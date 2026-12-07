// The PCF, ported from orb-engine's pcf.rs (see Pcf.hpp). Every expression keeps the Rust
// engine's order and precision: f64 arithmetic where the original keeps x87 registers, f32
// where it stores.
#include "Pcf.hpp"
#include "PcfTables.hpp"
#include <cmath>
#include <cstring>

namespace orbpcf {

namespace {

float bitsF(uint32_t b) {
	float f;
	std::memcpy(&f, &b, sizeof f);
	return f;
}

uint32_t fBits(float f) {
	uint32_t b;
	std::memcpy(&b, &f, sizeof b);
	return b;
}

// Rust's `as i64` from f64: saturating, NaN to 0
int64_t toI64(double x) {
	if (std::isnan(x))
		return 0;
	if (x >= 9223372036854775807.0)
		return INT64_MAX;
	if (x <= -9223372036854775808.0)
		return INT64_MIN;
	return (int64_t) x;
}

const int RESOLUTIONS = 0x70;
const int STEP_DATA = 0xE0;
const double ONE = 1.0;
const float ZERO = 0.f;
const float FREQ_SCALE = 512.f;
const uint32_t FREQ_SCALE2_BITS = 0x3C000000u;  // 1/128
const uint32_t TOP_BITS = 0x43FF8000u;          // 511
const uint32_t SLOW_KEEP_BITS = 0x3F7EB852u;    // 0.995
const uint32_t SLOW_TAKE_BITS = 0x3BA3D700u;
const float INSTANT_TAKE = 1.f;
const uint32_t METER_DECAY_BITS = 0x3F6B851Fu;  // 0.92
const float METER_SCALE = 127.f;

float st(double x) {
	return (float) x;
}

float fabsBits(float x) {
	return fBits(x) > 0x80000000u ? -x : x;
}

int clampWave(int w) {
	return w < 0 ? 0 : w > WAVES - 1 ? WAVES - 1 : w;
}

uint16_t dataU16(int o) {
	return (uint16_t) (DATA[o] | (DATA[o + 1] << 8));
}

// the step quotient for a resolution of 8, 16 or 32 (the only ones the 55 waves have)
bool stepQuotient(int32_t tick, uint16_t res, int32_t* q) {
	switch (res) {
		case 32: *q = tick / 24; return true;
		case 16: *q = tick / 48; return true;
		case 8: *q = tick / 96; return true;
		default: return false;
	}
}

double smoothCutoff(uint8_t freq, float y1, float y2) {
	float b2 = bitsF(SMOOTHER_BITS[0]), a = bitsF(SMOOTHER_BITS[1]), g = bitsF(SMOOTHER_BITS[2]);
	double f = ((double) freq * (double) FREQ_SCALE) * (double) bitsF(FREQ_SCALE2_BITS) * (double) g;
	return ((double) a * (double) y1 + f) - (double) b2 * (double) y2;
}

double triggerLevel(uint8_t v, uint8_t amount, float base) {
	double top = (double) bitsF(TOP_BITS);
	double raw = (double) (((int32_t) v * (int32_t) amount) >> 5);
	if (raw + (double) base > top)
		return top - (double) base;
	return raw;
}

int envIndex(double env) {
	double top = (double) bitsF(TOP_BITS);
	double v;
	if (env < (double) ZERO || std::isnan(env))
		v = (double) ZERO;
	else if (env > top)
		v = top;
	else
		v = env;
	return (int) toI64(v);
}

}  // namespace

void pattern(int wave, uint16_t* length, uint16_t* resolution) {
	int w = clampWave(wave);
	if (length)
		*length = dataU16(2 * w);
	if (resolution)
		*resolution = dataU16(RESOLUTIONS + 2 * w);
}

uint8_t velocity(int wave, int step) {
	int64_t i = (int64_t) STEP_DATA + (int64_t) clampWave(wave) * 32 + step;
	return i >= 0 && i < DATA_LEN ? DATA[i] : 0;
}

void Pcf::setParam(int ctrl, uint8_t value) {
	if (ctrl < 0 || ctrl > MODE)
		return;
	if (ctrl == WAVE)
		value = value > WAVES - 1 ? WAVES - 1 : value;
	else
		value = value > 127 ? 127 : value;
	live[ctrl] = value;
}

void Pcf::update() {
	if (counter == lastCounter)
		live[METER] = 0;
	lastCounter = counter;
}

void Pcf::process(float* bus, int meterIndex, int32_t tick) {
	if (live[ENABLED] == 0)
		return;
	if ((counter & 15) == 0) {
		// the meter update
		if ((int32_t) fBits(peak) > (int32_t) fBits(1.f))
			live[METER] = 0x7F;
		else
			live[METER] = (uint8_t) toI64((double) peak * (double) METER_SCALE);
		peak = st((double) peak * (double) bitsF(METER_DECAY_BITS));
	}
	counter = (uint16_t) (counter + 1);
	float v = fabsBits(bus[meterIndex]);
	if (v > peak)
		peak = v;

	// the control part: the step, the smoother, the trigger (the length is never 0 here)
	uint16_t len, res;
	pattern(live[WAVE], &len, &res);
	int32_t q;
	if (stepQuotient(tick, res, &q))
		quotient = q;
	double s = smoothCutoff(live[FREQUENCY], smooth[0], smooth[1]);
	smooth[1] = smooth[0];
	int32_t stp = quotient % (int32_t) len;
	smooth[0] = st(s);
	base = st(s);
	double e = (double) trigger;
	double keep = (double) attack, take = ONE - (double) attack;
	if (stp != step) {
		step = stp;
		int d = live[DECAY] >> 3;
		decay = bitsF(DECAY_BITS[d > 15 ? 15 : d]);
		uint8_t vel = velocity(live[WAVE], stp);
		if (vel != 0) {
			e = triggerLevel(vel, live[AMOUNT], base);
			if (vel & 1) {
				attack = bitsF(SLOW_KEEP_BITS);
				keep = (double) bitsF(SLOW_KEEP_BITS);
				take = (double) bitsF(SLOW_TAKE_BITS);
			}
			else {
				attack = 0.f;
				keep = (double) ZERO;
				take = (double) INSTANT_TAKE;
			}
		}
	}
	double envv = (double) env;

	int row = (live[RESONANCE] * 8) >> 7;
	if (row > 7)
		row = 7;
	bool lowpass = live[MODE] == 1;
	const uint32_t(*tab)[3] = lowpass ? LOWPASS_BITS[row] : BANDPASS_BITS[row];
	float* state = lowpass ? lp : bp;
	double y1 = (double) state[0], y2 = (double) state[1];
	double dec = (double) decay, b = (double) base;
	for (int g = 0; g < BLOCK / 4; g++) {
		e *= dec;
		envv = envv * keep + (e + b) * take;
		const uint32_t* c = tab[envIndex(envv)];
		double c0 = (double) bitsF(c[0]), c1 = (double) bitsF(c[1]), c2 = (double) bitsF(c[2]);
		for (int i = 4 * g; i < 4 * g + 4; i++) {
			double prev = y1;
			double y = ((double) bus[i] * c2 + c0 * y1) - c1 * y2;
			y2 = y1;
			y1 = y;
			bus[i] = st(lowpass ? y : y - prev);
		}
	}
	if (lowpass) {
		lp[0] = st(y1);
		lp[1] = st(y2);
		bp[0] = bp[1] = 0.f;
	}
	else {
		bp[0] = st(y1);
		bp[1] = st(y2);
		lp[0] = lp[1] = 0.f;
	}
	trigger = st(e);
	env = st(envv);
}

void Chain::process(float* bus, int32_t tick) {
	if ((counter & 15) == 0)
		pcf.update();
	counter++;
	meterIndex = (meterIndex + 23) & (BLOCK - 1);
	pcf.process(bus, meterIndex, tick);
}

}  // namespace orbpcf
