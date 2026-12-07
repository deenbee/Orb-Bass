// The ORB modules' panel themes, chosen per module in the context menu: a light metal panel with
// 303 knobs, or a dark one with the 808's red knobs or the 909's. The knob art is OpenRB-338's
// (res/knobs, written by tools/make_art.py).
#pragma once

#include "plugin.hpp"

namespace orbtheme {

enum Theme { LIGHT_303, DARK_808, DARK_909, THEMES_LEN };

inline std::vector<std::string> themeNames() {
	return {"Light metal, 303 knobs", "Dark, 808 knobs", "Dark, 909 knobs"};
}

// The trims along the panel's top and bottom edges: the orange bars, or one of OpenRB-338's
// woods (res/wood, written by tools/make_art.py).
enum Trim { TRIM_ORANGE, TRIM_ORIGINAL, TRIM_OAK, TRIM_WALNUT, TRIM_CHERRY, TRIM_EBONY, TRIMS_LEN };

inline std::vector<std::string> trimNames() {
	return {"Orange", "Wood: original", "Wood: oak", "Wood: walnut", "Wood: cherry", "Wood: ebony"};
}

inline bool isDark(int t) {
	return t != LIGHT_303;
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

	void themeToJson(json_t* root) const {
		json_object_set_new(root, "theme", json_integer(theme));
		json_object_set_new(root, "trim", json_integer(trim));
	}
	void themeFromJson(json_t* root) {
		json_t* t = json_object_get(root, "theme");
		theme = t ? clamp((int) json_integer_value(t), 0, THEMES_LEN - 1) : DARK_808;
		json_t* w = json_object_get(root, "trim");
		trim = w ? clamp((int) json_integer_value(w), 0, TRIMS_LEN - 1) : TRIM_ORANGE;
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

// The panel lettering.
inline NVGcolor textColor(int t) {
	return isDark(t) ? nvgRGB(0xd8, 0xd8, 0xd8) : nvgRGB(0x1e, 0x20, 0x24);
}
inline NVGcolor accentColor(int t) {
	return isDark(t) ? nvgRGB(0xf2, 0x8a, 0x2e) : nvgRGB(0xbc, 0x58, 0x08);
}

// The panel SVG of a theme: res/<name>.svg (dark) or res/<name>-light.svg.
inline std::shared_ptr<window::Svg> panelSvg(const std::string& name, int t) {
	return Svg::load(asset::plugin(pluginInstance, "res/" + name + (isDark(t) ? "" : "-light") + ".svg"));
}

// Swaps a module widget's panel when its module's theme changes.
inline void updatePanel(ModuleWidget* w, const std::string& name, int* shown) {
	int t = themeOf(w->module);
	if (t == *shown)
		return;
	*shown = t;
	if (SvgPanel* p = dynamic_cast<SvgPanel*>(w->getPanel()))
		p->setBackground(panelSvg(name, t));
}

// The wood trims over the panel's orange bars (3 mm, top and bottom), cut to the panel's width;
// nothing for the orange trim. Cached in a framebuffer, redrawn when the trim changes.
struct WoodTrim : widget::FramebufferWidget {
	engine::Module* module = nullptr;
	int shown = -2;

	struct Strips : widget::Widget {
		std::shared_ptr<window::Svg> svg;
		void draw(const DrawArgs& args) override {
			if (!svg || !svg->handle)
				return;
			float h = mm2px(3.f);
			for (float y : {0.f, box.size.y - h}) {
				nvgSave(args.vg);
				nvgScissor(args.vg, 0, y, box.size.x, h);
				nvgTranslate(args.vg, 0, y);
				window::svgDraw(args.vg, svg->handle);
				nvgRestore(args.vg);
			}
		}
	};
	Strips* strips;

	WoodTrim(engine::Module* m, Vec size) {
		module = m;
		box.size = size;
		strips = new Strips;
		strips->box.size = size;
		addChild(strips);
	}

	void step() override {
		int t = trimOf(module);
		if (t != shown) {
			static const char* NAME[TRIMS_LEN] = {"", "original", "oak", "walnut", "cherry", "ebony"};
			strips->svg = t == TRIM_ORANGE ? nullptr
				: Svg::load(asset::plugin(pluginInstance, std::string("res/wood/") + NAME[t] + ".svg"));
			shown = t;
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
		static const char* STYLE[THEMES_LEN] = {"303", "808", "909"};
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
