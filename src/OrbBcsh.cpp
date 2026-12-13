// ORB BCSH: the F38-BCSH bitcrusher of OpenRB-F38's Master Rack (orb-engine's master_rack.rs,
// ported in src/Master.cpp through orb_master.h) as a Rack module, stereo in, stereo out.
//
// Sample rate (44.1 kHz down to 1 kHz) and bit depth (16 down to 1) reduction in three modes:
// bitcrush (a hard staircase), high crush (only above 250 Hz, the bass stays clean) and sine
// crush (rounded steps). It runs in 64-sample blocks at 44.1 kHz with the input and output
// converted by Rack's resampler (src/StereoBlocks.hpp); controls are read once per block.

#include "plugin.hpp"
#include "DisplayStyle.hpp"
#include "Limiter.hpp"
#include "StereoBlocks.hpp"
#include "Theme.hpp"

#include "orb_master.h"

#include <cmath>

namespace {

const NVGcolor ORANGE = nvgRGB(0xf2, 0x8a, 0x2e);
const char* MODES[3] = {"BITCRUSH", "HIGH CRUSH", "SINE CRUSH"};
const float RATE_MIN_HZ = 1000.f, RATE_MAX_HZ = 44100.f;

std::shared_ptr<window::Font> bcshFont() {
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

struct OrbBcshModule : Module, orbtheme::Themed {
	enum ParamId { ON_PARAM, MODE_PARAM, RATE_PARAM, BITS_PARAM, MIX_PARAM, LEVEL_PARAM, PARAMS_LEN };
	enum InputId {
		MODE_INPUT,
		RATE_INPUT,
		BITS_INPUT,
		MIX_INPUT,
		LEVEL_INPUT,
		LEFT_INPUT,
		RIGHT_INPUT,
		INPUTS_LEN
	};
	enum OutputId { LEFT_OUTPUT, RIGHT_OUTPUT, OUTPUTS_LEN };
	enum LightId { ON_LIGHT, LIGHTS_LEN };

	OrbBcsh* bcsh = nullptr;
	orbblocks::StereoBlocks blocks;
	bool limiter = true;
	int displayStyle = orbdisplay::COLORS;  // the display's colors (src/DisplayStyle.hpp)

	// for the display
	int modeShown = 0;
	float rateShown = 0.35f, bitsShown = 8.f, peakShown = 0.f;

	OrbBcshModule() {
		config(PARAMS_LEN, INPUTS_LEN, OUTPUTS_LEN, LIGHTS_LEN);
		// the Master Rack's defaults (BitcrushSettings::default)
		configSwitch(ON_PARAM, 0.f, 1.f, 1.f, "BCSH", {"Off", "On"});
		configSwitch(MODE_PARAM, 0.f, 2.f, 0.f, "Mode",
			{"Bitcrush", "High crush (above 250 Hz only)", "Sine crush (rounded steps)"});
		// the rate the signal is held at: 44.1 kHz * (1/44.1)^RATE
		configParam(RATE_PARAM, 0.f, 1.f, 0.35f, "Sample rate", " Hz", RATE_MIN_HZ / RATE_MAX_HZ, RATE_MAX_HZ);
		configParam(BITS_PARAM, 1.f, 16.f, 8.f, "Bit depth", " bits");
		configParam(MIX_PARAM, 0.f, 1.f, 0.5f, "Mix", "%", 0.f, 100.f);
		configParam(LEVEL_PARAM, -24.f, 6.f, 0.f, "Level", " dB");
		getParamQuantity(RATE_PARAM)->displayPrecision = 4;
		configInput(MODE_INPUT, "Mode CV (1 V per mode)");
		configInput(RATE_INPUT, "Sample rate CV (±10 V = the whole range)");
		configInput(BITS_INPUT, "Bit depth CV (±10 V = ±15 bits)");
		configInput(MIX_INPUT, "Mix CV (±10 V = ±100 %)");
		configInput(LEVEL_INPUT, "Level CV (±10 V = ±30 dB)");
		configInput(LEFT_INPUT, "Left (5 V is full scale)");
		configInput(RIGHT_INPUT, "Right (normalled to left)");
		configOutput(LEFT_OUTPUT, "Left (with right unpatched, the mono mix)");
		configOutput(RIGHT_OUTPUT, "Right");
		configBypass(LEFT_INPUT, LEFT_OUTPUT);
		configBypass(RIGHT_INPUT, RIGHT_OUTPUT);

		bcsh = orb_bcsh_new();
	}

	~OrbBcshModule() override {
		orb_bcsh_free(bcsh);
	}

	void onReset(const ResetEvent& e) override {
		Module::onReset(e);
		orb_bcsh_free(bcsh);
		bcsh = orb_bcsh_new();
		limiter = true;
	}

	void onSampleRateChange(const SampleRateChangeEvent& e) override {
		blocks.setRate(e.sampleRate);
	}

	float control(int param, int input, float cvScale) {
		return params[param].getValue() + inputs[input].getVoltage() / 10.f * cvScale;
	}

	void applyParams() {
		orb_bcsh_set_param(bcsh, ORB_BCSH_ENABLED, params[ON_PARAM].getValue());
		float mode = params[MODE_PARAM].getValue() + inputs[MODE_INPUT].getVoltage();
		modeShown = clamp((int) std::round(mode), 0, 2);
		orb_bcsh_set_param(bcsh, ORB_BCSH_MODE, (float) modeShown);
		rateShown = clamp(control(RATE_PARAM, RATE_INPUT, 1.f), 0.f, 1.f);
		bitsShown = clamp(control(BITS_PARAM, BITS_INPUT, 15.f), 1.f, 16.f);
		orb_bcsh_set_param(bcsh, ORB_BCSH_RATE, rateShown);
		orb_bcsh_set_param(bcsh, ORB_BCSH_BITS, bitsShown);
		orb_bcsh_set_param(bcsh, ORB_BCSH_MIX, control(MIX_PARAM, MIX_INPUT, 1.f));
		orb_bcsh_set_param(bcsh, ORB_BCSH_LEVEL, control(LEVEL_PARAM, LEVEL_INPUT, 30.f));
	}

	void process(const ProcessArgs& args) override {
		float inL = inputs[LEFT_INPUT].getVoltage() / orblimit::GAIN;
		float inR = inputs[RIGHT_INPUT].isConnected() ? inputs[RIGHT_INPUT].getVoltage() / orblimit::GAIN : inL;
		float l, r;
		blocks.process(inL, inR, &l, &r, [&](float* bl, float* br) {
			applyParams();
			orb_bcsh_process(bcsh, bl, br, orbblocks::StereoBlocks::BLOCK);
			// the peak, held and falling about 20 dB a second
			float p = orb_bcsh_peak(bcsh);
			peakShown = std::max(p, peakShown * 0.9933f);
		});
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

		lights[ON_LIGHT].setBrightness(params[ON_PARAM].getValue());
	}

	json_t* dataToJson() override {
		json_t* root = json_object();
		json_object_set_new(root, "limiter", json_boolean(limiter));
		json_object_set_new(root, "display", json_integer(displayStyle));
		themeToJson(root);
		return root;
	}

	void dataFromJson(json_t* root) override {
		if (json_t* l = json_object_get(root, "limiter"))
			limiter = json_is_true(l);
		if (json_t* d = json_object_get(root, "display"))
			displayStyle = clamp((int) json_integer_value(d), 0, orbdisplay::STYLES - 1);
		themeFromJson(root);
	}
};

namespace {

// The panel layout in millimetres (16 HP), as ORB PCF's.
namespace layout {
const float PANEL_W = 81.28f;
const float COL4[4] = {12.f, 31.f, 50.f, 69.f};
const float COL3[3] = {14.f, 40.64f, 67.28f};
const float SCREEN_X = 5.f, SCREEN_Y = 14.5f, SCREEN_W = 71.28f, SCREEN_H = 22.f;
const float ROW_A = 51.f;  // on, mode, mode CV
const float ROW_B = 73.f;  // the four knobs
const float ROW_C = 90.f;  // their CVs
const float IO_ROW = 112.f;
const float LABEL_DY = 8.8f;
const float LABEL_SIZE = 7.f;
}  // namespace layout

// The display: the mode, the bits and the rate, a sine as the crusher would hold and step it,
// and the crushed signal's peak.
struct BcshDisplay : TransparentWidget {
	OrbBcshModule* module = nullptr;

	void drawLayer(const DrawArgs& args, int layer) override {
		if (layer == 1)
			paint(args.vg);
		Widget::drawLayer(args, layer);
	}

	void paint(NVGcontext* vg) {
		using namespace layout;
		std::shared_ptr<window::Font> font = bcshFont();
		if (!font)
			return;
		bool on = !module || module->params[OrbBcshModule::ON_PARAM].getValue() > 0.5f;
		int mode = module ? module->modeShown : 0;
		float rate = module ? module->rateShown : 0.35f;
		float bitsF = module ? module->bitsShown : 8.f;
		float peak = module ? module->peakShown : 0.f;
		// the display style (context menu): the module's orange, or one color in shades
#ifdef ORB_SCREENSHOT_DISPLAY
		int style = module ? module->displayStyle : ORB_SCREENSHOT_DISPLAY;
#else
		int style = module ? module->displayStyle : orbdisplay::COLORS;
#endif
		bool mono = orbdisplay::mono(style);
		NVGcolor dim = mono ? orbdisplay::hue(style, 0.35f) : nvgRGB(0x60, 0x48, 0x30);
		NVGcolor fg = !on ? dim : mono ? orbdisplay::hue(style, 1.f) : ORANGE;
		NVGcolor peakBg = mono ? orbdisplay::hue(style, 0.15f) : nvgRGB(0x30, 0x24, 0x1a);
		float hz = RATE_MAX_HZ * std::pow(RATE_MIN_HZ / RATE_MAX_HZ, rate);
		orbdisplay::glassScreen(vg, style, SCREEN_X, SCREEN_Y, SCREEN_W, SCREEN_H);

		nvgFontFaceId(vg, font->handle);
		nvgFontSize(vg, 8.f);
		nvgFillColor(vg, fg);
		nvgTextAlign(vg, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE);
		nvgText(vg, mm2px(SCREEN_X + 2.f), mm2px(SCREEN_Y + 3.f), on ? MODES[mode] : "OFF", nullptr);
		char s[48];
		snprintf(s, sizeof s, "%.1f BITS  %.2f kHz", bitsF, hz / 1000.f);
		nvgTextAlign(vg, NVG_ALIGN_RIGHT | NVG_ALIGN_MIDDLE);
		nvgText(vg, mm2px(SCREEN_X + SCREEN_W - 2.f), mm2px(SCREEN_Y + 3.f), s, nullptr);

		// a cycle of a sine at 1/40 of the held rate's scale, held and stepped (the levels shown
		// are capped so the staircase stays visible)
		float x0 = SCREEN_X + 2.f, w = SCREEN_W - 4.f;
		float top = SCREEN_Y + 6.f, bottom = SCREEN_Y + SCREEN_H - 4.5f;
		float mid = (top + bottom) / 2, amp = (bottom - top) / 2 * 0.9f;
		int pts = 160;
		float levels = std::pow(2.f, std::min(bitsF, 6.f));
		float stepQ = 2.f / std::max(levels, 2.f);
		// holds per cycle: the rate's share of 44.1 kHz, as on a 441 Hz sine (100 samples a cycle)
		float holds = std::max(2.f, 100.f * hz / RATE_MAX_HZ);
		nvgBeginPath(vg);
		for (int i = 0; i <= pts; i++) {
			float ph = (float) i / pts;
			float held = std::floor(ph * holds) / holds;
			float x = std::sin(2.f * M_PI * held);
			float y;
			if (mode == 2)
				y = x - std::sin(2.f * M_PI * x / stepQ) * stepQ / (2.f * M_PI);
			else if (mode == 1)
				y = 0.6f * std::sin(2.f * M_PI * ph) + 0.4f * std::round(x / stepQ) * stepQ;
			else
				y = std::round(x / stepQ) * stepQ;
			float px = mm2px(x0 + w * ph), py = mm2px(mid - amp * clamp(y, -1.f, 1.f));
			if (i == 0)
				nvgMoveTo(vg, px, py);
			else
				nvgLineTo(vg, px, py);
		}
		nvgStrokeColor(vg, fg);
		nvgStrokeWidth(vg, 1.2f);
		nvgLineJoin(vg, NVG_MITER);
		nvgStroke(vg);

		// the peak
		float pw = w * clamp(peak, 0.f, 1.f);
		nvgBeginPath(vg);
		nvgRect(vg, mm2px(x0), mm2px(bottom + 1.5f), mm2px(w), mm2px(1.2f));
		nvgFillColor(vg, peakBg);
		nvgFill(vg);
		nvgBeginPath(vg);
		nvgRect(vg, mm2px(x0), mm2px(bottom + 1.5f), mm2px(pw), mm2px(1.2f));
		nvgFillColor(vg, fg);
		nvgFill(vg);
	}
};

struct BcshLabels : TransparentWidget {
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
		std::shared_ptr<window::Font> font = bcshFont();
		if (!font)
			return;
		nvgFontFaceId(args.vg, font->handle);
		nvgTextAlign(args.vg, NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE);
		for (const Label& l : labels) {
			nvgFontSize(args.vg, l.size);
			nvgFillColor(args.vg, orbtheme::labelColor(module, "OrbBcsh", l.x, l.y, l.bright));
			nvgText(args.vg, mm2px(l.x), mm2px(l.y), l.text, nullptr);
		}
	}
};

}  // namespace

struct OrbBcshWidget : ModuleWidget {
	int shownTheme = -1;

