#pragma once
#include <cstdint>

void* rspcf_new();
void rspcf_free(void* p);
void rspcf_set_param(void* p, uint8_t ctrl, uint8_t value);
uint8_t rspcf_get_param(void* p, uint8_t index);
float rspcf_envelope(void* p);
void rspcf_process(void* p, float* buf, int32_t tick);
