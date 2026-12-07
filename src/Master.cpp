// See Master.hpp. Each function follows its namesake in orb-engine's master_rack.rs, operation
// for operation (the order of the floating-point operations is the Rust code's).
#include "Master.hpp"
#include <cmath>

namespace orbmaster {

static const double PI = 3.14159265358979323846;
static const double FRAC_1_SQRT_2 = 0.70710678118654752440;
static const double EQ_MAX_HZ = 19800.0;
static const double SMOOTH_SECONDS = 0.010;
static const double VINYL_MAX_MOD = VINYL_DELAY - 3.0;
static const uint64_t VINYL_SEED = 0x0338F38D1C5EED01ull;
static const double FLUTTER_HZ = 6.2;
static const double FLUTTER2_HZ = 10.7;
static const double WOW_MAX_DEV = 0.012;
static const double FLUTTER_MAX_DEV = 0.006;
static const double DRIFT_HZ = 0.13;
static const double HIGH_CRUSH_HZ = 250.0;
static const double CRUSH_MIN_HZ = 1000.0;
static const double CRUSH_MAX_HZ = SAMPLE_RATE;

// Rust's f64::clamp: NaN stays NaN.
static double clamp(double x, double lo, double hi) {
	if (x < lo)
		x = lo;
	if (x > hi)
		x = hi;
	return x;
}

// Rust's f64::max: ignores a NaN operand.
static double fmaxRust(double a, double b) {
	if (std::isnan(a))
		return b;
	if (std::isnan(b))
		return a;
	return a > b ? a : b;
}

void Biquad::setHighpass(double fc) {
	double omega = 2.0 * PI * fc / SAMPLE_RATE;
	double sn = std::sin(omega);
	double cs = std::cos(omega);
	double alpha = sn / (2.0 * FRAC_1_SQRT_2);
	double a0 = 1.0 + alpha;
	b0 = ((1.0 + cs) / 2.0) / a0;
	b1 = (-(1.0 + cs)) / a0;
	b2 = ((1.0 + cs) / 2.0) / a0;
	a1 = (-2.0 * cs) / a0;
	a2 = (1.0 - alpha) / a0;
}

void Biquad::setLowpass(double fc) {
	double omega = 2.0 * PI * fc / SAMPLE_RATE;
	double sn = std::sin(omega);
	double cs = std::cos(omega);
	double alpha = sn / (2.0 * FRAC_1_SQRT_2);
	double a0 = 1.0 + alpha;
	b0 = ((1.0 - cs) / 2.0) / a0;
	b1 = (1.0 - cs) / a0;
	b2 = ((1.0 - cs) / 2.0) / a0;
	a1 = (-2.0 * cs) / a0;
	a2 = (1.0 - alpha) / a0;
}

void Biquad::setPeaking(double fc, double gainDb, double q) {
	double a = std::pow(10.0, gainDb / 40.0);
	double omega = 2.0 * PI * fc / SAMPLE_RATE;
	double sn = std::sin(omega);
	double cs = std::cos(omega);
	double alpha = sn / (2.0 * fmaxRust(q, 0.1));
	double a0 = 1.0 + alpha / a;
	b0 = (1.0 + alpha * a) / a0;
	b1 = (-2.0 * cs) / a0;
	b2 = (1.0 - alpha * a) / a0;
	a1 = (-2.0 * cs) / a0;
	a2 = (1.0 - alpha / a) / a0;
}

// xorshift64*
static uint64_t nextU64(uint64_t& s) {
	uint64_t x = s;
	x ^= x >> 12;
	x ^= x << 25;
	x ^= x >> 27;
	s = x;
	return x * 0x2545F4914F6CDD1Dull;
}
static double uniform(uint64_t& s) {
	return (double) (nextU64(s) >> 11) / (double) (1ull << 53);
}
static double bipolar(uint64_t& s) {
	return 2.0 * uniform(s) - 1.0;
}

static double hermite(double xm1, double x0, double x1, double x2, double t) {
	double c1 = 0.5 * (x1 - xm1);
	double c2 = xm1 - 2.5 * x0 + 2.0 * x1 - 0.5 * x2;
	double c3 = 0.5 * (x2 - xm1) + 1.5 * (x0 - x1);
	return ((c3 * t + c2) * t + c1) * t + x0;
}

struct CartridgeVoice {
	double hpHz, lpHz, peakHz, peakDb, peakQ, drive, noise;
};
static const CartridgeVoice VOICES[4] = {
	{25.0, 15000.0, 2500.0, 1.5, 0.8, 0.15, 1.0},
	{20.0, 19000.0, 9000.0, 2.0, 0.7, 0.05, 0.9},
	{120.0, 7000.0, 1500.0, 5.0, 1.2, 0.6, 1.3},
	{300.0, 5000.0, 1800.0, 3.0, 1.0, 0.4, 2.0},
};

static double curve(float k) {
	return std::pow(clamp((double) k, 0.0, 1.0), 1.5);
}
static double depth(double dev, double hz) {
	return dev * SAMPLE_RATE / (2.0 * PI * hz);
}

VinylParams::VinylParams(const VinylSettings& v, bool playing) {
	const CartridgeVoice& voice = VOICES[v.cartridge];
	double wear = clamp((double) v.wear, 0.0, 1.0);
	double turnHz = (v.rpm45 ? 45.0 : 100.0 / 3.0) / 60.0;
	double wowDev = WOW_MAX_DEV * curve(v.wow);
	double flutterDev = FLUTTER_MAX_DEV * (curve(v.flutter) + 0.25 * wear);
	double rate = 2.0 * std::pow(60.0, clamp((double) v.density, 0.0, 1.0)) * (1.0 + 2.0 * wear);
	double clickMs = 0.35 + 0.5 * wear;
	clickProb = rate / SAMPLE_RATE;
	clickAmp = 0.25 * clamp((double) v.crackle, 0.0, 1.0) * voice.noise * (1.0 + wear);
	clickDecay = std::exp(-1.0 / (clickMs * 0.001 * SAMPLE_RATE));
	hissAmp = 0.03 * clamp((double) v.hiss, 0.0, 1.0) * voice.noise * (1.0 + 1.5 * wear);
	rumbleAmp = 0.6 * clamp((double) v.rumble, 0.0, 1.0) * (1.0 + wear);
	wowDepth = depth(wowDev, turnHz);
	wowInc = 2.0 * PI * turnHz / SAMPLE_RATE;
	flutterDepth = depth(0.7 * flutterDev, FLUTTER_HZ);
	flutterInc = 2.0 * PI * FLUTTER_HZ / SAMPLE_RATE;
	flutter2Depth = depth(0.3 * flutterDev, FLUTTER2_HZ);
	flutter2Inc = 2.0 * PI * FLUTTER2_HZ / SAMPLE_RATE;
	driftInc = 2.0 * PI * DRIFT_HZ / SAMPLE_RATE;
	driveGain = 1.0 + 3.0 * (voice.drive + 0.5 * wear);
	mix = clamp((double) v.mix, 0.0, 1.0);
	gate = playing ? 1.0 : 0.0;
}

void VinylState::clear() {
	for (int c = 0; c < 2; c++)
		for (int i = 0; i < VINYL_BUF; i++)
			buf[c][i] = 0.0;
	pos = 0;
	wowPhase = flutterPhase = flutter2Phase = driftPhase = 0.0;
	rng = VINYL_SEED;
	click[0] = click[1] = 0.0;
	for (int c = 0; c < 2; c++) {
		clickHp[c] = Biquad();
		clickHp[c].setHighpass(800.0);
		hissHp[c] = Biquad();
		hissHp[c].setHighpass(2000.0);
		rumbleLp[c] = Biquad();
		rumbleLp[c].setLowpass(40.0);
		for (int i = 0; i < 3; i++)
			cart[c][i] = Biquad();
	}
	smMix = Smooth();
	smGate = Smooth();
	primed = false;
}

void VinylState::setCartridge(const VinylSettings& v) {
	const CartridgeVoice& voice = VOICES[v.cartridge];
	double wear = clamp((double) v.wear, 0.0, 1.0);
	double lp = clamp(voice.lpHz * (1.0 - 0.55 * wear), 1000.0, EQ_MAX_HZ);
	for (int c = 0; c < 2; c++) {
		cart[c][0].setHighpass(voice.hpHz);
		cart[c][1].setPeaking(voice.peakHz, voice.peakDb, voice.peakQ);
		cart[c][2].setLowpass(lp);
	}
}

double VinylState::read(int ch, double delay) const {
	const int MASK = VINYL_BUF - 1;
	double rp = (double) pos - delay;
	double ip = std::floor(rp);
	double t = rp - ip;
	int64_t ii = (int64_t) ip % VINYL_BUF;
	if (ii < 0)
		ii += VINYL_BUF;
	int i = (int) ii;
	const double* b = buf[ch];
	return hermite(b[(i + MASK) & MASK], b[i], b[(i + 1) & MASK], b[(i + 2) & MASK], t);
}

void VinylState::process(double& l, double& r, const VinylParams& p, double k, double kGate) {
	if (!primed) {
		smMix.cur = p.mix;
		smGate.cur = p.gate;
		primed = true;
	}
	double mix = smMix.step(p.mix, k);
	double gate = smGate.step(p.gate, kGate);
	buf[0][pos] = l;
	buf[1][pos] = r;
	double dryL = read(0, (double) VINYL_DELAY);
	double dryR = read(1, (double) VINYL_DELAY);

	const double tau = 2.0 * PI;
	wowPhase = std::fmod(wowPhase + p.wowInc * gate, tau);
	flutterPhase = std::fmod(flutterPhase + p.flutterInc * gate, tau);
	flutter2Phase = std::fmod(flutter2Phase + p.flutter2Inc * gate, tau);
	driftPhase = std::fmod(driftPhase + p.driftInc * gate, tau);
	double wow = (std::sin(wowPhase) + 0.3 * std::sin(driftPhase)) / 1.3;
	double flutter = p.flutterDepth * std::sin(flutterPhase) + p.flutter2Depth * std::sin(flutter2Phase);
	double m = (p.wowDepth * wow + flutter) * gate;
	double d = (double) VINYL_DELAY + clamp(m, -VINYL_MAX_MOD, VINYL_MAX_MOD);
	double wl = read(0, d);
	double wr = read(1, d);
	pos = (pos + 1) & (VINYL_BUF - 1);

	if (uniform(rng) < p.clickProb) {
		double u = uniform(rng);
		double sign = uniform(rng) < 0.5 ? -1.0 : 1.0;
		double a = sign * p.clickAmp * u * u * u;
		double pan = uniform(rng);
		click[0] += a * (1.0 - 0.6 * pan);
		click[1] += a * (0.4 + 0.6 * pan);
	}
	double noise[2];
	double rumble = bipolar(rng) * p.rumbleAmp;
	rumble = rumbleLp[0].process(rumble);
	rumble = rumbleLp[1].process(rumble);
	for (int c = 0; c < 2; c++) {
		double cl = clickHp[c].process(click[c]);
		click[c] *= p.clickDecay;
		double hiss = hissHp[c].process(bipolar(rng) * p.hissAmp);
		noise[c] = (cl + hiss + rumble) * gate;
	}

	double wet[2] = {wl + noise[0], wr + noise[1]};
	for (int c = 0; c < 2; c++) {
		double y = wet[c];
		for (int i = 0; i < 3; i++)
			y = cart[c][i].process(y);
		wet[c] = std::tanh(p.driveGain * y) / p.driveGain;
	}
	l = dryL + mix * (wet[0] - dryL);
	r = dryR + mix * (wet[1] - dryR);
}

void Vinyl::process(float* left, float* right, int n) {
	if (n <= 0)
		return;
	double smoothK = 1.0 - std::exp(-1.0 / (SMOOTH_SECONDS * SAMPLE_RATE));
	VinylParams p(settings, playing);
	double gateK = 1.0 - std::exp(-1.0 / (0.150 * SAMPLE_RATE));
	if (settings.enabled && !wasOn)
		state.clear();
	wasOn = settings.enabled;
	if (settings.enabled)
		state.setCartridge(settings);
	for (int i = 0; i < n; i++) {
		double l = (double) left[i] * 1.0;
		double r = (double) right[i] * 1.0;
		if (settings.enabled)
			state.process(l, r, p, smoothK, gateK);
		left[i] = (float) l;
		right[i] = (float) r;
	}
	turn = (float) (state.wowPhase / (2.0 * PI));
}

static double crushSample(double x, double levels, bool sine) {
	double step = 2.0 / fmaxRust(levels, 2.0);
	if (sine)
		return x - std::sin(2.0 * PI * x / step) * step / (2.0 * PI);
	return std::round(x / step) * step;
}

void Bcsh::process(float* left, float* right, int n) {
	if (n <= 0)
		return;
	const BcshSettings& s = settings;
	double smoothK = 1.0 - std::exp(-1.0 / (SMOOTH_SECONDS * SAMPLE_RATE));
	double t = clamp((double) s.rate, 0.0, 1.0);
	double rateHz = CRUSH_MAX_HZ * std::pow(CRUSH_MIN_HZ / CRUSH_MAX_HZ, t);
	double step = rateHz / SAMPLE_RATE;
	double levels = std::pow(2.0, clamp((double) s.bits, 1.0, 16.0));
	double mixT = clamp((double) s.mix, 0.0, 1.0);
	double levelT = std::pow(10.0, clamp((double) s.levelDb, -24.0, 6.0) / 20.0);
	double lpK = 1.0 - std::exp(-2.0 * PI * HIGH_CRUSH_HZ / SAMPLE_RATE);
	if (!primed) {
		smMix.cur = mixT;
		smLevel.cur = levelT;
		primed = true;
	}
	float pk = 0.f;
	for (int i = 0; i < n; i++) {
		double mix = smMix.step(mixT, smoothK);
		double level = smLevel.step(levelT, smoothK);
		double l = (double) left[i] * 1.0;
		double r = (double) right[i] * 1.0;
		if (s.enabled) {
			double dry[2] = {l, r};
			double src[2] = {l, r};
			if (s.mode == 1) {
				for (int c = 0; c < 2; c++) {
					low[c] += lpK * (dry[c] - low[c]);
					src[c] = dry[c] - low[c];
				}
			}
			phase += step;
			if (phase >= 1.0) {
				phase -= std::floor(phase);
				for (int c = 0; c < 2; c++)
					hold[c] = crushSample(src[c], levels, s.mode == 2);
			}
			double wet[2] = {hold[0], hold[1]};
			if (s.mode == 1) {
				wet[0] += low[0];
				wet[1] += low[1];
			}
			float w = (float) fmaxRust(std::fabs(wet[0]), std::fabs(wet[1]));
			if (!std::isnan(w) && !(pk >= w))  // f32::max: a NaN operand is ignored
				pk = w;
			l = (dry[0] + mix * (wet[0] - dry[0])) * level;
			r = (dry[1] + mix * (wet[1] - dry[1])) * level;
		}
		left[i] = (float) l;
		right[i] = (float) r;
	}
	peak = pk;
}

}  // namespace orbmaster
