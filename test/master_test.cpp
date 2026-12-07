// The C++ Master Rack units (src/Master.cpp, through src/orb_master.cpp renamed to cpp_orb_*)
// against the Rust engine (orb-bass-core): random scripts of parameter changes (also past their
// ranges), on/off and play/stop switches, block lengths and stereo inputs (noise, sines,
// silence, loud and denormal-sized), every output sample, the record's turn and the crusher's
// peak compared bit for bit.
#include "../src/orb_master.h"
#include "rust_master_ref.hpp"
#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>

static uint64_t rng = 0xD1B54A32D192ED03ull;
static uint32_t rnd() {
	rng ^= rng << 13;
	rng ^= rng >> 7;
	rng ^= rng << 17;
	return (uint32_t) (rng >> 16);
}
static float rndf() {
	return (rnd() & 0xFFFFFF) / (float) 0x800000 - 1.f;
}
static float range(float lo, float hi) {
	return lo + (hi - lo) * (rnd() & 0xFFFF) / 65535.f;
}
static uint32_t bits(float f) {
	uint32_t b;
	std::memcpy(&b, &f, 4);
	return b;
}

struct Input {
	int kind;
	float amp;
	double ph[2] = {0, 0}, dph[2];
	Input() {
		kind = rnd() % 5;
		amp = kind == 3 ? 4.f : kind == 4 ? 1e-30f : 1.f;
		dph[0] = 0.001 + (rnd() % 1000) * 0.0005;
		dph[1] = 0.001 + (rnd() % 1000) * 0.0005;
	}
	void fill(float* l, float* r, int n, int b) {
		for (int i = 0; i < n; i++) {
			switch (kind) {
				case 0: l[i] = rndf(); r[i] = rndf(); break;
				case 1:
					l[i] = (float) std::sin(ph[0]) * 0.8f;
					r[i] = (float) std::sin(ph[1]) * 0.6f;
					ph[0] += dph[0];
					ph[1] += dph[1];
					break;
				case 2: l[i] = (b / 20) % 2 ? rndf() * 0.5f : 0.f; r[i] = l[i] * 0.5f; break;
				default: l[i] = rndf() * amp; r[i] = rndf() * amp; break;
			}
		}
	}
};

static bool same(const char* what, int s, int b, const std::vector<float>& a, const std::vector<float>& c, int n) {
	for (int i = 0; i < n; i++) {
		if (bits(a[i]) != bits(c[i])) {
			printf("master_test: FAIL %s script %d block %d sample %d: C++ %.9g (0x%08X), Rust %.9g (0x%08X)\n", what,
				s, b, i, a[i], bits(a[i]), c[i], bits(c[i]));
			return false;
		}
	}
	return true;
}

static float vinylValue(int p) {
	switch (p) {
		case ORB_VINYL_ENABLED: return rnd() % 5 == 0 ? 0.f : 1.f;
		case ORB_VINYL_CARTRIDGE: return range(-1.f, 4.5f);
		case ORB_VINYL_RPM45: return (float) (rnd() % 2);
		case ORB_VINYL_PLAYING: return rnd() % 4 == 0 ? 0.f : 1.f;
		default: return range(-0.2f, 1.2f);
	}
}

static float bcshValue(int p) {
	switch (p) {
		case ORB_BCSH_ENABLED: return rnd() % 5 == 0 ? 0.f : 1.f;
		case ORB_BCSH_MODE: return range(-1.f, 3.5f);
		case ORB_BCSH_BITS: return range(-1.f, 18.f);
		case ORB_BCSH_LEVEL: return range(-30.f, 10.f);
		default: return range(-0.2f, 1.2f);
	}
}

int main() {
	const int SCRIPTS = 400;
	long long frames[2] = {0, 0};
	for (int unit = 0; unit < 2; unit++) {
		for (int s = 0; s < SCRIPTS; s++) {
			OrbVinyl* cv = unit == 0 ? cpp_orb_vinyl_new() : nullptr;
			OrbBcsh* cb = unit == 1 ? cpp_orb_bcsh_new() : nullptr;
			void* r = unit == 0 ? rsvinyl_new() : rsbcsh_new();
			Input in;
			int nb = 50 + rnd() % 500;
			// most scripts start on
			if (rnd() % 4) {
				if (unit == 0) {
					cpp_orb_vinyl_set_param(cv, ORB_VINYL_ENABLED, 1.f);
					rsvinyl_set_param(r, ORB_VINYL_ENABLED, 1.f);
				} else {
					cpp_orb_bcsh_set_param(cb, ORB_BCSH_ENABLED, 1.f);
					rsbcsh_set_param(r, ORB_BCSH_ENABLED, 1.f);
				}
			}
			int len = 1 + rnd() % 300;
			for (int b = 0; b < nb; b++) {
				while (rnd() % 6 == 0) {
					int p = rnd() % (unit == 0 ? ORB_VINYL_PARAMS + 1 : ORB_BCSH_PARAMS + 1);
					float v = unit == 0 ? vinylValue(p) : bcshValue(p);
					if (unit == 0) {
						cpp_orb_vinyl_set_param(cv, p, v);
						rsvinyl_set_param(r, p, v);
					} else {
						cpp_orb_bcsh_set_param(cb, p, v);
						rsbcsh_set_param(r, p, v);
					}
				}
				if (rnd() % 30 == 0)
					len = 1 + rnd() % 300;
				std::vector<float> l(len), rr(len);
				in.fill(l.data(), rr.data(), len, b);
				std::vector<float> l2 = l, r2 = rr;
				if (unit == 0) {
					cpp_orb_vinyl_process(cv, l.data(), rr.data(), len);
					rsvinyl_process(r, l2.data(), r2.data(), len);
				} else {
					cpp_orb_bcsh_process(cb, l.data(), rr.data(), len);
					rsbcsh_process(r, l2.data(), r2.data(), len);
				}
				const char* what = unit == 0 ? "vinyl" : "bcsh";
				if (!same(what, s, b, l, l2, len) || !same(what, s, b, rr, r2, len))
					return 1;
				float m1 = unit == 0 ? cpp_orb_vinyl_turn(cv) : cpp_orb_bcsh_peak(cb);
				float m2 = unit == 0 ? rsvinyl_turn(r) : rsbcsh_peak(r);
				if (bits(m1) != bits(m2)) {
					printf("master_test: FAIL %s script %d block %d: meter C++ %.9g, Rust %.9g\n", what, s, b, m1, m2);
					return 1;
				}
				frames[unit] += len;
			}
			if (unit == 0) {
				cpp_orb_vinyl_free(cv);
				rsvinyl_free(r);
			} else {
				cpp_orb_bcsh_free(cb);
				rsbcsh_free(r);
			}
		}
	}
	printf("master_test: ok, %d scripts each, vinyl %lld frames, bcsh %lld frames bit-identical to Rust\n", SCRIPTS,
		frames[0], frames[1]);
	return 0;
}
