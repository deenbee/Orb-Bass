// ORB PCF: ReBirth 2.0's pattern controlled filter (orb-engine's pcf.rs, ported in src/Pcf.cpp
// through orb_pcf.h) as a Rack module, mono in, mono out.
//
// A low-pass or band-pass filter whose cutoff follows an envelope; one of 55 step patterns
// (the WAVE) triggers the envelope, its steps following the song position. Here the position
// comes from CLOCK (one pulse per 16th by default) and RESET, or from the TEMPO knob while
// nothing is patched to CLOCK. As ORB FX, the filter runs in 64-sample blocks at 44.1 kHz, the
// input and output converted with Rack's Speex resampler; controls are read once per block.

#include "plugin.hpp"
#include "DisplayStyle.hpp"
#include "Limiter.hpp"
#include "Theme.hpp"

#include "orb_pcf.h"
#include "Pcf.hpp"

#include <cmath>
#include <cstring>

namespace {

const float GATE_HIGH = 1.f;
const int CHUNK = 16;
const int FIFO_CAP = 256;
const int OUT_CAP = 1024;
// a gap between clock pulses longer than this: the position stops interpolating
const float MAX_CLOCK_GAP_S = 3.f;
// clock pulses per 16th step; 0.25 is one pulse per beat
const float PULSES_PER_STEP[] = {1.f, 2.f, 3.f, 4.f, 6.f, 12.f, 0.25f};
const int PULSES_PER_STEP_LEN = 7;

const NVGcolor ORANGE = nvgRGB(0xf2, 0x8a, 0x2e);

std::shared_ptr<window::Font> pcfFont() {
	return APP->window->loadFont(asset::system("res/fonts/ShareTechMono-Regular.ttf"));
}

template <typename TBase = GrayModuleLightWidget>
struct TOrangeLight : TBase {
	TOrangeLight() {
		this->addBaseColor(ORANGE);
	}
};
using OrangeLight = TOrangeLight<>;

}  // namespace

struct OrbPcfModule : Module, orbtheme::Themed {
	enum ParamId {
		ON_PARAM,
		WAVE_PARAM,
		MODE_PARAM,
		FREQ_PARAM,
		RESO_PARAM,
		AMOUNT_PARAM,
		DECAY_PARAM,
		TEMPO_PARAM,
		PARAMS_LEN
	};
	enum InputId {
		WAVE_INPUT,
		FREQ_INPUT,
		RESO_INPUT,
		AMOUNT_INPUT,
		DECAY_INPUT,
		AUDIO_INPUT,
		CLOCK_INPUT,
		RESET_INPUT,
		INPUTS_LEN
	};
	enum OutputId { AUDIO_OUTPUT, OUTPUTS_LEN };
	enum LightId { ON_LIGHT, CLOCK_LIGHT, LIGHTS_LEN };

	OrbPcf* pcf = nullptr;

	dsp::SampleRateConverter<1> srcIn, srcOut;
	float inChunk[CHUNK] = {};
	int inChunkLen = 0;
	float fifo[FIFO_CAP] = {};
	int fifoLen = 0;
	float outBuf[OUT_CAP] = {};
	int outRead = 0, outLen = 0;
	bool priming = true;
	int primeFrames = CHUNK + 72;
	float sampleRate = 44100.f;

	// the song position in ticks (48 per 16th): advanced by the clock's pulses and
	// interpolated between them, or run by the TEMPO knob
	dsp::SchmittTrigger clockTrigger, resetTrigger;
	dsp::PulseGenerator clockLight;
	int64_t now = 0;
	int64_t lastClock = -1;
	int64_t clockPeriod = 0;  // 0 until two pulses came
	int64_t pulseTicks = 0;   // the ticks of the pulses so far
	bool firstPulse = true;
	double freeTicks = 0.0;   // the position without a clock
	int pulsesIndex = 0;
	bool limiter = true;
	int displayStyle = orbdisplay::COLORS;  // the display's colors (src/DisplayStyle.hpp)

	// for the display
	int waveShown = 24;
	int32_t tickShown = 0;
	float envShown = 0.f;

