// ORB FX: the distortion, delay and compressor of orb-engine (src/Effects.cpp through
// orb_fx.h) in series as a Rack module, mono in, stereo out.
//
// IN is a ReBirth mixer channel: through the distortion, dry to the outputs and into the delay
// by the SEND knob. SEND IN goes into the delay alone, at full send (a channel at level 127
// sending 127): with ORB Mix's SEND patched there and IN left free, the outputs carry the
// delay's return only, for ORB Mix's RET inputs.
//
// The effects run in 64-sample blocks at 44.1 kHz, as in ReBirth: the input is converted from
// Rack's sample rate to 44.1 kHz, processed a block at a time, and converted back, both ways
// with Rack's Speex resampler. Controls are read once per block. The delay follows the tempo
// measured on CLOCK (or the TEMPO knob while nothing is patched there), as ReBirth's delay
// follows the song's tempo.

#include "plugin.hpp"
#include "Limiter.hpp"
#include "Theme.hpp"

#include "orb_fx.h"

#include <cmath>
#include <cstring>

namespace {

const float GATE_HIGH = 1.f;
// Rack-rate input frames converted at a time
const int CHUNK = 16;
// 44.1 kHz frames waiting for a block (two channels interleaved: IN, SEND IN)
const int FIFO_CAP = 256;
// converted output frames (stereo): a block at 192 kHz is ~280 frames
const int OUT_CAP = 1024;
// a gap between clock pulses longer than this restarts the tempo measurement
const float MAX_CLOCK_GAP_S = 3.f;
// the clock periods averaged
const int PERIODS = 8;
// a measured tempo change smaller than this (milli-BPM) is ignored, so a jittery clock does
// not move the delay line's read position
const int TEMPO_HYSTERESIS = 50;

// clock pulses per 16th step; 0.25 is one pulse per beat
const float PULSES_PER_STEP[] = {1.f, 2.f, 3.f, 4.f, 6.f, 12.f, 0.25f};
const int PULSES_PER_STEP_LEN = 7;

const NVGcolor ORANGE = nvgRGB(0xf2, 0x8a, 0x2e);

std::shared_ptr<window::Font> fxFont() {
	return APP->window->loadFont(asset::system("res/fonts/ShareTechMono-Regular.ttf"));
}

template <typename TBase = GrayModuleLightWidget>
struct TOrangeLight : TBase {
	TOrangeLight() {
		this->addBaseColor(ORANGE);
	}
};
using OrangeLight = TOrangeLight<>;

// The delay time of a steps byte at a tempo, in ms.
float delayMs(int steps, int mode, uint32_t milliBpm) {
	if (milliBpm == 0)
		return 0.f;
	float beat = 60000.f * 1000.f / milliBpm;
	return steps * beat / (mode == 0 ? 3.f : 4.f);
}

}  // namespace

struct OrbFxModule : Module, orbtheme::Themed {
	enum ParamId {
		DIST_ON_PARAM,
		DIST_AMOUNT_PARAM,
		DIST_SHAPE_PARAM,
		DELAY_ON_PARAM,
		DELAY_STEPS_PARAM,
		DELAY_MODE_PARAM,
		DELAY_FEEDBACK_PARAM,
		DELAY_PAN_PARAM,
		DELAY_SEND_PARAM,
		COMP_ON_PARAM,
		COMP_AMOUNT_PARAM,
		COMP_THRESHOLD_PARAM,
		TEMPO_PARAM,
		PARAMS_LEN
	};
	enum InputId {
		DIST_AMOUNT_INPUT,
		DIST_SHAPE_INPUT,
		DELAY_STEPS_INPUT,
		DELAY_FEEDBACK_INPUT,
		DELAY_PAN_INPUT,
		DELAY_SEND_INPUT,
		COMP_AMOUNT_INPUT,
		COMP_THRESHOLD_INPUT,
		AUDIO_INPUT,
		CLOCK_INPUT,
		SEND_IN_INPUT,
		INPUTS_LEN
	};
	enum OutputId { LEFT_OUTPUT, RIGHT_OUTPUT, OUTPUTS_LEN };
	enum LightId { DIST_ON_LIGHT, DELAY_ON_LIGHT, COMP_ON_LIGHT, CLOCK_LIGHT, LIGHTS_LEN };

	OrbFx* fx = nullptr;

	dsp::SampleRateConverter<2> srcIn;
	dsp::SampleRateConverter<2> srcOut;
	float inChunk[2 * CHUNK] = {};
	int inChunkLen = 0;
	float fifo[2 * FIFO_CAP] = {};
	int fifoLen = 0;
	float outBuf[2 * OUT_CAP] = {};
	int outRead = 0, outLen = 0;
	bool priming = true;
	int primeFrames = CHUNK + 72;

