// The C++ effects (src/Effects.cpp through src/orb_fx.cpp) against the Rust engine
// (orb-bass-core's fx module): random scripts of parameter changes (every byte, the clamps and
// the ignored controllers included), on/off switches, send levels, tempos, compressor
// positions, resets and blocks of random input (silence, noise, sines, impulses, loud and tiny
// signals), every output sample and every parameter and meter byte compared bit for bit.
// Build and run: sh test/run.sh
//
// This file and orb_fx.cpp are compiled with orb_fx_* renamed to cpp_orb_fx_*; the Rust
// functions keep their names and are reached through rust_fx_ref.cpp.
#include <cmath>
#include <cstdio>
#include <cstring>

#include "../src/orb_fx.h"
#include "rust_fx_ref.hpp"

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
	double unit() {
		return (double) (next() >> 11) * (1.0 / 9007199254740992.0);
	}
};

// The input of one block, in one of several kinds, continuing `phase` for the sines.
struct Source {
	int kind = 0;
	double amp = 0.5, freq = 0.01, phase = 0.0;

	void pick(Rng& rng) {
		kind = rng.below(6);
		// from tiny to far past full scale
		amp = std::pow(10.0, rng.unit() * 4.0 - 3.0);
		freq = rng.unit() * 0.3;
	}

	void fill(Rng& rng, float* b) {
		for (int i = 0; i < ORB_FX_BLOCK; i++) {
			double x = 0.0;
			switch (kind) {
				case 0: x = 0.0; break;
				case 1: x = (rng.unit() * 2.0 - 1.0) * amp; break;
				case 2:
				case 3: x = std::sin(phase) * amp; phase += freq; break;
				case 4: x = rng.below(40) == 0 ? (rng.below(2) ? amp : -amp) : 0.0; break;
				default: x = (rng.below(2) ? 1.0 : -1.0) * amp * (rng.below(8) == 0 ? 1e-30 : 1.0); break;
			}
			b[i] = (float) x;
		}
		if (rng.below(50) == 0)
			b[rng.below(ORB_FX_BLOCK)] = -0.0f;
	}
};

int compare(const float* a, const float* b, const char* side, int seed, int block) {
	for (int i = 0; i < ORB_FX_BLOCK; i++) {
		uint32_t x, y;
		std::memcpy(&x, &a[i], 4);
		std::memcpy(&y, &b[i], 4);
		if (x != y) {
			std::printf("seed %d, block %d, %s sample %d: C++ %.9g (0x%08X) != Rust %.9g (0x%08X)\n", seed,
				block, side, i, a[i], x, b[i], y);
			return 1;
		}
	}
	return 0;
}

// A parameter value: mostly in the panel's range, sometimes any byte.
uint8_t value(Rng& rng, int effect, int ctrl) {
	if (rng.below(8) == 0)
		return (uint8_t) rng.below(256);
	if (ctrl == 0)
		return (uint8_t) (rng.below(4) != 0);
	if (effect == ORB_FX_DELAY && ctrl == ORB_FX_DELAY_STEPS)
		return (uint8_t) (1 + rng.below(32));
	if (effect == ORB_FX_DELAY && ctrl == ORB_FX_DELAY_MODE)
		return (uint8_t) rng.below(2);
	return (uint8_t) rng.below(128);
}

uint32_t tempo(Rng& rng) {
	switch (rng.below(10)) {
		case 0: return (uint32_t) rng.next();      // anything, overflow and division by 0
		case 1: return (uint32_t) rng.below(40);  // below 34 milli-BPM: q = 0
		default: return 40000u + (uint32_t) rng.below(260000);
	}
}

// One random script of `events` events; returns the number of blocks compared, or -1.
long runScript(int seed, int events, double* peak) {
	Rng rng = {(uint64_t) seed * 104729u + 7u};
	OrbFx* c = orb_fx_new();
	void* r = rsfx_new();
	Source src;
	src.pick(rng);
	float in[ORB_FX_BLOCK], cl[ORB_FX_BLOCK], cr[ORB_FX_BLOCK], rl[ORB_FX_BLOCK], rr[ORB_FX_BLOCK];
	long blocks = 0;
	int fail = 0;
	for (int e = 0; e < events && !fail; e++) {
		int kind = rng.below(100);
		if (kind < 20) {
			int effect = rng.below(4) == 0 ? rng.below(5) : rng.below(3);
			int ctrl = rng.below(7);
			uint8_t v = value(rng, effect, ctrl);
			orb_fx_set_param(c, (uint8_t) effect, (uint8_t) ctrl, v);
			rsfx_set_param(r, (uint8_t) effect, (uint8_t) ctrl, v);
		}
		else if (kind < 25) {
			uint8_t s = (uint8_t) rng.below(rng.below(4) == 0 ? 256 : 128);
			orb_fx_set_send(c, s);
			rsfx_set_send(r, s);
		}
		else if (kind < 28) {
			uint32_t t = tempo(rng);
			orb_fx_set_tempo(c, t);
			rsfx_set_tempo(r, t);
		}
		else if (kind < 30) {
			bool m = rng.below(2) == 1;
			orb_fx_set_comp_on_master(c, m);
			rsfx_set_comp_on_master(r, m);
		}
		else if (kind < 31) {
			orb_fx_reset(c);
			rsfx_reset(r);
		}
		else if (kind < 36) {
			src.pick(rng);
		}
		else {
			int n = 1 + rng.below(rng.below(10) == 0 ? 200 : 8);
			for (int k = 0; k < n && !fail; k++, blocks++) {
				src.fill(rng, in);
				// the C API allows the input to be an output
				if (rng.below(10) == 0) {
					std::memcpy(cl, in, sizeof in);
					orb_fx_process(c, cl, cl, cr);
				}
				else {
					orb_fx_process(c, in, cl, cr);
				}
				rsfx_process(r, in, rl, rr);
				fail = compare(cl, rl, "left", seed, (int) blocks) || compare(cr, rr, "right", seed, (int) blocks);
				for (int ef = 0; ef < 3 && !fail; ef++) {
					for (int i = 0; i < 8; i++) {
						if (orb_fx_get_param(c, (uint8_t) ef, (uint8_t) i) != rsfx_get_param(r, (uint8_t) ef, (uint8_t) i)) {
							std::printf("seed %d, block %ld: effect %d byte %d differs\n", seed, blocks, ef, i);
							fail = 1;
							break;
						}
					}
				}
				for (int i = 0; i < ORB_FX_BLOCK; i++) {
					double a = std::fabs((double) cl[i]);
					if (a > *peak && std::isfinite(a))
						*peak = a;
				}
			}
		}
	}
	orb_fx_free(c);
	rsfx_free(r);
	return fail ? -1 : blocks;
}

}  // namespace

int main() {
	const int SEEDS = 1500;
	long blocks = 0;
	double peak = 0.0;
	for (int seed = 0; seed < SEEDS; seed++) {
		long n = runScript(seed, 300, &peak);
		if (n < 0)
			return 1;
		blocks += n;
	}
	// nulls are ignored
	float b[ORB_FX_BLOCK] = {};
	orb_fx_free(nullptr);
	orb_fx_process(nullptr, b, b, b);
	if (orb_fx_get_param(nullptr, ORB_FX_DIST, 0) != 0)
		return 1;
	std::printf("fx_test: ok, %d scripts, %ld blocks (%ld samples) bit-identical to Rust, peak %.3g\n",
		SEEDS, blocks, blocks * ORB_FX_BLOCK, peak);
	return peak > 0.01 ? 0 : 1;
}