	OrbPcfModule() {
		config(PARAMS_LEN, INPUTS_LEN, OUTPUTS_LEN, LIGHTS_LEN);
		// ReBirth's defaults (pcf.rs: DEFAULTS); the controls run 0..127
		configSwitch(ON_PARAM, 0.f, 1.f, 1.f, "PCF", {"Off", "On"});
		configParam(WAVE_PARAM, 1.f, ORB_PCF_WAVES, 25.f, "Wave (the trigger pattern)");
		configSwitch(MODE_PARAM, 0.f, 1.f, 1.f, "Filter", {"Band-pass", "Low-pass"});
		configParam(FREQ_PARAM, 0.f, 127.f, 70.f, "Frequency");
		configParam(RESO_PARAM, 0.f, 127.f, 64.f, "Resonance");
		configParam(AMOUNT_PARAM, 0.f, 127.f, 40.f, "Envelope amount");
		configParam(DECAY_PARAM, 0.f, 127.f, 90.f, "Envelope decay");
		configParam(TEMPO_PARAM, 20.f, 300.f, 120.f, "Tempo without a clock", " BPM");
		for (int p : {WAVE_PARAM, FREQ_PARAM, RESO_PARAM, AMOUNT_PARAM, DECAY_PARAM})
			getParamQuantity(p)->snapEnabled = true;
		getParamQuantity(TEMPO_PARAM)->displayPrecision = 4;

		configInput(WAVE_INPUT, "Wave CV (±10 V = ±54 waves)");
		configInput(FREQ_INPUT, "Frequency CV (±10 V = ±127)");
		configInput(RESO_INPUT, "Resonance CV (±10 V = ±127)");
		configInput(AMOUNT_INPUT, "Envelope amount CV (±10 V = ±127)");
		configInput(DECAY_INPUT, "Envelope decay CV (±10 V = ±127)");
		configInput(AUDIO_INPUT, "Audio (5 V is the filter's full scale)");
		configInput(CLOCK_INPUT, "Clock: the pattern's steps follow it (one pulse per 16th by default)");
		configInput(RESET_INPUT, "Reset: the pattern starts again at its first step");
		configOutput(AUDIO_OUTPUT, "Audio (soft limited to ±10 V)");
		configBypass(AUDIO_INPUT, AUDIO_OUTPUT);

		pcf = orb_pcf_new();
	}

	~OrbPcfModule() override {
		orb_pcf_free(pcf);
	}

	void onReset(const ResetEvent& e) override {
		Module::onReset(e);
		orb_pcf_free(pcf);
		pcf = orb_pcf_new();
		pulsesIndex = 0;
		limiter = true;
		resetPosition();
	}

	void onSampleRateChange(const SampleRateChangeEvent& e) override {
		sampleRate = e.sampleRate;
		int rate = (int) std::round(e.sampleRate);
		srcIn.setRates(rate, ORB_PCF_SAMPLE_RATE);
		srcOut.setRates(ORB_PCF_SAMPLE_RATE, rate);
		primeFrames = (int) std::ceil(ORB_PCF_BLOCK * e.sampleRate / ORB_PCF_SAMPLE_RATE) + CHUNK + 8;
		inChunkLen = 0;
		fifoLen = 0;
		outRead = outLen = 0;
		priming = true;
		lastClock = -1;
		clockPeriod = 0;
	}

	void resetPosition() {
		pulseTicks = 0;
		freeTicks = 0.0;
		firstPulse = true;
	}

	int ticksPerPulse() const {
		return (int) std::round(ORB_PCF_TICKS_PER_STEP / PULSES_PER_STEP[pulsesIndex]);
	}

	uint8_t control(int param, int input, float cvScale = 127.f, int lo = 0, int hi = 127) {
		float v = params[param].getValue() + inputs[input].getVoltage() / 10.f * cvScale;
		return (uint8_t) clamp((int) std::round(v), lo, hi);
	}

	void applyParams() {
		orb_pcf_set_param(pcf, ORB_PCF_ENABLED, params[ON_PARAM].getValue() > 0.5f);
		waveShown = control(WAVE_PARAM, WAVE_INPUT, ORB_PCF_WAVES - 1, 1, ORB_PCF_WAVES) - 1;
		orb_pcf_set_param(pcf, ORB_PCF_WAVE, (uint8_t) waveShown);
		orb_pcf_set_param(pcf, ORB_PCF_MODE, params[MODE_PARAM].getValue() > 0.5f ? 1 : 0);
		orb_pcf_set_param(pcf, ORB_PCF_FREQUENCY, control(FREQ_PARAM, FREQ_INPUT));
		orb_pcf_set_param(pcf, ORB_PCF_RESONANCE, control(RESO_PARAM, RESO_INPUT));
		orb_pcf_set_param(pcf, ORB_PCF_AMOUNT, control(AMOUNT_PARAM, AMOUNT_INPUT));
		orb_pcf_set_param(pcf, ORB_PCF_DECAY, control(DECAY_PARAM, DECAY_INPUT));
	}

