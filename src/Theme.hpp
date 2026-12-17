// The ORB modules' panel themes, chosen per module in the context menu: a light metal panel with
// 303 knobs, or a dark one with the 808's red knobs or the 909's. The knob art is OpenRB-338's
// (res/knobs, written by tools/make_art.py).
#pragma once

#include "plugin.hpp"

namespace orbtheme {

// (new themes go last: patches save the index)
enum Theme { LIGHT_303, DARK_808, DARK_909, DARK_303, LIGHT_RB, DARK_RB, LIGHT_BAR, DARK_BAR, THEMES_LEN };

inline std::vector<std::string> themeNames() {
	return {"Light metal, 303 knobs", "Dark, 808 knobs", "Dark, 909 knobs", "Dark, 303 knobs",
		"Light metal, ReBirth knobs", "Dark, ReBirth knobs", "Light metal, bar knobs", "Dark, bar knobs"};
}

// The trims along the panel's top and bottom edges: the orange bars, one of OpenRB-338's woods
// (res/wood, written by tools/make_art.py), or a flat color. New trims go at the end: patches
// keep the trim's number.
enum Trim {
	TRIM_ORANGE, TRIM_ORIGINAL, TRIM_OAK, TRIM_WALNUT, TRIM_CHERRY, TRIM_EBONY,
	TRIM_RED, TRIM_YELLOW, TRIM_GREEN, TRIM_TEAL, TRIM_BLUE, TRIM_PURPLE, TRIM_PINK, TRIM_SILVER,
	TRIM_BLACK, TRIMS_LEN
};

inline std::vector<std::string> trimNames() {
	return {"Orange", "Wood: original", "Wood: oak", "Wood: walnut", "Wood: cherry", "Wood: ebony",
		"Red", "Yellow", "Green", "Teal", "Blue", "Purple", "Pink", "Silver", "Black"};
}

inline bool isWood(int t) {
	return t >= TRIM_ORIGINAL && t <= TRIM_EBONY;
}

// A flat trim's color (the orange one is the panel's own bars)
inline NVGcolor flatTrimColor(int t) {
	switch (t) {
		case TRIM_RED: return nvgRGB(0xd2, 0x3a, 0x2e);
		case TRIM_YELLOW: return nvgRGB(0xf2, 0xc1, 0x2e);
		case TRIM_GREEN: return nvgRGB(0x4c, 0xa8, 0x4a);
		case TRIM_TEAL: return nvgRGB(0x2a, 0xa1, 0x98);
		case TRIM_BLUE: return nvgRGB(0x2e, 0x7f, 0xd2);
		case TRIM_PURPLE: return nvgRGB(0x8a, 0x4f, 0xd2);
		case TRIM_PINK: return nvgRGB(0xe0, 0x56, 0x9a);
		case TRIM_SILVER: return nvgRGB(0xa9, 0xaf, 0xb6);
		case TRIM_BLACK: return nvgRGB(0x14, 0x15, 0x18);
		default: return nvgRGB(0xf2, 0x8a, 0x2e);
	}
}

// A flat trim's warm plates, as the orange trim's are to its orange (#3a2a1e dark, #e2cdb4
// light): the color sunk into the dark panel, or washed out on the light one.
inline NVGcolor flatPlateColor(int t, bool dark) {
	NVGcolor c = flatTrimColor(t);
	return dark ? nvgLerpRGBA(c, nvgRGB(0x1d, 0x1e, 0x23), 0.85f) : nvgLerpRGBA(c, nvgRGB(0xe8, 0xea, 0xec), 0.65f);
}

// The Trim submenu: the orange and the flat colors first, the woods under them.
// (The trims' numbers stay in the enum's order, the patches' order.)
inline ui::MenuItem* trimMenuItem(int* trim) {
	struct Item : ui::MenuItem {
		int* trim;
		void step() override {
			std::vector<std::string> names = trimNames();
			rightText = names[clamp(*trim, 0, TRIMS_LEN - 1)] + "  " + RIGHT_ARROW;
			ui::MenuItem::step();
		}
		ui::Menu* createChildMenu() override {
			static const int ORDER[TRIMS_LEN] = {TRIM_ORANGE, TRIM_RED, TRIM_YELLOW, TRIM_GREEN, TRIM_TEAL,
				TRIM_BLUE, TRIM_PURPLE, TRIM_PINK, TRIM_SILVER, TRIM_BLACK,
				TRIM_ORIGINAL, TRIM_OAK, TRIM_WALNUT, TRIM_CHERRY, TRIM_EBONY};
			std::vector<std::string> names = trimNames();
			ui::Menu* menu = new ui::Menu;
			int* p = trim;
			for (int t : ORDER) {
				if (t == TRIM_ORIGINAL)
					menu->addChild(new ui::MenuSeparator);
				menu->addChild(createCheckMenuItem(names[t], "", [=]() { return *p == t; }, [=]() { *p = t; }));
			}
			return menu;
		}
	};
	Item* item = createMenuItem<Item>("Trim");
	item->trim = trim;
	return item;
}

inline bool isDark(int t) {
	return t != LIGHT_303 && t != LIGHT_RB && t != LIGHT_BAR;
}

// The Panel submenu: the light metal panels, a line, the dark ones.
inline ui::MenuItem* themeMenuItem(int* theme) {
	struct Item : ui::MenuItem {
		int* theme;
		void step() override {
			rightText = themeNames()[clamp(*theme, 0, THEMES_LEN - 1)] + "  " + RIGHT_ARROW;
			ui::MenuItem::step();
		}
		ui::Menu* createChildMenu() override {
			std::vector<std::string> names = themeNames();
			ui::Menu* menu = new ui::Menu;
			int* p = theme;
			for (bool dark : {false, true}) {
				if (dark)
					menu->addChild(new ui::MenuSeparator);
				for (int t = 0; t < THEMES_LEN; t++)
					if (isDark(t) == dark)
						menu->addChild(createCheckMenuItem(names[t], "", [=]() { return *p == t; }, [=]() { *p = t; }));
			}
			return menu;
		}
	};
	Item* item = createMenuItem<Item>("Panel");
	item->theme = theme;
	return item;
}

// A new module follows Rack's "prefer dark panels" setting.
inline int defaultTheme() {
#ifdef ORB_SCREENSHOT_THEME
	// for the docs' screenshots of every theme (Rack -t draws modules without a module)
	return ORB_SCREENSHOT_THEME;
#endif
	return settings::preferDarkPanels ? DARK_808 : LIGHT_303;
}

// What a module with a theme carries. Patches saved before the themes get DARK_808, the
// closest to their dark panel.
// Patches saved before the trims keep their orange bars.
struct Themed {
	int theme = defaultTheme();
	int trim = TRIM_ORIGINAL;
	int grain = 0;  // the background: 0 plain, 1 grain, 2 grain in OpenRB-338's blue

