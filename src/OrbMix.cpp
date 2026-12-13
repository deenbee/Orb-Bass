// ORB Mix: ReBirth's mixer (orb-engine's frame/mod.rs, ported in src/Mixer.hpp) as a Rack
// module: four channels with level, pan, delay send, mute and a distortion switch into a stereo
// master, with ReBirth's one distortion and one compressor (on the master or on a channel).
//
// The send bus leaves at SEND and the delay's return comes back at RET L/R, into the master
// before the compressor and the master level, as ReBirth's delay does: patch SEND into ORB FX's
// SEND IN (leaving its IN free) and its outputs into RET.
//
// It runs as ReBirth does, in 64-sample blocks at 44.1 kHz (at that rate the mix is the
// engine's bit for bit), with every input and output converted by Rack's resampler
// (src/MultiBlocks.hpp): about 2 ms of latency.

#include "plugin.hpp"
#include "Limiter.hpp"
#include "Mixer.hpp"
#include "MultiBlocks.hpp"
#include "Theme.hpp"

#include <cmath>

namespace {

const NVGcolor ORANGE = nvgRGB(0xf2, 0x8a, 0x2e);
const NVGcolor RED = nvgRGB(0xe0, 0x40, 0x30);

std::shared_ptr<window::Font> mixFont() {
	return APP->window->loadFont(asset::system("res/fonts/ShareTechMono-Regular.ttf"));
}

template <typename TBase = GrayModuleLightWidget>
struct TOrangeLight : TBase {
	TOrangeLight() {
		this->addBaseColor(ORANGE);
	}
};

template <typename TBase = GrayModuleLightWidget>
struct TMuteLight : TBase {
	TMuteLight() {
		this->addBaseColor(RED);
	}
};

const char* COMP_PLACES[6] = {"OFF", "MASTER", "CH 1", "CH 2", "CH 3", "CH 4"};

}  // namespace

struct OrbMixModule : Module, orbtheme::Themed {
	static const int N = orbmix::CHANNELS;

	enum ParamId {
		ENUMS(LEVEL_PARAM, N),
		ENUMS(PAN_PARAM, N),
		ENUMS(SEND_PARAM, N),
		ENUMS(MUTE_PARAM, N),
		MASTER_PARAM,
		ENUMS(DIST_PARAM, N),
		DIST_AMOUNT_PARAM,
		DIST_SHAPE_PARAM,
		COMP_AMOUNT_PARAM,
		COMP_THRESHOLD_PARAM,
		COMP_PLACE_PARAM,
		PARAMS_LEN
	};
	enum InputId {
		ENUMS(AUDIO_INPUT, N),
		ENUMS(PAN_INPUT, N),
		ENUMS(LEVEL_INPUT, N),
		MASTER_INPUT,
		RETURN_L_INPUT,
		RETURN_R_INPUT,
		DIST_AMOUNT_INPUT,
		DIST_SHAPE_INPUT,
		COMP_AMOUNT_INPUT,
		COMP_THRESHOLD_INPUT,
		INPUTS_LEN
	};
	enum OutputId { LEFT_OUTPUT, RIGHT_OUTPUT, SEND_OUTPUT, OUTPUTS_LEN };
	enum LightId { ENUMS(MUTE_LIGHT, N), ENUMS(DIST_LIGHT, N), LIGHTS_LEN };

	orbmix::Mixer mixer;
	// in: the four channels, the returns; out: left, right, send
	orbblocks::MultiBlocks<N + 2, 3> blocks;
	bool limiter = true;
	// the compressor's gain meter byte, for the panel
	uint8_t compGain = 18;

