/* ORB FX: the distortion, delay and compressor of orb-engine (OpenRB-338) in series.
 *
 * One ReBirth mixer channel: the input runs through the distortion (an insert), feeds the delay
 * (the send effect) through the send level, and the compressor sits on the master after the
 * delay (stereo, linked) or on the channel after the distortion (mono). The chain processes
 * blocks of ORB_FX_BLOCK samples at 44.1 kHz into a left and a right output.
 *
 * Implemented twice with the same behaviour bit for bit: in C++ (src/orb_fx.cpp over
 * src/Effects.cpp), which the plugin uses, and in Rust over orb-engine itself
 * (orb-bass-core/src/fx.rs), the reference test/fx_test.cpp compares against. A test in
 * orb-bass-core checks the constants below.
 *
 * Every function ignores a null OrbFx (get_param gives 0). */
#ifndef ORB_FX_H
#define ORB_FX_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define ORB_FX_BLOCK 64
#define ORB_FX_SAMPLE_RATE 44100

/* the effects */
#define ORB_FX_DIST 0
#define ORB_FX_DELAY 1
#define ORB_FX_COMP 2

/* their parameter bytes (orb-engine's indices); 0 is each effect's on switch */
#define ORB_FX_ENABLED 0
#define ORB_FX_DIST_AMOUNT 1    /* 0..127 */
#define ORB_FX_DIST_SHAPE 2     /* 0..127; 0 is a hard clip */
#define ORB_FX_DIST_METER 3     /* read only: the input peak, 0..127 */
#define ORB_FX_DELAY_STEPS 1    /* 1..32 */
#define ORB_FX_DELAY_MODE 2     /* 0 triplet steps (1/3 beat), else sixteenths */
#define ORB_FX_DELAY_FEEDBACK 3 /* 0..127 */
#define ORB_FX_DELAY_PAN 4      /* 0..127, 64 centred */
#define ORB_FX_DELAY_METER 5    /* read only: the send's peak */
#define ORB_FX_COMP_AMOUNT 1    /* 0..127 */
#define ORB_FX_COMP_THRESHOLD 2 /* 0..127 */
#define ORB_FX_COMP_GAIN_METER 3 /* read only: min(gain * 18, 127) */
#define ORB_FX_COMP_PEAK_METER 4 /* read only: the input peak */

#define ORB_FX_SEND_MAX 127
/* the tempo of a new chain, BPM * 1000 */
#define ORB_FX_DEFAULT_TEMPO 120000

typedef struct OrbFx OrbFx;

/* every effect at ReBirth's defaults and on, send 0, 120 BPM, the compressor on the master */
OrbFx* orb_fx_new(void);
void orb_fx_free(OrbFx* f);

/* an effect's set-param as a song track sets it: the distortion takes 0..2 (amount and shape
 * clamped to 127), the delay 0..4 (the pan clamped), the compressor 0..2; the rest is ignored */
void orb_fx_set_param(OrbFx* f, uint8_t effect, uint8_t ctrl, uint8_t value);
/* an effect's live byte, meters included; 0 for an unknown effect or index */
uint8_t orb_fx_get_param(const OrbFx* f, uint8_t effect, uint8_t index);
/* the send level into the delay, 0..127 (larger is clamped) */
void orb_fx_set_send(OrbFx* f, uint8_t send);
/* the tempo the delay follows, BPM * 1000 (read every 16 blocks) */
void orb_fx_set_tempo(OrbFx* f, uint32_t milli_bpm);
/* true: the compressor on the master after the delay; false: on the channel before it */
void orb_fx_set_comp_on_master(OrbFx* f, bool master);
/* ReBirth's reset: the delay line refilled with 1e-6; parameters kept */
void orb_fx_reset(OrbFx* f);
/* one block: in[64] into out_l[64] and out_r[64] at 44.1 kHz; in may be one of the outputs;
 * any null pointer does nothing */
void orb_fx_process(OrbFx* f, const float* in, float* out_l, float* out_r);
/* as orb_fx_process, with send_in[64] (null: none) into the delay alone, as a second mixer
 * channel at level 127 sending 127: the outputs carry in's dry signal and the delay's return of
 * both (the plugin's own, not in orb-engine or orb-bass-core) */
void orb_fx_process_send(OrbFx* f, const float* in, const float* send_in, float* out_l, float* out_r);

#ifdef __cplusplus
}
#endif

#endif