	// the tempo: measured on CLOCK, else the TEMPO knob
	dsp::SchmittTrigger clockTrigger;
	dsp::PulseGenerator clockLight;
	int64_t now = 0;
	int64_t lastClock = -1;
	int64_t periods[PERIODS] = {};
	int periodCount = 0, periodPos = 0;
	uint32_t measuredTempo = 0;  // 0 until two pulses came
	uint32_t tempo = ORB_FX_DEFAULT_TEMPO;  // what the delay follows
	float sampleRate = 44100.f;

	int pulsesIndex = 0;
	bool compMaster = true;
	bool limiter = true;

	// the meters' bytes, for the panel
	uint8_t distMeter = 0, delayMeter = 0, compGain = 0, compPeak = 0;
	uint8_t stepsShown = 3, modeShown = 1;

	OrbFxModule() {
		config(PARAMS_LEN, INPUTS_LEN, OUTPUTS_LEN, LIGHTS_LEN);
		// ReBirth's defaults (dist.rs, delay.rs, comp.rs: DEFAULTS); the controls run 0..127
		configSwitch(DIST_ON_PARAM, 0.f, 1.f, 1.f, "Distortion", {"Off", "On"});
		configParam(DIST_AMOUNT_PARAM, 0.f, 127.f, 70.f, "Distortion amount");
		configParam(DIST_SHAPE_PARAM, 0.f, 127.f, 0.f, "Distortion shape (0: hard clip)");
		configSwitch(DELAY_ON_PARAM, 0.f, 1.f, 1.f, "Delay", {"Off (clears the line)", "On"});
		struct StepsQuantity : ParamQuantity {
			std::string getDisplayValueString() override {
				OrbFxModule* m = reinterpret_cast<OrbFxModule*>(module);
				int steps = (int) std::round(getValue());
				if (!m)
					return string::f("%d", steps);
				int mode = m->params[DELAY_MODE_PARAM].getValue() > 0.5f ? 1 : 0;
				return string::f("%d (%.0f ms at %.1f BPM)", steps, delayMs(steps, mode, m->tempo),
					m->tempo / 1000.f);
			}
		};
		configParam<StepsQuantity>(DELAY_STEPS_PARAM, 1.f, 32.f, 3.f, "Delay time, in steps");
		configSwitch(DELAY_MODE_PARAM, 0.f, 1.f, 1.f, "Delay step", {"1/8 triplet (1/3 beat)", "1/16"});
		configParam(DELAY_FEEDBACK_PARAM, 0.f, 127.f, 80.f, "Delay feedback");
		configParam(DELAY_PAN_PARAM, 0.f, 127.f, 64.f, "Delay pan (64: centre)");
		configParam(DELAY_SEND_PARAM, 0.f, 127.f, 64.f, "Delay send (the input into the delay)");
		configSwitch(COMP_ON_PARAM, 0.f, 1.f, 1.f, "Compressor", {"Off", "On"});
		configParam(COMP_AMOUNT_PARAM, 0.f, 127.f, 70.f, "Compressor amount");
		configParam(COMP_THRESHOLD_PARAM, 0.f, 127.f, 64.f, "Compressor threshold");
		configParam(TEMPO_PARAM, 20.f, 300.f, 120.f, "Tempo without a clock", " BPM");
		for (int p : {DIST_AMOUNT_PARAM, DIST_SHAPE_PARAM, DELAY_STEPS_PARAM, DELAY_FEEDBACK_PARAM,
			     DELAY_PAN_PARAM, DELAY_SEND_PARAM, COMP_AMOUNT_PARAM, COMP_THRESHOLD_PARAM})
			getParamQuantity(p)->snapEnabled = true;
		getParamQuantity(TEMPO_PARAM)->displayPrecision = 4;

		configInput(DIST_AMOUNT_INPUT, "Distortion amount CV (±10 V = ±127)");
		configInput(DIST_SHAPE_INPUT, "Distortion shape CV (±10 V = ±127)");
		configInput(DELAY_STEPS_INPUT, "Delay steps CV (±10 V = ±32 steps)");
		configInput(DELAY_FEEDBACK_INPUT, "Delay feedback CV (±10 V = ±127)");
		configInput(DELAY_PAN_INPUT, "Delay pan CV (±10 V = ±127)");
		configInput(DELAY_SEND_INPUT, "Delay send CV (±10 V = ±127)");
		configInput(COMP_AMOUNT_INPUT, "Compressor amount CV (±10 V = ±127)");
		configInput(COMP_THRESHOLD_INPUT, "Compressor threshold CV (±10 V = ±127)");
		configInput(AUDIO_INPUT, "Audio (5 V is the effects' full scale)");
		configInput(SEND_IN_INPUT,
			"Send in: into the delay alone at full send, no dry signal (ORB Mix's SEND; leave IN free for the "
			"delay's return only)");
		configInput(CLOCK_INPUT, "Clock: the delay follows its tempo (one pulse per 16th by default)");
		configOutput(LEFT_OUTPUT, "Left (with the right unpatched: the mono mix; soft limited to ±10 V)");
		configOutput(RIGHT_OUTPUT, "Right (soft limited to ±10 V)");
		configBypass(AUDIO_INPUT, LEFT_OUTPUT);
		configBypass(AUDIO_INPUT, RIGHT_OUTPUT);

		fx = orb_fx_new();
		srcIn.setChannels(2);
		srcOut.setChannels(2);
	}

