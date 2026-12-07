// The 303 voice of orb-engine in C++: a line-by-line port of crates/orb-engine/src/tb303.rs
// (note_on, note_off, reset, process_20, process_vintage). Each step keeps the Rust code's
// operand order and its f32 stores; see the header for the compile flags this file needs.

#include "Tb303.hpp"

#include "Tb303Tables.hpp"

namespace orb303 {

namespace {

double dbits(uint64_t u) {
	double d;
	std::memcpy(&d, &u, sizeof d);
	return d;
}

float st(double x) {
	return (float) x;
}

// The parameter block of the ctor: enabled, pattern 0, tune 64, cutoff 20, resonance 90,
// envmod 20, decay 100, accent 64, saw.
const uint8_t DEFAULT_PARAMS[12] = {1, 0, 0x40, 0x14, 0x5A, 0x14, 0x64, 0x40, 0, 0, 0, 0};

// The tune table, indexed by tune >> 2, in semitones.
const int16_t TUNE_TABLE[32] = {
	-12, -12, -11, -10, -9, -8, -7, -6, -5, -4, -3, -2, -1, 0, 0, 0,
	0, 0, 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 12,
};

// Note-on.
const double ACC_RESO_SCALE = dbits(0x3F14A4299AE3DC33ULL);
const double ACC_RESO_BASE = dbits(0x3FEFAE147AE147AEULL);
const double ACC_RESO_MUL = dbits(0x3FEFF7CED916872BULL);
const double ACC_AMOUNT_SCALE = dbits(0x3F983060C183060CULL);
const double DECAY_ONE = 1.0;
const double DECAY_SPAN = dbits(0x3F33A92A30553261ULL);
const double DECAY_BASE = dbits(0x3FEFFFEB074A771DULL);
const float DECAY_SCALE = bitsToFloat(0x3C010204u);
const float ACC_DECAY = bitsToFloat(0x3F7FEBAFu);

// The amp's input and feedback.
const float AMP_ON_20_IN = 1.f, AMP_ON_20_FB = 0.f;
const float AMP_VINTAGE_IN = bitsToFloat(0x3DCCCCCDu), AMP_VINTAGE_FB = bitsToFloat(0x3F666666u);
const float AMP_OFF_20_IN = bitsToFloat(0x3D810625u), AMP_OFF_20_FB = bitsToFloat(0x3F6FDF3Bu);

// The audio.
const double ONE = 1.0;
const double CUT_SCALE = dbits(0x3F62B4C5B45E7F8EULL);
const double CUT_BASE = dbits(0x3FDD70A3D70A3D71ULL);
const double EM_SCALE = dbits(0x3F6882F167EE957DULL);
const double EM_BASE = dbits(0x3FB47AE147AE147BULL);
const double KA_SLOPE = dbits(0x3FB1111111111111ULL);
const double KA_BASE = dbits(0x3FBA06D3A06D3A07ULL);
const double ENV_BIAS = dbits(0x3FD999999999999AULL);
const float OFFSET = bitsToFloat(0x358637BDu);
const float RESO_VINTAGE = bitsToFloat(0x3C010204u);
const double RESO_20 = dbits(0x3F80204081020408ULL);
const float RESO_ROW = bitsToFloat(0x3C00FEB7u);
const float ROWS = 7.f;
const float C_MAX = 1.f;
const float C_MIN = 0.f;
const float C_SCALE = 1023.f;
const double RAMP = dbits(0x3FA0000000000000ULL);
const float PHASE_MAX = 1.f;
const float PHASE_WRAP = 2.f;
const float DC = bitsToFloat(0x3F7C60E3u);
const float SQ_THRESH = bitsToFloat(0x3D3B8000u);
const float SQ_HI = bitsToFloat(0x3F0CA000u);
const float SQ_LO = bitsToFloat(0xBF0CA000u);

// x^(2^n) by repeated squaring, from the stored f32 and stored back as f32.
float squareN(float x, int n) {
	double v = (double) x;
	for (int i = 0; i < n; i++)
		v = v * v;
	return st(v);
}

// The cutoff clamp of both engines: > 1 gives 1, then < 0 gives 0.
double clampC(double c) {
	if (c > (double) C_MAX)
		c = (double) C_MAX;
	if (c < (double) C_MIN)
		c = (double) C_MIN;
	return c;
}

float pitchTable(uint32_t i) {
	return bitsToFloat(PITCH_BITS[i]);
}

float filterTable(int row, int idx, int k) {
	return bitsToFloat(FILTER_BITS[row][idx][k]);
}

struct Coefs {
	double c0, c1, g, c3;
};

// The per-sample state the loops keep in registers.
struct VoiceState {
	double ph, s, y1, y2, o;

