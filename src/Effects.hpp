// The distortion, the delay and the compressor of orb-engine (OpenRB-338,
// crates/orb-engine/src/dist.rs, delay.rs, comp.rs) in C++, and the chain ORB FX runs them in
// (orb-bass-core/src/fx.rs). Sample for sample the same as the Rust engine:
// test/fx_test.cpp checks that against the Rust library (orb-bass-core).
//
// Effects.cpp must be compiled with IEEE double arithmetic as written: no fused multiply-add and
// no reassociation (the Makefile adds -ffp-contract=off -fno-unsafe-math-optimizations for it,
// overriding Rack's -funsafe-math-optimizations).
#pragma once

#include <cstdint>

namespace orbfx {

const int BLOCK = 64;
// the delay line's length (process.rs: DELAY_LEN) and index mask
const uint32_t DELAY_LEN = 1u << 17;
const uint32_t DELAY_MASK = DELAY_LEN - 1;

// What frame::BlockContext gives the effects.
struct Context {
	int meterIndex;
	uint32_t tempo;  // BPM * 1000
};

// dist.rs: Distortion (an insert).
struct Distortion {
	enum { ENABLED, AMOUNT, SHAPE, METER };
	uint8_t live[4];
	uint16_t counter;
	uint16_t lastCounter;
	bool clip;
	float gainIn, gainOut;
	float targetIn, targetOut;
	float peak;
	uint16_t row;

	Distortion();
	void setParam(uint8_t ctrl, uint8_t value);
	void process(float bus[BLOCK], const Context& ctx);
	void update();

private:
	void paramUpdate();
};

// delay.rs: Delay (the send effect), with its own line (process.rs: DelayLine).
struct Delay {
	enum { ENABLED, STEPS, MODE, FEEDBACK, PAN, METER };
	uint8_t live[6];
	uint16_t counter;
	float target[2];
	float gain[2];
	float feedback;
	uint32_t length;
	uint32_t write;
	float peak;
	// the line and its gate, all zero as the DLL's BSS
	float line[DELAY_LEN];
	bool gate;

	Delay();
	void setParam(uint8_t ctrl, uint8_t value);
	// slot 5: the line refilled with 1e-6, the gate set
	void reset();
	void process(float send[BLOCK], float l[BLOCK], float r[BLOCK], const Context& ctx);

private:
	void refill();
	void paramUpdate(const Context& ctx);
};

// delay.rs: length(), the delay in samples for a tempo (BPM * 1000), steps and mode.
uint32_t delayLength(uint32_t tempo, uint8_t steps, uint8_t mode);

// comp.rs: Compressor (an insert, mono on a channel or linked stereo on the master).
struct Compressor {
	enum { ENABLED, AMOUNT, THRESHOLD, GAIN_METER, PEAK_METER };
	uint8_t live[5];
	uint16_t counter;
	uint16_t lastCounter;
	float x, off, env, gain, floor;
	uint16_t hold;
	float peak;

	Compressor();
	void setParam(uint8_t ctrl, uint8_t value);
	void process(float bus[BLOCK], const Context& ctx);
	void processStereo(float l[BLOCK], float r[BLOCK], const Context& ctx);
	void update();

private:
	void paramUpdate();
	bool begin(const float bus[BLOCK], const Context& ctx);
	void run(float* buses[], int n);
};

// fx.rs: OrbFx, the chain.
struct Chain {
	Distortion dist;
	Delay delay;
	Compressor comp;
	float send[BLOCK];
	uint8_t sendLevel;
	uint32_t tempo;
	bool compMaster;
	uint32_t counter;
	int meterIndex;

	Chain();
	void reset();
	// sendIn (not in orb-engine, may be null): a signal into the delay alone, as a mixer
	// channel at level 127 sending 127 would add it (ORB Mix's send bus)
	void process(const float in[BLOCK], float l[BLOCK], float r[BLOCK], const float* sendIn = nullptr);
};

}  // namespace orbfx
