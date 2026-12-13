// The C API of orb_fx.h over the C++ effects (Effects.cpp), with the same checks as the Rust
// implementation in orb-bass-core/src/fx.rs: set-param as each effect takes it, the send
// clamped to 127, null chains and buffers ignored.

#include "orb_fx.h"

#include <cstring>
#include <new>

#include "Effects.hpp"

struct OrbFx {
	orbfx::Chain chain;
};

OrbFx* orb_fx_new(void) {
	return new (std::nothrow) OrbFx();
}

void orb_fx_free(OrbFx* f) {
	delete f;
}

void orb_fx_set_param(OrbFx* f, uint8_t effect, uint8_t ctrl, uint8_t value) {
	if (!f)
		return;
	switch (effect) {
		case ORB_FX_DIST: f->chain.dist.setParam(ctrl, value); break;
		case ORB_FX_DELAY: f->chain.delay.setParam(ctrl, value); break;
		case ORB_FX_COMP: f->chain.comp.setParam(ctrl, value); break;
		default: break;
	}
}

uint8_t orb_fx_get_param(const OrbFx* f, uint8_t effect, uint8_t index) {
	if (!f)
		return 0;
	switch (effect) {
		case ORB_FX_DIST: return index < sizeof f->chain.dist.live ? f->chain.dist.live[index] : 0;
		case ORB_FX_DELAY: return index < sizeof f->chain.delay.live ? f->chain.delay.live[index] : 0;
		case ORB_FX_COMP: return index < sizeof f->chain.comp.live ? f->chain.comp.live[index] : 0;
		default: return 0;
	}
}

void orb_fx_set_send(OrbFx* f, uint8_t send) {
	if (f)
		f->chain.sendLevel = send > ORB_FX_SEND_MAX ? ORB_FX_SEND_MAX : send;
}

void orb_fx_set_tempo(OrbFx* f, uint32_t milli_bpm) {
	if (f)
		f->chain.tempo = milli_bpm;
}

void orb_fx_set_comp_on_master(OrbFx* f, bool master) {
	if (f)
		f->chain.compMaster = master;
}

void orb_fx_reset(OrbFx* f) {
	if (f)
		f->chain.reset();
}

void orb_fx_process(OrbFx* f, const float* in, float* out_l, float* out_r) {
	orb_fx_process_send(f, in, nullptr, out_l, out_r);
}

void orb_fx_process_send(OrbFx* f, const float* in, const float* send_in, float* out_l, float* out_r) {
	if (!f || !in || !out_l || !out_r)
		return;
	float bus[ORB_FX_BLOCK], extra[ORB_FX_BLOCK];
	std::memcpy(bus, in, sizeof bus);
	if (send_in)
		std::memcpy(extra, send_in, sizeof extra);
	float l[ORB_FX_BLOCK], r[ORB_FX_BLOCK];
	f->chain.process(bus, l, r, send_in ? extra : nullptr);
	std::memcpy(out_l, l, sizeof l);
	std::memcpy(out_r, r, sizeof r);
}