	float sample(double inc, bool square, const Coefs& k) {
		double p = ph + inc;
		if (p > (double) PHASE_MAX)
			p -= (double) PHASE_WRAP;
		ph = p;
		double x;
		if (!square)
			x = p;
		else if (p <= (double) SQ_THRESH)
			x = (double) SQ_LO;
		else
			x = (double) SQ_HI;
		s = s * k.c3 + x;
		double y = (s * k.g + y1 * k.c0) - y2 * k.c1;
		o = (y - y1) + o * (double) DC;
		y2 = y1;
		y1 = y;
		return st(o);
	}
};

// The coefficients at cutoff c (an f32), between resonance rows l and l + 1.
void interpolate(float c, double rf, float out[4]) {
	int idx = (int) (int64_t) ((double) c * (double) C_SCALE);
	double r7 = rf * (double) ROWS;
	int l = (int) (uint16_t) (int64_t) r7;
	double frac = r7 - (double) l;
	for (int k = 0; k < 4; k++) {
		double lo = (double) filterTable(l, idx, k);
		double hi = (double) filterTable(l + 1, idx, k);
		double d = hi - lo;
		out[k] = st(lo + d * frac);
	}
}

}  // namespace

Voice::Voice() {
	std::memcpy(live, DEFAULT_PARAMS, sizeof live);
	retrig = false;
	slide = false;
	phase = env = envDecay = 0.f;
	pitchTarget = pitch = 0;
	accAmount = accEnv = 0.f;
	cs1 = cs2 = 0.5f;
	ampIn = ampFb = gate = amp = 0.f;
	y1 = y2 = s = o = 0.f;
	accCoef = 0.f;
	for (int k = 0; k < 4; k++)
		coefs[k] = 0.f;
	vintage = false;
}

void Voice::noteOff() {
	if (slide)
		return;
	gate = 0.f;
	if (vintage) {
		ampIn = AMP_VINTAGE_IN;
		ampFb = AMP_VINTAGE_FB;
	}
	else {
		ampIn = AMP_OFF_20_IN;
		ampFb = AMP_OFF_20_FB;
	}
}

void Voice::noteOn(uint8_t note, uint8_t stepSlide, uint8_t accent, uint8_t up, uint8_t down, uint8_t rest) {
	int n = vintage ? 2 : 6;
	float c = st(((double) live[RESONANCE] * ACC_RESO_SCALE + ACC_RESO_BASE) * ACC_RESO_MUL);
	accCoef = squareN(c, n);
	if (accent == 0) {
		accAmount = 0.f;
		double d = DECAY_ONE - (double) live[DECAY] * (double) DECAY_SCALE;
		envDecay = st(DECAY_BASE - d * d * DECAY_SPAN);
	}
	else {
		envDecay = ACC_DECAY;
		accAmount = st((double) live[ACCENT] * ACC_AMOUNT_SCALE);
	}
	envDecay = squareN(envDecay, n);
	if (rest == 0) {
		gate = 1.f;
		if (vintage) {
			ampIn = AMP_VINTAGE_IN;
			ampFb = AMP_VINTAGE_FB;
		}
		else {
			ampIn = AMP_ON_20_IN;
			ampFb = AMP_ON_20_FB;
		}
		if (!slide) {
			env = 1.f;
			retrig = true;
		}
	}
	// ((tune + (int16)(note + 12*up - 12*down)) * 64 + 3072) * 16
	int semis = (int) (int16_t) ((int) note + 12 * (int) up - 12 * (int) down);
	int tune = TUNE_TABLE[live[TUNE] >> 2];
	pitchTarget = (uint32_t) ((tune * 64 + semis * 64 + 0xC00) * 16);
	if (!slide)
		pitch = pitchTarget;
	slide = stepSlide != 0;
}

void Voice::reset() {
	slide = false;
	pitchTarget = 0;
	pitch = 0;
	accCoef = 0.f;
	o = s = y2 = y1 = 0.f;
	amp = gate = ampFb = ampIn = 0.f;
	accEnv = accAmount = 0.f;
	envDecay = env = 0.f;
	phase = 0.f;
	cs2 = cs1 = 0.5f;
	// silence: the slide flag cleared, then note-off
	slide = false;
	noteOff();
}

double Voice::glide() {
	pitch = (pitch * 11u + pitchTarget) / 12u;
	return (double) pitchTable(pitch >> 4);
}

double Voice::smoothCutoff() {
	double a = (double) bitsToFloat(SMOOTHER_BITS[1]);
	double g = (double) bitsToFloat(SMOOTHER_BITS[2]);
	double b2 = (double) bitsToFloat(SMOOTHER_BITS[0]);
	double cut = (double) live[CUTOFF] * CUT_SCALE + CUT_BASE;
	double cs = (a * (double) cs1 + cut * g) - b2 * (double) cs2;
	cs2 = cs1;
	cs1 = st(cs);
	return cs;
}

void Voice::process(float out[BLOCK]) {
	if (vintage)
		processVintage(out);
	else
		process20(out);
}

void Voice::process20(float out[BLOCK]) {
	double cs = smoothCutoff();
	double inc = glide();
	double amp0 = (double) amp + (double) OFFSET;
	amp = st(amp0);
	double ampV = amp0 * (double) ampFb + (double) gate * (double) ampIn;
	double e0 = (double) OFFSET + (double) env;
	env = st(e0);
	double accC = (double) accCoef;
	double acc = accC * (double) accEnv + e0 * ((ONE - accC) * (double) accAmount);
	accEnv = st(acc);
	double g = ampV * (acc + ONE);
	double em = (double) live[ENVMOD] * EM_SCALE + EM_BASE;
	double r = (double) live[RESONANCE] * RESO_20;
	double ka = KA_BASE - r * KA_SLOPE;
	double acc32 = (double) accEnv;
	double rf = (double) live[RESONANCE] * (double) RESO_ROW;
	if (retrig) {
		double c = clampC(ka * acc32 + ((e0 - ENV_BIAS) * em + cs));
		float k[4];
		interpolate(st(c), rf, k);
		coefs[0] = k[0];
		coefs[1] = k[1];
		coefs[2] = 0.f;
		coefs[3] = k[3];
		retrig = false;
	}
	double e1 = e0 * (double) envDecay;
	double c = clampC(ka * acc32 + ((e1 - ENV_BIAS) * em + cs));
	float n[4];
	interpolate(st(c), rf, n);
	double k0 = coefs[0], k1 = coefs[1], k2 = coefs[2], k3 = coefs[3];
	double d2 = ((double) n[2] * g - k2) * RAMP;
	double d0 = ((double) n[0] - k0) * RAMP;
	double d1 = ((double) n[1] - k1) * RAMP;
	double d3 = ((double) n[3] - k3) * RAMP;
	Coefs k = {k0, k1, k2, k3};
	bool square = live[WAVEFORM] != 0;
	VoiceState v = {(double) phase, (double) s, (double) y1, (double) y2, (double) o};
	for (int i = 0; i < BLOCK; i += 2) {
		out[i] = v.sample(inc, square, k);
		out[i + 1] = v.sample(inc, square, k);
		k.c0 += d0;
		k.c1 += d1;
		k.g += d2;
		k.c3 += d3;
	}
	coefs[0] = st(k.c0);
	coefs[1] = st(k.c1);
	coefs[2] = st(k.g);
	coefs[3] = st(k.c3);
	phase = st(v.ph);
	s = st(v.s);
	y1 = st(v.y1);
	y2 = st(v.y2);
	o = st(v.o);
	env = st(e1);
	amp = st(ampV);
}

void Voice::processVintage(float out[BLOCK]) {
	double r = (double) live[RESONANCE] * (double) RESO_VINTAGE;
	double cs = smoothCutoff();
	double inc = glide();
	double ampV = (double) amp + (double) OFFSET;
	amp = st(ampV);
	double e = (double) OFFSET + (double) env;
	env = st(e);
	double ka = KA_BASE - r * KA_SLOPE;
	double em = (double) live[ENVMOD] * EM_SCALE + EM_BASE;
	double accIn = (ONE - (double) accCoef) * (double) accAmount;
	double accC = (double) accCoef;
	double decay = (double) envDecay;
	int row = live[RESONANCE] >> 4;
	bool square = live[WAVEFORM] != 0;
	VoiceState v = {(double) phase, (double) s, (double) y1, (double) y2, (double) o};
	for (int i = 0; i < BLOCK; i += 4) {
		double e1 = e * decay;
		double acc = accC * (double) accEnv + e * accIn;
		accEnv = st(acc);
		ampV = ampV * (double) ampFb + (double) gate * (double) ampIn;
		double c = clampC(((e1 - ENV_BIAS) * em + cs) + acc * ka);
		double g = (acc + ONE) * ampV;
		e = e1;
		int idx = (int) (int64_t) (c * (double) C_SCALE);
		Coefs k = {(double) filterTable(row, idx, 0), (double) filterTable(row, idx, 1),
			g * (double) filterTable(row, idx, 2), (double) filterTable(row, idx, 3)};
		for (int j = 0; j < 4; j++)
			out[i + j] = v.sample(inc, square, k);
	}
	phase = st(v.ph);
	s = st(v.s);
	y1 = st(v.y1);
	y2 = st(v.y2);
	o = st(v.o);
	env = st(e);
	amp = st(ampV);
}

}  // namespace orb303