	// The clock and the reset, at Rack's rate.
	void processPosition() {
		if (resetTrigger.process(inputs[RESET_INPUT].getVoltage(), 0.1f, GATE_HIGH))
			resetPosition();
		if (!inputs[CLOCK_INPUT].isConnected()) {
			lastClock = -1;
			clockPeriod = 0;
			return;
		}
		if (clockTrigger.process(inputs[CLOCK_INPUT].getVoltage(), 0.1f, GATE_HIGH)) {
			clockLight.trigger(0.03f);
			// the first pulse after a reset plays the first step; each later one moves a pulse on
			if (firstPulse)
				firstPulse = false;
			else
				pulseTicks += ticksPerPulse();
			if (lastClock >= 0) {
				int64_t p = now - lastClock;
				clockPeriod = p > 0 && p <= (int64_t) (sampleRate * MAX_CLOCK_GAP_S) ? p : 0;
			}
			lastClock = now;
		}
	}

	// The position for the block about to run.
	int32_t blockTick() {
		if (!inputs[CLOCK_INPUT].isConnected()) {
			double bpm = params[TEMPO_PARAM].getValue();
			int32_t t = (int32_t) freeTicks;
			// ticks per block: 4 sixteenths a beat, 48 ticks each
			freeTicks += ORB_PCF_BLOCK / (double) ORB_PCF_SAMPLE_RATE * bpm / 60.0 * 4.0 * ORB_PCF_TICKS_PER_STEP;
			if (freeTicks > 1e9)
				freeTicks = 0.0;
			return t;
		}
		if (firstPulse)
			return 0;
		int64_t t = pulseTicks;
		if (clockPeriod > 0 && lastClock >= 0) {
			// between pulses, the ticks of the pulse so far (never reaching the next pulse)
			double f = (double) (now - lastClock) / (double) clockPeriod;
			int tp = ticksPerPulse();
			t += std::min(tp - 1, (int) std::floor(f * tp));
		}
		if (t > 1000000000)
			pulseTicks = t = 0;
		return (int32_t) t;
	}

	void runBlocks() {
		while (fifoLen >= ORB_PCF_BLOCK) {
			applyParams();
			float b[ORB_PCF_BLOCK];
			std::memcpy(b, fifo, sizeof b);
			tickShown = blockTick();
			orb_pcf_process(pcf, b, tickShown);
			envShown = orb_pcf_envelope(pcf);
			fifoLen -= ORB_PCF_BLOCK;
			std::memmove(fifo, fifo + ORB_PCF_BLOCK, fifoLen * sizeof(float));
			if (outRead > 0) {
				std::memmove(outBuf, outBuf + outRead, (outLen - outRead) * sizeof(float));
				outLen -= outRead;
				outRead = 0;
			}
			int inFrames = ORB_PCF_BLOCK;
			int outFrames = OUT_CAP - outLen;
			srcOut.process(b, 1, &inFrames, outBuf + outLen, 1, &outFrames);
			outLen += outFrames;
		}
	}

	void process(const ProcessArgs& args) override {
		now++;
		processPosition();

		float x = inputs[AUDIO_INPUT].getVoltage() / orblimit::GAIN;
		if (!std::isfinite(x))
			x = 0.f;
		inChunk[inChunkLen++] = x;
		if (inChunkLen == CHUNK) {
			int inFrames = CHUNK;
			int outFrames = FIFO_CAP - fifoLen;
			srcIn.process(inChunk, 1, &inFrames, fifo + fifoLen, 1, &outFrames);
			fifoLen += outFrames;
			inChunkLen -= inFrames;
			if (inChunkLen > 0)
				std::memmove(inChunk, inChunk + inFrames, inChunkLen * sizeof(float));
			runBlocks();
		}

		float y = 0.f;
		if (priming && outLen - outRead >= primeFrames)
			priming = false;
		if (!priming) {
			if (outRead < outLen)
				y = outBuf[outRead++];
			else
				priming = true;
		}
		y *= orblimit::GAIN;
		if (!std::isfinite(y))
			y = 0.f;
		outputs[AUDIO_OUTPUT].setVoltage(limiter ? orblimit::softLimit(y) : y);

		lights[ON_LIGHT].setBrightness(params[ON_PARAM].getValue());
		lights[CLOCK_LIGHT].setBrightness(clockLight.process(args.sampleTime) ? 1.f : 0.f);
	}

