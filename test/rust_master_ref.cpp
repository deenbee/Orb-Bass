// The Rust reference of the Master Rack units (orb-bass-core's master module) behind plain C++
// names, so master_test.cpp can use it next to the C++ implementation, whose functions it sees
// renamed to cpp_orb_* (see run.sh).
#include "../src/orb_master.h"

#include "rust_master_ref.hpp"

void* rsvinyl_new() { return orb_vinyl_new(); }
void rsvinyl_free(void* p) { orb_vinyl_free((OrbVinyl*) p); }
void rsvinyl_set_param(void* p, uint8_t i, float v) { orb_vinyl_set_param((OrbVinyl*) p, i, v); }
void rsvinyl_process(void* p, float* l, float* r, uint32_t n) { orb_vinyl_process((OrbVinyl*) p, l, r, n); }
float rsvinyl_turn(void* p) { return orb_vinyl_turn((OrbVinyl*) p); }
void* rsbcsh_new() { return orb_bcsh_new(); }
void rsbcsh_free(void* p) { orb_bcsh_free((OrbBcsh*) p); }
void rsbcsh_set_param(void* p, uint8_t i, float v) { orb_bcsh_set_param((OrbBcsh*) p, i, v); }
void rsbcsh_process(void* p, float* l, float* r, uint32_t n) { orb_bcsh_process((OrbBcsh*) p, l, r, n); }
float rsbcsh_peak(void* p) { return orb_bcsh_peak((OrbBcsh*) p); }
