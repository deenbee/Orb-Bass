// The C API of orb_bass.h over the C++ voice (Tb303.cpp), with the same checks as the Rust
// implementation in orb-bass-core/src/lib.rs: controls clamped to 0..127, semitones clamped
// and split into a step's note and octave, null voices ignored.

#include "orb_bass.h"

#include <new>

#include "Tb303.hpp"

struct OrbBass {
	orb303::Voice voice;
};

namespace {

bool isControl(uint8_t which) {
	return which >= ORB_BASS_TUNE && which <= ORB_BASS_WAVEFORM;
}

}  // namespace

OrbBass* orb_bass_new(void) {
	return new (std::nothrow) OrbBass();
}

void orb_bass_free(OrbBass* b) {
	delete b;
}

void orb_bass_set_param(OrbBass* b, uint8_t which, uint8_t value) {
	if (!b || !isControl(which))
		return;
	b->voice.live[which] = value > ORB_BASS_PARAM_MAX ? ORB_BASS_PARAM_MAX : value;
}

uint8_t orb_bass_get_param(const OrbBass* b, uint8_t which) {
	if (!b || !isControl(which))
		return 0;
	return b->voice.live[which];
}

void orb_bass_set_vintage(OrbBass* b, bool vintage) {
	if (b)
		b->voice.vintage = vintage;
}

void orb_bass_note_on(OrbBass* b, int32_t semitone, bool slide, bool accent, bool rest) {
	if (!b)
		return;
	int s = semitone < ORB_BASS_SEMITONE_MIN ? ORB_BASS_SEMITONE_MIN
		: semitone > ORB_BASS_SEMITONE_MAX ? ORB_BASS_SEMITONE_MAX : semitone;
	uint8_t note, up = 0, down = 0;
	if (s < 0) {
		note = (uint8_t) (s + 12);
		down = 1;
	}
	else if (s <= 12) {
		note = (uint8_t) s;
	}
	else {
		note = (uint8_t) (s - 12);
		up = 1;
	}
	b->voice.noteOn(note, slide, accent, up, down, rest);
}

void orb_bass_note_off(OrbBass* b) {
	if (b)
		b->voice.noteOff();
}

void orb_bass_reset(OrbBass* b) {
	if (b)
		b->voice.reset();
}

void orb_bass_render_block(OrbBass* b, float* out) {
	if (b && out)
		b->voice.process(out);
}
