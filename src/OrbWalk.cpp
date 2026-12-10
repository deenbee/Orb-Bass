// ORB Walk: random modulation for ORB Bass, after Bogaudio's WALK2 idea. Five smooth random
// walks, one for each of the Bass's CV inputs (cutoff, resonance, env mod, decay, accent), and
// a random pattern CV for its PATTERN input. The generators are in src/Walk.hpp.

#include "plugin.hpp"
#include "Theme.hpp"
#include "Walk.hpp"

#include <chrono>
#include <cmath>

namespace {

const float GATE_HIGH = 1.f;
// a walk at 100 % AMOUNT swings this far to each side
const float WALK_VOLTS = 5.f;
// RATE 0..1 is MIN_HZ * (MAX_HZ / MIN_HZ)^RATE points a second
const float MIN_HZ = 0.02f, MAX_HZ = 20.f;
// with no trigger patched, the pattern changes every so many points of the walk
const float PATTERN_PERIODS = 4.f;
const int HISTORY = 160;
const float HISTORY_SECONDS = 8.f;

const char* NAMES[orbwalk::CHANNELS] = {"CUT", "RES", "ENV", "DEC", "ACC"};

// The display's styles (context menu): a color per walk, a green phosphor screen, or the bright
// red of a CD player's readout, or the ice blue of a stereo's readout. The one-color styles tell the walks apart by brightness.
enum DisplayStyle { DISPLAY_COLORS, DISPLAY_GREEN, DISPLAY_RED, DISPLAY_BLUE, DISPLAY_STYLES };

std::vector<std::string> displayNames() {
	return {"Default (a color per walk)", "Retro green phosphor", "Retro red (CD player)", "Retro blue (stereo readout)"};
}

NVGcolor channelColor(int style, int i) {
	static const NVGcolor c[orbwalk::CHANNELS] = {nvgRGB(0xf2, 0x8a, 0x2e), nvgRGB(0xe0, 0x48, 0x3c),
		nvgRGB(0x50, 0xd0, 0x70), nvgRGB(0x40, 0xa8, 0xe8), nvgRGB(0xf0, 0xd0, 0x30)};
	static const float shade[orbwalk::CHANNELS] = {1.f, 0.85f, 0.72f, 0.6f, 0.5f};
	if (style == DISPLAY_GREEN)
		return nvgRGBf(0.22f * shade[i], 1.f * shade[i], 0.08f * shade[i]);
	if (style == DISPLAY_RED)
		return nvgRGBf(1.f * shade[i], 0.12f * shade[i], 0.1f * shade[i]);
	if (style == DISPLAY_BLUE)
		return nvgRGBf(0.25f * shade[i], 0.7f * shade[i], 1.f * shade[i]);
	return c[i];
}

// the readout's text and the grid
NVGcolor textColor(int style) {
	return style == DISPLAY_GREEN ? nvgRGB(0x60, 0xff, 0x40)
		: style == DISPLAY_RED ? nvgRGB(0xff, 0x40, 0x30)
		: style == DISPLAY_BLUE ? nvgRGB(0x60, 0xc8, 0xff) : nvgRGB(0xd8, 0xd8, 0xd8);
}
NVGcolor gridColor(int style) {
	return style == DISPLAY_GREEN ? nvgRGB(0x14, 0x48, 0x10)
		: style == DISPLAY_RED ? nvgRGB(0x50, 0x10, 0x0c)
		: style == DISPLAY_BLUE ? nvgRGB(0x0c, 0x2c, 0x50) : nvgRGB(0x45, 0x47, 0x50);
}

std::shared_ptr<window::Font> walkFont() {
	return APP->window->loadFont(asset::system("res/fonts/ShareTechMono-Regular.ttf"));
}

struct RangeQuantity : ParamQuantity {
	std::string getDisplayValueString() override {
		int n = (int) std::round(getValue());
		return n == 1 ? std::string("1 pattern") : string::f("%d patterns", n);
	}
};

}  // namespace

struct OrbWalkModule : Module, orbtheme::Themed {
	enum ParamId {
		RATE_PARAM,
		RANGE_PARAM,
		ENUMS(AMOUNT_PARAM, orbwalk::CHANNELS),
		ENUMS(MODE_PARAM, orbwalk::CHANNELS),
		PARAMS_LEN
	};
	enum InputId { RATE_INPUT, TRIG_INPUT, PATTERN_TRIG_INPUT, INPUTS_LEN };
	enum OutputId { ENUMS(WALK_OUTPUT, orbwalk::CHANNELS), PATTERN_OUTPUT, OUTPUTS_LEN };
	enum LightId { LIGHTS_LEN };