	void themeToJson(json_t* root) const {
		json_object_set_new(root, "theme", json_integer(theme));
		json_object_set_new(root, "trim", json_integer(trim));
		json_object_set_new(root, "grain", json_integer(grain));
	}
	void themeFromJson(json_t* root) {
		json_t* t = json_object_get(root, "theme");
		theme = t ? clamp((int) json_integer_value(t), 0, THEMES_LEN - 1) : DARK_808;
		json_t* w = json_object_get(root, "trim");
		trim = w ? clamp((int) json_integer_value(w), 0, TRIMS_LEN - 1) : TRIM_ORANGE;
		json_t* g = json_object_get(root, "grain");
		grain = g ? clamp((int) json_integer_value(g), 0, 2) : 0;
	}
};

// The theme of a module, or the default where there is none (the module browser).
inline int themeOf(engine::Module* m) {
	Themed* t = m ? dynamic_cast<Themed*>(m) : nullptr;
	return t ? t->theme : defaultTheme();
}

// The trim of a module, or the default where there is none.
inline int trimOf(engine::Module* m) {
	Themed* t = m ? dynamic_cast<Themed*>(m) : nullptr;
#ifdef ORB_SCREENSHOT_TRIM
	if (!t)
		return ORB_SCREENSHOT_TRIM;
#endif
	return t ? t->trim : TRIM_ORIGINAL;
}

inline std::vector<std::string> backgroundNames() {
	return {"Plain", "Grain", "Grain, OpenRB blue"};
}

inline int grainOf(engine::Module* m) {
	Themed* t = m ? dynamic_cast<Themed*>(m) : nullptr;
#ifdef ORB_SCREENSHOT_GRAIN
	if (!t)
		return ORB_SCREENSHOT_GRAIN;
#endif
	return t ? t->grain : 0;
}

// The panel lettering.
inline NVGcolor textColor(int t) {
	return isDark(t) ? nvgRGB(0xd8, 0xd8, 0xd8) : nvgRGB(0x1e, 0x20, 0x24);
}
inline NVGcolor accentColor(int t) {
	return isDark(t) ? nvgRGB(0xf2, 0x8a, 0x2e) : nvgRGB(0xbc, 0x58, 0x08);
}

// The panel SVG of a theme: res/<name>.svg (dark) or res/<name>-light.svg, with -grain for the
// variant without a background color.
inline std::shared_ptr<window::Svg> panelSvg(const std::string& name, int t, int grain = 0) {
	return Svg::load(asset::plugin(pluginInstance,
		"res/" + name + (isDark(t) ? "" : "-light") + (grain ? "-grain" : "") + ".svg"));
}

// Swaps a module widget's panel when its module's theme or background changes.
inline void updatePanel(ModuleWidget* w, const std::string& name, int* shown) {
	int g = grainOf(w->module);
	int t = themeOf(w->module);
	int key = 3 * t + g;
	if (key == *shown)
		return;
	*shown = key;
	if (SvgPanel* p = dynamic_cast<SvgPanel*>(w->getPanel()))
		p->setBackground(panelSvg(name, t, g != 0));
}

// The grain background, after OpenRB-338's rack_grain (assets/ui/rack_grain.svg): a fine
// speckle of dark and light grains and faint larger blotches over the panel color. The original
// draws it with SVG turbulence filters, which Rack's renderer lacks, so it is made here once as
// a tiling noise texture (value noise on a wrapping lattice, the filters' opacities and contrast
// curves), one per panel color. Drawn under the panel, which then has no background color.
namespace grain {

const int TILE = 512;          // texels, square, tiling
const float TEXEL_MM = 0.3f;   // about a screen pixel at 100 % zoom

inline float hash(int x, int y, int seed) {
	uint32_t h = (uint32_t) x * 374761393u + (uint32_t) y * 668265263u + (uint32_t) seed * 2246822519u;
	h = (h ^ (h >> 13)) * 1274126177u;
	h ^= h >> 16;
	return (h & 0xFFFFFF) / 16777216.f;
}

// value noise with cells of `cell` texels on a lattice that wraps at the tile
inline float noise(int x, int y, int cell, int seed) {
	int period = TILE / cell;
	float fx = (float) x / cell, fy = (float) y / cell;
	int x0 = (int) fx, y0 = (int) fy;
	float tx = fx - x0, ty = fy - y0;
	tx = tx * tx * (3 - 2 * tx);
	ty = ty * ty * (3 - 2 * ty);
	auto h = [&](int i, int j) { return hash((i % period + period) % period, (j % period + period) % period, seed); };
	float a = h(x0, y0) + (h(x0 + 1, y0) - h(x0, y0)) * tx;
	float b = h(x0, y0 + 1) + (h(x0 + 1, y0 + 1) - h(x0, y0 + 1)) * tx;
	return a + (b - a) * ty;
}

inline float curve(float v, float k, float o) {
	return clamp(k * v + o, 0.f, 1.f);
}

// the tile over `base`, RGBA; `strength` scales the grains' opacities (fainter on light metal)
inline std::vector<uint8_t> tile(NVGcolor base, float strength) {
	std::vector<uint8_t> px(TILE * TILE * 4);
	for (int y = 0; y < TILE; y++) {
		for (int x = 0; x < TILE; x++) {
			// the fine grains (rack_grain's grDs/grLs, baseFrequency 1.3): per-texel noise
			float nd = 0.65f * hash(x, y, 3) + 0.35f * noise(x, y, 2, 4);
			float nl = 0.65f * hash(x, y, 11) + 0.35f * noise(x, y, 2, 12);
			// the blotches (blotD/blotL, baseFrequency 0.09/0.07, 3 octaves)
			float bd = 0.f, bl = 0.f, amp = 0.5f, sum = 0.f;
			for (int o = 0, cell = 32; o < 3; o++, cell /= 2, amp *= 0.5f) {
				bd += amp * noise(x, y, cell, 5 + o);
				bl += amp * noise(x, y, cell, 21 + o);
				sum += amp;
			}
			bd /= sum;
			bl /= sum;
			float aD = (0.46f * curve(nd, 2.6f, -1.25f) + 0.11f * curve(bd, 2.2f, -1.f)) * strength;
			float aL = (0.32f * curve(nl, 2.6f, -1.3f) + 0.06f * curve(bl, 2.2f, -1.05f)) * strength;
			float c[3] = {base.r, base.g, base.b};
			uint8_t* p = &px[(y * TILE + x) * 4];
			for (int i = 0; i < 3; i++) {
				float v = c[i] * (1.f - aD);
				v = v + (1.f - v) * aL;
				p[i] = (uint8_t) clamp((int) std::round(v * 255.f), 0, 255);
			}
			p[3] = 255;
		}
	}
	return px;
}

}  // namespace grain

struct GrainBackground : widget::Widget {
	engine::Module* module = nullptr;
	NVGcontext* vgImages = nullptr;
	int images[3] = {-1, -1, -1};  // dark, light, blue

