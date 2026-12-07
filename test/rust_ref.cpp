// The Rust reference (orb-bass-core, liborb_bass_core.a) behind plain C++ names, so
// voice_test.cpp can use it next to the C++ implementation, whose orb_bass_* functions it sees
// renamed to cpp_orb_bass_* (see run.sh).
#include "../src/orb_bass.h"

#include "rust_ref.hpp"

void* rs_new() { return orb_bass_new(); }
void rs_free(void* b) { orb_bass_free((OrbBass*) b); }
void rs_set_param(void* b, uint8_t w, uint8_t v) { orb_bass_set_param((OrbBass*) b, w, v); }
uint8_t rs_get_param(void* b, uint8_t w) { return orb_bass_get_param((OrbBass*) b, w); }
void rs_set_vintage(void* b, bool v) { orb_bass_set_vintage((OrbBass*) b, v); }
void rs_note_on(void* b, int s, bool sl, bool ac, bool re) { orb_bass_note_on((OrbBass*) b, s, sl, ac, re); }
void rs_note_off(void* b) { orb_bass_note_off((OrbBass*) b); }
void rs_reset(void* b) { orb_bass_reset((OrbBass*) b); }
void rs_render(void* b, float* out) { orb_bass_render_block((OrbBass*) b, out); }