	~OrbFxModule() override {
		orb_fx_free(fx);
	}

	void onReset(const ResetEvent& e) override {
		Module::onReset(e);
		orb_fx_reset(fx);
		pulsesIndex = 0;
		compMaster = true;
		limiter = true;
		resetClock();
	}

	void onSampleRateChange(const SampleRateChangeEvent& e) override {
		sampleRate = e.sampleRate;
		int rate = (int) std::round(e.sampleRate);
		srcIn.setRates(rate, ORB_FX_SAMPLE_RATE);
		srcOut.setRates(ORB_FX_SAMPLE_RATE, rate);
		// the output waits until it holds a block and a chunk, so a block's frames arrive
		// before the last ones run out
		primeFrames = (int) std::ceil(ORB_FX_BLOCK * e.sampleRate / ORB_FX_SAMPLE_RATE) + CHUNK + 8;
		inChunkLen = 0;
		fifoLen = 0;
		outRead = outLen = 0;
		priming = true;
		resetClock();
	}

	void resetClock() {
		lastClock = -1;
		periodCount = periodPos = 0;
		measuredTempo = 0;
	}

	// A knob plus its CV, as an effect's byte.
	uint8_t control(int param, int input, float cvScale = 127.f, int lo = 0, int hi = 127) {
		float v = params[param].getValue() + inputs[input].getVoltage() / 10.f * cvScale;
		return (uint8_t) clamp((int) std::round(v), lo, hi);
	}

	void applyParams() {
		orb_fx_set_param(fx, ORB_FX_DIST, ORB_FX_ENABLED, params[DIST_ON_PARAM].getValue() > 0.5f);
		orb_fx_set_param(fx, ORB_FX_DIST, ORB_FX_DIST_AMOUNT, control(DIST_AMOUNT_PARAM, DIST_AMOUNT_INPUT));
		orb_fx_set_param(fx, ORB_FX_DIST, ORB_FX_DIST_SHAPE, control(DIST_SHAPE_PARAM, DIST_SHAPE_INPUT));
		stepsShown = control(DELAY_STEPS_PARAM, DELAY_STEPS_INPUT, 32.f, 1, 32);
		modeShown = params[DELAY_MODE_PARAM].getValue() > 0.5f ? 1 : 0;
		orb_fx_set_param(fx, ORB_FX_DELAY, ORB_FX_ENABLED, params[DELAY_ON_PARAM].getValue() > 0.5f);
		orb_fx_set_param(fx, ORB_FX_DELAY, ORB_FX_DELAY_STEPS, stepsShown);
		orb_fx_set_param(fx, ORB_FX_DELAY, ORB_FX_DELAY_MODE, modeShown);
		orb_fx_set_param(fx, ORB_FX_DELAY, ORB_FX_DELAY_FEEDBACK,
			control(DELAY_FEEDBACK_PARAM, DELAY_FEEDBACK_INPUT));
		orb_fx_set_param(fx, ORB_FX_DELAY, ORB_FX_DELAY_PAN, control(DELAY_PAN_PARAM, DELAY_PAN_INPUT));
		orb_fx_set_send(fx, control(DELAY_SEND_PARAM, DELAY_SEND_INPUT));
		orb_fx_set_param(fx, ORB_FX_COMP, ORB_FX_ENABLED, params[COMP_ON_PARAM].getValue() > 0.5f);
		orb_fx_set_param(fx, ORB_FX_COMP, ORB_FX_COMP_AMOUNT, control(COMP_AMOUNT_PARAM, COMP_AMOUNT_INPUT));
		orb_fx_set_param(fx, ORB_FX_COMP, ORB_FX_COMP_THRESHOLD,
			control(COMP_THRESHOLD_PARAM, COMP_THRESHOLD_INPUT));
		orb_fx_set_comp_on_master(fx, compMaster);
		orb_fx_set_tempo(fx, tempo);
	}