	GrainBackground(engine::Module* m, Vec size) {
		module = m;
		box.size = size;
	}

	~GrainBackground() override {
		if (vgImages)
			for (int i : images)
				if (i >= 0)
					nvgDeleteImage(vgImages, i);
	}

	void draw(const DrawArgs& args) override {
		if (!grainOf(module))
			return;
		if (vgImages != args.vg) {
			// the images belong to their context
			static const std::vector<uint8_t> DARK = grain::tile(nvgRGB(0x1d, 0x1e, 0x23), 0.7f);
			static const std::vector<uint8_t> LIGHT = grain::tile(nvgRGB(0xd6, 0xd9, 0xdd), 0.4f);
			vgImages = args.vg;
			int flags = NVG_IMAGE_REPEATX | NVG_IMAGE_REPEATY;
			images[0] = nvgCreateImageRGBA(args.vg, grain::TILE, grain::TILE, flags, DARK.data());
			images[1] = nvgCreateImageRGBA(args.vg, grain::TILE, grain::TILE, flags, LIGHT.data());
			// rack_grain's own panel color
			static const std::vector<uint8_t> BLUE = grain::tile(nvgRGB(0x5f, 0x70, 0x79), 1.f);
			images[2] = nvgCreateImageRGBA(args.vg, grain::TILE, grain::TILE, flags, BLUE.data());
		}
		int img = images[grainOf(module) == 2 ? 2 : isDark(themeOf(module)) ? 0 : 1];
		if (img < 0)
			return;
		float s = mm2px(grain::TILE * grain::TEXEL_MM);
		nvgBeginPath(args.vg);
		nvgRect(args.vg, 0, 0, box.size.x, box.size.y);
		nvgFillPaint(args.vg, nvgImagePattern(args.vg, 0, 0, s, s, 0, img, 1.f));
		nvgFill(args.vg);
	}
};

// The warm plates of a panel (res/<name>.svg, fill #3a2a1e: outputs, transport, Random...),
// in the panel's pixels. With a wood trim they are wood too, with a flat color tinted by it.
inline const std::vector<math::Rect>& warmPlates(const std::string& name) {
	static std::map<std::string, std::vector<math::Rect>> cache;
	auto it = cache.find(name);
	if (it != cache.end())
		return it->second;
	std::vector<math::Rect>& v = cache[name];
	std::shared_ptr<window::Svg> svg = Svg::load(asset::plugin(pluginInstance, "res/" + name + ".svg"));
	if (svg && svg->handle) {
		for (NSVGshape* sh = svg->handle->shapes; sh; sh = sh->next) {
			// nanosvg's colors are 0xAABBGGRR
			if (sh->fill.type == NSVG_PAINT_COLOR && sh->fill.color == 0xFF1E2A3Au)
				v.push_back(math::Rect(Vec(sh->bounds[0], sh->bounds[1]),
					Vec(sh->bounds[2] - sh->bounds[0], sh->bounds[3] - sh->bounds[1])));
		}
	}
	return v;
}

// A label's color: the theme's, or the dark panel's light lettering where it sits on a wood
// plate.
inline NVGcolor labelColor(engine::Module* m, const std::string& panel, float xMm, float yMm, bool bright) {
	int t = themeOf(m);
	if (isWood(trimOf(m))) {
		Vec p = mm2px(Vec(xMm, yMm));
		for (const math::Rect& r : warmPlates(panel))
			if (r.contains(p)) {
				t = DARK_808;
				break;
			}
	}
	return bright ? accentColor(t) : textColor(t);
}

// The wood or flat-color trims over the panel's orange bars (3 mm, top and bottom), cut to the
// panel's width; nothing for the orange trim. Cached in a framebuffer, redrawn when the trim
// changes.
struct WoodTrim : widget::FramebufferWidget {
	engine::Module* module = nullptr;
	int shown = -2, shownTheme = -1;

