// The effects of orb-engine in C++: line-by-line ports of crates/orb-engine/src/dist.rs,
// delay.rs and comp.rs, and the chain of orb-bass-core/src/fx.rs. Each step keeps the Rust
// code's operand order and its f32 stores; see the header for the compile flags this file needs.

#include "Effects.hpp"

#include <cstring>

#include "EffectsTables.hpp"

namespace orbfx {

namespace {

float fbits(uint32_t u) {
	float f;
	std::memcpy(&f, &u, sizeof f);
	return f;
}

double dbits(uint64_t u) {
	double d;
	std::memcpy(&d, &u, sizeof d);
	return d;
}

uint32_t bitsOf(float f) {
	uint32_t u;
	std::memcpy(&u, &f, sizeof u);
	return u;
}

float st(double x) {
	return (float) x;
}

// Rust's `f64 as i64`: truncation, saturating, NaN to 0.
int64_t toI64(double x) {
	if (x != x)
		return 0;
	if (x >= 9223372036854775807.0)
		return INT64_MAX;
	if (x <= -9223372036854775808.0)
		return INT64_MIN;
	return (int64_t) x;
}

// `|x|` as the DLL takes it: the sign flipped when the bits are above 0x80000000, so -0.0
// stays -0.0.
float fabsBits(float x) {
	return bitsOf(x) > 0x80000000u ? -x : x;
}

// The meter test of every update: an integer compare of the float bits with 1.0.
bool overOne(float peak) {
	return (int32_t) bitsOf(peak) > (int32_t) bitsOf(1.f);
}

float level(int i) {
	return fbits(LEVEL_BITS[i]);
}

// frame::GUARD, the 1e-6 every bus starts from.
const float GUARD = fbits(0x358637BDu);
// the meters' decay per update (all three effects) and their byte scale
const float METER_DECAY = fbits(0x3F6B851Fu);
const float METER_SCALE = 127.f;
// f32 1/127
const float C127 = fbits(0x3C010204u);
// the gain smoothing of the distortion and the delay
const double KEEP = dbits(0x3FECCCCCCCCCCCCDULL);
const double TAKE = dbits(0x3FB999999999999AULL);

// ------------------------------------------------------------------ distortion (dist.rs)

const float GRID[5][5] = {
	{fbits(0x3F99999Au), fbits(0x3ECCCCCDu), fbits(0x3E8F5C29u), fbits(0x3E4CCCCDu), fbits(0x3E19999Au)},
	{fbits(0x3EB33333u), fbits(0x3E4CCCCDu), fbits(0x3E19999Au), fbits(0x3E0F5C29u), fbits(0x3DF5C28Fu)},
	{fbits(0x3E4CCCCDu), fbits(0x3E19999Au), fbits(0x3E051EB8u), fbits(0x3DF5C28Fu), fbits(0x3DF5C28Fu)},
	{fbits(0x3E19999Au), fbits(0x3DF5C28Fu), fbits(0x3DE147AEu), fbits(0x3DCCCCCDu), fbits(0x3DCCCCCDu)},
	{fbits(0x3DF5C28Fu), fbits(0x3DCCCCCDu), fbits(0x3DA3D70Au), fbits(0x3DA3D70Au), fbits(0x3DA3D70Au)},
};
const uint8_t DIST_DEFAULTS[4] = {1, 70, 0, 0};
const double GRID_SCALE = dbits(0x400FFDF3B645A1CBULL);
const double IN_OFFSET = 0.0625;
const double IN_SCALE = 2048.0;
const double OUT_SCALE = 5.0;
const double OUT_SCALE2 = 0.00390625;
const double ONE = 1.0;
const double CLIP_SCALE = 16.0;
const double CLIP_OFFSET = 1.0;
const double NEG = -1.0;
const uint8_t CLIP_KNEE = 90;
const float SHAPER_LO = 0.f;
const float SHAPER_MID = 128.f;
const float SHAPER_HI = 254.f;

uint8_t clampParam(uint8_t x) {
	return x > 127 ? 127 : x;
}

double coord(uint8_t x) {
	return ((double) x * (double) C127) * GRID_SCALE;
}

double grid(uint8_t shape, uint8_t amount) {
	double s = coord(shape);
	double a = coord(amount);
	int i = (uint16_t) toI64(s);
	int j = (uint16_t) toI64(a);
	double fs = s - (double) i;
	double fa = a - (double) j;
	double g00 = GRID[i][j], g01 = GRID[i][j + 1], g10 = GRID[i + 1][j], g11 = GRID[i + 1][j + 1];
	double top = (g11 - g10) * fa + g10;
	double bot = (g01 - g00) * fa + g00;
	return fs * (top - bot) + bot;
}

double shape(const uint32_t* w, double v) {
	if (v < (double) SHAPER_LO)
		return (double) fbits(w[0]);
	if (v > (double) SHAPER_HI)
		return (double) fbits(w[254]);
	int i = (int) toI64(v);
	double wi = fbits(w[i]), wn = fbits(w[i + 1]);
	return (v - (double) i) * (wn - wi) + wi;
}

double clipTo(double y, double th, double nth) {
	if (y > th)
		return th;
	if (y < nth)
		return nth;
	return y;
}

float smoothDist(float gain, float target) {
	return st((double) gain * KEEP + (double) target * TAKE);
}

// ------------------------------------------------------------------ delay (delay.rs)

const uint8_t DELAY_DEFAULTS[6] = {1, 3, 1, 80, 64, 0};
const double FB_SCALE = dbits(0x3F80204081020408ULL);
const uint32_t STEP_SAMPLES = 26460000u;
const uint32_t MAX_LENGTH = 0x1FFFFu;

double smoothDelay(float gain, float target) {
	return (double) gain * KEEP + (double) target * TAKE;
}

// ------------------------------------------------------------------ compressor (comp.rs)

const uint8_t COMP_DEFAULTS[5] = {1, 70, 64, 127, 0};
const float ATTACK = fbits(0x3C23D70Au);
const float RELEASE = fbits(0x3F7F9724u);
const uint16_t HOLD = 300;
const float FLOOR_INIT = 1000.f;
const double GAIN_METER_SCALE = 18.0;
const float METER_FULL = 127.f;
const double OFF_SCALE = dbits(0x3FEFAE147AE147AEULL);
const double TH_SCALE = 0.03125;
const double X_SCALE = 0.3662109375;
const float FLOOR_SCALE = 80000.f;
const double FLOOR_SCALE2 = 1.0 / 32768.0;
const double FLOOR_OFFSET = 0.01220703125;
const double RAMP = 0.25;
const float ZERO = 0.f;
const float COMP_GUARD = fbits(0x358637BDu);

void compParams(uint8_t amount, uint8_t threshold, float* x, float* off, float* floor) {
	double af = (double) amount * (double) C127;
	double th = (double) threshold;
	double o = ONE - af * OFF_SCALE;
	double xx = (af * (th * TH_SCALE + ONE)) * X_SCALE;
	double fl = ((th * (double) C127) * (double) FLOOR_SCALE) * FLOOR_SCALE2 + FLOOR_OFFSET;
	*x = st(xx);
	*off = st(o);
	*floor = st(fl);
}

double envelope(double env, double s, uint16_t* hold, float floor) {
	double e;
	if (s > env) {
		*hold = HOLD;
		e = env + (s - env) * (double) ATTACK;
	}
	else if (*hold == 0) {
		e = env * (double) RELEASE + (double) COMP_GUARD;
	}
	else {
		*hold -= 1;
		e = env;
	}
	if (e < (double) floor || e != e)
		return (double) floor;
	return e;
}

double detect(double s) {
	return (s < (double) ZERO || s != s) ? -s : s;
}

}  // namespace

// ------------------------------------------------------------------ Distortion

Distortion::Distortion() {
	std::memcpy(live, DIST_DEFAULTS, sizeof live);
	counter = 0;
	lastCounter = 0;
	clip = false;
	gainIn = gainOut = 0.f;
	targetIn = targetOut = 0.f;
	peak = 0.f;
	row = 0;
}

void Distortion::setParam(uint8_t ctrl, uint8_t value) {
	if (ctrl == ENABLED)
		live[ENABLED] = value;
	else if (ctrl == AMOUNT || ctrl == SHAPE)
		live[ctrl] = clampParam(value);
}

void Distortion::paramUpdate() {
	if (overOne(peak))
		live[METER] = 0x7F;
	else
		live[METER] = (uint8_t) toI64((double) peak * (double) METER_SCALE);
	peak = st((double) peak * (double) METER_DECAY);
	uint8_t sh = live[SHAPE];
	uint8_t amount = live[AMOUNT];
	clip = sh == 0;
	targetIn = st(((double) level(amount) + IN_OFFSET) * IN_SCALE);
	row = (uint16_t) (sh >> 2);
	targetOut = st(grid(sh, amount) * OUT_SCALE * OUT_SCALE2);
}

void Distortion::process(float bus[BLOCK], const Context& ctx) {
	if (live[ENABLED] == 0)
		return;
	if ((counter & 15) == 0)
		paramUpdate();
	counter = (uint16_t) (counter + 1);
	float v = fabsBits(bus[ctx.meterIndex]);
	if (v > peak)
		peak = v;
	gainIn = smoothDist(gainIn, targetIn);
	gainOut = smoothDist(gainOut, targetOut);
	if (clip) {
		uint8_t a = live[AMOUNT];
		double g = CLIP_SCALE * (double) level(a) + CLIP_OFFSET;
		double h = a < CLIP_KNEE ? g : CLIP_SCALE * (double) level(CLIP_KNEE) + CLIP_OFFSET;
		double th = ONE / h;
		double nth = th * NEG;
		for (int i = 0; i < BLOCK; i++)
			bus[i] = st(clipTo(g * (double) bus[i], th, nth));
	}
	else {
		const uint32_t* w = SHAPER_BITS[row];
		double gi = gainIn;
		double go = gainOut;
		for (int i = 0; i < BLOCK; i++) {
			double vv = gi * (double) bus[i] + (double) SHAPER_MID;
			bus[i] = st(shape(w, vv) * go);
		}
	}
}

void Distortion::update() {
	if (counter == lastCounter)
		live[METER] = 0;
	lastCounter = counter;
}

// ------------------------------------------------------------------ Delay

uint32_t delayLength(uint32_t tempo, uint8_t steps, uint8_t mode) {
	int32_t t = (int32_t) tempo;
	int32_t q = mode == 0 ? (int32_t) ((uint32_t) t * 3u) / 100 : (int32_t) ((uint32_t) t * 4u) / 100;
	uint32_t n = STEP_SAMPLES * (uint32_t) steps;
	uint32_t len = q == 0 ? MAX_LENGTH : n / (uint32_t) q;
	return len < MAX_LENGTH ? len : MAX_LENGTH;
}

Delay::Delay() {
	std::memcpy(live, DELAY_DEFAULTS, sizeof live);
	counter = 0;
	target[0] = target[1] = 0.f;
	gain[0] = gain[1] = 0.f;
	feedback = 0.f;
	length = 0;
	write = 0;
	peak = 0.f;
	std::memset(line, 0, sizeof line);
	gate = false;
}

void Delay::setParam(uint8_t ctrl, uint8_t value) {
	if (ctrl == PAN)
		live[PAN] = value > 127 ? 127 : value;
	else if (ctrl <= FEEDBACK)
		live[ctrl] = value;
}

void Delay::refill() {
	for (uint32_t i = 0; i < DELAY_LEN; i++)
		line[i] = GUARD;
	gate = true;
}

void Delay::reset() {
	refill();
}

void Delay::paramUpdate(const Context& ctx) {
	length = delayLength(ctx.tempo, live[STEPS], live[MODE]);
	const uint32_t* pg = PAN127_BITS[live[PAN]];
	target[0] = st((double) GUARD + (double) fbits(pg[0]));
	target[1] = st((double) GUARD + (double) fbits(pg[1]));
	feedback = st((double) live[FEEDBACK] * FB_SCALE);
	if (overOne(peak))
		live[METER] = 0x7F;
	else
		live[METER] = (uint8_t) toI64((double) peak * (double) METER_SCALE);
	peak = st((double) peak * (double) METER_DECAY);
}

void Delay::process(float send[BLOCK], float l[BLOCK], float r[BLOCK], const Context& ctx) {
	if (live[ENABLED] == 0) {
		if (!gate)
			refill();
		for (int i = 0; i < BLOCK; i++)
			send[i] = GUARD;
		live[METER] = 0;
		peak = GUARD;
		return;
	}
	gate = false;
	if ((counter & 15) == 0)
		paramUpdate(ctx);
	counter = (uint16_t) (counter + 1);
	float v = fabsBits(send[ctx.meterIndex]);
	if (v > peak)
		peak = v;
	double gl = smoothDelay(gain[0], target[0]);
	double gr = smoothDelay(gain[1], target[1]);
	gain[0] = st(gl);
	gain[1] = st(gr);
	double fb = feedback;
	uint32_t rd = (write - length) & DELAY_MASK;
	uint32_t w = write;
	for (int i = 0; i < BLOCK; i++) {
		double x = line[rd];
		l[i] = st(x * gl + (double) l[i]);
		r[i] = st((double) r[i] + x * gr);
		double s = send[i];
		send[i] = GUARD;
		line[w] = st(x * fb + s);
		rd = (rd + 1) & DELAY_MASK;
		w = (w + 1) & DELAY_MASK;
	}
	write = w;
}

// ------------------------------------------------------------------ Compressor

Compressor::Compressor() {
	std::memcpy(live, COMP_DEFAULTS, sizeof live);
	counter = 0;
	lastCounter = 0;
	x = 1.f;
	off = 1.f;
	env = 1.f;
	gain = 0.f;
	floor = FLOOR_INIT;
	hold = 0;
	peak = 0.f;
}

void Compressor::setParam(uint8_t ctrl, uint8_t value) {
	if (ctrl <= THRESHOLD)
		live[ctrl] = value;
}

void Compressor::paramUpdate() {
	double g = (double) gain * GAIN_METER_SCALE;
	if (g > (double) METER_FULL)
		g = (double) METER_FULL;
	live[GAIN_METER] = (uint8_t) toI64(g);
	compParams(live[AMOUNT], live[THRESHOLD], &x, &off, &floor);
	if (overOne(peak))
		live[PEAK_METER] = 0x7F;
	else
		live[PEAK_METER] = (uint8_t) toI64((double) METER_FULL * (double) peak);
	peak = st((double) peak * (double) METER_DECAY);
}

bool Compressor::begin(const float bus[BLOCK], const Context& ctx) {
	if (live[ENABLED] == 0)
		return false;
	if ((counter & 15) == 0)
		paramUpdate();
	counter = (uint16_t) (counter + 1);
	float v = fabsBits(bus[ctx.meterIndex]);
	if (v > peak)
		peak = v;
	return true;
}

void Compressor::run(float* buses[], int n) {
	double xx = x;
	double of = off;
	double e = env;
	double g = gain;
	for (int i = 0; i < BLOCK; i += 4) {
		double s = (double) buses[0][i + 1] + (double) buses[0][i + 3];
		for (int b = 1; b < n; b++)
			s = s + (double) buses[b][i + 1] + (double) buses[b][i + 3];
		e = envelope(e, detect(s), &hold, floor);
		double d = ((xx / e + of) - g) * RAMP;
		for (int k = 0; k < 4; k++) {
			g += d;
			for (int b = 0; b < n; b++)
				buses[b][i + k] = st((double) buses[b][i + k] * g);
		}
	}
	env = st(e);
	gain = st(g);
}

void Compressor::process(float bus[BLOCK], const Context& ctx) {
	if (begin(bus, ctx)) {
		float* b[1] = {bus};
		run(b, 1);
	}
}

void Compressor::processStereo(float l[BLOCK], float r[BLOCK], const Context& ctx) {
	if (begin(l, ctx)) {
		float* b[2] = {l, r};
		run(b, 2);
	}
}

void Compressor::update() {
	if (counter == lastCounter) {
		live[GAIN_METER] = 0;
		live[PEAK_METER] = 0;
	}
	lastCounter = counter;
}

// ------------------------------------------------------------------ Chain (fx.rs)

Chain::Chain() {
	for (int i = 0; i < BLOCK; i++)
		send[i] = GUARD;
	sendLevel = 0;
	tempo = 120000;
	compMaster = true;
	counter = 0;
	meterIndex = 0;
}

void Chain::reset() {
	delay.reset();
}

void Chain::process(const float in[BLOCK], float l[BLOCK], float r[BLOCK], const float* sendIn) {
	if ((counter & 15) == 0) {
		dist.update();
		comp.update();
	}
	counter++;
	meterIndex = (meterIndex + 23) & (BLOCK - 1);
	Context ctx = {meterIndex, tempo};
	float bus[BLOCK];
	std::memcpy(bus, in, sizeof bus);
	dist.process(bus, ctx);
	if (!compMaster)
		comp.process(bus, ctx);
	std::memcpy(l, bus, sizeof bus);
	std::memcpy(r, bus, sizeof bus);
	float sg = st((double) level(127) * (double) level(sendLevel) + (double) GUARD);
	for (int i = 0; i < BLOCK; i++)
		send[i] = st((double) bus[i] * (double) sg + (double) send[i]);
	if (sendIn) {
		float sgMax = st((double) level(127) * (double) level(127) + (double) GUARD);
		for (int i = 0; i < BLOCK; i++)
			send[i] = st((double) sendIn[i] * (double) sgMax + (double) send[i]);
	}
	delay.process(send, l, r, ctx);
	if (compMaster)
		comp.processStereo(l, r, ctx);
}

}  // namespace orbfx
