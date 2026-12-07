// Links liborb_bass_core.a from C++ with Rack's flags and plays a few notes.
// Build and run: orb-bass-core/ctest/run.sh
#include <cmath>
#include <cstdio>

#include "orb_bass.h"

int main() {
    OrbBass* b = orb_bass_new();
    if (!b) {
        std::puts("orb_bass_new failed");
        return 1;
    }
    orb_bass_set_param(b, ORB_BASS_CUTOFF, 70);
    orb_bass_set_param(b, ORB_BASS_RESONANCE, 110);
    orb_bass_set_param(b, ORB_BASS_TUNE, 200);  // clamped to 127
    if (orb_bass_get_param(b, ORB_BASS_TUNE) != ORB_BASS_PARAM_MAX) {
        std::puts("set_param did not clamp");
        return 1;
    }
    float block[ORB_BASS_BLOCK];
    float peak = 0.0f;
    int blocks = 0;
    const int notes[] = {0, 12, 7, -5, 24, 3};
    for (int vintage = 0; vintage < 2; vintage++) {
        orb_bass_set_vintage(b, vintage != 0);
        for (int i = 0; i < 6; i++) {
            orb_bass_note_on(b, notes[i], i == 2, i % 2 == 1, false);
            for (int k = 0; k < 8; k++, blocks++) {
                orb_bass_render_block(b, block);
                for (float x : block) {
                    if (!std::isfinite(x)) {
                        std::puts("non-finite sample");
                        return 1;
                    }
                    peak = std::fmax(peak, std::fabs(x));
                }
            }
            orb_bass_note_off(b);
        }
    }
    orb_bass_reset(b);
    orb_bass_free(b);
    std::printf("ok: %d blocks of %d samples at %d Hz, peak %.4f\n", blocks, ORB_BASS_BLOCK,
                ORB_BASS_SAMPLE_RATE, peak);
    return peak > 0.01f ? 0 : 1;
}