	orbwalk::Walks walks;
	orbwalk::PatternPicker pattern;
	dsp::SchmittTrigger trigger, patternTrigger;
	float patternPhase = 0.f;
	int displayStyle = DISPLAY_COLORS;

	// for the display: the walks as sent out (-1..1, AMOUNT applied), a ring
	float history[HISTORY][orbwalk::CHANNELS] = {};
	int historyPos = 0;
	float historyTime = 0.f;

	OrbWalkModule() {
		config(PARAMS_LEN, INPUTS_LEN, OUTPUTS_LEN, LIGHTS_LEN);
		configParam(RATE_PARAM, 0.f, 1.f, 0.45f, "Rate", " Hz", MAX_HZ / MIN_HZ, MIN_HZ);
		configParam<RangeQuantity>(RANGE_PARAM, 1.f, (float) orbwalk::RANGE_MAX, 4.f, "Pattern range");
		getParamQuantity(RANGE_PARAM)->snapEnabled = true;
		for (int i = 0; i < orbwalk::CHANNELS; i++) {
			configParam(AMOUNT_PARAM + i, 0.f, 1.f, 0.5f, std::string(NAMES[i]) + " amount", "%", 0.f, 100.f);
			configSwitch(MODE_PARAM + i, 0.f, 2.f, (float) orbwalk::JUMP, std::string(NAMES[i]) + " trigger mode",
				{"Track and hold", "Sample and hold", "Jump"});
			configOutput(WALK_OUTPUT + i, std::string(NAMES[i]) + " random (±5 V at 100 %)");
		}
		configInput(RATE_INPUT, "Rate CV (±10 V = the whole range)");
		configInput(TRIG_INPUT, "Trigger (each output's switch: jump, sample and hold, track and hold)");
		configInput(PATTERN_TRIG_INPUT, "Next pattern trigger (normalled to TRIG; with neither, follows RATE)");
		configOutput(PATTERN_OUTPUT,
			"Random pattern, for ORB Bass's PATTERN CV with its switch on WALK (0.25 V per pattern from 0 V)");
		reseed();
	}

	void reseed() {
		uint64_t t = (uint64_t) std::chrono::high_resolution_clock::now().time_since_epoch().count();
		walks.reset(t ^ ((uint64_t) (uintptr_t) this * 0x9e3779b97f4a7c15ULL));
	}

	void onReset(const ResetEvent& e) override {
		Module::onReset(e);
		reseed();
		pattern.value = 0;
		patternPhase = 0.f;
	}

	int patternRange() {
		return (int) std::round(params[RANGE_PARAM].getValue());
	}

	void process(const ProcessArgs& args) override {
		float rate = clamp(params[RATE_PARAM].getValue() + inputs[RATE_INPUT].getVoltage() / 10.f, 0.f, 1.f);
		float hz = MIN_HZ * std::pow(MAX_HZ / MIN_HZ, rate);
		float periods = hz * args.sampleTime;

		bool patched = inputs[TRIG_INPUT].isConnected();
		bool rise = trigger.process(inputs[TRIG_INPUT].getVoltage(), 0.1f, GATE_HIGH);
		int modes[orbwalk::CHANNELS];
		for (int i = 0; i < orbwalk::CHANNELS; i++)
			modes[i] = (int) std::round(params[MODE_PARAM + i].getValue());
		walks.process(periods, modes, patched, rise, trigger.isHigh());

		// the pattern: its own trigger, else TRIG, else its own pace
		bool ownRise = patternTrigger.process(inputs[PATTERN_TRIG_INPUT].getVoltage(), 0.1f, GATE_HIGH);
		bool next;
		if (inputs[PATTERN_TRIG_INPUT].isConnected()) {
			next = ownRise;
		}
		else if (patched) {
			next = rise;
		}
		else {
			patternPhase += periods / PATTERN_PERIODS;
			next = patternPhase >= 1.f;
			if (next)
				patternPhase -= 1.f;
		}
		int range = patternRange();
		if (next)
			pattern.pick(range, walks.rng);
		pattern.limit(range);

		for (int i = 0; i < orbwalk::CHANNELS; i++)
			outputs[WALK_OUTPUT + i].setVoltage(
				walks.out[i] * params[AMOUNT_PARAM + i].getValue() * WALK_VOLTS);
		outputs[PATTERN_OUTPUT].setVoltage(pattern.value * orbwalk::VOLTS_PER_PATTERN);

		historyTime += args.sampleTime;
		if (historyTime >= HISTORY_SECONDS / HISTORY) {
			historyTime = 0.f;
			for (int i = 0; i < orbwalk::CHANNELS; i++)
				history[historyPos][i] = walks.out[i] * params[AMOUNT_PARAM + i].getValue();
			historyPos = (historyPos + 1) % HISTORY;
		}
	}