	// Measures the tempo from the clock's period, averaged over the last PERIODS pulses.
	void processClock() {
		if (!inputs[CLOCK_INPUT].isConnected()) {
			resetClock();
			tempo = (uint32_t) std::round(params[TEMPO_PARAM].getValue() * 1000.f);
			return;
		}
		if (clockTrigger.process(inputs[CLOCK_INPUT].getVoltage(), 0.1f, GATE_HIGH)) {
			clockLight.trigger(0.03f);
			if (lastClock >= 0) {
				int64_t p = now - lastClock;
				if (p > (int64_t) (sampleRate * MAX_CLOCK_GAP_S) || p <= 0) {
					periodCount = periodPos = 0;
				}
				else {
					// a jump of more than 5% starts the average again, so tempo changes are quick
					if (periodCount > 0) {
						int64_t last = periods[(periodPos + PERIODS - 1) % PERIODS];
						if (std::abs((double) (p - last)) > 0.05 * (double) last)
							periodCount = periodPos = 0;
					}
					periods[periodPos] = p;
					periodPos = (periodPos + 1) % PERIODS;
					if (periodCount < PERIODS)
						periodCount++;
					int64_t sum = 0;
					for (int i = 0; i < periodCount; i++)
						sum += periods[i];
					double period = (double) sum / periodCount;
					// BPM = 60 s / (a 16th's period * 4)
					double stepS = period / sampleRate * PULSES_PER_STEP[pulsesIndex];
					double bpm = 60.0 / (4.0 * stepS);
					uint32_t t = (uint32_t) std::min(std::max(std::round(bpm * 1000.0), 1000.0), 999000.0);
					if (measuredTempo == 0 || std::abs((double) t - (double) measuredTempo) >= TEMPO_HYSTERESIS)
						measuredTempo = t;
				}
			}
			lastClock = now;
		}
		if (measuredTempo)
			tempo = measuredTempo;
		else
			tempo = (uint32_t) std::round(params[TEMPO_PARAM].getValue() * 1000.f);
	}

	// Runs every full block in the 44.1 kHz FIFO and appends its converted output.
	void runBlocks() {
		while (fifoLen >= ORB_FX_BLOCK) {
			applyParams();
			float in[ORB_FX_BLOCK], sendIn[ORB_FX_BLOCK];
			for (int i = 0; i < ORB_FX_BLOCK; i++) {
				in[i] = fifo[2 * i];
				sendIn[i] = fifo[2 * i + 1];
			}
			float l[ORB_FX_BLOCK], r[ORB_FX_BLOCK];
			orb_fx_process_send(fx, in, inputs[SEND_IN_INPUT].isConnected() ? sendIn : nullptr, l, r);
			fifoLen -= ORB_FX_BLOCK;
			std::memmove(fifo, fifo + 2 * ORB_FX_BLOCK, 2 * fifoLen * sizeof(float));
			distMeter = orb_fx_get_param(fx, ORB_FX_DIST, ORB_FX_DIST_METER);
			delayMeter = orb_fx_get_param(fx, ORB_FX_DELAY, ORB_FX_DELAY_METER);
			compGain = orb_fx_get_param(fx, ORB_FX_COMP, ORB_FX_COMP_GAIN_METER);
			compPeak = orb_fx_get_param(fx, ORB_FX_COMP, ORB_FX_COMP_PEAK_METER);

			float st[2 * ORB_FX_BLOCK];
			for (int i = 0; i < ORB_FX_BLOCK; i++) {
				st[2 * i] = l[i];
				st[2 * i + 1] = r[i];
			}
			if (outRead > 0) {
				std::memmove(outBuf, outBuf + 2 * outRead, 2 * (outLen - outRead) * sizeof(float));
				outLen -= outRead;
				outRead = 0;
			}
			int inFrames = ORB_FX_BLOCK;
			int outFrames = OUT_CAP - outLen;
			srcOut.process(st, 2, &inFrames, outBuf + 2 * outLen, 2, &outFrames);
			outLen += outFrames;
		}
	}

