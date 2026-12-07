// The C API of src/orb_master.h over the C++ Master Rack units (src/Master.cpp).
#include "orb_master.h"
#include "Master.hpp"
#include <cmath>

struct OrbVinyl {
	orbmaster::Vinyl unit;
};
struct OrbBcsh {
	orbmaster::Bcsh unit;
};

static bool on(float v) {
	return v >= 0.5f;
}

// Rust's `(v.round() as i32).clamp(0, n - 1)`: NaN is 0, out of range saturates.
static int index(float v, int n) {
	float r = std::round(v);
	if (!(r >= 0.f))
		return 0;
	if (r >= (float) (n - 1))
		return n - 1;
	return (int) r;
}

OrbVinyl* orb_vinyl_new(void) {
	return new OrbVinyl;
}

void orb_vinyl_free(OrbVinyl* p) {
	delete p;
}

void orb_vinyl_set_param(OrbVinyl* p, uint8_t i, float value) {
	if (!p)
		return;
	orbmaster::VinylSettings& v = p->unit.settings;
	switch (i) {
		case ORB_VINYL_ENABLED: v.enabled = on(value); break;
		case ORB_VINYL_CARTRIDGE: v.cartridge = index(value, 4); break;
		case ORB_VINYL_CRACKLE: v.crackle = value; break;
		case ORB_VINYL_DENSITY: v.density = value; break;
		case ORB_VINYL_HISS: v.hiss = value; break;
		case ORB_VINYL_RUMBLE: v.rumble = value; break;
		case ORB_VINYL_WOW: v.wow = value; break;
		case ORB_VINYL_FLUTTER: v.flutter = value; break;
		case ORB_VINYL_WEAR: v.wear = value; break;
		case ORB_VINYL_RPM45: v.rpm45 = on(value); break;
		case ORB_VINYL_MIX: v.mix = value; break;
		case ORB_VINYL_PLAYING: p->unit.playing = on(value); break;
		default: break;
	}
}

void orb_vinyl_process(OrbVinyl* p, float* left, float* right, uint32_t n) {
	if (p && left && right)
		p->unit.process(left, right, (int) n);
}

float orb_vinyl_turn(const OrbVinyl* p) {
	return p ? p->unit.turn : 0.f;
}

OrbBcsh* orb_bcsh_new(void) {
	return new OrbBcsh;
}

void orb_bcsh_free(OrbBcsh* p) {
	delete p;
}

void orb_bcsh_set_param(OrbBcsh* p, uint8_t i, float value) {
	if (!p)
		return;
	orbmaster::BcshSettings& b = p->unit.settings;
	switch (i) {
		case ORB_BCSH_ENABLED: b.enabled = on(value); break;
		case ORB_BCSH_MODE: b.mode = index(value, 3); break;
		case ORB_BCSH_RATE: b.rate = value; break;
		case ORB_BCSH_BITS: b.bits = value; break;
		case ORB_BCSH_MIX: b.mix = value; break;
		case ORB_BCSH_LEVEL: b.levelDb = value; break;
		default: break;
	}
}

void orb_bcsh_process(OrbBcsh* p, float* left, float* right, uint32_t n) {
	if (p && left && right)
		p->unit.process(left, right, (int) n);
}

float orb_bcsh_peak(const OrbBcsh* p) {
	return p ? p->unit.peak : 0.f;
}
