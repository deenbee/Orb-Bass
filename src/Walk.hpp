// ORB Walk's generators, without Rack (test/walk_test.cpp): five smooth random walks with
// WALK2-style trigger modes, and a random pattern picker.
//
// A walk is a spline through points a random distance apart, one point per period of the rate,
// kept within -1..1. The pattern picker gives a whole number 0..range-1, for ORB Bass's PATTERN
// CV (1 V per pattern).
#pragma once

#include <cmath>

#include "Random.hpp"

namespace orbwalk {

const int CHANNELS = 5;
// the Bass's 32 patterns
const int RANGE_MAX = 32;
// the PATTERN output's volts per pattern: the Bass's PATTERN CV with its switch on WALK
const float VOLTS_PER_PATTERN = 0.25f;
// how far a point may be from the one before, of the -1..1 span
const float MAX_STEP = 0.7f;

// What a patched TRIG does.
enum Mode {
	TRACK_HOLD,   // the output follows the walk while TRIG is high, holds while low
	SAMPLE_HOLD,  // a trigger takes the walk's value and holds it
	JUMP,         // a trigger jumps the walk to a random place, it goes on from there
	MODES
};

inline float uniform(orbrand::Rng& rng) {
	return (float) (rng.next() >> 40) / 16777216.f;
}

// -1..1
inline float bipolar(orbrand::Rng& rng) {
	return 2.f * uniform(rng) - 1.f;
}

// A value past -1 or 1 comes back from that edge.
inline float reflect(float v) {
	if (v > 1.f)
		return 2.f - v;
	if (v < -1.f)
		return -2.f - v;
	return v;
}

struct Walker {
	float p[4] = {};  // the spline's points: the walk is between p[1] and p[2]
	float phase = 0.f;

	float next(orbrand::Rng& rng) const {
		return reflect(p[3] + MAX_STEP * bipolar(rng));
	}

	// Starts (or jumps) to a random place.
	void jump(orbrand::Rng& rng) {
		p[0] = p[1] = p[2] = p[3] = bipolar(rng);
		p[2] = next(rng);
		p[3] = reflect(p[2] + MAX_STEP * bipolar(rng));
		phase = 0.f;
	}

	// Advances by `periods` of the rate (less than 1) and returns the walk's value.
	float process(float periods, orbrand::Rng& rng) {
		phase += periods;
		if (phase >= 1.f) {
			phase -= std::floor(phase);
			p[0] = p[1];
			p[1] = p[2];
			p[2] = p[3];
			p[3] = next(rng);
		}
		return value();
	}

	// Catmull-Rom between p[1] and p[2]; it can overshoot a little, so it is clipped.
	float value() const {
		float t = phase;
		float v = 0.5f * (2.f * p[1] + (p[2] - p[0]) * t + (2.f * p[0] - 5.f * p[1] + 4.f * p[2] - p[3]) * t * t
			+ (3.f * p[1] - p[0] - 3.f * p[2] + p[3]) * t * t * t);
		return v > 1.f ? 1.f : v < -1.f ? -1.f : v;
	}
};

struct Walks {
	orbrand::Rng rng;
	Walker walker[CHANNELS];
	float out[CHANNELS] = {};  // -1..1

	explicit Walks(uint64_t seed = 0) {
		reset(seed);
	}

	void reset(uint64_t seed) {
		rng = orbrand::Rng(seed);
		for (int i = 0; i < CHANNELS; i++) {
			walker[i].jump(rng);
			// the channels turn at different times
			walker[i].phase = (float) i / CHANNELS;
			out[i] = walker[i].value();
		}
	}

	// `periods`: the time passed, in periods of the rate. `patched`: TRIG has a cable (without
	// one the outputs follow the walks in every mode). `rise`: TRIG went high now; `high`: it is.
	void process(float periods, int mode, bool patched, bool rise, bool high) {
		int modes[CHANNELS];
		for (int i = 0; i < CHANNELS; i++)
			modes[i] = mode;
		process(periods, modes, patched, rise, high);
	}

	// The same with a mode for each channel.
	void process(float periods, const int* modes, bool patched, bool rise, bool high) {
		for (int i = 0; i < CHANNELS; i++) {
			int mode = modes[i];
			if (patched && rise && mode == JUMP)
				walker[i].jump(rng);
			float v = walker[i].process(periods, rng);
			bool pass = !patched || mode == JUMP || (mode == SAMPLE_HOLD ? rise : high);
			if (pass)
				out[i] = v;
		}
	}
};

struct PatternPicker {
	int value = 0;  // 0..range-1, the output in volts

	// A new pattern in 0..range-1, other than the current one when there is another.
	void pick(int range, orbrand::Rng& rng) {
		range = clampRange(range);
		if (range == 1) {
			value = 0;
			return;
		}
		if (value >= range) {
			value = (int) rng.below(range);
			return;
		}
		int v = (int) rng.below(range - 1);
		value = v >= value ? v + 1 : v;
	}

	// A range turned down takes effect at once.
	void limit(int range) {
		range = clampRange(range);
		if (value >= range)
			value %= range;
	}

	static int clampRange(int range) {
		return range < 1 ? 1 : range > RANGE_MAX ? RANGE_MAX : range;
	}
};

}  // namespace orbwalk