	void process(const ProcessArgs& args) override {
		now++;
		processClock();

		// the input, in units of the effects' full scale; NaN and inf would stick in the line
		float x = inputs[AUDIO_INPUT].getVoltage() / orblimit::GAIN;
		if (!std::isfinite(x))
			x = 0.f;
		float y = inputs[SEND_IN_INPUT].getVoltage() / orblimit::GAIN;
		if (!std::isfinite(y))
			y = 0.f;
		inChunk[2 * inChunkLen] = x;
		inChunk[2 * inChunkLen + 1] = y;
		inChunkLen++;
		if (inChunkLen == CHUNK) {
			int inFrames = CHUNK;
			int outFrames = FIFO_CAP - fifoLen;
			srcIn.process(inChunk, 2, &inFrames, fifo + 2 * fifoLen, 2, &outFrames);
			fifoLen += outFrames;
			inChunkLen -= inFrames;
			if (inChunkLen > 0)
				std::memmove(inChunk, inChunk + 2 * inFrames, 2 * inChunkLen * sizeof(float));
			runBlocks();
		}

		float l = 0.f, r = 0.f;
		if (priming && outLen - outRead >= primeFrames)
			priming = false;
		if (!priming) {
			if (outRead < outLen) {
				l = outBuf[2 * outRead];
				r = outBuf[2 * outRead + 1];
				outRead++;
			}
			else {
				priming = true;
			}
		}
		if (!outputs[RIGHT_OUTPUT].isConnected())
			l = r = 0.5f * (l + r);
		l *= orblimit::GAIN;
		r *= orblimit::GAIN;
		if (limiter) {
			l = orblimit::softLimit(l);
			r = orblimit::softLimit(r);
		}
		outputs[LEFT_OUTPUT].setVoltage(l);
		outputs[RIGHT_OUTPUT].setVoltage(r);

		lights[DIST_ON_LIGHT].setBrightness(params[DIST_ON_PARAM].getValue());
		lights[DELAY_ON_LIGHT].setBrightness(params[DELAY_ON_PARAM].getValue());
		lights[COMP_ON_LIGHT].setBrightness(params[COMP_ON_PARAM].getValue());
		lights[CLOCK_LIGHT].setBrightness(clockLight.process(args.sampleTime) ? 1.f : 0.f);
	}

	json_t* dataToJson() override {
		json_t* root = json_object();
		json_object_set_new(root, "pulsesPerStep", json_real(PULSES_PER_STEP[pulsesIndex]));
		json_object_set_new(root, "compMaster", json_boolean(compMaster));
		json_object_set_new(root, "limiter", json_boolean(limiter));
		themeToJson(root);
		return root;
	}

	void dataFromJson(json_t* root) override {
		if (json_t* pp = json_object_get(root, "pulsesPerStep")) {
			double v = json_number_value(pp);
			for (int i = 0; i < PULSES_PER_STEP_LEN; i++)
				if (PULSES_PER_STEP[i] == (float) v)
					pulsesIndex = i;
		}
		if (json_t* c = json_object_get(root, "compMaster"))
			compMaster = json_is_true(c);
		if (json_t* l = json_object_get(root, "limiter"))
			limiter = json_is_true(l);
		themeFromJson(root);
	}
};

namespace {

// The panel layout in millimetres (20 HP), shared by the widgets and the labels.
namespace layout {
const float COL[6] = {10.f, 26.f, 42.f, 58.f, 74.f, 90.f};
const float DIST_ROW = 29.f;
const float DELAY_ROW1 = 57.f;
const float DELAY_ROW2 = 74.5f;
const float COMP_ROW = 98.5f;
const float IO_ROW = 118.5f;
const float READOUT_X = 42.f;
// the meters: 8 segments upwards from their bottom edge
const float SEG_W = 3.f, SEG_H = 1.6f, SEG_GAP = 0.6f;
const int SEGS = 8;
}  // namespace layout

// The labels, drawn with Rack's own font (Rack's SVG renderer draws no text).
struct FxLabels : TransparentWidget {
	struct Label {
		float x, y, size;
		const char* text;
		bool bright;
	};
	std::vector<Label> labels;
	engine::Module* module = nullptr;

	void add(float x, float y, const char* text, float size = 7.f, bool bright = false) {
		labels.push_back({x, y, size, text, bright});
	}

	void draw(const DrawArgs& args) override {
		std::shared_ptr<window::Font> font = fxFont();
		if (!font)
			return;
		nvgFontFaceId(args.vg, font->handle);
		nvgTextAlign(args.vg, NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE);
		for (const Label& l : labels) {
			nvgFontSize(args.vg, l.size);
			nvgFillColor(args.vg, orbtheme::labelColor(module, "OrbFx", l.x, l.y, l.bright));
			nvgText(args.vg, mm2px(l.x), mm2px(l.y), l.text, nullptr);
		}
	}
};

// The LED meters and the delay's readout. The unlit segments and the readout's frame are panel;
// the lit segments and the readout's text are in Rack's light layer, so they glow in the dark.
struct FxDisplay : TransparentWidget {
	OrbFxModule* module = nullptr;

