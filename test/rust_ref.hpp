#pragma once
#include <cstdint>

void* rs_new();
void rs_free(void* b);
void rs_set_param(void* b, uint8_t which, uint8_t value);
uint8_t rs_get_param(void* b, uint8_t which);
void rs_set_vintage(void* b, bool vintage);
void rs_note_on(void* b, int semitone, bool slide, bool accent, bool rest);
void rs_note_off(void* b);
void rs_reset(void* b);
void rs_render(void* b, float* out);
