#pragma once
#include <cstdint>

void* rsvinyl_new();
void rsvinyl_free(void* p);
void rsvinyl_set_param(void* p, uint8_t index, float value);
void rsvinyl_process(void* p, float* l, float* r, uint32_t n);
float rsvinyl_turn(void* p);
void* rsbcsh_new();
void rsbcsh_free(void* p);
void rsbcsh_set_param(void* p, uint8_t index, float value);
void rsbcsh_process(void* p, float* l, float* r, uint32_t n);
float rsbcsh_peak(void* p);