	OrbMixModule() {
		config(PARAMS_LEN, INPUTS_LEN, OUTPUTS_LEN, LIGHTS_LEN);
		// the mixer device's defaults (ChannelParams::default, MixerParams::default) and the
		// distortion's and compressor's (dist.rs, comp.rs: DEFAULTS)
		for (int i = 0; i < N; i++) {
			std::string c = string::f("Channel %d ", i + 1);
			configParam(LEVEL_PARAM + i, 0.f, 127.f, 100.f, c + "level");
			configParam(PAN_PARAM + i, 0.f, 127.f, 64.f, c + "pan (64: centre)");
			configParam(SEND_PARAM + i, 0.f, 127.f, 0.f, c + "delay send");
			configSwitch(MUTE_PARAM + i, 0.f, 1.f, 0.f, c + "mute", {"Playing", "Muted"});
			configSwitch(DIST_PARAM + i, 0.f, 1.f, 0.f, c + "distortion", {"Off", "On"});
			for (int p : {LEVEL_PARAM + i, PAN_PARAM + i, SEND_PARAM + i})
				getParamQuantity(p)->snapEnabled = true;
			configInput(AUDIO_INPUT + i, c + "audio (5 V is full scale)");
			configInput(PAN_INPUT + i, c + "pan CV (±10 V = ±127)");
			configInput(LEVEL_INPUT + i, c + "level CV (±10 V = ±127)");
		}
		configParam(MASTER_PARAM, 0.f, 127.f, 100.f, "Master level");
		configParam(DIST_AMOUNT_PARAM, 0.f, 127.f, 70.f, "Distortion amount");
		configParam(DIST_SHAPE_PARAM, 0.f, 127.f, 0.f, "Distortion shape (0: hard clip)");
		configParam(COMP_AMOUNT_PARAM, 0.f, 127.f, 70.f, "Compressor amount");
		configParam(COMP_THRESHOLD_PARAM, 0.f, 127.f, 64.f, "Compressor threshold");
		for (int p : {MASTER_PARAM, DIST_AMOUNT_PARAM, DIST_SHAPE_PARAM, COMP_AMOUNT_PARAM, COMP_THRESHOLD_PARAM})
			getParamQuantity(p)->snapEnabled = true;
		configSwitch(COMP_PLACE_PARAM, 0.f, 5.f, 0.f, "Compressor",
			{"Off", "Master (after the delay's return, stereo linked)", "Channel 1", "Channel 2", "Channel 3",
				"Channel 4"});
		configInput(MASTER_INPUT, "Master level CV (±10 V = ±127)");
		configInput(RETURN_L_INPUT, "Delay return left (ORB FX's OUT L)");
		configInput(RETURN_R_INPUT, "Delay return right (normalled to left)");
		configInput(DIST_AMOUNT_INPUT, "Distortion amount CV (±10 V = ±127)");
		configInput(DIST_SHAPE_INPUT, "Distortion shape CV (±10 V = ±127)");
		configInput(COMP_AMOUNT_INPUT, "Compressor amount CV (±10 V = ±127)");
		configInput(COMP_THRESHOLD_INPUT, "Compressor threshold CV (±10 V = ±127)");
		configOutput(LEFT_OUTPUT, "Left (with right unpatched, the mono mix)");
		configOutput(RIGHT_OUTPUT, "Right");
		configOutput(SEND_OUTPUT, "Delay send (into ORB FX's SEND IN)");

		blocks.setRate(44100.f);
	}

	void onReset(const ResetEvent& e) override {
		Module::onReset(e);
		mixer = orbmix::Mixer();
		blocks.setRate(APP->engine->getSampleRate());
		limiter = true;
	}

	void onSampleRateChange(const SampleRateChangeEvent& e) override {
		blocks.setRate(e.sampleRate);
	}

	// A knob plus its CV, as a byte 0..127.
	uint8_t control(int param, int input) {
		float v = params[param].getValue() + inputs[input].getVoltage() / 10.f * 127.f;
		return (uint8_t) clamp((int) std::round(v), 0, 127);
	}

	// The controls into the mixer, before each block (the engine reads them at its updates).
	void applyParams() {
		for (int i = 0; i < N; i++) {
			orbmix::Channel& c = mixer.ch[i];
			c.level = control(LEVEL_PARAM + i, LEVEL_INPUT + i);
			c.pan = control(PAN_PARAM + i, PAN_INPUT + i);
			c.send = (uint8_t) clamp((int) std::round(params[SEND_PARAM + i].getValue()), 0, 127);
			c.enabled = params[MUTE_PARAM + i].getValue() < 0.5f;
			c.dist = params[DIST_PARAM + i].getValue() > 0.5f;
		}
		mixer.master = control(MASTER_PARAM, MASTER_INPUT);
		mixer.compId = (uint8_t) clamp((int) std::round(params[COMP_PLACE_PARAM].getValue()), 0, 5);
		mixer.dist.setParam(orbfx::Distortion::AMOUNT, control(DIST_AMOUNT_PARAM, DIST_AMOUNT_INPUT));
		mixer.dist.setParam(orbfx::Distortion::SHAPE, control(DIST_SHAPE_PARAM, DIST_SHAPE_INPUT));
		mixer.comp.setParam(orbfx::Compressor::AMOUNT, control(COMP_AMOUNT_PARAM, COMP_AMOUNT_INPUT));
		mixer.comp.setParam(orbfx::Compressor::THRESHOLD, control(COMP_THRESHOLD_PARAM, COMP_THRESHOLD_INPUT));
	}