	json_t* dataToJson() override {
		json_t* root = json_object();
		json_object_set_new(root, "pattern", json_integer(pattern.value));
		json_object_set_new(root, "display", json_integer(displayStyle));
		themeToJson(root);
		return root;
	}

	void dataFromJson(json_t* root) override {
		if (json_t* p = json_object_get(root, "pattern"))
			pattern.value = clamp((int) json_integer_value(p), 0, orbwalk::RANGE_MAX - 1);
		if (json_t* d = json_object_get(root, "display"))
			displayStyle = clamp((int) json_integer_value(d), 0, DISPLAY_STYLES - 1);
		themeFromJson(root);
	}
};

namespace {

// The panel layout in millimetres (16 HP).
namespace layout {
const float PANEL_W = 81.28f;
const float COL5[5] = {10.f, 25.32f, 40.64f, 55.96f, 71.28f};
const float SCREEN_X = 5.f, SCREEN_Y = 14.5f, SCREEN_W = 71.28f, SCREEN_H = 24.f;
const float NAME_Y = 45.5f, AMOUNT_Y = 52.5f, MODE_Y = 66.5f, OUT_Y = 80.f;
const float WALK_LABEL_Y = 91.f, WALK_Y = 98.f;
const float WALK_X[3] = {15.f, 40.64f, 66.28f};
const float PAT_LABEL_Y = 110.f, PAT_Y = 117.f;
const float LABEL_SIZE = 7.f;
}  // namespace layout

// The display: the five walks over the last seconds, the newest at the right, and the pattern's
// offset.
struct WalkDisplay : TransparentWidget {
	OrbWalkModule* module = nullptr;

	void drawLayer(const DrawArgs& args, int layer) override {
		if (layer == 1)
			paint(args.vg);
		Widget::drawLayer(args, layer);
	}