	// a meter: its byte against its thresholds (bytes), at (x, bottom)
	struct Meter {
		float x, bottom;
		const uint8_t* thresholds;
	};

	static void rect(NVGcontext* vg, float x, float y, float w, float h, NVGcolor c) {
		nvgBeginPath(vg);
		nvgRoundedRect(vg, mm2px(x), mm2px(y), mm2px(w), mm2px(h), mm2px(0.3f));
		nvgFillColor(vg, c);
		nvgFill(vg);
	}

	// an LED with its halo, which follows Rack's "Light bloom" setting as Rack's lights do
	static void led(NVGcontext* vg, float x, float y, float w, float h, NVGcolor c) {
		float bloom = settings::haloBrightness;
		if (bloom > 0.f) {
			float g = 0.6f + 3.f * bloom;
			nvgBeginPath(vg);
			nvgRect(vg, mm2px(x - g), mm2px(y - g), mm2px(w + 2 * g), mm2px(h + 2 * g));
			NVGcolor inner = c;
			inner.a = std::min(1.f, 1.2f * bloom);
			NVGcolor outer = c;
			outer.a = 0.f;
			nvgFillPaint(vg, nvgBoxGradient(vg, mm2px(x), mm2px(y), mm2px(w), mm2px(h), mm2px(0.8f),
				mm2px(2 * g), inner, outer));
			nvgGlobalCompositeBlendFunc(vg, NVG_ONE_MINUS_DST_COLOR, NVG_ONE);
			nvgFill(vg);
			nvgGlobalCompositeOperation(vg, NVG_SOURCE_OVER);
		}
		rect(vg, x, y, w, h, c);
	}

	static NVGcolor segColor(int i) {
		if (i >= 7)
			return nvgRGB(0xe0, 0x40, 0x30);
		if (i >= 5)
			return nvgRGB(0xf0, 0xc0, 0x30);
		return nvgRGB(0x50, 0xd0, 0x70);
	}

	void meter(NVGcontext* vg, float x, float bottom, const uint8_t* th, uint8_t value, bool lit) {
		using namespace layout;
		for (int i = 0; i < SEGS; i++) {
			float y = bottom - (i + 1) * SEG_H - i * SEG_GAP;
			bool on = value >= th[i] && th[i] > 0;
			if (!lit)
				rect(vg, x - SEG_W / 2, y, SEG_W, SEG_H, nvgRGB(0x18, 0x19, 0x1d));
			else if (on)
				led(vg, x - SEG_W / 2, y, SEG_W, SEG_H, segColor(i));
		}
	}

	void paint(NVGcontext* vg, bool lit) {
		using namespace layout;
		// the levels in dB of full scale (127): -36, -30, -24, -18, -12, -6, -3, 0
		static const uint8_t LEVEL[SEGS] = {2, 4, 8, 16, 32, 64, 90, 127};
		// the compressor's gain, min(G * 18, 127): -12, -6, -3, 0, +3, +6, +12, +16 dB
		static const uint8_t GAIN[SEGS] = {5, 9, 13, 18, 25, 36, 72, 114};
		uint8_t dm = module ? module->distMeter : 0;
		uint8_t sm = module ? module->delayMeter : 0;
		uint8_t cg = module ? module->compGain : 18;
		uint8_t cp = module ? module->compPeak : 0;
		meter(vg, COL[5], 36.f, LEVEL, dm, lit);
		meter(vg, COL[0], 81.f, LEVEL, sm, lit);
		meter(vg, 87.f, 105.5f, GAIN, cg, lit);
		meter(vg, 93.f, 105.5f, LEVEL, cp, lit);
		if (lit) {
			std::shared_ptr<window::Font> font = fxFont();
			if (!font)
				return;
			nvgFontFaceId(vg, font->handle);
			nvgTextAlign(vg, NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE);
			nvgFillColor(vg, ORANGE);
			int steps = module ? module->stepsShown : 3;
			int mode = module ? module->modeShown : 1;
			uint32_t t = module ? module->tempo : ORB_FX_DEFAULT_TEMPO;
			std::string a = string::f("%d x %s", steps, mode ? "1/16" : "1/8T");
			std::string b = string::f("%.1f BPM", t / 1000.f);
			nvgFontSize(vg, 7.f);
			nvgText(vg, mm2px(READOUT_X), mm2px(DELAY_ROW2 - 2.4f), a.c_str(), nullptr);
			nvgFontSize(vg, 6.f);
			nvgText(vg, mm2px(READOUT_X), mm2px(DELAY_ROW2 + 2.4f), b.c_str(), nullptr);
		}
	}

