/* The C API of ORB PCF: ReBirth 2.0's pattern controlled filter as orb-engine runs it.
 * orb-bass-core/src/pcf.rs is the Rust reference; src/orb_pcf.cpp is the plugin's own C++
 * implementation (src/Pcf.cpp), which test/pcf_test.cpp compares with it. A test checks these
 * constants against the crate's. */
#ifndef ORB_PCF_H
#define ORB_PCF_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define ORB_PCF_BLOCK 64
#define ORB_PCF_SAMPLE_RATE 44100

/* The parameter bytes: orb-engine's indices. */
#define ORB_PCF_ENABLED 0
#define ORB_PCF_FREQUENCY 1
#define ORB_PCF_RESONANCE 2
#define ORB_PCF_AMOUNT 3
#define ORB_PCF_WAVE 4
#define ORB_PCF_DECAY 5
#define ORB_PCF_MODE 6 /* 1 low-pass, anything else band-pass */
#define ORB_PCF_METER 7
/* The patterns: ORB_PCF_WAVE 0..ORB_PCF_WAVES-1. */
#define ORB_PCF_WAVES 55
/* The song position's ticks per 16th. */
#define ORB_PCF_TICKS_PER_STEP 48

typedef struct OrbPcf OrbPcf;

/* A new PCF at ReBirth's defaults (on, 70, 64, 40, wave 24, decay 90, low-pass). */
OrbPcf* orb_pcf_new(void);
void orb_pcf_free(OrbPcf* p);
/* Controllers 0..6: the wave clamped to 0..54, the others to 0..127. */
void orb_pcf_set_param(OrbPcf* p, uint8_t ctrl, uint8_t value);
uint8_t orb_pcf_get_param(const OrbPcf* p, uint8_t index);
/* The envelope, 0..511 (the filter table's index), for a display. */
float orb_pcf_envelope(const OrbPcf* p);
/* One block of ORB_PCF_BLOCK samples at 44.1 kHz in place, at song position `tick`. */
void orb_pcf_process(OrbPcf* p, float* buf, int32_t tick);
/* A wave's length in steps and resolution in steps per bar (8, 16 or 32). */
void orb_pcf_pattern(uint8_t wave, uint16_t* length, uint16_t* resolution);

#ifdef __cplusplus
}
#endif

#endif