	void paint(NVGcontext* vg) {
		using namespace layout;
		std::shared_ptr<window::Font> font = walkFont();
		if (!font)
			return;
		float x0 = SCREEN_X + 2.f, w = SCREEN_W - 4.f;
		float top = SCREEN_Y + 6.f, bottom = SCREEN_Y + SCREEN_H - 2.f;
		float mid = (top + bottom) / 2, amp = (bottom - top) / 2;
		#ifdef ORB_SCREENSHOT_DISPLAY
		int style = module ? module->displayStyle : ORB_SCREENSHOT_DISPLAY;
#else
		int style = module ? module->displayStyle : DISPLAY_COLORS;
#endif
		bool mono = style != DISPLAY_COLORS;

		if (mono) {
			// the tinted glass, with faint scan lines
			nvgBeginPath(vg);
			nvgRoundedRect(vg, mm2px(SCREEN_X), mm2px(SCREEN_Y), mm2px(SCREEN_W), mm2px(SCREEN_H), mm2px(1.f));
			nvgFillColor(vg, style == DISPLAY_GREEN ? nvgRGB(0x03, 0x12, 0x05)
				: style == DISPLAY_RED ? nvgRGB(0x14, 0x03, 0x03) : nvgRGB(0x02, 0x08, 0x16));
			nvgFill(vg);
			nvgBeginPath(vg);
			for (float y = SCREEN_Y + 0.5f; y < SCREEN_Y + SCREEN_H; y += 0.6f) {
				nvgMoveTo(vg, mm2px(SCREEN_X + 0.5f), mm2px(y));
				nvgLineTo(vg, mm2px(SCREEN_X + SCREEN_W - 0.5f), mm2px(y));
			}
			nvgStrokeColor(vg, nvgRGBA(0, 0, 0, 0x50));
			nvgStrokeWidth(vg, 0.6f);
			nvgStroke(vg);
		}

		// the grid: the middle line and a tick every second
		nvgBeginPath(vg);
		nvgMoveTo(vg, mm2px(x0), mm2px(mid));
		nvgLineTo(vg, mm2px(x0 + w), mm2px(mid));
		for (int s = 0; s <= (int) HISTORY_SECONDS; s++) {
			float x = x0 + w * s / HISTORY_SECONDS;
			nvgMoveTo(vg, mm2px(x), mm2px(mid - 1.f));
			nvgLineTo(vg, mm2px(x), mm2px(mid + 1.f));
		}
		nvgStrokeColor(vg, gridColor(style));
		nvgStrokeWidth(vg, 1.f);
		nvgStroke(vg);

		for (int c = 0; c < orbwalk::CHANNELS; c++) {
			float x = 0.f, y = 0.f;
			nvgBeginPath(vg);
			for (int i = 0; i < HISTORY; i++) {
				float v = module ? module->history[(module->historyPos + i) % HISTORY][c]
					// the module browser's picture
					: 0.5f * std::sin(0.045f * i * (1.f + 0.23f * c) + 1.7f * c)
						+ 0.25f * std::sin(0.11f * i + c);
				x = x0 + w * i / (HISTORY - 1);
				y = mid - amp * clamp(v, -1.f, 1.f);
				if (i == 0)
					nvgMoveTo(vg, mm2px(x), mm2px(y));
				else
					nvgLineTo(vg, mm2px(x), mm2px(y));
			}
			NVGcolor col = channelColor(style, c);
			nvgLineJoin(vg, NVG_ROUND);
			if (mono) {
				// the phosphor's glow around the trace
				NVGcolor halo = col;
				halo.a = 0.25f;
				nvgStrokeColor(vg, halo);
				nvgStrokeWidth(vg, 3.5f);
				nvgStroke(vg);
			}
			nvgStrokeColor(vg, col);
			nvgStrokeWidth(vg, 1.1f);
			nvgStroke(vg);
			nvgBeginPath(vg);
			nvgCircle(vg, mm2px(x), mm2px(y), mm2px(0.7f));
			nvgFillColor(vg, col);
			nvgFill(vg);
		}

		nvgFontFaceId(vg, font->handle);
		nvgFontSize(vg, 8.f);
		nvgTextAlign(vg, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE);
		for (int c = 0; c < orbwalk::CHANNELS; c++) {
			nvgFillColor(vg, channelColor(style, c));
			nvgText(vg, mm2px(x0 + 9.f * c), mm2px(SCREEN_Y + 3.f), NAMES[c], nullptr);
		}
		char s[16];
		snprintf(s, sizeof s, "PAT +%d/%d", module ? module->pattern.value : 0, module ? module->patternRange() : 4);
		nvgTextAlign(vg, NVG_ALIGN_RIGHT | NVG_ALIGN_MIDDLE);
		nvgFillColor(vg, textColor(style));
		nvgText(vg, mm2px(x0 + w), mm2px(SCREEN_Y + 3.f), s, nullptr);
	}
};

struct WalkLabels : TransparentWidget {
	struct Label {
		float x, y, size;
		std::string text;
		bool bright;
	};
	std::vector<Label> labels;
	engine::Module* module = nullptr;

	void add(float x, float y, const std::string& text, float size, bool bright = false) {
		labels.push_back({x, y, size, text, bright});
	}

	void draw(const DrawArgs& args) override {
		std::shared_ptr<window::Font> font = walkFont();
		if (!font)
			return;
		nvgFontFaceId(args.vg, font->handle);
		nvgTextAlign(args.vg, NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE);
		for (const Label& l : labels) {
			nvgFontSize(args.vg, l.size);
			nvgFillColor(args.vg, orbtheme::labelColor(module, "OrbWalk", l.x, l.y, l.bright));
			nvgText(args.vg, mm2px(l.x), mm2px(l.y), l.text.c_str(), nullptr);
		}
	}
};

}  // namespace

struct OrbWalkWidget : ModuleWidget {
	int shownTheme = -1;