	struct Strips : widget::Widget {
		std::shared_ptr<window::Svg> svg, plate;
		std::vector<math::Rect> plates;
		bool flat = false, dark = true;
		NVGcolor color, plateColor;
		void draw(const DrawArgs& args) override {
			float h = mm2px(3.f);
			if (flat) {
				for (float y : {0.f, box.size.y - h}) {
					nvgBeginPath(args.vg);
					nvgRect(args.vg, 0, y, box.size.x, h);
					nvgFillColor(args.vg, color);
					nvgFill(args.vg);
				}
				// the warm plates in the trim's color (the light panel's keep their grey edge)
				float rx = mm2px(1.5f);
				for (const math::Rect& r : plates) {
					nvgBeginPath(args.vg);
					nvgRoundedRect(args.vg, r.pos.x, r.pos.y, r.size.x, r.size.y, rx);
					nvgFillColor(args.vg, plateColor);
					nvgFill(args.vg);
					if (!dark) {
						nvgStrokeColor(args.vg, nvgRGB(0xa9, 0xaf, 0xb6));
						nvgStrokeWidth(args.vg, mm2px(0.25f));
						nvgStroke(args.vg);
					}
				}
				return;
			}
			if (!svg || !svg->handle)
				return;
			for (float y : {0.f, box.size.y - h}) {
				nvgSave(args.vg);
				nvgScissor(args.vg, 0, y, box.size.x, h);
				nvgTranslate(args.vg, 0, y);
				window::svgDraw(args.vg, svg->handle);
				nvgRestore(args.vg);
			}
			if (!plate || !plate->handle)
				return;
			// each warm plate: its rounded shape first, then the wood drawn only over it
			// (source-atop keeps the shape's coverage), then a thin dark edge
			float rx = mm2px(1.5f);
			int i = 0;
			for (const math::Rect& r : plates) {
				nvgSave(args.vg);
				nvgScissor(args.vg, r.pos.x, r.pos.y, r.size.x, r.size.y);
				nvgBeginPath(args.vg);
				nvgRoundedRect(args.vg, r.pos.x, r.pos.y, r.size.x, r.size.y, rx);
				nvgFillColor(args.vg, nvgRGB(0, 0, 0));
				nvgFill(args.vg);
				nvgGlobalCompositeOperation(args.vg, NVG_ATOP);
				// a different part of the wood for each plate
				nvgTranslate(args.vg, r.pos.x - mm2px(17.f * (i % 4)), r.pos.y - mm2px(3.f * (i % 3)));
				window::svgDraw(args.vg, plate->handle);
				nvgRestore(args.vg);
				nvgBeginPath(args.vg);
				nvgRoundedRect(args.vg, r.pos.x + 0.5f, r.pos.y + 0.5f, r.size.x - 1.f, r.size.y - 1.f, rx);
				nvgStrokeColor(args.vg, nvgRGBA(0, 0, 0, 0x70));
				nvgStrokeWidth(args.vg, 1.f);
				nvgStroke(args.vg);
				i++;
			}
		}
	};
	Strips* strips;

