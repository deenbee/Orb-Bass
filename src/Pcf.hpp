// ReBirth 2.0's PCF, the pattern controlled filter: a C++ port of orb-engine's pcf.rs, bit for
// bit (test/pcf_test.cpp compares it with the Rust engine). Compiled without fast math or FMA
// contraction (Makefile), as Effects.cpp.
#pragma once
#include <cstdint>

namespace orbpcf {

const int BLOCK = 64;
const int WAVES = 55;
const int TICKS_PER_STEP = 48;
enum { ENABLED, FREQUENCY, RESONANCE, AMOUNT, WAVE, DECAY, MODE, METER, PARAMS };

// A wave's length in steps and resolution in steps per bar (wave clamped to 0..54).
void pattern(int wave, uint16_t* length, uint16_t* resolution);
// A wave's velocity at a step (0: no trigger; odd: slow attack).
uint8_t velocity(int wave, int step);

struct Pcf {
	uint8_t live[PARAMS] = {1, 70, 64, 40, 24, 90, 1, 0};
	uint16_t counter = 0;
	uint16_t lastCounter = 0;
	float lp[2] = {0.f, 0.f};
	float bp[2] = {0.f, 0.f};
	float trigger = 0.f;
	float base = 0.f;
	float env = 0.f;
	int32_t step = -1;
	float attack = 0.f;
	float decay = 0.f;
	float smooth[2] = {0.f, 0.f};
	float peak = 0.f;
	int32_t quotient = 0;

	void setParam(int ctrl, uint8_t value);
	// slot 16, the mixer update's meter check
	void update();
	void process(float* bus, int meterIndex, int32_t tick);
};

// The PCF with its mixer counters, as orb-bass-core's OrbPcf.
struct Chain {
	Pcf pcf;
	uint32_t counter = 0;
	int meterIndex = 0;
	void process(float* bus, int32_t tick);
};

}  // namespace orbpcf
