// The 303 voice of orb-engine (OpenRB-338, crates/orb-engine/src/tb303.rs) in C++: the
// note-on, note-off, reset and the two sound engines ("ReBirth 2.0" and "Vintage"), sample for
// sample the same as the Rust engine. test/voice_test.cpp checks that against the Rust
// library (orb-bass-core).
//
// Tb303.cpp must be compiled with IEEE double arithmetic as written: no fused multiply-add and
// no reassociation (the Makefile adds -ffp-contract=off -fno-unsafe-math-optimizations for it,
// overriding Rack's -funsafe-math-optimizations).
#pragma once

#include <cstdint>

namespace orb303 {

const int BLOCK = 64;

// The live parameter bytes (tb303.rs: TUNE..WAVEFORM).
enum Param { ENABLED, PATTERN, TUNE, CUTOFF, RESONANCE, ENVMOD, DECAY, ACCENT, WAVEFORM };

// One voice. The fields keep tb303.rs's names; see its docs for their DLL offsets.
struct Voice {
	uint8_t live[12];
	bool retrig;
	bool slide;
	float phase;
	float env;
	float envDecay;
	uint32_t pitchTarget;
	uint32_t pitch;
	float accAmount;
	float accEnv;
	float cs1, cs2;
	float ampIn, ampFb, gate, amp;
	float y1, y2, s, o;
	float accCoef;
	float coefs[4];
	bool vintage;

	// ReBirth's defaults (tb303.rs: Tb303::new, DEFAULT_PARAMS).
	Voice();

	// A step's six bytes, as tb303.rs's note_on takes them.
	void noteOn(uint8_t note, uint8_t slide, uint8_t accent, uint8_t up, uint8_t down, uint8_t rest);
	void noteOff();
	// SongDevice::reset: the state to silence; controls, sound model, 2.0 coefficients kept.
	void reset();
	// ChannelDevice::process: the next BLOCK samples at 44.1 kHz.
	void process(float out[BLOCK]);

private:
	double glide();
	double smoothCutoff();
	void process20(float out[BLOCK]);
	void processVintage(float out[BLOCK]);
};

}  // namespace orb303