	json_t* dataToJson() override {
		json_t* root = json_object();
		json_object_set_new(root, "pulsesPerStep", json_real(PULSES_PER_STEP[pulsesIndex]));
		json_object_set_new(root, "limiter", json_boolean(limiter));
		json_object_set_new(root, "display", json_integer(displayStyle));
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
		if (json_t* l = json_object_get(root, "limiter"))
			limiter = json_is_true(l);
		if (json_t* d = json_object_get(root, "display"))
			displayStyle = clamp((int) json_integer_value(d), 0, orbdisplay::STYLES - 1);
		themeFromJson(root);
	}
};

namespace {

// The panel layout in millimetres (16 HP).
namespace layout {
const float PANEL_W = 81.28f;
const float COL4[4] = {12.f, 31.f, 50.f, 69.f};
const float SCREEN_X = 5.f, SCREEN_Y = 14.5f, SCREEN_W = 71.28f, SCREEN_H = 22.f;
const float ROW_A = 51.f;   // on, wave, wave CV, mode
const float ROW_B = 73.f;   // the four knobs
const float ROW_C = 90.f;   // their CVs
const float IO_ROW = 112.f;
const float IO_X[5] = {9.f, 24.f, 39.f, 54.f, 72.f};
const float LABEL_DY = 8.8f;
const float LABEL_SIZE = 7.f;
}  // namespace layout

// The display: the wave's number, length and resolution, its steps as bars (the slow-attack
// steps, odd velocities, hollow) with the playing step lit, and the envelope as a bar under them.
struct PcfDisplay : TransparentWidget {
	OrbPcfModule* module = nullptr;

	void drawLayer(const DrawArgs& args, int layer) override {
		if (layer == 1)
			paint(args.vg);
		Widget::drawLayer(args, layer);
	}

	void paint(NVGcontext* vg) {
		using namespace layout;
		std::shared_ptr<window::Font> font = pcfFont();
		if (!font)
			return;
		int wave = module ? module->waveShown : 24;
		int32_t tick = module ? module->tickShown : 0;
		float env = module ? module->envShown : 0.f;
		bool on = !module || module->params[OrbPcfModule::ON_PARAM].getValue() > 0.5f;
		uint16_t len = 1, res = 16;
		orb_pcf_pattern((uint8_t) wave, &len, &res);
		int tpStep = res == 32 ? 24 : res == 16 ? 48 : 96;
		int step = (tick / tpStep) % len;

		// the display style (context menu): the module's orange, or one color in shades
#ifdef ORB_SCREENSHOT_DISPLAY
		int style = module ? module->displayStyle : ORB_SCREENSHOT_DISPLAY;
#else
		int style = module ? module->displayStyle : orbdisplay::COLORS;
#endif
		bool mono = orbdisplay::mono(style);
		auto hue = [&](float shade) { return orbdisplay::hue(style, shade); };
		const NVGcolor ORANGE = mono ? hue(1.f) : ::ORANGE;
		const NVGcolor DIM = mono ? hue(0.35f) : nvgRGB(0x60, 0x48, 0x30);
		const NVGcolor PLAYING = mono ? nvgLerpRGBA(hue(1.f), nvgRGB(0xff, 0xff, 0xff), 0.4f)
			: nvgRGB(0xff, 0xd0, 0x90);
		NVGcolor rest = mono ? hue(0.45f) : nvgRGB(0x80, 0x60, 0x40);
		rest.a = 0x60 / 255.f;
		const NVGcolor ENV_BG = mono ? hue(0.15f) : nvgRGB(0x30, 0x24, 0x1a);

		orbdisplay::glassScreen(vg, style, SCREEN_X, SCREEN_Y, SCREEN_W, SCREEN_H);

		nvgFontFaceId(vg, font->handle);
		nvgFontSize(vg, 8.f);
		nvgFillColor(vg, ORANGE);
		nvgTextAlign(vg, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE);
		char s[48];
		snprintf(s, sizeof s, "WAVE %02d", wave + 1);
		nvgText(vg, mm2px(SCREEN_X + 2.f), mm2px(SCREEN_Y + 3.f), s, nullptr);
		nvgTextAlign(vg, NVG_ALIGN_RIGHT | NVG_ALIGN_MIDDLE);
		snprintf(s, sizeof s, "%d x 1/%d", len, res);
		nvgText(vg, mm2px(SCREEN_X + SCREEN_W - 2.f), mm2px(SCREEN_Y + 3.f), s, nullptr);

		// the steps
		float x0 = SCREEN_X + 2.f, w = SCREEN_W - 4.f;
		float top = SCREEN_Y + 6.f, bottom = SCREEN_Y + SCREEN_H - 4.5f;
		float cw = w / 32.f;
		for (int i = 0; i < len; i++) {
			int v = orbpcf::velocity(wave, i);
			float h = (bottom - top) * std::max(v, 4) / 127.f;
			float x = x0 + i * cw + 0.2f;
			NVGcolor c = !on ? DIM : i == step ? PLAYING : ORANGE;
			if (v == 0)
				c = rest;
			nvgBeginPath(vg);
			nvgRect(vg, mm2px(x), mm2px(bottom - h), mm2px(cw - 0.4f), mm2px(h));
			if (v & 1) {
				nvgStrokeColor(vg, c);
				nvgStrokeWidth(vg, mm2px(0.25f));
				nvgStroke(vg);
			}
			else {
				nvgFillColor(vg, c);
				nvgFill(vg);
			}
		}
		// the envelope
		float ew = w * clamp(env / 511.f, 0.f, 1.f);
		nvgBeginPath(vg);
		nvgRect(vg, mm2px(x0), mm2px(bottom + 1.5f), mm2px(w), mm2px(1.2f));
		nvgFillColor(vg, ENV_BG);
		nvgFill(vg);
		nvgBeginPath(vg);
		nvgRect(vg, mm2px(x0), mm2px(bottom + 1.5f), mm2px(ew), mm2px(1.2f));
		nvgFillColor(vg, on ? ORANGE : DIM);
		nvgFill(vg);
	}
};

struct PcfLabels : TransparentWidget {
	struct Label {
		float x, y, size;
		const char* text;
		bool bright;
	};
	std::vector<Label> labels;
	engine::Module* module = nullptr;

