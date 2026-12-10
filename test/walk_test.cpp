// Tests of ORB Walk's generators (src/Walk.hpp).

#include "../src/Walk.hpp"

#include <cmath>
#include <cstdio>

static int failures = 0;

#define CHECK(cond) \
	do { \
		if (!(cond)) { \
			std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
			failures++; \
		} \
	} while (0)

using namespace orbwalk;

// The walks stay in -1..1, move without steps and cover most of the span.
static void testWalks() {
	Walks w(1);
	float lo[CHANNELS], hi[CHANNELS], last[CHANNELS];
	for (int i = 0; i < CHANNELS; i++)
		lo[i] = hi[i] = last[i] = w.out[i];
	float biggest = 0.f;
	for (int n = 0; n < 1000000; n++) {
		w.process(0.001f, JUMP, false, false, false);
		for (int i = 0; i < CHANNELS; i++) {
			float v = w.out[i];
			CHECK(v >= -1.f && v <= 1.f);
			biggest = std::fmax(biggest, std::fabs(v - last[i]));
			last[i] = v;
			lo[i] = std::fmin(lo[i], v);
			hi[i] = std::fmax(hi[i], v);
		}
		if (failures)
			return;
	}
	CHECK(biggest < 0.01f);
	for (int i = 0; i < CHANNELS; i++)
		CHECK(lo[i] < -0.8f && hi[i] > 0.8f);
}

static void testModes() {
	// sample and hold: still between triggers, new at a trigger
	Walks w(2);
	w.process(0.1f, SAMPLE_HOLD, true, true, true);
	float held = w.out[0];
	for (int n = 0; n < 50; n++)
		w.process(0.1f, SAMPLE_HOLD, true, false, true);
	CHECK(w.out[0] == held);
	w.process(0.1f, SAMPLE_HOLD, true, true, true);
	CHECK(w.out[0] != held);

	// track and hold: follows while high, still while low
	float a = w.out[0];
	w.process(0.1f, TRACK_HOLD, true, false, true);
	CHECK(w.out[0] != a);
	float b = w.out[0];
	for (int n = 0; n < 50; n++)
		w.process(0.1f, TRACK_HOLD, true, false, false);
	CHECK(w.out[0] == b);

	// jump: a trigger moves a walk that is standing still
	float c = w.out[0];
	w.process(0.f, JUMP, true, true, true);
	CHECK(w.out[0] != c);

	// without a cable the outputs follow the walk in the hold modes too
	float d = w.out[0];
	w.process(0.1f, SAMPLE_HOLD, false, false, false);
	CHECK(w.out[0] != d);
}

static void testPatterns() {
	orbrand::Rng rng(3);
	PatternPicker p;
	for (int range = 2; range <= RANGE_MAX; range++) {
		int seen[RANGE_MAX] = {};
		for (int n = 0; n < 1000; n++) {
			int before = p.value;
			p.pick(range, rng);
			CHECK(p.value >= 0 && p.value < range);
			CHECK(p.value != before);
			seen[p.value]++;
		}
		for (int i = 0; i < range; i++)
			CHECK(seen[i] > 0);
	}
	p.pick(1, rng);
	CHECK(p.value == 0);
	p.value = 9;
	p.limit(4);
	CHECK(p.value >= 0 && p.value < 4);
	// out of range settings are clamped
	p.pick(100, rng);
	CHECK(p.value >= 0 && p.value < RANGE_MAX);
	p.pick(-3, rng);
	CHECK(p.value == 0);
}

int main() {
	testWalks();
	testModes();
	testPatterns();
	if (failures) {
		std::printf("walk_test: %d failures\n", failures);
		return 1;
	}
	std::printf("walk_test: ok\n");
	return 0;
}