	void process(const ProcessArgs& args) override {
		float in[N + 2];
		for (int i = 0; i < N; i++)
			in[i] = inputs[AUDIO_INPUT + i].getVoltage() / orblimit::GAIN;
		in[N] = inputs[RETURN_L_INPUT].getVoltage() / orblimit::GAIN;
		in[N + 1] = inputs[RETURN_R_INPUT].isConnected() ? inputs[RETURN_R_INPUT].getVoltage() / orblimit::GAIN
			: in[N];

		float out[3];
		blocks.process(in, out, [&](float (*bin)[orbmix::BLOCK], float (*bout)[orbmix::BLOCK]) {
			applyParams();
			mixer.block(bin, bin[N], bin[N + 1], bout[0], bout[1], bout[2]);
			compGain = mixer.compId ? mixer.comp.live[orbfx::Compressor::GAIN_METER] : 18;
		});

		float l = out[0], r = out[1], s = out[2];
		if (!outputs[RIGHT_OUTPUT].isConnected())
			l = r = 0.5f * (l + r);
		l *= orblimit::GAIN;
		r *= orblimit::GAIN;
		s *= orblimit::GAIN;
		if (limiter) {
			l = orblimit::softLimit(l);
			r = orblimit::softLimit(r);
			s = orblimit::softLimit(s);
		}
		outputs[LEFT_OUTPUT].setVoltage(l);
		outputs[RIGHT_OUTPUT].setVoltage(r);
		outputs[SEND_OUTPUT].setVoltage(s);

		for (int i = 0; i < N; i++) {
			lights[MUTE_LIGHT + i].setBrightness(params[MUTE_PARAM + i].getValue());
			lights[DIST_LIGHT + i].setBrightness(params[DIST_PARAM + i].getValue());
		}
	}

	json_t* dataToJson() override {
		json_t* root = json_object();
		json_object_set_new(root, "vintage", json_boolean(mixer.vintage));
		json_object_set_new(root, "limiter", json_boolean(limiter));
		themeToJson(root);
		return root;
	}

	void dataFromJson(json_t* root) override {
		if (json_t* v = json_object_get(root, "vintage"))
			mixer.vintage = json_is_true(v);
		if (json_t* l = json_object_get(root, "limiter"))
			limiter = json_is_true(l);
		themeFromJson(root);
	}
};

namespace {

// The panel layout in millimetres (30 HP): four channel strips, the master, the distortion and
// the compressor.
namespace layout {
const float PANEL_W = 152.4f;
const float COL[4] = {10.5f, 27.5f, 44.5f, 61.5f};
const float SMALL_DX = -1.5f;  // the small knobs, left of the strip's centre to make room for its meter
const float METER_DX = 6.5f;
const float BUTTON_DX = 4.f;   // mute left, distortion right
const float MX[3] = {81.5f, 90.6f, 99.7f};
const float FX[2] = {121.5f, 140.5f};
const float FX_MID = 131.f;
const float SEND_ROW = 23.5f;
const float PAN_ROW = 40.f;
const float LEVEL_ROW = 59.5f;
const float BUTTON_ROW = 72.f;
const float CV_ROW1 = 88.f;
const float CV_ROW2 = 100.f;
const float IO_ROW = 116.f;
// the distortion's and the compressor's knobs, each with its CV below it
const float DIST_ROW = 27.f, DIST_CV_ROW = 40.f;
const float COMP_ROW = 62.f, COMP_CV_ROW = 74.f;
const float PLACE_ROW = 102.f;
const float LABEL_SIZE = 7.f;
const float JACK_LABEL_DY = 5.5f;
const float KNOB_LABEL_DY = 7.f;
// the big knobs' labels: a little smaller, clear of the plate's top edge and of the ticks
const float LEVEL_LABEL_DY = 8.9f, LEVEL_LABEL_SIZE = 6.5f;
// the compressor place's readout (its frame is panel), right of its knob
const float READOUT_X = 130.f, READOUT_W = 17.f;
// the meters: 8 segments upwards from their bottom edge
const float SEG_W = 2.2f, SEG_H = 1.6f, SEG_GAP = 0.6f;
const int SEGS = 8;
const float CH_METER_BOTTOM = 45.f;
const float MASTER_METER_BOTTOM = 68.f;
const float COMP_METER_BOTTOM = 77.5f;
}  // namespace layout

struct MixLabels : TransparentWidget {
	struct Label {
		float x, y, size;
		std::string text;
		bool bright;
	};
	std::vector<Label> labels;
	engine::Module* module = nullptr;