	void add(float x, float y, const char* text, float size, bool bright = false) {
		labels.push_back({x, y, size, text, bright});
	}

	void draw(const DrawArgs& args) override {
		std::shared_ptr<window::Font> font = pcfFont();
		if (!font)
			return;
		nvgFontFaceId(args.vg, font->handle);
		nvgTextAlign(args.vg, NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE);
		for (const Label& l : labels) {
			nvgFontSize(args.vg, l.size);
			nvgFillColor(args.vg, orbtheme::labelColor(module, "OrbPcf", l.x, l.y, l.bright));
			nvgText(args.vg, mm2px(l.x), mm2px(l.y), l.text, nullptr);
		}
	}
};

}  // namespace

struct OrbPcfWidget : ModuleWidget {
	int shownTheme = -1;

	OrbPcfWidget(OrbPcfModule* module) {
		using namespace layout;
		using M = OrbPcfModule;
		setModule(module);
		setPanel(createPanel(asset::plugin(pluginInstance, "res/OrbPcf.svg")));
		orbtheme::updatePanel(this, "OrbPcf", &shownTheme);
		addChild(new orbtheme::WoodTrim(module, box.size, "OrbPcf"));
		addChildBottom(new orbtheme::GrainBackground(module, box.size));

		addChild(createWidget<ScrewSilver>(Vec(RACK_GRID_WIDTH, 0)));
		addChild(createWidget<ScrewSilver>(Vec(box.size.x - 2 * RACK_GRID_WIDTH, 0)));
		addChild(createWidget<ScrewSilver>(Vec(RACK_GRID_WIDTH, RACK_GRID_HEIGHT - RACK_GRID_WIDTH)));
		addChild(createWidget<ScrewSilver>(Vec(box.size.x - 2 * RACK_GRID_WIDTH, RACK_GRID_HEIGHT - RACK_GRID_WIDTH)));

		PcfDisplay* display = createWidget<PcfDisplay>(Vec(0, 0));
		display->module = module;
		display->box.size = box.size;
		addChild(display);

		PcfLabels* labels = createWidget<PcfLabels>(Vec(0, 0));
		labels->module = module;
		labels->box.size = box.size;
		labels->add(PANEL_W / 2, 8.5f, "ORB PCF", 14.f, true);

		auto knob = [&](float x, float y, int param, const char* name) {
			addParam(createParamCentered<orbtheme::Knob>(mm2px(Vec(x, y)), module, param));
			labels->add(x, y - LABEL_DY, name, LABEL_SIZE);
		};
		auto jack = [&](float x, float y, int input, const char* name, float labelY) {
			addInput(createInputCentered<PJ301MPort>(mm2px(Vec(x, y)), module, input));
			labels->add(x, labelY, name, LABEL_SIZE);
		};

		// on, wave, mode
		addParam(createLightParamCentered<VCVLightBezelLatch<OrangeLight>>(mm2px(Vec(COL4[0], ROW_A)), module,
			M::ON_PARAM, M::ON_LIGHT));
		labels->add(COL4[0], ROW_A - LABEL_DY, "PCF", 8.f, true);
		knob(COL4[1], ROW_A, M::WAVE_PARAM, "WAVE");
		jack(COL4[2], ROW_A, M::WAVE_INPUT, "WAVE CV", ROW_A - LABEL_DY);
		addParam(createParamCentered<CKSS>(mm2px(Vec(COL4[3], ROW_A)), module, M::MODE_PARAM));
		labels->add(COL4[3], ROW_A - LABEL_DY, "LP", LABEL_SIZE);
		labels->add(COL4[3], ROW_A + LABEL_DY - 1.5f, "BP", LABEL_SIZE);

		// the filter and the envelope, and their CVs
		const char* names[4] = {"FREQ", "RESO", "AMOUNT", "DECAY"};
		const int knobs[4] = {M::FREQ_PARAM, M::RESO_PARAM, M::AMOUNT_PARAM, M::DECAY_PARAM};
		const int cvs[4] = {M::FREQ_INPUT, M::RESO_INPUT, M::AMOUNT_INPUT, M::DECAY_INPUT};
		for (int i = 0; i < 4; i++) {
			knob(COL4[i], ROW_B, knobs[i], names[i]);
			jack(COL4[i], ROW_C, cvs[i], i == 2 ? "AMT" : names[i], ROW_C - 6.f);
		}

		// input, clock, reset, tempo, output
		const float ioLabel = IO_ROW - 6.f;
		jack(IO_X[0], IO_ROW, M::AUDIO_INPUT, "IN", ioLabel);
		jack(IO_X[1], IO_ROW, M::CLOCK_INPUT, "CLOCK", ioLabel);
		addChild(createLightCentered<SmallLight<YellowLight>>(mm2px(Vec(IO_X[1] + 5.5f, IO_ROW - 3.5f)), module,
			M::CLOCK_LIGHT));
		jack(IO_X[2], IO_ROW, M::RESET_INPUT, "RESET", ioLabel);
		addParam(createParamCentered<orbtheme::SmallKnob>(mm2px(Vec(IO_X[3], IO_ROW)), module, M::TEMPO_PARAM));
		labels->add(IO_X[3], ioLabel, "TEMPO", LABEL_SIZE);
		addOutput(createOutputCentered<PJ301MPort>(mm2px(Vec(IO_X[4], IO_ROW)), module, M::AUDIO_OUTPUT));
		labels->add(IO_X[4], ioLabel, "OUT", LABEL_SIZE, true);

		addChild(labels);
	}

