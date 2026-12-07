// The C API of src/orb_pcf.h over the C++ PCF (src/Pcf.cpp).
#include "orb_pcf.h"
#include "Pcf.hpp"
#include <cstring>

struct OrbPcf {
	orbpcf::Chain chain;
};

OrbPcf* orb_pcf_new(void) {
	return new OrbPcf;
}

void orb_pcf_free(OrbPcf* p) {
	delete p;
}

void orb_pcf_set_param(OrbPcf* p, uint8_t ctrl, uint8_t value) {
	if (p)
		p->chain.pcf.setParam(ctrl, value);
}

uint8_t orb_pcf_get_param(const OrbPcf* p, uint8_t index) {
	return p && index < orbpcf::PARAMS ? p->chain.pcf.live[index] : 0;
}

float orb_pcf_envelope(const OrbPcf* p) {
	return p ? p->chain.pcf.env : 0.f;
}

void orb_pcf_process(OrbPcf* p, float* buf, int32_t tick) {
	if (p && buf)
		p->chain.process(buf, tick);
}

void orb_pcf_pattern(uint8_t wave, uint16_t* length, uint16_t* resolution) {
	orbpcf::pattern(wave, length, resolution);
}