	void add(float x, float y, const std::string& text, float size = layout::LABEL_SIZE, bool bright = false) {
		labels.push_back({x, y, size, text, bright});
	}

	void draw(const DrawArgs& args) override {
		std::shared_ptr<window::Font> font = mixFont();
		if (!font)
			return;
		nvgFontFaceId(args.vg, font->handle);
		nvgTextAlign(args.vg, NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE);
		for (const Label& l : labels) {
			nvgFontSize(args.vg, l.size);
			nvgFillColor(args.vg, orbtheme::labelColor(module, "OrbMix", l.x, l.y, l.bright));
			nvgText(args.vg, mm2px(l.x), mm2px(l.y), l.text.c_str(), nullptr);
		}
	}
};

// The LED meters, as ORB FX's (the unlit segments are panel, the lit ones in the light layer),
// and the compressor place's readout.
// the meters' thresholds: the levels in dB of full scale (127): -36, -30, -24, -18, -12, -6, -3,
// 0; the compressor's gain, min(G * 18, 127): -12, -6, -3, 0, +3, +6, +12, +16 dB (ORB FX's)
const uint8_t LEVEL[layout::SEGS] = {2, 4, 8, 16, 32, 64, 90, 127};
const uint8_t GAIN[layout::SEGS] = {5, 9, 13, 18, 25, 36, 72, 114};

struct MixDisplay : TransparentWidget {
	OrbMixModule* module = nullptr;

	static void rect(NVGcontext* vg, float x, float y, float w, float h, NVGcolor c) {
		nvgBeginPath(vg);
		nvgRoundedRect(vg, mm2px(x), mm2px(y), mm2px(w), mm2px(h), mm2px(0.3f));
		nvgFillColor(vg, c);
		nvgFill(vg);
	}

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
			return RED;
		if (i >= 5)
			return nvgRGB(0xf0, 0xc0, 0x30);
		return nvgRGB(0x50, 0xd0, 0x70);
	}

	void meter(NVGcontext* vg, float x, float bottom, uint8_t value, bool lit, const uint8_t* th = LEVEL) {
		using namespace layout;
		for (int i = 0; i < SEGS; i++) {
			float y = bottom - (i + 1) * SEG_H - i * SEG_GAP;
			if (!lit)
				rect(vg, x - SEG_W / 2, y, SEG_W, SEG_H, nvgRGB(0x18, 0x19, 0x1d));
			else if (value >= th[i])
				led(vg, x - SEG_W / 2, y, SEG_W, SEG_H, segColor(i));
		}
	}

