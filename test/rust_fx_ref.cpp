// The Rust reference of the effects (orb-bass-core's fx module, liborb_bass_core.a) behind
// plain C++ names, so fx_test.cpp can use it next to the C++ implementation, whose orb_fx_*
// functions it sees renamed to cpp_orb_fx_* (see run.sh).
#include "../src/orb_fx.h"

#include "rust_fx_ref.hpp"

void* rsfx_new() { return orb_fx_new(); }
void rsfx_free(void* f) { orb_fx_free((OrbFx*) f); }
void rsfx_set_param(void* f, uint8_t e, uint8_t c, uint8_t v) { orb_fx_set_param((OrbFx*) f, e, c, v); }
uint8_t rsfx_get_param(void* f, uint8_t e, uint8_t i) { return orb_fx_get_param((OrbFx*) f, e, i); }
void rsfx_set_send(void* f, uint8_t s) { orb_fx_set_send((OrbFx*) f, s); }
void rsfx_set_tempo(void* f, uint32_t t) { orb_fx_set_tempo((OrbFx*) f, t); }
void rsfx_set_comp_on_master(void* f, bool m) { orb_fx_set_comp_on_master((OrbFx*) f, m); }
void rsfx_reset(void* f) { orb_fx_reset((OrbFx*) f); }
void rsfx_process(void* f, const float* in, float* l, float* r) { orb_fx_process((OrbFx*) f, in, l, r); }
