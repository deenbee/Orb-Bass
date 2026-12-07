// Two units of OpenRB-F38's Master Rack, a C++ port of orb-engine's master_rack.rs, bit for bit
// (test/master_test.cpp compares it with the Rust engine): the vinyl simulator and the F38-BCSH
// bitcrusher, each as a rack with only that unit on. Compiled without fast math or FMA
// contraction (Makefile), as Effects.cpp.
#pragma once
#include <cstdint>

namespace orbmaster {

const double SAMPLE_RATE = 44100.0;
const int VINYL_DELAY = 192;
const int VINYL_BUF = 512;

struct Biquad {
	double b0 = 1.0, b1 = 0.0, b2 = 0.0, a1 = 0.0, a2 = 0.0, z1 = 0.0, z2 = 0.0;
	double process(double x) {
		double out = b0 * x + z1;
		z1 = b1 * x - a1 * out + z2;
		z2 = b2 * x - a2 * out;
		return out;
	}
	void setHighpass(double fc);
	void setLowpass(double fc);
	void setPeaking(double fc, double gainDb, double q);
};

struct Smooth {
	double cur = 0.0;
	double step(double target, double k) {
		cur += (target - cur) * k;
		return cur;
	}
};

struct VinylSettings {
	bool enabled = false;
	int cartridge = 0;  // moving magnet, moving coil, ceramic, shellac
	float crackle = 0.4f;
	float density = 0.4f;
	float hiss = 0.25f;
	float rumble = 0.2f;
	float wow = 0.35f;
	float flutter = 0.3f;
	float wear = 0.2f;
	bool rpm45 = false;
	float mix = 1.f;
};

struct VinylParams {
	double clickProb, clickAmp, clickDecay, hissAmp, rumbleAmp;
	double wowDepth, wowInc, flutterDepth, flutterInc, flutter2Depth, flutter2Inc, driftInc;
	double driveGain, mix, gate;
	VinylParams(const VinylSettings& v, bool playing);
};

// The vinyl unit's state (orb-engine's `Vinyl`).
struct VinylState {
	double buf[2][VINYL_BUF];
	int pos;
	double wowPhase, flutterPhase, flutter2Phase, driftPhase;
	uint64_t rng;
	double click[2];
	Biquad clickHp[2], hissHp[2], rumbleLp[2];
	Biquad cart[2][3];
	Smooth smMix, smGate;
	bool primed;

	VinylState() { clear(); }
	void clear();
	void setCartridge(const VinylSettings& v);
	double read(int ch, double delay) const;
	void process(double& l, double& r, const VinylParams& p, double k, double kGate);
};

// A Master Rack with only its vinyl unit (it may be off).
struct Vinyl {
	VinylSettings settings;
	bool playing = true;
	VinylState state;
	bool wasOn = false;
	float turn = 0.f;
	// n stereo frames at 44.1 kHz, in place.
	void process(float* left, float* right, int n);
};

struct BcshSettings {
	bool enabled = false;
	int mode = 0;  // bitcrush, high crush, sine crush
	float rate = 0.35f;
	float bits = 8.f;
	float mix = 0.5f;
	float levelDb = 0.f;
};

// A Master Rack with only its bitcrusher (it may be off).
struct Bcsh {
	BcshSettings settings;
	double hold[2] = {0.0, 0.0};
	double phase = 1.0;
	double low[2] = {0.0, 0.0};
	Smooth smMix, smLevel;
	bool primed = false;
	float peak = 0.f;
	void process(float* left, float* right, int n);
};

}  // namespace orbmaster
