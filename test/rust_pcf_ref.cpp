// The Rust reference of the PCF (orb-bass-core's pcf module, liborb_bass_core.a) behind plain
// C++ names, so pcf_test.cpp can use it next to the C++ implementation, whose orb_pcf_*
// functions it sees renamed to cpp_orb_pcf_* (see run.sh).
#include "../src/orb_pcf.h"

#include "rust_pcf_ref.hpp"

void* rspcf_new() { return orb_pcf_new(); }
void rspcf_free(void* p) { orb_pcf_free((OrbPcf*) p); }
void rspcf_set_param(void* p, uint8_t c, uint8_t v) { orb_pcf_set_param((OrbPcf*) p, c, v); }
uint8_t rspcf_get_param(void* p, uint8_t i) { return orb_pcf_get_param((OrbPcf*) p, i); }
float rspcf_envelope(void* p) { return orb_pcf_envelope((OrbPcf*) p); }
void rspcf_process(void* p, float* buf, int32_t tick) { orb_pcf_process((OrbPcf*) p, buf, tick); }