	void draw(const DrawArgs& args) override {
		paint(args.vg, false);
		Widget::draw(args);
	}

	void drawLayer(const DrawArgs& args, int layer) override {
		if (layer == 1)
			paint(args.vg, true);
		Widget::drawLayer(args, layer);
	}
};

}  // namespace

struct OrbFxWidget : ModuleWidget {
	int shownTheme = -1;

	void step() override {
		orbtheme::updatePanel(this, "OrbFx", &shownTheme);
		ModuleWidget::step();
	}

	OrbFxWidget(OrbFxModule* module) {
		using namespace layout;
		typedef OrbFxModule M;
		setModule(module);
		setPanel(createPanel(asset::plugin(pluginInstance, "res/OrbFx.svg")));
		orbtheme::updatePanel(this, "OrbFx", &shownTheme);
		addChild(new orbtheme::WoodTrim(module, box.size, "OrbFx"));
		addChildBottom(new orbtheme::GrainBackground(module, box.size));

		addChild(createWidget<ScrewSilver>(Vec(RACK_GRID_WIDTH, 0)));
		addChild(createWidget<ScrewSilver>(Vec(box.size.x - 2 * RACK_GRID_WIDTH, 0)));
		addChild(createWidget<ScrewSilver>(Vec(RACK_GRID_WIDTH, RACK_GRID_HEIGHT - RACK_GRID_WIDTH)));
		addChild(createWidget<ScrewSilver>(
			Vec(box.size.x - 2 * RACK_GRID_WIDTH, RACK_GRID_HEIGHT - RACK_GRID_WIDTH)));

		FxDisplay* display = createWidget<FxDisplay>(Vec(0, 0));
		display->module = module;
		display->box.size = box.size;
		addChild(display);

		FxLabels* labels = createWidget<FxLabels>(Vec(0, 0));
		labels->module = module;
		labels->box.size = box.size;
		labels->add(50.8f, 8.f, "ORB FX", 14.f, true);

		// Every label of a row sits on one line, the knobs' (LABEL_DY above the row), so knobs,
		// jacks and switches side by side read level; all control labels have one size.
		const float LABEL_DY = 8.8f;
		const float LABEL_SIZE = 7.f;
		auto knob = [&](float x, float y, int param, const char* name) {
			addParam(createParamCentered<orbtheme::Knob>(mm2px(Vec(x, y)), module, param));
			labels->add(x, y - LABEL_DY, name, LABEL_SIZE);
		};
		auto jack = [&](float x, float y, int input, const char* name, float labelY) {
			addInput(createInputCentered<PJ301MPort>(mm2px(Vec(x, y)), module, input));
			labels->add(x, labelY, name, LABEL_SIZE);
		};
		// an effect's on button, its name above it on the row's label line
		auto onSwitch = [&](float y, int param, int light, const char* name) {
			addParam(createLightParamCentered<VCVLightBezelLatch<OrangeLight>>(mm2px(Vec(COL[0], y)), module,
				param, light));
			labels->add(COL[0], y - LABEL_DY, name, 8.f, true);
		};

		// distortion
		onSwitch(DIST_ROW, M::DIST_ON_PARAM, M::DIST_ON_LIGHT, "DIST");
		knob(COL[1], DIST_ROW, M::DIST_AMOUNT_PARAM, "AMOUNT");
		knob(COL[2], DIST_ROW, M::DIST_SHAPE_PARAM, "SHAPE");
		jack(COL[3], DIST_ROW, M::DIST_AMOUNT_INPUT, "AMT", DIST_ROW - LABEL_DY);
		jack(COL[4], DIST_ROW, M::DIST_SHAPE_INPUT, "SHAPE", DIST_ROW - LABEL_DY);
		labels->add(COL[5], 38.3f, "IN", 5.5f);

		// delay
		onSwitch(DELAY_ROW1, M::DELAY_ON_PARAM, M::DELAY_ON_LIGHT, "DELAY");
		knob(COL[1], DELAY_ROW1, M::DELAY_STEPS_PARAM, "STEPS");
		addParam(createParamCentered<CKSS>(mm2px(Vec(COL[2], DELAY_ROW1)), module, M::DELAY_MODE_PARAM));
		labels->add(COL[2], DELAY_ROW1 - LABEL_DY, "1/16", LABEL_SIZE);
		labels->add(COL[2], DELAY_ROW1 + LABEL_DY, "1/8T", LABEL_SIZE);
		knob(COL[3], DELAY_ROW1, M::DELAY_FEEDBACK_PARAM, "FEEDBK");
		knob(COL[4], DELAY_ROW1, M::DELAY_PAN_PARAM, "PAN");
		knob(COL[5], DELAY_ROW1, M::DELAY_SEND_PARAM, "SEND");
		const float row2Label = DELAY_ROW2 - 6.f;
		jack(COL[1], DELAY_ROW2, M::DELAY_STEPS_INPUT, "STEPS", row2Label);
		jack(COL[3], DELAY_ROW2, M::DELAY_FEEDBACK_INPUT, "FB", row2Label);
		jack(COL[4], DELAY_ROW2, M::DELAY_PAN_INPUT, "PAN", row2Label);
		jack(COL[5], DELAY_ROW2, M::DELAY_SEND_INPUT, "SEND", row2Label);
		labels->add(COL[0] + 4.f, 72.f, "S", 5.5f);
		labels->add(COL[0] + 4.f, 75.f, "N", 5.5f);
		labels->add(COL[0] + 4.f, 78.f, "D", 5.5f);

		// compressor
		onSwitch(COMP_ROW, M::COMP_ON_PARAM, M::COMP_ON_LIGHT, "COMP");
		knob(COL[1], COMP_ROW, M::COMP_AMOUNT_PARAM, "AMOUNT");
		knob(COL[2], COMP_ROW, M::COMP_THRESHOLD_PARAM, "THRESH");
		jack(COL[3], COMP_ROW, M::COMP_AMOUNT_INPUT, "AMT", COMP_ROW - LABEL_DY);
		jack(COL[4], COMP_ROW, M::COMP_THRESHOLD_INPUT, "THR", COMP_ROW - LABEL_DY);
		labels->add(87.f, 107.5f, "G", 5.5f);
		labels->add(93.f, 107.5f, "IN", 5.5f);

		// input, clock, tempo, outputs
		const float ioLabel = IO_ROW - 6.f;
		jack(COL[0], IO_ROW, M::AUDIO_INPUT, "IN", ioLabel);
		jack(COL[1], IO_ROW, M::SEND_IN_INPUT, "SEND IN", ioLabel);
		jack(COL[2], IO_ROW, M::CLOCK_INPUT, "CLOCK", ioLabel);
		addChild(createLightCentered<SmallLight<YellowLight>>(mm2px(Vec(COL[2] + 5.5f, IO_ROW - 3.5f)), module,
			M::CLOCK_LIGHT));
		addParam(createParamCentered<orbtheme::SmallKnob>(mm2px(Vec(COL[3], IO_ROW)), module, M::TEMPO_PARAM));
		labels->add(COL[3], ioLabel, "TEMPO", LABEL_SIZE);
		addOutput(createOutputCentered<PJ301MPort>(mm2px(Vec(COL[4], IO_ROW)), module, M::LEFT_OUTPUT));
		labels->add(COL[4], ioLabel, "OUT L", LABEL_SIZE, true);
		addOutput(createOutputCentered<PJ301MPort>(mm2px(Vec(COL[5], IO_ROW)), module, M::RIGHT_OUTPUT));
		labels->add(COL[5], ioLabel, "OUT R", LABEL_SIZE, true);

		addChild(labels);
	}

