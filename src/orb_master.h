/* The C APIs of ORB Vinyl and ORB BCSH: the vinyl simulator and the F38-BCSH bitcrusher of
 * OpenRB-F38's Master Rack, each a rack with only its own unit on. orb-bass-core/src/master.rs
 * is the Rust reference; src/orb_master.cpp is the plugin's own C++ implementation
 * (src/Master.cpp), which test/master_test.cpp compares with it. A test checks these constants
 * against the crate's. */
#ifndef ORB_MASTER_H
#define ORB_MASTER_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define ORB_MASTER_SAMPLE_RATE 44100
/* The vinyl unit's delay, in samples at 44.1 kHz. */
#define ORB_VINYL_DELAY 192

/* Vinyl parameters. Switches are on at 0.5 and above; the cartridge is 0..3 (moving magnet,
 * moving coil, ceramic, shellac); the rest 0..1. */
#define ORB_VINYL_ENABLED 0
#define ORB_VINYL_CARTRIDGE 1
#define ORB_VINYL_CRACKLE 2
#define ORB_VINYL_DENSITY 3
#define ORB_VINYL_HISS 4
#define ORB_VINYL_RUMBLE 5
#define ORB_VINYL_WOW 6
#define ORB_VINYL_FLUTTER 7
#define ORB_VINYL_WEAR 8
#define ORB_VINYL_RPM45 9
#define ORB_VINYL_MIX 10
#define ORB_VINYL_PLAYING 11
#define ORB_VINYL_PARAMS 12

/* BCSH parameters: enabled (switch), mode 0..2 (bitcrush, high crush, sine crush), rate 0..1
 * (44.1 kHz down to 1 kHz), bits 1..16, mix 0..1, level in dB (-24..6). */
#define ORB_BCSH_ENABLED 0
#define ORB_BCSH_MODE 1
#define ORB_BCSH_RATE 2
#define ORB_BCSH_BITS 3
#define ORB_BCSH_MIX 4
#define ORB_BCSH_LEVEL 5
#define ORB_BCSH_PARAMS 6

typedef struct OrbVinyl OrbVinyl;
typedef struct OrbBcsh OrbBcsh;

OrbVinyl* orb_vinyl_new(void);
void orb_vinyl_free(OrbVinyl* p);
void orb_vinyl_set_param(OrbVinyl* p, uint8_t index, float value);
/* n stereo frames at 44.1 kHz, in place; the settings are read at the start. */
void orb_vinyl_process(OrbVinyl* p, float* left, float* right, uint32_t n);
/* Where the record is in its turn, 0..1. */
float orb_vinyl_turn(const OrbVinyl* p);

OrbBcsh* orb_bcsh_new(void);
void orb_bcsh_free(OrbBcsh* p);
void orb_bcsh_set_param(OrbBcsh* p, uint8_t index, float value);
void orb_bcsh_process(OrbBcsh* p, float* left, float* right, uint32_t n);
/* The crushed signal's peak in the last block (linear). */
float orb_bcsh_peak(const OrbBcsh* p);

#ifdef __cplusplus
}
#endif

#endif