	OrbBcshWidget(OrbBcshModule* module) {
		using namespace layout;
		using M = OrbBcshModule;
		setModule(module);
		setPanel(createPanel(asset::plugin(pluginInstance, "res/OrbBcsh.svg")));
		orbtheme::updatePanel(this, "OrbBcsh", &shownTheme);
		addChild(new orbtheme::WoodTrim(module, box.size, "OrbBcsh"));
		addChildBottom(new orbtheme::GrainBackground(module, box.size));

		addChild(createWidget<ScrewSilver>(Vec(RACK_GRID_WIDTH, 0)));
		addChild(createWidget<ScrewSilver>(Vec(box.size.x - 2 * RACK_GRID_WIDTH, 0)));
		addChild(createWidget<ScrewSilver>(Vec(RACK_GRID_WIDTH, RACK_GRID_HEIGHT - RACK_GRID_WIDTH)));
		addChild(createWidget<ScrewSilver>(Vec(box.size.x - 2 * RACK_GRID_WIDTH, RACK_GRID_HEIGHT - RACK_GRID_WIDTH)));

		BcshDisplay* display = createWidget<BcshDisplay>(Vec(0, 0));
		display->module = module;
		display->box.size = box.size;
		addChild(display);

		BcshLabels* labels = createWidget<BcshLabels>(Vec(0, 0));
		labels->module = module;
		labels->box.size = box.size;
		labels->add(PANEL_W / 2, 8.5f, "ORB BCSH", 14.f, true);

		auto jack = [&](float x, float y, int input, const char* name, float labelY) {
			addInput(createInputCentered<PJ301MPort>(mm2px(Vec(x, y)), module, input));
			labels->add(x, labelY, name, LABEL_SIZE);
		};

		// on, mode
		addParam(createLightParamCentered<VCVLightBezelLatch<OrangeLight>>(mm2px(Vec(COL3[0], ROW_A)), module,
			M::ON_PARAM, M::ON_LIGHT));
		labels->add(COL3[0], ROW_A - LABEL_DY, "BCSH", 8.f, true);
		addParam(createParamCentered<orbtheme::SmallKnob>(mm2px(Vec(COL3[1], ROW_A)), module, M::MODE_PARAM));
		labels->add(COL3[1], ROW_A - LABEL_DY, "MODE", LABEL_SIZE);
		jack(COL3[2], ROW_A, M::MODE_INPUT, "MODE CV", ROW_A - LABEL_DY);

		// rate, bits, mix, level, and their CVs
		const char* names[4] = {"RATE", "BITS", "MIX", "LEVEL"};
		for (int i = 0; i < 4; i++) {
			addParam(createParamCentered<orbtheme::Knob>(mm2px(Vec(COL4[i], ROW_B)), module, M::RATE_PARAM + i));
			labels->add(COL4[i], ROW_B - LABEL_DY, names[i], LABEL_SIZE);
			jack(COL4[i], ROW_C, M::RATE_INPUT + i, names[i], ROW_C - 6.f);
		}

		// inputs and outputs
		const float ioLabel = IO_ROW - 6.f;
		jack(COL4[0], IO_ROW, M::LEFT_INPUT, "IN L", ioLabel);
		jack(COL4[1], IO_ROW, M::RIGHT_INPUT, "IN R", ioLabel);
		addOutput(createOutputCentered<PJ301MPort>(mm2px(Vec(COL4[2], IO_ROW)), module, M::LEFT_OUTPUT));
		labels->add(COL4[2], ioLabel, "OUT L", LABEL_SIZE, true);
		addOutput(createOutputCentered<PJ301MPort>(mm2px(Vec(COL4[3], IO_ROW)), module, M::RIGHT_OUTPUT));
		labels->add(COL4[3], ioLabel, "OUT R", LABEL_SIZE, true);

		addChild(labels);
	}

	void step() override {
		orbtheme::updatePanel(this, "OrbBcsh", &shownTheme);
		ModuleWidget::step();
	}

	void appendContextMenu(Menu* menu) override {
		OrbBcshModule* module = getModule<OrbBcshModule>();
		menu->addChild(new MenuSeparator);
		menu->addChild(createIndexPtrSubmenuItem("Panel", orbtheme::themeNames(), &module->theme));
		menu->addChild(orbtheme::trimMenuItem(&module->trim));
		menu->addChild(createIndexPtrSubmenuItem("Background", orbtheme::backgroundNames(), &module->grain));
		menu->addChild(createIndexPtrSubmenuItem("Display", orbdisplay::names("Default (orange)"),
			&module->displayStyle));
		menu->addChild(createBoolPtrMenuItem("Output soft limiter (untouched below 8 V, ceiling 10 V)", "",
			&module->limiter));
	}
};

Model* modelOrbBcsh = createModel<OrbBcshModule, OrbBcshWidget>("BCSH");