	OrbWalkWidget(OrbWalkModule* module) {
		using namespace layout;
		using M = OrbWalkModule;
		setModule(module);
		setPanel(createPanel(asset::plugin(pluginInstance, "res/OrbWalk.svg")));
		orbtheme::updatePanel(this, "OrbWalk", &shownTheme);
		addChild(new orbtheme::WoodTrim(module, box.size, "OrbWalk"));
		addChildBottom(new orbtheme::GrainBackground(module, box.size));

		addChild(createWidget<ScrewSilver>(Vec(RACK_GRID_WIDTH, 0)));
		addChild(createWidget<ScrewSilver>(Vec(box.size.x - 2 * RACK_GRID_WIDTH, 0)));
		addChild(createWidget<ScrewSilver>(Vec(RACK_GRID_WIDTH, RACK_GRID_HEIGHT - RACK_GRID_WIDTH)));
		addChild(createWidget<ScrewSilver>(Vec(box.size.x - 2 * RACK_GRID_WIDTH, RACK_GRID_HEIGHT - RACK_GRID_WIDTH)));

		WalkDisplay* display = createWidget<WalkDisplay>(Vec(0, 0));
		display->module = module;
		display->box.size = box.size;
		addChild(display);

		WalkLabels* labels = createWidget<WalkLabels>(Vec(0, 0));
		labels->module = module;
		labels->box.size = box.size;
		labels->add(PANEL_W / 2, 8.5f, "ORB WALK", 14.f, true);

		// the five walks: amount and output
		for (int i = 0; i < orbwalk::CHANNELS; i++) {
			labels->add(COL5[i], NAME_Y, NAMES[i], 8.f, true);
			addParam(createParamCentered<orbtheme::SmallKnob>(mm2px(Vec(COL5[i], AMOUNT_Y)), module,
				M::AMOUNT_PARAM + i));
			// its trigger mode: J jump, S sample and hold, T track and hold
			addParam(createParamCentered<CKSSThree>(mm2px(Vec(COL5[i] - 1.5f, MODE_Y)), module, M::MODE_PARAM + i));
			labels->add(COL5[i] + 3.5f, MODE_Y - 3.6f, "J", 6.f);
			labels->add(COL5[i] + 3.5f, MODE_Y, "S", 6.f);
			labels->add(COL5[i] + 3.5f, MODE_Y + 3.6f, "T", 6.f);
			addOutput(createOutputCentered<PJ301MPort>(mm2px(Vec(COL5[i], OUT_Y)), module, M::WALK_OUTPUT + i));
		}

		// rate, its CV, trigger and what it does
		addParam(createParamCentered<orbtheme::SmallKnob>(mm2px(Vec(WALK_X[0], WALK_Y)), module, M::RATE_PARAM));
		labels->add(WALK_X[0], WALK_LABEL_Y, "RATE", LABEL_SIZE);
		addInput(createInputCentered<PJ301MPort>(mm2px(Vec(WALK_X[1], WALK_Y)), module, M::RATE_INPUT));
		labels->add(WALK_X[1], WALK_LABEL_Y, "RATE CV", LABEL_SIZE);
		addInput(createInputCentered<PJ301MPort>(mm2px(Vec(WALK_X[2], WALK_Y)), module, M::TRIG_INPUT));
		labels->add(WALK_X[2], WALK_LABEL_Y, "TRIG", LABEL_SIZE);

		// the pattern CV
		addParam(createParamCentered<orbtheme::SmallKnob>(mm2px(Vec(18.f, PAT_Y)), module, M::RANGE_PARAM));
		labels->add(18.f, PAT_LABEL_Y, "RANGE", LABEL_SIZE);
		addInput(createInputCentered<PJ301MPort>(mm2px(Vec(40.64f, PAT_Y)), module, M::PATTERN_TRIG_INPUT));
		labels->add(40.64f, PAT_LABEL_Y, "NEXT", LABEL_SIZE);
		addOutput(createOutputCentered<PJ301MPort>(mm2px(Vec(63.f, PAT_Y)), module, M::PATTERN_OUTPUT));
		labels->add(63.f, PAT_LABEL_Y, "PATTERN", LABEL_SIZE, true);

		addChild(labels);
	}

	void step() override {
		orbtheme::updatePanel(this, "OrbWalk", &shownTheme);
		ModuleWidget::step();
	}

	void appendContextMenu(Menu* menu) override {
		OrbWalkModule* module = getModule<OrbWalkModule>();
		menu->addChild(new MenuSeparator);
		menu->addChild(createIndexPtrSubmenuItem("Panel", orbtheme::themeNames(), &module->theme));
		menu->addChild(createIndexPtrSubmenuItem("Trim", orbtheme::trimNames(), &module->trim));
		menu->addChild(createIndexPtrSubmenuItem("Background", orbtheme::backgroundNames(), &module->grain));
		menu->addChild(createIndexPtrSubmenuItem("Display", displayNames(), &module->displayStyle));
	}
};

Model* modelOrbWalk = createModel<OrbWalkModule, OrbWalkWidget>("Walk");
