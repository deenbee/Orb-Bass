// ORB Bass's step sequencer, ReBirth's 303 pattern model driven by an external clock.
//
// Plain C++ without Rack, so test/seq_test.cpp can test it alone. Time runs in samples
// of the host's rate; the module calls process() once per sample.
//
// As in ReBirth (orb-engine tb303.rs, SongDevice::step):
// - a step is played at its clock pulse and its gate closes half a step later (24 of 48 ticks),
//   the half step measured from the clock's period;
// - with the pattern's shuffle flag, the second 16th of each 8th (steps 2, 4, ...) is delayed
//   by (shuffle / 6) of the step's 48 ticks (seq.rs, `shuffled`), and its gate closes half a
//   step after the delayed start;
// - a rest step still sends its note-on (the voice sets pitch and slide but opens no gate);
// - a pattern change waits for the pattern's end.
#pragma once

#include <cstdint>

namespace orbseq {

const int STEPS = 16;
const int BANKS = 4;
const int PER_BANK = 8;
const int PATTERNS = BANKS * PER_BANK;  // banks A-D, 8 patterns each
// The ticks of one step and ReBirth's shuffle divisor (seq.rs).
const int TICKS_PER_STEP = 48;
const int SHUFFLE_DIV = 6;

struct Step {
	uint8_t note = 0;  // 0..12 within the octave (12 is the C above)
	uint8_t up = 0;
	uint8_t down = 0;
	uint8_t accent = 0;
	uint8_t slide = 0;
	uint8_t gate = 0;  // 0 is a rest

	// The voice's semitone (orb_bass_note_on): -12..24.
	int semitone() const {
		return note + 12 * up - 12 * down;
	}
};

struct Pattern {
	Step steps[STEPS];
	int length = STEPS;
	bool shuffle = false;
};

struct Event {
	enum Type { NONE, NOTE_ON, NOTE_OFF };
	Type type = NONE;
	Step step;  // NOTE_ON: the step to play
};

struct Sequencer {
	Pattern patterns[PATTERNS];
	int current = 0;  // the playing pattern
	int pending = 0;  // the pattern to play from the next pattern start
	int pos = -1;     // the step last advanced to; -1: the next pulse plays step 1

	int pulsesPerStep = 1;  // clock pulses per 16th step
	int shuffle = 0;        // 0..127, ReBirth's song shuffle amount

	// Timing, in samples. The module sets the two limits from the sample rate.
	int64_t now = 0;
	int64_t lastPulse = -1;
	int64_t pulsePeriod = 0;      // 0: unknown
	int64_t maxPulsePeriod = 0;   // a longer gap between pulses counts as a restart (0: none)
	int64_t defaultHalfStep = 1;  // the gate length while the clock's period is unknown
	int pulseCount = 0;

	int64_t noteAt = -1;     // when the scheduled step plays, -1 for none
	int64_t gateOffAt = -1;  // when the playing step's gate closes, -1 for none
	Step scheduled;
	Step playing;
	bool gateOut = false;  // the gate as the voice has it (a sliding step keeps it open)

	// The next pulse plays step 1 (of the pending pattern). A playing gate still closes.
	void reset() {
		pos = -1;
		pulseCount = 0;
		noteAt = -1;
	}

	// Stops the playing: the gate closes and a step still waiting for its shuffle delay plays
	// when it runs again. The position stays. The caller closes the voice's note.
	void stop() {
		if (noteAt >= 0) {
			noteAt = -1;
			pos--;
		}
		gateOffAt = -1;
		gateOut = false;
		lastPulse = -1;  // the pause is not a clock period
	}

	void selectPattern(int p) {
		if (p < 0 || p >= PATTERNS)
			return;
		pending = p;
		if (pos < 0)
			current = p;
	}

	int64_t stepPeriod() const {
		return pulsePeriod > 0 ? pulsePeriod * pulsesPerStep : 0;
	}

	int64_t halfStep() const {
		int64_t s = stepPeriod();
		return s > 0 ? s / 2 : defaultHalfStep;
	}

	// One sample. `clock` and `resetEdge` are rising edges. Writes the events of this sample
	// into out (a note-off always before a note-on) and returns their count, at most 3. While not
	// `running` (after stop()) the pulses only count, so it runs again on the clock's 16ths.
	int process(bool clock, bool resetEdge, Event out[3], bool running = true) {
		int n = 0;
		now++;
		if (resetEdge)
			reset();
		if (clock) {
			if (lastPulse >= 0) {
				pulsePeriod = now - lastPulse;
				if (maxPulsePeriod > 0 && pulsePeriod > maxPulsePeriod)
					pulsePeriod = 0;
			}
			lastPulse = now;
			if (pulseCount == 0 && running)
				advance();
			pulseCount = (pulseCount + 1) % (pulsesPerStep > 0 ? pulsesPerStep : 1);
		}
		if (noteAt >= 0 && now >= noteAt) {
			noteAt = -1;
			if (gateOffAt >= 0)
				n += noteOff(&out[n]);
			out[n].type = Event::NOTE_ON;
			out[n].step = scheduled;
			n++;
			playing = scheduled;
			if (playing.gate)
				gateOut = true;
			gateOffAt = now + halfStep();
		}
		if (gateOffAt >= 0 && now >= gateOffAt)
			n += noteOff(&out[n]);
		return n;
	}

private:
	void advance() {
		pos++;
		if (pos <= 0 || pos >= patterns[current].length) {
			pos = 0;
			current = pending;
		}
		const Pattern& p = patterns[current];
		int64_t delay = 0;
		if (p.shuffle && (pos & 1)) {
			int ticks = shuffle / SHUFFLE_DIV;
			delay = stepPeriod() * ticks / TICKS_PER_STEP;
		}
		scheduled = p.steps[pos];
		noteAt = now + delay;
	}

	int noteOff(Event* e) {
		gateOffAt = -1;
		// the voice skips the note-off of a sliding step, and so does the gate output
		if (!playing.slide)
			gateOut = false;
		e->type = Event::NOTE_OFF;
		return 1;
	}
};

}  // namespace orbseq