	void paint(NVGcontext* vg, bool lit) {
		using namespace layout;
		for (int i = 0; i < orbmix::CHANNELS; i++)
			meter(vg, COL[i] + METER_DX, CH_METER_BOTTOM, module ? module->mixer.ch[i].meter : 0, lit);
		meter(vg, MX[0] - 1.2f, MASTER_METER_BOTTOM, module ? module->mixer.masterMeter[0] : 0, lit);
		meter(vg, MX[2] + 1.2f, MASTER_METER_BOTTOM, module ? module->mixer.masterMeter[1] : 0, lit);
		// the compressor's gain (18 is unity; it reads 0 while the compressor has no work)
		meter(vg, FX_MID, COMP_METER_BOTTOM, module ? module->compGain : 18, lit, GAIN);
		if (lit) {
			std::shared_ptr<window::Font> font = mixFont();
			if (!font)
				return;
			int place = module ? (int) std::round(module->params[OrbMixModule::COMP_PLACE_PARAM].getValue()) : 0;
			place = clamp(place, 0, 5);
			nvgFontFaceId(vg, font->handle);
			nvgTextAlign(vg, NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE);
			nvgFontSize(vg, 8.f);
			nvgFillColor(vg, place ? ORANGE : nvgRGB(0x60, 0x48, 0x30));
			nvgText(vg, mm2px(READOUT_X + READOUT_W / 2), mm2px(PLACE_ROW), COMP_PLACES[place], nullptr);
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

struct OrbMixWidget : ModuleWidget {
	int shownTheme = -1;

	OrbMixWidget(OrbMixModule* module) {
		using namespace layout;
		using M = OrbMixModule;
		setModule(module);
		setPanel(createPanel(asset::plugin(pluginInstance, "res/OrbMix.svg")));
		orbtheme::updatePanel(this, "OrbMix", &shownTheme);
		addChild(new orbtheme::WoodTrim(module, box.size, "OrbMix"));
		addChildBottom(new orbtheme::GrainBackground(module, box.size));

		addChild(createWidget<ScrewSilver>(Vec(RACK_GRID_WIDTH, 0)));
		addChild(createWidget<ScrewSilver>(Vec(box.size.x - 2 * RACK_GRID_WIDTH, 0)));
		addChild(createWidget<ScrewSilver>(Vec(RACK_GRID_WIDTH, RACK_GRID_HEIGHT - RACK_GRID_WIDTH)));
		addChild(createWidget<ScrewSilver>(Vec(box.size.x - 2 * RACK_GRID_WIDTH, RACK_GRID_HEIGHT - RACK_GRID_WIDTH)));

		MixDisplay* display = createWidget<MixDisplay>(Vec(0, 0));
		display->module = module;
		display->box.size = box.size;
		addChild(display);

		MixLabels* labels = createWidget<MixLabels>(Vec(0, 0));
		labels->module = module;
		labels->box.size = box.size;
		labels->add(PANEL_W / 2, 8.f, "ORB MIX", 14.f, true);

		// a jack with its label above it (dy below the default where a knob's row sets it)
		auto input = [&](float x, float y, int id, const std::string& name, float dy = JACK_LABEL_DY) {
			addInput(createInputCentered<PJ301MPort>(mm2px(Vec(x, y)), module, id));
			labels->add(x, y - dy, name);
		};
		auto output = [&](float x, float y, int id, const std::string& name, float dy = JACK_LABEL_DY) {
			addOutput(createOutputCentered<PJ301MPort>(mm2px(Vec(x, y)), module, id));
			labels->add(x, y - dy, name, LABEL_SIZE, true);
		};
		auto smallKnob = [&](float x, float y, int id, const std::string& name) {
			addParam(createParamCentered<orbtheme::SmallKnob>(mm2px(Vec(x, y)), module, id));
			labels->add(x, y - KNOB_LABEL_DY, name);
		};

		// the channel strips
		for (int i = 0; i < OrbMixModule::N; i++) {
			float x = COL[i], xs = COL[i] + SMALL_DX;
			smallKnob(xs, SEND_ROW, M::SEND_PARAM + i, "SEND");
			smallKnob(xs, PAN_ROW, M::PAN_PARAM + i, "PAN");
			addParam(createParamCentered<orbtheme::Knob>(mm2px(Vec(x, LEVEL_ROW)), module, M::LEVEL_PARAM + i));
			labels->add(x, LEVEL_ROW - LEVEL_LABEL_DY, "LEVEL", LEVEL_LABEL_SIZE);
			addParam(createLightParamCentered<VCVLightBezelLatch<TMuteLight<>>>(
				mm2px(Vec(x - BUTTON_DX, BUTTON_ROW)), module, M::MUTE_PARAM + i, M::MUTE_LIGHT + i));
			labels->add(x - BUTTON_DX, BUTTON_ROW + 5.3f, "MUTE", 5.f);
			addParam(createLightParamCentered<VCVLightBezelLatch<TOrangeLight<>>>(
				mm2px(Vec(x + BUTTON_DX, BUTTON_ROW)), module, M::DIST_PARAM + i, M::DIST_LIGHT + i));
			labels->add(x + BUTTON_DX, BUTTON_ROW + 5.3f, "DIST", 5.f);
			input(x, CV_ROW1, M::PAN_INPUT + i, "PAN");
			input(x, CV_ROW2, M::LEVEL_INPUT + i, "LEV");
			input(x, IO_ROW, M::AUDIO_INPUT + i, string::f("IN %d", i + 1));
		}

		// the master: the delay's send and return, the level, the outputs
		output(MX[1], SEND_ROW, M::SEND_OUTPUT, "SEND", KNOB_LABEL_DY);
		input(MX[0], PAN_ROW, M::RETURN_L_INPUT, "RET L", KNOB_LABEL_DY);
		input(MX[2], PAN_ROW, M::RETURN_R_INPUT, "RET R", KNOB_LABEL_DY);
		addParam(createParamCentered<orbtheme::Knob>(mm2px(Vec(MX[1], LEVEL_ROW)), module, M::MASTER_PARAM));
		labels->add(MX[1], LEVEL_ROW - LEVEL_LABEL_DY, "MASTER", LEVEL_LABEL_SIZE, true);
		labels->add(MX[0] - 1.2f, MASTER_METER_BOTTOM + 2.5f, "L", 6.f);
		labels->add(MX[2] + 1.2f, MASTER_METER_BOTTOM + 2.5f, "R", 6.f);
		input(MX[1], CV_ROW1, M::MASTER_INPUT, "MASTER");
		output(MX[0], IO_ROW, M::LEFT_OUTPUT, "OUT L");
		output(MX[2], IO_ROW, M::RIGHT_OUTPUT, "OUT R");

		// the distortion and the compressor: each knob with its CV below it, the section's name
		// between them on the labels' line
		auto cv = [&](float x, float y, int id) {
			addInput(createInputCentered<PJ301MPort>(mm2px(Vec(x, y)), module, id));
		};
		smallKnob(FX[0], DIST_ROW, M::DIST_AMOUNT_PARAM, "AMOUNT");
		smallKnob(FX[1], DIST_ROW, M::DIST_SHAPE_PARAM, "SHAPE");
		labels->add(FX_MID, DIST_ROW - KNOB_LABEL_DY, "DIST", 8.f, true);
		cv(FX[0], DIST_CV_ROW, M::DIST_AMOUNT_INPUT);
		cv(FX[1], DIST_CV_ROW, M::DIST_SHAPE_INPUT);
		labels->add(FX_MID, DIST_CV_ROW, "CV", 5.f);
		smallKnob(FX[0], COMP_ROW, M::COMP_AMOUNT_PARAM, "AMOUNT");
		smallKnob(FX[1], COMP_ROW, M::COMP_THRESHOLD_PARAM, "THRESH");
		labels->add(FX_MID, COMP_ROW - KNOB_LABEL_DY, "COMP", 8.f, true);
		labels->add(FX_MID, COMP_METER_BOTTOM + 1.6f, "G", 5.f);
		cv(FX[0], COMP_CV_ROW, M::COMP_AMOUNT_INPUT);
		cv(FX[1], COMP_CV_ROW, M::COMP_THRESHOLD_INPUT);
		addParam(createParamCentered<orbtheme::SmallKnob>(mm2px(Vec(FX[0] - 1.f, PLACE_ROW)), module,
			M::COMP_PLACE_PARAM));
		labels->add(FX_MID, PLACE_ROW - 9.f, "COMP ON", LABEL_SIZE, true);

		addChild(labels);
	}

	void step() override {
		orbtheme::updatePanel(this, "OrbMix", &shownTheme);
		ModuleWidget::step();
	}

	void appendContextMenu(Menu* menu) override {
		OrbMixModule* module = getModule<OrbMixModule>();
		menu->addChild(new MenuSeparator);
		menu->addChild(createIndexPtrSubmenuItem("Panel", orbtheme::themeNames(), &module->theme));
		menu->addChild(orbtheme::trimMenuItem(&module->trim));
		menu->addChild(createIndexPtrSubmenuItem("Background", orbtheme::backgroundNames(), &module->grain));
		menu->addChild(createIndexSubmenuItem("Delay send",
			{"ReBirth 2.0: level x send, before the pan", "Vintage: after the pan (the two sides' mean)"},
			[=]() { return module->mixer.vintage ? 1 : 0; },
			[=](size_t i) { module->mixer.vintage = i == 1; }));
		menu->addChild(createBoolPtrMenuItem("Output soft limiter (untouched below 8 V, ceiling 10 V)", "",
			&module->limiter));
	}
};

Model* modelOrbMix = createModel<OrbMixModule, OrbMixWidget>("Mix");