	void step() override {
		orbtheme::updatePanel(this, "OrbPcf", &shownTheme);
		ModuleWidget::step();
	}

	void appendContextMenu(Menu* menu) override {
		OrbPcfModule* module = getModule<OrbPcfModule>();
		menu->addChild(new MenuSeparator);
		menu->addChild(createIndexPtrSubmenuItem("Panel", orbtheme::themeNames(), &module->theme));
		menu->addChild(orbtheme::trimMenuItem(&module->trim));
		menu->addChild(createIndexPtrSubmenuItem("Background", orbtheme::backgroundNames(), &module->grain));
		menu->addChild(createIndexPtrSubmenuItem("Display", orbdisplay::names("Default (orange)"),
			&module->displayStyle));
		menu->addChild(createIndexPtrSubmenuItem("Clock pulses per step",
			{"1 (16ths)", "2", "3", "4 (16 PPQN)", "6 (24 PPQN)", "12 (48 PPQN)", "1/4 (one per beat)"},
			&module->pulsesIndex));
		menu->addChild(createBoolPtrMenuItem("Output soft limiter (untouched below 8 V, ceiling 10 V)", "",
			&module->limiter));
	}
};

Model* modelOrbPcf = createModel<OrbPcfModule, OrbPcfWidget>("PCF");
