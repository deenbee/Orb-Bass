// orb-engine's 303 tables, generated into Tb303Tables.cpp by orb-bass-core
// (cargo test write_cpp_tables -- --ignored). Stored as f32 bit patterns.
#pragma once

#include <cstdint>
#include <cstring>

namespace orb303 {

const int PITCH_LEN = 6144;
const int FILTER_ROWS = 8;
const int FILTER_LEN = 1024;

extern const uint32_t PITCH_BITS[PITCH_LEN];
extern const uint32_t FILTER_BITS[FILTER_ROWS][FILTER_LEN][4];
extern const uint32_t SMOOTHER_BITS[3];  // b2, a, g

inline float bitsToFloat(uint32_t u) {
	float f;
	std::memcpy(&f, &u, sizeof f);
	return f;
}

}  // namespace orb303
