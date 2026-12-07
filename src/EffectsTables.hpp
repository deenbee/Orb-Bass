// orb-engine's tables for the effects, generated into EffectsTables.cpp by orb-bass-core
// (cargo test write_cpp_fx_tables -- --ignored). Stored as f32 bit patterns.
#pragma once

#include <cstdint>

namespace orbfx {

const int LEVEL_LEN = 128;
const int SHAPER_ROWS = 32;
const int SHAPER_LEN = 256;

// the level curve T (tables::level_curve)
extern const uint32_t LEVEL_BITS[LEVEL_LEN];
// PAN[127][pan] = [L, R] (tables::pan_table, the level-127 row the delay reads)
extern const uint32_t PAN127_BITS[LEVEL_LEN][2];
// the distortion's waveshaper W[shape >> 2][x] (tables::dist_shaper)
extern const uint32_t SHAPER_BITS[SHAPER_ROWS][SHAPER_LEN];

}  // namespace orbfx