	void appendContextMenu(Menu* menu) override {
		OrbFxModule* module = getModule<OrbFxModule>();
		menu->addChild(new MenuSeparator);
		menu->addChild(createIndexPtrSubmenuItem("Panel", orbtheme::themeNames(), &module->theme));
		menu->addChild(createIndexPtrSubmenuItem("Trim", orbtheme::trimNames(), &module->trim));
		menu->addChild(createIndexPtrSubmenuItem("Background", orbtheme::backgroundNames(), &module->grain));
		menu->addChild(createIndexPtrSubmenuItem("Clock pulses per step",
			{"1 (16ths)", "2", "3", "4 (16 PPQN)", "6 (24 PPQN)", "12 (48 PPQN)", "1 per beat (quarter notes)"},
			&module->pulsesIndex));
		menu->addChild(createIndexSubmenuItem("Compressor position",
			{"Master: after the delay (stereo, linked)", "Channel: before the delay (mono)"},
			[=]() { return module->compMaster ? 0 : 1; },
			[=](size_t i) { module->compMaster = i == 0; }));
		menu->addChild(createBoolPtrMenuItem("Output soft limiter (untouched below 8 V, ceiling 10 V)", "",
			&module->limiter));
	}
};

Model* modelOrbFx = createModel<OrbFxModule, OrbFxWidget>("FX");
