// The C++ PCF (src/Pcf.cpp, through src/orb_pcf.cpp renamed to cpp_orb_pcf_*) against the Rust
// engine (orb-bass-core): random scripts of parameter changes, song positions (forward, jumps,
// resets) and inputs (noise, sines, silence, loud and denormal-sized), every output sample
// and the meter compared bit for bit.
#include "../src/orb_pcf.h"
#include "rust_pcf_ref.hpp"
#include <cmath>
#include <cstdio>
#include <cstring>

static uint64_t rng = 0x9E3779B97F4A7C15ull;
static uint32_t rnd() {
	rng ^= rng << 13;
	rng ^= rng >> 7;
	rng ^= rng << 17;
	return (uint32_t) (rng >> 16);
}
static float rndf() {
	return (rnd() & 0xFFFFFF) / (float) 0x800000 - 1.f;
}
static uint32_t bits(float f) {
	uint32_t b;
	std::memcpy(&b, &f, 4);
	return b;
}

int main() {
	const int SCRIPTS = 1500;
	long long samples = 0, blocks = 0;
	float peak = 0.f;
	for (int s = 0; s < SCRIPTS; s++) {
		OrbPcf* c = cpp_orb_pcf_new();
		void* r = rspcf_new();
		int32_t tick = (int32_t) (rnd() % 5000);
		int tpb = 1 + rnd() % 40;  // ticks per block
		int kind = rnd() % 5;
		float amp = kind == 3 ? 8.f : kind == 4 ? 1e-30f : 1.f;
		double ph = 0, dph = 0.001 + (rnd() % 1000) * 0.0005;
		int n = 50 + rnd() % 400;
		for (int b = 0; b < n; b++) {
			if (rnd() % 8 == 0) {
				int ctrl = rnd() % 8;  // 7 (the meter) and above are ignored
				uint8_t v = (uint8_t) (rnd() % 256);
				if (ctrl == 0)
					v = rnd() % 6 == 0 ? 0 : 1;
				if (ctrl == 6)
					v = rnd() % 3;
				cpp_orb_pcf_set_param(c, ctrl, v);
				rspcf_set_param(r, ctrl, v);
			}
			if (rnd() % 60 == 0)
				tick = 0;
			else if (rnd() % 80 == 0)
				tick = (int32_t) (rnd() % 20000);
			else if (rnd() % 50 == 0)
				tpb = 1 + rnd() % 40;
			float in[ORB_PCF_BLOCK], a[ORB_PCF_BLOCK], bb[ORB_PCF_BLOCK];
			for (int i = 0; i < ORB_PCF_BLOCK; i++) {
				switch (kind) {
					case 0: in[i] = rndf(); break;
					case 1: in[i] = (float) std::sin(ph) * 0.8f; ph += dph; break;
					case 2: in[i] = (b / 20) % 2 ? rndf() * 0.5f : 0.f; break;
					default: in[i] = rndf() * amp; break;
				}
			}
			std::memcpy(a, in, sizeof in);
			std::memcpy(bb, in, sizeof in);
			cpp_orb_pcf_process(c, a, tick);
			rspcf_process(r, bb, tick);
			for (int i = 0; i < ORB_PCF_BLOCK; i++) {
				if (bits(a[i]) != bits(bb[i])) {
					printf("pcf_test: FAIL script %d block %d sample %d: C++ %.9g (0x%08X), Rust %.9g (0x%08X)\n",
						s, b, i, a[i], bits(a[i]), bb[i], bits(bb[i]));
					return 1;
				}
				if (std::fabs(a[i]) > peak)
					peak = std::fabs(a[i]);
			}
			for (int p = 0; p < 8; p++) {
				if (cpp_orb_pcf_get_param(c, p) != rspcf_get_param(r, p)) {
					printf("pcf_test: FAIL script %d block %d param %d: C++ %d, Rust %d\n", s, b, p,
						cpp_orb_pcf_get_param(c, p), rspcf_get_param(r, p));
					return 1;
				}
			}
			if (bits(cpp_orb_pcf_envelope(c)) != bits(rspcf_envelope(r))) {
				printf("pcf_test: FAIL script %d block %d: envelope\n", s, b);
				return 1;
			}
			tick += tpb;
			samples += ORB_PCF_BLOCK;
			blocks++;
		}
		cpp_orb_pcf_free(c);
		rspcf_free(r);
	}
	printf("pcf_test: ok, %d scripts, %lld blocks (%lld samples) bit-identical to Rust, peak %.5g\n", SCRIPTS,
		blocks, samples, peak);
	return 0;
}
