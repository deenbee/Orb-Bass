// ORB Vinyl: the vinyl simulator of OpenRB-F38's Master Rack (orb-engine's master_rack.rs,
// ported in src/Master.cpp through orb_master.h) as a Rack module, stereo in, stereo out.
//
// Wow and flutter, crackle, hiss and rumble, the record's wear and a choice of four cartridges.
// It runs in 64-sample blocks at 44.1 kHz with the input and output converted by Rack's
// resampler (src/StereoBlocks.hpp); controls are read once per block. RUN, when patched, starts
// and stops the record (its noise and its wow fade in and out over about 150 ms).

#include "plugin.hpp"
#include "DisplayStyle.hpp"
#include "Limiter.hpp"
#include "StereoBlocks.hpp"
#include "Theme.hpp"

#include "orb_master.h"

#include <cmath>

namespace {

const NVGcolor ORANGE = nvgRGB(0xf2, 0x8a, 0x2e);
const char* CARTRIDGES[4] = {"MOVING MAGNET", "MOVING COIL", "CERAMIC", "SHELLAC 78"};

std::shared_ptr<window::Font> vinylFont() {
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

struct OrbVinylModule : Module, orbtheme::Themed {
	enum ParamId {
		ON_PARAM,
		RPM_PARAM,
		CRACKLE_PARAM,
		DENSITY_PARAM,
		HISS_PARAM,
		RUMBLE_PARAM,
		WEAR_PARAM,
		CART_PARAM,
		WOW_PARAM,
		FLUTTER_PARAM,
		MIX_PARAM,
		PARAMS_LEN
	};
	enum InputId {
		CRACKLE_INPUT,
		DENSITY_INPUT,
		HISS_INPUT,
		RUMBLE_INPUT,
		WEAR_INPUT,
		CART_INPUT,
		WOW_INPUT,
		FLUTTER_INPUT,
		MIX_INPUT,
		RUN_INPUT,
		LEFT_INPUT,
		RIGHT_INPUT,
		INPUTS_LEN
	};
	enum OutputId { LEFT_OUTPUT, RIGHT_OUTPUT, OUTPUTS_LEN };
	enum LightId { ON_LIGHT, PLAY_LIGHT, LIGHTS_LEN };

	OrbVinyl* vinyl = nullptr;
	orbblocks::StereoBlocks blocks;
	dsp::SchmittTrigger runTrigger;
	bool playing = true;
	bool limiter = true;
	int displayStyle = orbdisplay::COLORS;  // the display's colors (src/DisplayStyle.hpp)

	// for the display
	float turnShown = 0.f;
	int cartShown = 0;

	OrbVinylModule() {
		config(PARAMS_LEN, INPUTS_LEN, OUTPUTS_LEN, LIGHTS_LEN);
		// the Master Rack's defaults (VinylSettings::default)
		configSwitch(ON_PARAM, 0.f, 1.f, 1.f, "Vinyl", {"Off", "On"});
		configSwitch(RPM_PARAM, 0.f, 1.f, 0.f, "Speed (the wow's rate)", {"33 1/3 rpm", "45 rpm"});
		auto pct = [&](int p, float def, const char* name) {
			configParam(p, 0.f, 1.f, def, name, "%", 0.f, 100.f);
		};
		pct(CRACKLE_PARAM, 0.4f, "Crackle");
		pct(DENSITY_PARAM, 0.4f, "Crackle density (about 2 to 120 a second)");
		pct(HISS_PARAM, 0.25f, "Hiss");
		pct(RUMBLE_PARAM, 0.2f, "Rumble");
		pct(WEAR_PARAM, 0.2f, "Wear (more noise, fewer highs, more flutter and grit)");
		configSwitch(CART_PARAM, 0.f, 3.f, 0.f, "Cartridge",
			{"Moving magnet", "Moving coil", "Ceramic", "Shellac (78 rpm record)"});
		pct(WOW_PARAM, 0.35f, "Wow (slow pitch drift, once per turn)");
		pct(FLUTTER_PARAM, 0.3f, "Flutter (fast pitch wobble)");
		pct(MIX_PARAM, 1.f, "Mix");

		const char* names[] = {"Crackle", "Density", "Hiss", "Rumble", "Wear"};
		for (int i = 0; i < 5; i++)
			configInput(CRACKLE_INPUT + i, string::f("%s CV (±10 V = ±100 %%)", names[i]));
		configInput(CART_INPUT, "Cartridge CV (1 V per cartridge)");
		configInput(WOW_INPUT, "Wow CV (±10 V = ±100 %)");
		configInput(FLUTTER_INPUT, "Flutter CV (±10 V = ±100 %)");
		configInput(MIX_INPUT, "Mix CV (±10 V = ±100 %)");
		configInput(RUN_INPUT, "Run: the record turns while high (it always turns while unpatched)");
		configInput(LEFT_INPUT, "Left (5 V is full scale)");
		configInput(RIGHT_INPUT, "Right (normalled to left)");
		configOutput(LEFT_OUTPUT, "Left (with right unpatched, the mono mix)");
		configOutput(RIGHT_OUTPUT, "Right");
		configBypass(LEFT_INPUT, LEFT_OUTPUT);
		configBypass(RIGHT_INPUT, RIGHT_OUTPUT);

		vinyl = orb_vinyl_new();
	}

	~OrbVinylModule() override {
		orb_vinyl_free(vinyl);
	}

	void onReset(const ResetEvent& e) override {
		Module::onReset(e);
		orb_vinyl_free(vinyl);
		vinyl = orb_vinyl_new();
		limiter = true;
	}

	void onSampleRateChange(const SampleRateChangeEvent& e) override {
		blocks.setRate(e.sampleRate);
	}

	float control(int param, int input) {
		return params[param].getValue() + inputs[input].getVoltage() / 10.f;
	}

	void applyParams() {
		orb_vinyl_set_param(vinyl, ORB_VINYL_ENABLED, params[ON_PARAM].getValue());
		orb_vinyl_set_param(vinyl, ORB_VINYL_RPM45, params[RPM_PARAM].getValue());
		orb_vinyl_set_param(vinyl, ORB_VINYL_PLAYING, playing ? 1.f : 0.f);
		const int ids[5] = {ORB_VINYL_CRACKLE, ORB_VINYL_DENSITY, ORB_VINYL_HISS, ORB_VINYL_RUMBLE, ORB_VINYL_WEAR};
		for (int i = 0; i < 5; i++)
			orb_vinyl_set_param(vinyl, ids[i], control(CRACKLE_PARAM + i, CRACKLE_INPUT + i));
		orb_vinyl_set_param(vinyl, ORB_VINYL_WOW, control(WOW_PARAM, WOW_INPUT));
		orb_vinyl_set_param(vinyl, ORB_VINYL_FLUTTER, control(FLUTTER_PARAM, FLUTTER_INPUT));
		orb_vinyl_set_param(vinyl, ORB_VINYL_MIX, control(MIX_PARAM, MIX_INPUT));
		float cart = params[CART_PARAM].getValue() + inputs[CART_INPUT].getVoltage();
		cartShown = clamp((int) std::round(cart), 0, 3);
		orb_vinyl_set_param(vinyl, ORB_VINYL_CARTRIDGE, (float) cartShown);
	}

	void process(const ProcessArgs& args) override {
		if (inputs[RUN_INPUT].isConnected()) {
			runTrigger.process(inputs[RUN_INPUT].getVoltage(), 0.1f, 1.f);
			playing = runTrigger.isHigh();
		}
		else {
			playing = true;
		}

		float inL = inputs[LEFT_INPUT].getVoltage() / orblimit::GAIN;
		float inR = inputs[RIGHT_INPUT].isConnected() ? inputs[RIGHT_INPUT].getVoltage() / orblimit::GAIN : inL;
		float l, r;
		blocks.process(inL, inR, &l, &r, [&](float* bl, float* br) {
			applyParams();
			orb_vinyl_process(vinyl, bl, br, orbblocks::StereoBlocks::BLOCK);
			turnShown = orb_vinyl_turn(vinyl);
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
		lights[PLAY_LIGHT].setBrightness(playing && params[ON_PARAM].getValue() > 0.5f ? 1.f : 0.f);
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

// The panel layout in millimetres (20 HP).
namespace layout {
const float PANEL_W = 101.6f;
const float COL5[5] = {11.f, 30.8f, 50.8f, 70.8f, 90.6f};
const float SCREEN_X = 5.f, SCREEN_Y = 14.5f, SCREEN_W = 55.f, SCREEN_H = 20.f;
const float TOP_ROW = 26.f;  // on and speed, right of the record
const float ON_X = 71.f, RPM_X = 90.6f;
const float K1 = 52.f, C1 = 69.5f;  // noise and wear, their CVs
const float K2 = 87.f, C2 = 104.5f;  // cartridge and turntable, their CVs
const float IO_ROW = 118.5f;
const float IO_X[4] = {11.f, 30.8f, 70.8f, 90.6f};
const float LABEL_DY = 8.8f;
const float LABEL_SIZE = 7.f;
}  // namespace layout

// The record turning (the wow's phase) under the arm, and the cartridge and speed beside it.
struct VinylDisplay : TransparentWidget {
	OrbVinylModule* module = nullptr;

	void drawLayer(const DrawArgs& args, int layer) override {
		if (layer == 1)
			paint(args.vg);
		Widget::drawLayer(args, layer);
	}

	void paint(NVGcontext* vg) {
		using namespace layout;
		std::shared_ptr<window::Font> font = vinylFont();
		if (!font)
			return;
		bool on = !module || module->params[OrbVinylModule::ON_PARAM].getValue() > 0.5f;
		bool playing = !module || module->playing;
		bool rpm45 = module && module->params[OrbVinylModule::RPM_PARAM].getValue() > 0.5f;
		float turn = module ? module->turnShown : 0.1f;
		int cart = module ? module->cartShown : 0;
		// the display style (context menu): the module's orange, or one color in shades
#ifdef ORB_SCREENSHOT_DISPLAY
		int style = module ? module->displayStyle : ORB_SCREENSHOT_DISPLAY;
#else
		int style = module ? module->displayStyle : orbdisplay::COLORS;
#endif
		bool mono = orbdisplay::mono(style);
		NVGcolor dim = mono ? orbdisplay::hue(style, 0.35f) : nvgRGB(0x60, 0x48, 0x30);
		NVGcolor fg = !on ? dim : mono ? orbdisplay::hue(style, 1.f) : ORANGE;
		NVGcolor groove = mono ? orbdisplay::hue(style, 1.f) : ORANGE;
		groove.a = (on ? 0x38 : 0x18) / 255.f;
		NVGcolor arm = mono ? orbdisplay::hue(style, on ? 0.8f : 0.3f)
			: on ? nvgRGB(0xc8, 0xc8, 0xcc) : nvgRGB(0x50, 0x50, 0x54);
		orbdisplay::glassScreen(vg, style, SCREEN_X, SCREEN_Y, SCREEN_W, SCREEN_H);

		// the record
		float cx = mm2px(SCREEN_X + 10.f), cy = mm2px(SCREEN_Y + SCREEN_H / 2);
		float rad = mm2px(8.6f);
		nvgBeginPath(vg);
		nvgCircle(vg, cx, cy, rad);
		nvgFillColor(vg, nvgRGB(0x0a, 0x0a, 0x0c));
		nvgFill(vg);
		nvgStrokeWidth(vg, 0.6f);
		for (int i = 0; i < 6; i++) {
			nvgBeginPath(vg);
			nvgCircle(vg, cx, cy, rad * (0.48f + 0.09f * i));
			nvgStrokeColor(vg, groove);
			nvgStroke(vg);
		}
		// the label, with a mark that turns
		nvgBeginPath(vg);
		nvgCircle(vg, cx, cy, rad * 0.36f);
		nvgFillColor(vg, fg);
		nvgFill(vg);
		float a = turn * 2.f * M_PI;
		nvgBeginPath(vg);
		nvgMoveTo(vg, cx, cy);
		nvgLineTo(vg, cx + std::cos(a) * rad * 0.34f, cy + std::sin(a) * rad * 0.34f);
		nvgStrokeColor(vg, nvgRGB(0x14, 0x15, 0x18));
		nvgStrokeWidth(vg, 1.6f);
		nvgStroke(vg);
		nvgBeginPath(vg);
		nvgCircle(vg, cx, cy, 1.2f);
		nvgFillColor(vg, nvgRGB(0x14, 0x15, 0x18));
		nvgFill(vg);
		// the arm
		float px = mm2px(SCREEN_X + 22.f), py = mm2px(SCREEN_Y + 3.f);
		nvgBeginPath(vg);
		nvgMoveTo(vg, px, py);
		nvgLineTo(vg, mm2px(SCREEN_X + 19.5f), mm2px(SCREEN_Y + 13.f));
		nvgLineTo(vg, cx + rad * 0.62f, cy + rad * 0.5f);
		nvgStrokeColor(vg, arm);
		nvgStrokeWidth(vg, 1.4f);
		nvgLineCap(vg, NVG_ROUND);
		nvgStroke(vg);
		nvgBeginPath(vg);
		nvgCircle(vg, px, py, 2.2f);
		nvgFillColor(vg, arm);
		nvgFill(vg);

		// the cartridge and the speed
		nvgFontFaceId(vg, font->handle);
		nvgFontSize(vg, 8.f);
		nvgFillColor(vg, fg);
		nvgTextAlign(vg, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE);
		float tx = mm2px(SCREEN_X + 25.f);
		nvgText(vg, tx, mm2px(SCREEN_Y + 4.f), CARTRIDGES[cart], nullptr);
		nvgText(vg, tx, mm2px(SCREEN_Y + 10.f), rpm45 ? "45 RPM" : "33 1/3 RPM", nullptr);
		nvgText(vg, tx, mm2px(SCREEN_Y + 16.f), !on ? "OFF" : playing ? "PLAYING" : "STOPPED", nullptr);
	}
};

struct VinylLabels : TransparentWidget {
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
		std::shared_ptr<window::Font> font = vinylFont();
		if (!font)
			return;
		nvgFontFaceId(args.vg, font->handle);
		nvgTextAlign(args.vg, NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE);
		for (const Label& l : labels) {
			nvgFontSize(args.vg, l.size);
			nvgFillColor(args.vg, orbtheme::labelColor(module, "OrbVinyl", l.x, l.y, l.bright));
			nvgText(args.vg, mm2px(l.x), mm2px(l.y), l.text, nullptr);
		}
	}
};

}  // namespace

struct OrbVinylWidget : ModuleWidget {
	int shownTheme = -1;

	OrbVinylWidget(OrbVinylModule* module) {
		using namespace layout;
		using M = OrbVinylModule;
		setModule(module);
		setPanel(createPanel(asset::plugin(pluginInstance, "res/OrbVinyl.svg")));
		orbtheme::updatePanel(this, "OrbVinyl", &shownTheme);
		addChild(new orbtheme::WoodTrim(module, box.size, "OrbVinyl"));
		addChildBottom(new orbtheme::GrainBackground(module, box.size));

		addChild(createWidget<ScrewSilver>(Vec(RACK_GRID_WIDTH, 0)));
		addChild(createWidget<ScrewSilver>(Vec(box.size.x - 2 * RACK_GRID_WIDTH, 0)));
		addChild(createWidget<ScrewSilver>(Vec(RACK_GRID_WIDTH, RACK_GRID_HEIGHT - RACK_GRID_WIDTH)));
		addChild(createWidget<ScrewSilver>(Vec(box.size.x - 2 * RACK_GRID_WIDTH, RACK_GRID_HEIGHT - RACK_GRID_WIDTH)));

		VinylDisplay* display = createWidget<VinylDisplay>(Vec(0, 0));
		display->module = module;
		display->box.size = box.size;
		addChild(display);

		VinylLabels* labels = createWidget<VinylLabels>(Vec(0, 0));
		labels->module = module;
		labels->box.size = box.size;
		labels->add(PANEL_W / 2, 8.5f, "ORB VINYL", 14.f, true);

		auto knob = [&](float x, float y, int param, const char* name) {
			addParam(createParamCentered<orbtheme::Knob>(mm2px(Vec(x, y)), module, param));
			labels->add(x, y - LABEL_DY, name, LABEL_SIZE);
		};
		auto jack = [&](float x, float y, int input, const char* name) {
			addInput(createInputCentered<PJ301MPort>(mm2px(Vec(x, y)), module, input));
			labels->add(x, y - 6.f, name, LABEL_SIZE);
		};

		// on and speed
		addParam(createLightParamCentered<VCVLightBezelLatch<OrangeLight>>(mm2px(Vec(ON_X, TOP_ROW)), module,
			M::ON_PARAM, M::ON_LIGHT));
		labels->add(ON_X, TOP_ROW - 7.f, "VINYL", 8.f, true);
		addParam(createParamCentered<CKSS>(mm2px(Vec(RPM_X, TOP_ROW)), module, M::RPM_PARAM));
		labels->add(RPM_X, TOP_ROW - 7.f, "45", LABEL_SIZE);
		labels->add(RPM_X, TOP_ROW + 7.f, "33", LABEL_SIZE);

		// the record's noise and its wear
		const char* n1[5] = {"CRACKLE", "DENSITY", "HISS", "RUMBLE", "WEAR"};
		const char* c1[5] = {"CRACK", "DENS", "HISS", "RUMB", "WEAR"};
		for (int i = 0; i < 5; i++) {
			knob(COL5[i], K1, M::CRACKLE_PARAM + i, n1[i]);
			jack(COL5[i], C1, M::CRACKLE_INPUT + i, c1[i]);
		}
		// the cartridge and the turntable
		knob(COL5[0], K2, M::CART_PARAM, "CART");
		jack(COL5[0], C2, M::CART_INPUT, "CART");
		knob(COL5[1], K2, M::WOW_PARAM, "WOW");
		jack(COL5[1], C2, M::WOW_INPUT, "WOW");
		knob(COL5[2], K2, M::FLUTTER_PARAM, "FLUTTER");
		jack(COL5[2], C2, M::FLUTTER_INPUT, "FLUT");
		knob(COL5[3], K2, M::MIX_PARAM, "MIX");
		jack(COL5[3], C2, M::MIX_INPUT, "MIX");
		addChild(createLightCentered<MediumLight<OrangeLight>>(mm2px(Vec(COL5[4], K2)), module, M::PLAY_LIGHT));
		labels->add(COL5[4], K2 - 5.f, "PLAY", LABEL_SIZE);
		jack(COL5[4], C2, M::RUN_INPUT, "RUN");

		// inputs and outputs
		const float ioLabel = IO_ROW - 6.f;
		jack(IO_X[0], IO_ROW, M::LEFT_INPUT, "IN L");
		jack(IO_X[1], IO_ROW, M::RIGHT_INPUT, "IN R");
		addOutput(createOutputCentered<PJ301MPort>(mm2px(Vec(IO_X[2], IO_ROW)), module, M::LEFT_OUTPUT));
		labels->add(IO_X[2], ioLabel, "OUT L", LABEL_SIZE, true);
		addOutput(createOutputCentered<PJ301MPort>(mm2px(Vec(IO_X[3], IO_ROW)), module, M::RIGHT_OUTPUT));
		labels->add(IO_X[3], ioLabel, "OUT R", LABEL_SIZE, true);

		addChild(labels);
	}

	void step() override {
		orbtheme::updatePanel(this, "OrbVinyl", &shownTheme);
		ModuleWidget::step();
	}

	void appendContextMenu(Menu* menu) override {
		OrbVinylModule* module = getModule<OrbVinylModule>();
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

Model* modelOrbVinyl = createModel<OrbVinylModule, OrbVinylWidget>("Vinyl");
