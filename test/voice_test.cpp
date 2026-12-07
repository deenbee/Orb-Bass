// The C++ voice (src/Tb303.cpp through src/orb_bass.cpp) against the Rust engine
// (orb-bass-core): random scripts of notes, control changes, sound-model switches and resets,
// every sample compared bit for bit. Build and run: sh test/run.sh
//
// This file and orb_bass.cpp are compiled with orb_bass_* renamed to cpp_orb_bass_*; the Rust
// functions keep their names and are reached through rust_ref.cpp.
#include <cstdio>
#include <cstring>

#include "../src/orb_bass.h"
#include "rust_ref.hpp"

namespace {

// SplitMix64, for the scripts.
struct Rng {
	uint64_t s;
	uint64_t next() {
		s += 0x9e3779b97f4a7c15ULL;
		uint64_t z = s;
		z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ULL;
		z = (z ^ (z >> 27)) * 0x94d049bb133111ebULL;
		return z ^ (z >> 31);
	}
	int below(int n) {
		return (int) (next() % (uint64_t) n);
	}
};

int compareBlock(const float* a, const float* b, int seed, int block) {
	for (int i = 0; i < ORB_BASS_BLOCK; i++) {
		uint32_t x, y;
		std::memcpy(&x, &a[i], 4);
		std::memcpy(&y, &b[i], 4);
		if (x != y) {
			std::printf("seed %d, block %d, sample %d: C++ %.9g (0x%08X) != Rust %.9g (0x%08X)\n", seed,
				block, i, a[i], x, b[i], y);
			return 1;
		}
	}
	return 0;
}

// One random script of `events` events; returns the number of blocks compared, or -1.
int runScript(int seed, int events, double* peak) {
	Rng rng = {(uint64_t) seed * 7919u + 1u};
	OrbBass* c = orb_bass_new();
	void* r = rs_new();
	float bc[ORB_BASS_BLOCK], br[ORB_BASS_BLOCK];
	int blocks = 0;
	int fail = 0;
	for (int e = 0; e < events && !fail; e++) {
		int kind = rng.below(100);
		if (kind < 30) {
			// semitones past the range test the clamp
			int s = rng.below(41) - 14;
			bool slide = rng.below(4) == 0, accent = rng.below(3) == 0, rest = rng.below(6) == 0;
			orb_bass_note_on(c, s, slide, accent, rest);
			rs_note_on(r, s, slide, accent, rest);
		}
		else if (kind < 45) {
			orb_bass_note_off(c);
			rs_note_off(r);
		}
		else if (kind < 65) {
			// every byte, so the clamp and the ignored controls are tested too
			uint8_t w = (uint8_t) rng.below(11), v = (uint8_t) rng.below(256);
			orb_bass_set_param(c, w, v);
			rs_set_param(r, w, v);
			if (orb_bass_get_param(c, w) != rs_get_param(r, w)) {
				std::printf("seed %d: get_param(%d) differs\n", seed, w);
				fail = 1;
			}
		}
		else if (kind < 70) {
			bool v = rng.below(2) == 1;
			orb_bass_set_vintage(c, v);
			rs_set_vintage(r, v);
		}
		else if (kind < 72) {
			orb_bass_reset(c);
			rs_reset(r);
		}
		else {
			int n = 1 + rng.below(6);
			for (int k = 0; k < n && !fail; k++, blocks++) {
				orb_bass_render_block(c, bc);
				rs_render(r, br);
				fail = compareBlock(bc, br, seed, blocks);
				for (int i = 0; i < ORB_BASS_BLOCK; i++) {
					double a = bc[i] < 0 ? -bc[i] : bc[i];
					if (a > *peak)
						*peak = a;
				}
			}
		}
	}
	orb_bass_free(c);
	rs_free(r);
	return fail ? -1 : blocks;
}

}  // namespace

int main() {
	const int SEEDS = 2000;
	long blocks = 0;
	double peak = 0.0;
	for (int seed = 0; seed < SEEDS; seed++) {
		int n = runScript(seed, 400, &peak);
		if (n < 0)
			return 1;
		blocks += n;
	}
	// nulls are ignored
	orb_bass_free(nullptr);
	orb_bass_render_block(nullptr, nullptr);
	if (orb_bass_get_param(nullptr, ORB_BASS_CUTOFF) != 0)
		return 1;
	std::printf("voice_test: ok, %d scripts, %ld blocks (%ld samples) bit-identical to Rust, peak %.3f\n",
		SEEDS, blocks, blocks * ORB_BASS_BLOCK, peak);
	return peak > 0.01 ? 0 : 1;
}
