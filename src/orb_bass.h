/* ORB Bass: the C API of orb-engine's 303 voice.
 *
 * Two implementations: orb_bass.cpp (the plugin's, over the C++ port in Tb303.cpp) and
 * orb-bass-core (Rust, over orb-engine itself), the reference the tests compare against. A Rust
 * test checks these constants against orb-bass-core/src/lib.rs.
 * Every function ignores a null voice. None of them is thread-safe on the same voice.
 */
#ifndef ORB_BASS_H
#define ORB_BASS_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Samples per block, and the only sample rate the voice renders at. */
#define ORB_BASS_BLOCK 64
#define ORB_BASS_SAMPLE_RATE 44100

/* Controls for orb_bass_set_param: ReBirth's 0..ORB_BASS_PARAM_MAX, larger values clamped
 * (waveform: 0 saw, else square). */
#define ORB_BASS_PARAM_MAX 127
#define ORB_BASS_TUNE 2
#define ORB_BASS_CUTOFF 3
#define ORB_BASS_RESONANCE 4
#define ORB_BASS_ENVMOD 5
#define ORB_BASS_DECAY 6
#define ORB_BASS_ACCENT 7
#define ORB_BASS_WAVEFORM 8

/* The semitones orb_bass_note_on plays (clamped): a step's note 0..12, octave down or up. */
#define ORB_BASS_SEMITONE_MIN (-12)
#define ORB_BASS_SEMITONE_MAX 24
/* Semitone 0 is C2; this is C4 (261.63 Hz), Rack's 0 V on V/OCT. */
#define ORB_BASS_SEMITONE_C4 24

typedef struct OrbBass OrbBass;

/* A new voice: ReBirth's default controls, silent, 2.0 sound. The first call builds the
 * shared tables. */
OrbBass *orb_bass_new(void);
void orb_bass_free(OrbBass *b);

/* Other `which` values are ignored; get gives 0 for them. */
void orb_bass_set_param(OrbBass *b, uint8_t which, uint8_t value);
uint8_t orb_bass_get_param(const OrbBass *b, uint8_t which);

/* false: "ReBirth 2.0" sound; true: "Vintage". */
void orb_bass_set_vintage(OrbBass *b, bool vintage);

/* A step. slide: the next step glides and this one skips its note-off. rest: no gate, but
 * the pitch and the slide are set. */
void orb_bass_note_on(OrbBass *b, int32_t semitone, bool slide, bool accent, bool rest);
/* Closes the gate; nothing while the last step slides. */
void orb_bass_note_off(OrbBass *b);
/* The voice back to silence; controls and sound model kept. */
void orb_bass_reset(OrbBass *b);

/* The next ORB_BASS_BLOCK samples at 44.1 kHz into out[ORB_BASS_BLOCK]. */
void orb_bass_render_block(OrbBass *b, float *out);

#ifdef __cplusplus
}
#endif

#endif /* ORB_BASS_H */
