// ORB Mix's mixer (src/Mixer.hpp) against orb-engine's own (orb-bass-core's mix module, over
// Frame::block with the engine's distortion and compressor): noise into the four channels and
// the returns, the controls changed every few blocks (levels, pans, sends, mutes, distortion
// switches, the compressor's place, the inserts' controls, master, the Vintage send), the
// master and the send bus compared bit for bit.
#include "../src/Mixer.hpp"

#include <cstdio>
#include <cstring>
#include <random>

extern "C" {
struct OrbMixRef;
OrbMixRef* orb_mix_ref_new();
void orb_mix_ref_free(OrbMixRef* m);
void orb_mix_ref_set(OrbMixRef* m, const uint8_t* levels, const uint8_t* pans, const uint8_t* sends,
	const uint8_t* enabled, const uint8_t* dists, uint8_t master, uint8_t compId, bool vintage);
void orb_mix_ref_insert(OrbMixRef* m, uint8_t effect, uint8_t ctrl, uint8_t value);
void orb_mix_ref_block(OrbMixRef* m, const float* input, const float* retL, const float* retR, float* l,
	float* r, float* send);
}

int main() {
	const int BLOCK = orbmix::BLOCK;
	const int BLOCKS = 40000;
	std::mt19937 rng(338);
	std::uniform_real_distribution<float> noise(-1.2f, 1.2f);
	std::uniform_int_distribution<int> byte(0, 127);

	OrbMixRef* ref = orb_mix_ref_new();
	orbmix::Mixer mix;

	int failures = 0;
	for (int b = 0; b < BLOCKS; b++) {
		if (b % 7 == 0) {
			uint8_t lv[4], pn[4], sn[4], en[4], ds[4];
			for (int c = 0; c < 4; c++) {
				lv[c] = (uint8_t) byte(rng);
				pn[c] = (uint8_t) (rng() % 4 == 0 ? (rng() % 2 ? 0 : 127) : byte(rng));
				sn[c] = (uint8_t) byte(rng);
				en[c] = rng() % 6 != 0;
				ds[c] = rng() % 3 == 0;
				mix.ch[c].level = lv[c];
				mix.ch[c].pan = pn[c];
				mix.ch[c].send = sn[c];
				mix.ch[c].enabled = en[c] != 0;
				mix.ch[c].dist = ds[c] != 0;
			}
			uint8_t master = (uint8_t) byte(rng);
			uint8_t compId = (uint8_t) (rng() % 6);
			bool vintage = (b / 700) % 2 == 1;
			mix.master = master;
			mix.compId = compId;
			mix.vintage = vintage;
			orb_mix_ref_set(ref, lv, pn, sn, en, ds, master, compId, vintage);
		}
		if (b % 23 == 0) {
			// the inserts' controls: on, amount, shape / threshold
			for (uint8_t e = 0; e < 2; e++) {
				for (uint8_t k = 0; k < 3; k++) {
					uint8_t v = k == 0 ? (uint8_t) (rng() % 5 != 0) : (uint8_t) byte(rng);
					if (e == 0)
						mix.dist.setParam(k, v);
					else
						mix.comp.setParam(k, v);
					orb_mix_ref_insert(ref, e, k, v);
				}
			}
		}
		float in[4][BLOCK], retL[BLOCK], retR[BLOCK];
		for (int c = 0; c < 4; c++)
			for (int i = 0; i < BLOCK; i++)
				in[c][i] = (b / 300) % 5 == 4 && c > 0 ? 0.f : noise(rng);
		for (int i = 0; i < BLOCK; i++) {
			retL[i] = 0.3f * noise(rng);
			retR[i] = 0.3f * noise(rng);
		}
		float rl[BLOCK], rr[BLOCK], rs[BLOCK];
		orb_mix_ref_block(ref, &in[0][0], retL, retR, rl, rr, rs);
		float l[BLOCK], r[BLOCK], s[BLOCK];
		mix.block(in, retL, retR, l, r, s);
		for (int i = 0; i < BLOCK; i++) {
			if (orbmix::bitsOf(l[i]) != orbmix::bitsOf(rl[i]) || orbmix::bitsOf(r[i]) != orbmix::bitsOf(rr[i]) ||
				orbmix::bitsOf(s[i]) != orbmix::bitsOf(rs[i])) {
				if (failures < 10)
					std::printf("block %d sample %d: L %.9g/%.9g R %.9g/%.9g send %.9g/%.9g\n", b, i, l[i], rl[i],
						r[i], rr[i], s[i], rs[i]);
				failures++;
			}
		}
	}
	orb_mix_ref_free(ref);

	// the pan law's ends and centre
	float pl, pr;
	orbmix::panGains(100, 64, &pl, &pr);
	bool panOk = pl == pr && pl == orbmix::levelT(100);
	orbmix::panGains(100, 0, &pl, &pr);
	panOk = panOk && pl == orbmix::levelT(100) && pr == 0.f;
	orbmix::panGains(100, 127, &pl, &pr);
	panOk = panOk && pr == orbmix::levelT(100) && pl == 0.f;
	if (!panOk) {
		std::printf("pan law: wrong ends or centre\n");
		failures++;
	}

	if (failures) {
		std::printf("mix_test: %d mismatches\n", failures);
		return 1;
	}
	std::printf("mix_test: ok, %d blocks bit-exact with orb-engine's mixer, distortion and compressor\n", BLOCKS);
	return 0;
}
