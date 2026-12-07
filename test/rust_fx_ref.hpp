#pragma once
#include <cstdint>

void* rsfx_new();
void rsfx_free(void* f);
void rsfx_set_param(void* f, uint8_t effect, uint8_t ctrl, uint8_t value);
uint8_t rsfx_get_param(void* f, uint8_t effect, uint8_t index);
void rsfx_set_send(void* f, uint8_t send);
void rsfx_set_tempo(void* f, uint32_t milli_bpm);
void rsfx_set_comp_on_master(void* f, bool master);
void rsfx_reset(void* f);
void rsfx_process(void* f, const float* in, float* l, float* r);
