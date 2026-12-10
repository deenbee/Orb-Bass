// The display styles of the ORB modules' screens (ORB Walk's display, ORB Bass's step editor),
// chosen in the context menu: the module's own colors, or one color in shades, as an old
// green phosphor screen, a CD player's red readout or a stereo's blue one.
#pragma once

#include "plugin.hpp"

namespace orbdisplay {

enum Style { COLORS, GREEN, RED, BLUE, STYLES };

// `colors`: what the default style is called on this module
inline std::vector<std::string> names(const std::string& colors) {
	return {colors, "Retro green phosphor", "Retro red (CD player)", "Retro blue (stereo readout)"};
}

inline bool mono(int style) {
	return style == GREEN || style == RED || style == BLUE;
}

// The style's color at `shade` (0 black, 1 full); the default style has none, white is returned.
inline NVGcolor hue(int style, float shade) {
	switch (style) {
		case GREEN: return nvgRGBf(0.22f * shade, 1.f * shade, 0.08f * shade);
		case RED: return nvgRGBf(1.f * shade, 0.12f * shade, 0.1f * shade);
		case BLUE: return nvgRGBf(0.25f * shade, 0.7f * shade, 1.f * shade);
		default: return nvgRGBf(shade, shade, shade);
	}
}

// the dark tinted glass behind a one-color screen
inline NVGcolor glass(int style) {
	switch (style) {
		case GREEN: return nvgRGB(0x03, 0x12, 0x05);
		case RED: return nvgRGB(0x14, 0x03, 0x03);
		case BLUE: return nvgRGB(0x02, 0x08, 0x16);
		default: return nvgRGB(0x14, 0x15, 0x18);
	}
}

}  // namespace orbdisplay
