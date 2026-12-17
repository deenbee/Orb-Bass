// Tests of src/Sequencer.hpp. Build and run: sh test/run.sh
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <vector>

#include "../src/Limiter.hpp"
#include "../src/Random.hpp"
#include "../src/Sequencer.hpp"

using namespace orbseq;

static int failures = 0;

#define CHECK(cond)                                                     \
	do {                                                                \
		if (!(cond)) {                                                  \
			std::printf("%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); \
			failures++;                                                 \
		}                                                               \
	} while (0)

struct Logged {
	int64_t t;
	Event::Type type;
	int semitone;
};

// Runs `samples` samples with a clock pulse every `period` samples starting at sample 1.
static std::vector<Logged> run(Sequencer& s, int64_t samples, int64_t period, int64_t resetAt = -1) {
	std::vector<Logged> log;
	Event ev[3];
	for (int64_t i = 1; i <= samples; i++) {
		bool clock = (i - 1) % period == 0;
		int n = s.process(clock, i == resetAt, ev);
		for (int k = 0; k < n; k++)
			log.push_back({s.now, ev[k].type, ev[k].step.semitone()});
	}
	return log;
}

static Pattern ramp(int length) {
	Pattern p;
	p.length = length;
	for (int i = 0; i < STEPS; i++) {
		p.steps[i].note = i % 13;
		p.steps[i].gate = 1;
	}
	return p;
}

static void plays_steps_with_half_step_gates() {
	Sequencer s;
	s.patterns[0] = ramp(4);
	s.defaultHalfStep = 10;
	std::vector<Logged> log = run(s, 1000, 100);
	// the first pulse has no period yet: its gate is the default; then half of 100
	CHECK(log.size() >= 4);
	CHECK(log[0].type == Event::NOTE_ON && log[0].t == 1 && log[0].semitone == 0);
	CHECK(log[1].type == Event::NOTE_OFF && log[1].t == 11);
	CHECK(log[2].type == Event::NOTE_ON && log[2].t == 101 && log[2].semitone == 1);
	CHECK(log[3].type == Event::NOTE_OFF && log[3].t == 151);
	// the pattern of length 4 wraps: the fifth step is step 1 again
	CHECK(log[8].type == Event::NOTE_ON && log[8].t == 401 && log[8].semitone == 0);
}

static void reset_restarts_at_step_one() {
	Sequencer s;
	s.patterns[0] = ramp(16);
	std::vector<Logged> log = run(s, 1000, 100, 350);
	// steps 1, 2, 3, 4 at 1, 101, 201, 301; reset at 350; the pulse at 401 plays step 1
	int ons = 0;
	for (const Logged& l : log) {
		if (l.type != Event::NOTE_ON)
			continue;
		if (ons == 4) {
			CHECK(l.t == 401 && l.semitone == 0);
		}
		ons++;
	}
	CHECK(ons == 10);
}

static void shuffle_delays_the_even_steps() {
	Sequencer s;
	s.patterns[0] = ramp(16);
	s.patterns[0].shuffle = true;
	s.shuffle = 127;  // 127 / 6 = 21 ticks of 48
	std::vector<Logged> log = run(s, 1000, 480);
	std::vector<int64_t> ons;
	for (const Logged& l : log)
		if (l.type == Event::NOTE_ON)
			ons.push_back(l.t);
	CHECK(ons.size() >= 3);
	// step 2's pulse at 481: the period is known (480), so it moves by 480 * 21 / 48 = 210
	CHECK(ons[0] == 1);
	CHECK(ons[1] == 481 + 210);
	CHECK(ons[2] == 961);
}

static void pattern_change_waits_for_the_end() {
	Sequencer s;
	s.patterns[0] = ramp(2);
	s.patterns[1] = ramp(2);
	s.patterns[1].steps[0].note = 7;
	Event ev[3];
	s.process(true, false, ev);  // step 1 of pattern 1
	s.selectPattern(1);
	CHECK(s.current == 0 && s.pending == 1);
	for (int i = 0; i < 99; i++)
		s.process(false, false, ev);
	s.process(true, false, ev);  // step 2, still pattern 1
	CHECK(s.current == 0 && s.pos == 1);
	for (int i = 0; i < 99; i++)
		s.process(false, false, ev);
	int n = s.process(true, false, ev);  // the end: pattern 2, step 1
	CHECK(s.current == 1 && s.pos == 0);
	bool on7 = false;
	for (int k = 0; k < n; k++)
		on7 |= ev[k].type == Event::NOTE_ON && ev[k].step.semitone() == 7;
	CHECK(on7);
	// before the first pulse a selection is immediate
	Sequencer t;
	t.selectPattern(3);
	CHECK(t.current == 3);
}

static void slide_keeps_the_gate_and_rests_open_none() {
	Sequencer s;
	s.patterns[0] = ramp(3);
	s.patterns[0].steps[0].slide = 1;
	s.patterns[0].steps[1].gate = 0;
	Event ev[3];
	s.process(true, false, ev);
	CHECK(s.gateOut);
	for (int i = 0; i < 60; i++)
		s.process(false, false, ev);
	CHECK(s.gateOut);  // the sliding step's gate-off is skipped
	s.pulsePeriod = 100;
	s.lastPulse = s.now - 99;
	s.process(true, false, ev);  // a rest: the gate stays as it was
	CHECK(s.gateOut);
}

static void pulses_per_step_divide_the_clock() {
	Sequencer s;
	s.patterns[0] = ramp(16);
	s.pulsesPerStep = 6;
	std::vector<Logged> log = run(s, 1200, 20);
	std::vector<int64_t> ons;
	for (const Logged& l : log)
		if (l.type == Event::NOTE_ON)
			ons.push_back(l.t);
	// a step every 6 pulses of 20 samples; the gate is half of 120
	CHECK(ons.size() == 10);
	CHECK(ons[1] == 121 && ons[2] == 241);
	CHECK(s.halfStep() == 60);
}

static void stop_holds_the_position_and_the_grid() {
	Sequencer s;
	s.patterns[0] = ramp(4);
	s.pulsesPerStep = 2;
	s.defaultHalfStep = 10;
	Event ev[3];
	std::vector<Logged> log;
	// a pulse every 50 samples, a step every 100; stopped from 120 to 350, in the middle of step 2
	for (int64_t i = 1; i <= 620; i++) {
		if (i == 120) {
			CHECK(s.gateOut);
			s.stop();
			CHECK(!s.gateOut);
		}
		int n = s.process((i - 1) % 50 == 0, false, ev, i < 120 || i >= 350);
		for (int k = 0; k < n; k++) {
			CHECK(i < 120 || i >= 350);
			if (ev[k].type == Event::NOTE_ON)
				log.push_back({i, ev[k].type, ev[k].step.semitone()});
		}
	}
	// the pulse at 351 is the middle of a 16th: step 3 plays on the next one
	CHECK(log.size() == 5);
	CHECK(log[2].t == 401 && log[2].semitone == 2);
	CHECK(log[3].t == 501 && log[3].semitone == 3);
	// a reset while stopped: step 1 when it runs again
	s.stop();
	s.process(false, true, ev, false);
	CHECK(s.process(true, false, ev) == 1 && ev[0].step.semitone() == 0);
	// a step stopped within its shuffle delay plays when it runs again
	Sequencer d;
	d.patterns[0] = ramp(4);
	d.patterns[0].shuffle = true;
	d.shuffle = 127;
	run(d, 105, 100);
	CHECK(d.noteAt >= 0 && d.pos == 1);
	d.stop();
	for (int i = 0; i < 300; i++)
		CHECK(d.process(false, false, ev, false) == 0);
	CHECK(d.pos == 0);
	d.process(true, false, ev);
	CHECK(d.pos == 1 && d.scheduled.semitone() == 1);
}

static void a_long_gap_forgets_the_period() {
	Sequencer s;
	s.patterns[0] = ramp(16);
	s.maxPulsePeriod = 1000;
	s.defaultHalfStep = 7;
	Event ev[3];
	s.process(true, false, ev);
	for (int i = 0; i < 99; i++)
		s.process(false, false, ev);
	s.process(true, false, ev);
	CHECK(s.pulsePeriod == 100);
	for (int i = 0; i < 4999; i++)
		s.process(false, false, ev);
	s.process(true, false, ev);
	CHECK(s.pulsePeriod == 0 && s.halfStep() == 7);
}


static int pitchOf(const orbseq::Step& st) {
	return st.semitone() + 12;
}

static void splitmix_matches_the_reference() {
	// SplitMix64's first output for seed 0 (the reference sequence, and orb-ui's Rng)
	orbrand::Rng r(0);
	CHECK(r.next() == 0xe220a8397b1dcdafULL);
	CHECK(r.next() == 0x6e789e6aa1b965f4ULL);
}

static void random_keeps_range_scale_and_flags() {
	for (int scale = 0; scale < orbrand::SCALES; scale++) {
		for (int seed = 0; seed < 50; seed++) {
			orbrand::Settings set;
			set.notes = 70;
			set.slideRest = 50;
			set.low = 5 + seed % 10;
			set.high = set.low + 14;
			set.scale = scale;
			set.root = 9;
			orbrand::Rng rng(seed);
			Pattern p;
			p.length = 1 + seed % 16;
			orbrand::randomize(p, set, rng);
			for (int i = 0; i < p.length; i++) {
				const Step& st = p.steps[i];
				CHECK(st.note <= 12 && st.up + st.down <= 1);
				if (st.gate || st.slide) {
					int q = pitchOf(st);
					CHECK(q >= set.low && q <= set.high);
					CHECK(orbrand::scaleContains(scale, 9, q));
				}
				else {
					CHECK(pitchOf(st) == 12 && !st.accent);
				}
				if (!st.gate)
					CHECK(!st.accent);
			}
		}
	}
}

static void random_percentages_and_length() {
	orbrand::Settings all;
	all.notes = all.accent = all.slide = 100;
	orbrand::Rng rng(1);
	Pattern p;
	orbrand::randomize(p, all, rng);
	for (int i = 0; i < STEPS; i++)
		CHECK(p.steps[i].gate && p.steps[i].accent && p.steps[i].slide);
	orbrand::Settings none;
	none.notes = none.slideRest = 0;
	orbrand::randomize(p, none, rng);
	for (int i = 0; i < STEPS; i++)
		CHECK(!p.steps[i].gate && !p.steps[i].slide);
	// only the pattern's length is drawn
	Pattern q;
	q.length = 4;
	q.steps[10].note = 7;
	q.steps[10].gate = 1;
	orbrand::randomize(q, all, rng);
	CHECK(q.steps[3].gate && q.steps[10].note == 7 && !q.steps[10].accent);
}

static void limiter_is_transparent_then_bounded() {
	using namespace orblimit;
	// untouched up to the knee, both signs
	for (float v = -KNEE; v <= KNEE; v += 0.01f)
		CHECK(softLimit(v) == v);
	// above it: monotonic, never past the ceiling, odd
	float last = KNEE;
	for (float v = KNEE + 0.001f; v < 200.f; v *= 1.01f) {
		float y = softLimit(v);
		CHECK(y > KNEE && y <= CEILING && y >= last);
		CHECK(softLimit(-v) == -y);
		last = y;
	}
	// continuous slope at the knee: just above it the output follows the input
	float e = 0.01f;
	CHECK(std::fabs(softLimit(KNEE + e) - (KNEE + e)) < 1e-4f);
	// the fuzz test's worst peak (21.7 * 5 V) stays within 10 V
	CHECK(softLimit(21.7f * GAIN) <= CEILING);
}

int main() {
	plays_steps_with_half_step_gates();
	reset_restarts_at_step_one();
	shuffle_delays_the_even_steps();
	pattern_change_waits_for_the_end();
	slide_keeps_the_gate_and_rests_open_none();
	pulses_per_step_divide_the_clock();
	stop_holds_the_position_and_the_grid();
	a_long_gap_forgets_the_period();
	splitmix_matches_the_reference();
	random_keeps_range_scale_and_flags();
	random_percentages_and_length();
	limiter_is_transparent_then_bounded();
	if (failures) {
		std::printf("%d failures\n", failures);
		return 1;
	}
	std::puts("seq_test: ok");
	return 0;
}