	// `panel`: the panel's name (res/<panel>.svg), for its warm plates
	WoodTrim(engine::Module* m, Vec size, const std::string& panel) {
		module = m;
		box.size = size;
		strips = new Strips;
		strips->box.size = size;
		strips->plates = warmPlates(panel);
		addChild(strips);
	}

	void step() override {
		int t = trimOf(module);
		int theme = themeOf(module);
		if (t != shown || theme != shownTheme) {
			static const char* NAME[TRIM_EBONY + 1] = {"", "original", "oak", "walnut", "cherry", "ebony"};
			bool wood = isWood(t);
			strips->svg = !wood ? nullptr
				: Svg::load(asset::plugin(pluginInstance, std::string("res/wood/") + NAME[t] + ".svg"));
			strips->plate = !wood ? nullptr
				: Svg::load(asset::plugin(pluginInstance, std::string("res/wood/") + NAME[t] + "-plate.svg"));
			strips->flat = !wood && t != TRIM_ORANGE;
			strips->color = flatTrimColor(t);
			strips->dark = isDark(theme);
			strips->plateColor = flatPlateColor(t, strips->dark);
			shown = t;
			shownTheme = theme;
			setDirty();
		}
		FramebufferWidget::step();
	}
};

// A knob in the module's theme: a still body (ticks, cast shadow, cap) and a turning pointer,
// swapped in place when the theme changes (every style has the same size per class).
template <bool SMALL>
struct OrbKnob : app::SvgKnob {
	widget::SvgWidget* bg;
	int shown = -1;

	OrbKnob() {
		minAngle = -0.75f * M_PI;
		maxAngle = 0.75f * M_PI;
		bg = new widget::SvgWidget;
		fb->addChildBelow(bg, tw);
		// the body carries its own cast shadow
		shadow->opacity = 0.f;
		load(defaultTheme());
	}

	void load(int t) {
		// the dark panels' 303, ReBirth and bar knobs have light ticks (303d, rbd, bard)
		static const char* STYLE[THEMES_LEN] = {"303", "808", "909", "303d", "rb", "rbd", "bar", "bard"};
		std::string base = std::string("res/knobs/") + STYLE[t];
		std::string cls = SMALL ? "_S.svg" : "_L.svg";
		setSvg(Svg::load(asset::plugin(pluginInstance, base + "_pointer" + cls)));
		bg->setSvg(Svg::load(asset::plugin(pluginInstance, base + "_body" + cls)));
		shown = t;
		ChangeEvent e;
		onChange(e);
		fb->setDirty();
	}

	void step() override {
		int t = themeOf(module);
		if (t != shown)
			load(t);
		SvgKnob::step();
	}
};

using Knob = OrbKnob<false>;
using SmallKnob = OrbKnob<true>;

}  // namespace orbtheme
