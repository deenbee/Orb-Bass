// ORB Bass's Random function: a port of the Random button of OpenRB-338's 303 piano roll
// (crates/orb-ui/src/tb303_editor.rs: RandomSettings, Rng, random_steps), with the same
// generator and the same order of draws.
//
// Each step of the pattern's length is drawn as a note, a slide rest (no gate, slide on: it
// holds the previous note and glides to its pitch) or a rest, with accents and slides, by
// percentages; the pitches come from a range of C1..C4 and a scale. Steps past the length keep
// what they hold.
#pragma once

#include <cstdint>

#include "Sequencer.hpp"

namespace orbrand {

// Pitches 0..36 are C1..C4, the voice's range; pitch 12 (C2) is semitone 0.
const int TOTAL_PITCHES = 37;

enum Scale { CHROMATIC, MAJOR, MINOR, MINOR_PENTATONIC, PHRYGIAN, SCALES };

inline const char* scaleName(int s) {
	static const char* names[SCALES] = {"Chromatic", "Major", "Minor", "Minor pent.", "Phrygian"};
	return s >= 0 && s < SCALES ? names[s] : "";
}

// Whether `pitch` is in the scale built on `root` (0..11, C to B).
inline bool scaleContains(int scale, int root, int pitch) {
	static const uint16_t masks[SCALES] = {
		0xFFF,                                                        // every semitone
		(1 << 0) | (1 << 2) | (1 << 4) | (1 << 5) | (1 << 7) | (1 << 9) | (1 << 11),
		(1 << 0) | (1 << 2) | (1 << 3) | (1 << 5) | (1 << 7) | (1 << 8) | (1 << 10),
		(1 << 0) | (1 << 3) | (1 << 5) | (1 << 7) | (1 << 10),
		(1 << 0) | (1 << 1) | (1 << 3) | (1 << 5) | (1 << 7) | (1 << 8) | (1 << 10),
	};
	if (scale < 0 || scale >= SCALES)
		return true;
	int degree = (pitch + 12 - root % 12) % 12;
	return (masks[scale] >> degree) & 1;
}

struct Settings {
	int notes = 75;      // % of steps that play a note
	int accent = 25;     // % of notes with an accent
	int slide = 20;      // % of notes that slide into the next step
	int slideRest = 15;  // % of the silent steps that are slide rests
	int low = 12;        // lowest pitch, 0..36 (C2)
	int high = 24;       // highest pitch, low..36 (C3)
	int scale = MINOR;
	int root = 0;        // C
};

// SplitMix64: the Random button needs variety, not quality.
struct Rng {
	uint64_t state;
	explicit Rng(uint64_t seed = 0) : state(seed) {}

	uint64_t next() {
		state += 0x9e3779b97f4a7c15ULL;
		uint64_t z = state;
		z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ULL;
		z = (z ^ (z >> 27)) * 0x94d049bb133111ebULL;
		return z ^ (z >> 31);
	}

	// A number in 0..n (n > 0).
	uint32_t below(uint32_t n) {
		return (uint32_t) (((next() >> 32) * (uint64_t) n) >> 32);
	}

	// True `percent` times out of 100.
	bool chance(int percent) {
		if (percent < 0)
			percent = 0;
		if (percent > 100)
			percent = 100;
		return below(100) < (uint32_t) percent;
	}
};

// A pitch 0..36 as a step's note and octave (as orb_bass_note_on splits a semitone).
inline void setPitch(orbseq::Step& st, int pitch) {
	int s = pitch - 12;
	st.up = st.down = 0;
	if (s < 0) {
		st.note = (uint8_t) (s + 12);
		st.down = 1;
	}
	else if (s <= 12) {
		st.note = (uint8_t) s;
	}
	else {
		st.note = (uint8_t) (s - 12);
		st.up = 1;
	}
}

// Fills the first `p.length` steps of `p`.
inline void randomize(orbseq::Pattern& p, const Settings& set, Rng& rng) {
	int top = TOTAL_PITCHES - 1;
	int low = set.low < 0 ? 0 : set.low > top ? top : set.low;
	int high = set.high < low ? low : set.high > top ? top : set.high;
	int pitches[TOTAL_PITCHES];
	int count = 0;
	for (int q = low; q <= high; q++)
		if (scaleContains(set.scale, set.root, q))
			pitches[count++] = q;
	if (count == 0) {
		// a range too narrow for the scale: every pitch of the range
		for (int q = low; q <= high; q++)
			pitches[count++] = q;
	}
	int len = p.length < 1 ? 1 : p.length > orbseq::STEPS ? orbseq::STEPS : p.length;
	for (int i = 0; i < len; i++) {
		orbseq::Step st;
		if (rng.chance(set.notes)) {
			setPitch(st, pitches[rng.below(count)]);
			st.slide = rng.chance(set.slide);
			st.accent = rng.chance(set.accent);
			st.gate = 1;
		}
		else if (rng.chance(set.slideRest)) {
			setPitch(st, pitches[rng.below(count)]);
			st.slide = 1;
		}
		else {
			setPitch(st, 12);
		}
		p.steps[i] = st;
	}
}

}  // namespace orbrand
