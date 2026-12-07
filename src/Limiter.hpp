// ORB Bass's output limiter. Plain C++ so test/seq_test.cpp can test it.
//
// The voice's 1.0 (ReBirth's digital full scale) is 5 V, Rack's audio level. Over a grid of 7500
// control settings playing a line at 120 BPM, the voice peaks at 1.36 in the median setting, 2.76
// at the 90th percentile and 5.65 at most (resonance and accent high); sudden control jumps in
// mid-note reach ~21. The limiter leaves everything up to KNEE untouched and bends what is above
// towards CEILING with a tanh, continuous in value and slope at the knee, so no setting can
// drive the output past ±10 V.
#pragma once

#include <cmath>

namespace orblimit {

const float GAIN = 5.f;      // volts per unit of the voice
const float KNEE = 8.f;      // volts: untouched below
const float CEILING = 10.f;  // volts: never exceeded (reached in float for large inputs)

inline float softLimit(float v) {
	float a = std::fabs(v);
	if (a <= KNEE)
		return v;
	float room = CEILING - KNEE;
	float y = KNEE + room * std::tanh((a - KNEE) / room);
	return v < 0.f ? -y : y;
}

}  // namespace orblimit
