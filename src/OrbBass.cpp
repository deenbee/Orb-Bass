// ORB Bass: the 303-style voice of orb-engine (through orb-bass-core) as a Rack module, played
// from GATE/V/OCT inputs or from its own 16-step sequencer on an external CLOCK (or, with
// CLOCK unpatched, on its own clock at the TEMPO knob's tempo).
//
// The voice renders 64-sample blocks at 44.1 kHz; a block is rendered when the output buffer
// runs dry and is converted to Rack's sample rate with Rack's Speex resampler. Notes and
// control changes therefore reach the sound at the next block, as in ReBirth, where the
// controls are also read once per block.

#include "plugin.hpp"
#include "Limiter.hpp"
#include "Random.hpp"
#include "Sequencer.hpp"
#include "Rbs.hpp"
#include "DisplayStyle.hpp"
#include "Theme.hpp"

#include "orb_bass.h"

#include <osdialog.h>

#include <chrono>
#include <cmath>

namespace {

// A gate or a clock counts as high from this voltage.
const float GATE_HIGH = 1.f;
// The output buffer holds one converted block: 64 samples at 44.1 kHz become at most ~280 at
// 192 kHz.
const int OUT_CAP = 512;
// A gap between clock pulses (or gates) longer than this restarts the period measurement.
const float MAX_PERIOD_S = 2.f;
// The half step while no period is known: a 16th at 120 BPM.
const float DEFAULT_HALF_STEP_S = 0.0625f;

const int PULSES_PER_STEP[] = {1, 2, 3, 4, 6, 12};
const int PULSES_PER_STEP_LEN = 6;

// The voice's semitone, folded by octaves into its range.
int foldSemitone(int s) {
	while (s > ORB_BASS_SEMITONE_MAX)
		s -= 12;
	while (s < ORB_BASS_SEMITONE_MIN)
		s += 12;
	return s;
}

// A short original line in pattern 1, so the sequencer plays something when first clocked.
orbseq::Pattern demoPattern() {
	// note, up, down, accent, slide, gate
	const uint8_t s[16][6] = {
		{0, 0, 0, 1, 0, 1}, {0, 0, 0, 0, 0, 1}, {0, 0, 0, 0, 0, 0}, {0, 1, 0, 0, 0, 1},
		{3, 0, 0, 0, 0, 1}, {0, 0, 0, 0, 1, 1}, {7, 0, 0, 0, 0, 1}, {0, 0, 0, 0, 0, 0},
		{0, 0, 0, 1, 0, 1}, {10, 0, 1, 0, 0, 1}, {0, 0, 0, 0, 0, 1}, {0, 1, 0, 0, 1, 1},
		{5, 0, 0, 0, 0, 1}, {0, 0, 0, 0, 0, 0}, {3, 0, 0, 1, 0, 1}, {7, 0, 0, 0, 1, 1},
	};
	orbseq::Pattern p;
	for (int i = 0; i < orbseq::STEPS; i++) {
		orbseq::Step& st = p.steps[i];
		st.note = s[i][0];
		st.up = s[i][1];
		st.down = s[i][2];
		st.accent = s[i][3];
		st.slide = s[i][4];
		st.gate = s[i][5];
	}
	return p;
}

orbseq::Pattern clipboard;
bool clipboardFull = false;

// A pitch 0..36 as a name, C1..C4.
std::string pitchName(int q) {
	static const char* names[12] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
	q = clamp(q, 0, orbrand::TOTAL_PITCHES - 1);
	return string::f("%s%d", names[q % 12], q / 12 + 1);
}

// The Random range knobs show note names.
struct PitchQuantity : ParamQuantity {
	std::string getDisplayValueString() override {
		return pitchName((int) std::round(getValue()));
	}
};

}  // namespace

struct OrbBassModule : Module, orbtheme::Themed {
	enum ParamId {
		TUNE_PARAM,
		CUTOFF_PARAM,
		RESO_PARAM,
		ENVMOD_PARAM,
		DECAY_PARAM,
		ACCENT_PARAM,
		WAVE_PARAM,
		SOUND_PARAM,
		MODE_PARAM,
		SHUFFLE_PARAM,
		RANDOM_PARAM,
		RAND_NOTES_PARAM,
		RAND_ACCENT_PARAM,
		RAND_SLIDE_PARAM,
		RAND_SLIDE_REST_PARAM,
		RAND_LOW_PARAM,
		RAND_HIGH_PARAM,
		RAND_ROOT_PARAM,
		RAND_SCALE_PARAM,
		PATTERN_SCALE_PARAM,
		COPY_PARAM,
		PASTE_PARAM,
		STEP_TARGET_PARAM,
		TEMPO_PARAM,  // after the others: the patches' param ids stay
		PARAMS_LEN
	};
	enum InputId {
		CUTOFF_INPUT,
		RESO_INPUT,
		ENVMOD_INPUT,
		DECAY_INPUT,
		ACCENT_INPUT,
		GATE_INPUT,
		VOCT_INPUT,
		ACC_INPUT,
		SLIDE_INPUT,
		CLOCK_INPUT,
		RESET_INPUT,
		RANDOM_INPUT,
		PATTERN_INPUT,
		ENUMS(STEP_INPUT, 16),
		LEN_INPUT,
		ENUMS(RAND_CV_INPUT, 8),  // NOTES, ACCENT, SLIDE, S.REST, LOW, HIGH, ROOT, SCALE
		SHUFFLE_INPUT,
		TUNE_INPUT,
		RUN_INPUT,  // last: the patches' input ids stay
		INPUTS_LEN
	};
	enum OutputId { OUT_OUTPUT, SEQ_GATE_OUTPUT, SEQ_VOCT_OUTPUT, SEQ_ACC_OUTPUT, CLOCK_OUTPUT, OUTPUTS_LEN };
	enum LightId { GATE_LIGHT, ACC_LIGHT, SLIDE_LIGHT, CLOCK_LIGHT, RANDOM_LIGHT, LIGHTS_LEN };

	OrbBass* voice = nullptr;

	dsp::SampleRateConverter<1> src;
	float inBuf[ORB_BASS_BLOCK] = {};
	int inPos = ORB_BASS_BLOCK;  // all consumed: the next refill renders a block
	float outBuf[OUT_CAP] = {};
	int outPos = 0;
	int outLen = 0;

	orbseq::Sequencer seq;
	int pulsesIndex = 0;  // into PULSES_PER_STEP
	// GATE mode: hold the voice's gate for at least half the period between gates, as
	// ReBirth's sequencer does. Without it short gates cut the Vintage sound to a click (its
	// amp closes in ~1 ms; the 2.0 sound's in ~23 ms).
	bool minGate = true;
	// the output's soft limiter (Limiter.hpp); off, the output is the voice times 5 V, raw
	bool limiter = true;

	dsp::SchmittTrigger gateTrigger, clockTrigger, resetTrigger, runTrigger, randomTrigger;
	dsp::BooleanTrigger randomButton, copyButton, pasteButton;
	dsp::PulseGenerator clockLight, randomLight;
	// the own clock while CLOCK is unpatched: the phase of its pulse, 0..1 (high below 0.5);
	// it starts with a pulse
	double clockPhase = 1.0;
	bool ownClock = false;
	orbrand::Rng rng;
	int64_t now = 0;
	int64_t lastGateRise = -1;
	int64_t minGateOffAt = 0;
	bool voiceGate = false;  // the GATE mode's gate as the voice has it
	bool lastSeqMode = false;
	bool lastRunning = true;  // RUN as of the last sample
	// RUN takes triggers that start and stop (as Impromptu's Clocked sends them), or a gate
	bool runGate = false;
	bool runState = true;  // on or off: the RUN key and RUN's triggers switch it
	// CLOCK's last pulse (-1: none yet) and the gap before it, in samples
	int64_t lastClockAt = -1;
	int64_t clockGap = 0;
	// the pattern keys: the key last pressed and the PATTERN CV's offset in patterns (whole
	// volts, with hysteresis); the selected pattern is their sum, modulo 32 (4 banks of 8)
	int patternKey = 0;
	int cvOffset = 0;
	int displayStyle = orbdisplay::COLORS;  // the step editor's colors (src/DisplayStyle.hpp)
	int keypadStyle = 0;  // the pattern keys: 0 classic keycaps, 1 display (the step editor's colors)
	// ReBirth songs (src/Rbs.hpp): which of the song's two 303s the patterns come from (0 #1,
	// 1 #2) and the song last loaded, which a change of 303 loads again
	int rbsSource = 0;
	std::string rbsPath;

	// what the last note-on played, for the lights and the SEQ outputs
	int lastSemitone = ORB_BASS_SEMITONE_C4;
	bool lastAccent = false;
	bool lastSlide = false;

	OrbBassModule() {
		config(PARAMS_LEN, INPUTS_LEN, OUTPUTS_LEN, LIGHTS_LEN);
		// ReBirth's defaults (tb303::DEFAULT_PARAMS); the controls run 0..127
		configParam(TUNE_PARAM, 0.f, 127.f, 64.f, "Tune");
		configParam(CUTOFF_PARAM, 0.f, 127.f, 20.f, "Cutoff");
		configParam(RESO_PARAM, 0.f, 127.f, 90.f, "Resonance");
		configParam(ENVMOD_PARAM, 0.f, 127.f, 20.f, "Env mod");
		configParam(DECAY_PARAM, 0.f, 127.f, 100.f, "Decay");
		configParam(ACCENT_PARAM, 0.f, 127.f, 64.f, "Accent");
		configParam(SHUFFLE_PARAM, 0.f, 127.f, 64.f, "Shuffle (patterns with SHUF on)");
		for (int p : {TUNE_PARAM, CUTOFF_PARAM, RESO_PARAM, ENVMOD_PARAM, DECAY_PARAM, ACCENT_PARAM,
			     SHUFFLE_PARAM})
			getParamQuantity(p)->snapEnabled = true;
		configSwitch(WAVE_PARAM, 0.f, 1.f, 0.f, "Waveform", {"Saw", "Square"});
		configSwitch(SOUND_PARAM, 0.f, 1.f, 0.f, "Sound", {"ReBirth 2.0", "Vintage"});
		configSwitch(MODE_PARAM, 0.f, 1.f, 0.f, "Mode",
			{"Gate (GATE, V/OCT, ACC, SLIDE inputs)", "Sequencer (CLOCK, RESET)"});

		configInput(TUNE_INPUT, "Tune CV (±10 V = ±127)");
		configInput(CUTOFF_INPUT, "Cutoff CV (±10 V = ±127)");
		configInput(RESO_INPUT, "Resonance CV (±10 V = ±127)");
		configInput(ENVMOD_INPUT, "Env mod CV (±10 V = ±127)");
		configInput(DECAY_INPUT, "Decay CV (±10 V = ±127)");
		configInput(ACCENT_INPUT, "Accent level CV (±10 V = ±127)");
		configInput(GATE_INPUT, "Gate (GATE mode)");
		configInput(VOCT_INPUT,
			"1V/octave: pitch in GATE mode, transpose in SEQ mode (0 V = C4, folded into C1..C4)");
		configInput(ACC_INPUT, "Accent gate (GATE mode, read at note-on)");
		configInput(SLIDE_INPUT, "Slide gate (GATE mode, read at note-on: this note slides into the next)");
		configInput(CLOCK_INPUT, "Clock (SEQ mode; unpatched, the TEMPO knob's)");
		// ReBirth's tempo range is 40..300 BPM; this goes lower, as ORB FX's
		configParam(TEMPO_PARAM, 20.f, 300.f, 120.f, "Tempo without a clock (CLOCK unpatched)", " BPM");
		getParamQuantity(TEMPO_PARAM)->displayPrecision = 5;
		configInput(RESET_INPUT, "Reset (SEQ mode: the next clock plays step 1)");
		configInput(RUN_INPUT,
			"Run (SEQ mode: each trigger switches it on or off, as the RUN key; or a gate, in the context menu). It also stops the TEMPO knob's clock");
		configButton(RANDOM_PARAM, "Randomize the pattern being edited");
		configInput(RANDOM_INPUT, "Randomize trigger (the pattern being edited)");
		configInput(PATTERN_INPUT,
			"Pattern CV (counted from the key last pressed: after A1, 0 V = A1, then one pattern per step of the WALK/DEFAULT switch; wraps after D8)");
		// DEFAULT: 1 V per pattern (eleven up to 10 V); WALK: 0.25 V, all 32 within 8 V, as ORB Walk sends them
		configSwitch(PATTERN_SCALE_PARAM, 0.f, 1.f, 0.f, "PATTERN CV scale",
			{"Default (1 V per pattern)", "ORB Walk (0.25 V per pattern, all 32)"});
		configButton(COPY_PARAM, "Copy the pattern being edited");
		configButton(PASTE_PARAM, "Paste into the pattern being edited");
		// what the step inputs set in the playing pattern, in the order of the editor's rows
		configSwitch(STEP_TARGET_PARAM, 0.f, 4.f, 0.f, "Step inputs set",
			{"Gate (the step plays)", "Up (an octave up)", "Down (an octave down)", "Accent", "Slide"});
		for (int i = 0; i < orbseq::STEPS; i++)
			configInput(STEP_INPUT + i, string::f("Step %d (above 0 V: on, 0 V or below: off; the switch says what)", i + 1));
		// orb-ui's Random defaults (tb303_editor.rs, RandomSettings)
		configParam(RAND_NOTES_PARAM, 0.f, 100.f, 75.f, "Random: steps that play a note", "%");
		configParam(RAND_ACCENT_PARAM, 0.f, 100.f, 25.f, "Random: notes with an accent", "%");
		configParam(RAND_SLIDE_PARAM, 0.f, 100.f, 20.f, "Random: notes that slide into the next", "%");
		configParam(RAND_SLIDE_REST_PARAM, 0.f, 100.f, 15.f,
			"Random: silent steps that are slide rests (hold the note)", "%");
		configParam<PitchQuantity>(RAND_LOW_PARAM, 0.f, 36.f, 12.f, "Random: lowest note");
		configParam<PitchQuantity>(RAND_HIGH_PARAM, 0.f, 36.f, 24.f, "Random: highest note");
		configSwitch(RAND_ROOT_PARAM, 0.f, 11.f, 0.f, "Random: scale root",
			{"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"});
		std::vector<std::string> scales;
		for (int sc = 0; sc < orbrand::SCALES; sc++)
			scales.push_back(orbrand::scaleName(sc));
		configSwitch(RAND_SCALE_PARAM, 0.f, orbrand::SCALES - 1, orbrand::MINOR, "Random: scale", scales);
		for (int p = RAND_NOTES_PARAM; p <= RAND_HIGH_PARAM; p++)
			getParamQuantity(p)->snapEnabled = true;
		configInput(SHUFFLE_INPUT, "Shuffle CV (±10 V = ±127)");
		configInput(LEN_INPUT, "Length of the playing pattern (0 V = 1 step ... 10 V = 16 steps)");
		{
			const char* names[8] = {"Random notes CV (±10 V = ±100 %)", "Random accent CV (±10 V = ±100 %)",
				"Random slide CV (±10 V = ±100 %)", "Random slide rests CV (±10 V = ±100 %)",
				"Random lowest note CV (1 V/octave)", "Random highest note CV (1 V/octave)",
				"Random scale root CV (1 V/octave: 1/12 V per semitone)", "Random scale CV (1 V per scale)"};
			for (int i = 0; i < 8; i++)
				configInput(RAND_CV_INPUT + i, names[i]);
		}

		configOutput(OUT_OUTPUT, "Audio (the voice's full scale is 5 V; soft limited to ±10 V)");
		configOutput(SEQ_GATE_OUTPUT, "Gate of the played notes");
		configOutput(SEQ_VOCT_OUTPUT, "1V/octave of the played notes (0 V = C4)");
		configOutput(SEQ_ACC_OUTPUT, "Accent of the played notes");
		configOutput(CLOCK_OUTPUT,
			"Clock: CLOCK's, or the TEMPO knob's while CLOCK is unpatched (pulses per step as in the context menu)");

		voice = orb_bass_new();
		src.setChannels(1);
		uint64_t t = (uint64_t) std::chrono::high_resolution_clock::now().time_since_epoch().count();
		rng = orbrand::Rng(t ^ ((uint64_t) (uintptr_t) this * 0x9e3779b97f4a7c15ULL));
		seq.patterns[0] = demoPattern();
	}

	~OrbBassModule() override {
		orb_bass_free(voice);
	}

	void onReset(const ResetEvent& e) override {
		Module::onReset(e);
		orb_bass_reset(voice);
		gateTrigger.reset();
		voiceGate = false;
		for (int p = 0; p < orbseq::PATTERNS; p++)
			seq.patterns[p] = orbseq::Pattern();
		seq.patterns[0] = demoPattern();
		seq.reset();
		seq.current = seq.pending = 0;
		patternKey = cvOffset = 0;
		pulsesIndex = 0;
		minGate = true;
		limiter = true;
		runGate = false;
		runState = true;
		rbsSource = 0;
		rbsPath.clear();
		clockPhase = 1.0;
	}

	// Replaces the 32 patterns with those of TB-303 #(rbsSource + 1) of the song at `path`, and
	// sets the TEMPO knob to the song's tempo and the SHUFFLE knob to its shuffle amount (a 1.x
	// song has none: the knob stays).
	// The selected pattern and the play position stay. False (patterns untouched) with the
	// reason in err when the file is not a ReBirth song.
	bool loadRbs(const std::string& path, std::string& err) {
		std::vector<uint8_t> data = system::readFile(path);
		if (data.empty()) {
			err = "cannot read the file";
			return false;
		}
		orbseq::Pattern pats[orbseq::PATTERNS];
		orbrbs::SongInfo info;
		if (!orbrbs::loadPatterns(data, rbsSource, pats, info, err))
			return false;
		for (int p = 0; p < orbseq::PATTERNS; p++)
			seq.patterns[p] = pats[p];
		if (info.shuffle >= 0)
			params[SHUFFLE_PARAM].setValue((float) info.shuffle);
		if (info.tempo > 0)
			params[TEMPO_PARAM].setValue(clamp(info.tempo / 1000.f, 20.f, 300.f));
		rbsPath = path;
		return true;
	}

	void onSampleRateChange(const SampleRateChangeEvent& e) override {
		src.setRates(ORB_BASS_SAMPLE_RATE, (int) std::round(e.sampleRate));
		seq.maxPulsePeriod = (int64_t) (e.sampleRate * MAX_PERIOD_S);
		seq.defaultHalfStep = (int64_t) (e.sampleRate * DEFAULT_HALF_STEP_S);
	}

	// A knob plus its CV, as the voice's 0..127 byte.
	uint8_t controlValue(int param, int input) {
		float v = params[param].getValue();
		if (input >= 0)
			v += inputs[input].getVoltage() / 10.f * 127.f;
		return (uint8_t) clamp((int) std::round(v), 0, ORB_BASS_PARAM_MAX);
	}

	void applyParams() {
		orb_bass_set_param(voice, ORB_BASS_TUNE, controlValue(TUNE_PARAM, TUNE_INPUT));
		orb_bass_set_param(voice, ORB_BASS_CUTOFF, controlValue(CUTOFF_PARAM, CUTOFF_INPUT));
		orb_bass_set_param(voice, ORB_BASS_RESONANCE, controlValue(RESO_PARAM, RESO_INPUT));
		orb_bass_set_param(voice, ORB_BASS_ENVMOD, controlValue(ENVMOD_PARAM, ENVMOD_INPUT));
		orb_bass_set_param(voice, ORB_BASS_DECAY, controlValue(DECAY_PARAM, DECAY_INPUT));
		orb_bass_set_param(voice, ORB_BASS_ACCENT, controlValue(ACCENT_PARAM, ACCENT_INPUT));
		orb_bass_set_param(voice, ORB_BASS_WAVEFORM, params[WAVE_PARAM].getValue() > 0.5f ? 1 : 0);
		orb_bass_set_vintage(voice, params[SOUND_PARAM].getValue() > 0.5f);
	}

	// The V/OCT input in semitones (0 V = 0).
	int voctSemitones() {
		float v = clamp(inputs[VOCT_INPUT].getVoltage(), -10.f, 10.f);
		return (int) std::round(v * 12.f);
	}

	void noteOn(int semitone, bool slide, bool accent, bool rest) {
		// the decay and the accent level are read at note-on
		applyParams();
		orb_bass_note_on(voice, semitone, slide, accent, rest);
		lastSemitone = semitone;
		lastSlide = slide;
		lastAccent = accent && !rest;
	}

	// Closes the voice's note, also a sliding one, whose note-off the voice skips: a rest on the
	// same note takes the slide back first.
	void closeNote() {
		if (lastSlide)
			noteOn(lastSemitone, false, lastAccent, true);
		orb_bass_note_off(voice);
	}

	// Refills outBuf with the next converted samples, rendering blocks as needed.
	void refill() {
		outPos = 0;
		outLen = 0;
		// a few rounds at most: the resampler may hold back the first samples
		for (int guard = 0; outLen == 0 && guard < 16; guard++) {
			if (inPos >= ORB_BASS_BLOCK) {
				applyParams();
				orb_bass_render_block(voice, inBuf);
				inPos = 0;
			}
			int inFrames = ORB_BASS_BLOCK - inPos;
			int outFrames = OUT_CAP;
			src.process(inBuf + inPos, 1, &inFrames, outBuf, 1, &outFrames);
			inPos += inFrames;
			outLen = outFrames;
		}
	}

	void processGateMode(const ProcessArgs& args) {
		gateTrigger.process(inputs[GATE_INPUT].getVoltage(), 0.1f, GATE_HIGH);
		bool high = gateTrigger.isHigh();
		bool rise = high && !gateWasHigh;
		gateWasHigh = high;
		if (rise) {
			int64_t period = lastGateRise >= 0 ? now - lastGateRise : 0;
			if (period > (int64_t) (args.sampleRate * MAX_PERIOD_S))
				period = 0;
			lastGateRise = now;
			minGateOffAt = now + (period > 0 ? period / 2 : (int64_t) (args.sampleRate * DEFAULT_HALF_STEP_S));
			// as ReBirth's sequencer, the gate closes before the next step
			if (voiceGate)
				orb_bass_note_off(voice);
			bool accent = inputs[ACC_INPUT].getVoltage() >= GATE_HIGH;
			bool slide = inputs[SLIDE_INPUT].getVoltage() >= GATE_HIGH;
			noteOn(foldSemitone(voctSemitones() + ORB_BASS_SEMITONE_C4), slide, accent, false);
			voiceGate = true;
		}
		else if (voiceGate && !high && (!minGate || now >= minGateOffAt)) {
			orb_bass_note_off(voice);
			voiceGate = false;
		}
	}
	bool gateWasHigh = false;

	// Whether a clock is patched to CLOCK and has stopped (two of its periods without a pulse).
	bool clockStandsStill() {
		return inputs[CLOCK_INPUT].isConnected()
			&& (lastClockAt < 0 || (clockGap > 0 && now - lastClockAt > 2 * clockGap));
	}

	void processSeqMode(bool clock, bool reset, bool running) {
		orbseq::Event ev[3];
		int n = seq.process(clock, reset, ev, running);
		for (int k = 0; k < n; k++) {
			if (ev[k].type == orbseq::Event::NOTE_ON) {
				const orbseq::Step& st = ev[k].step;
				int transpose = inputs[VOCT_INPUT].isConnected() ? voctSemitones() : 0;
				noteOn(foldSemitone(st.semitone() + transpose), st.slide, st.accent, !st.gate);
			}
			else if (ev[k].type == orbseq::Event::NOTE_OFF) {
				orb_bass_note_off(voice);
			}
		}
	}

	// A Random knob plus its CV: `perVolt` of the knob's units per volt.
	int randomValue(int i, float perVolt, int lo, int hi) {
		float v = params[RAND_NOTES_PARAM + i].getValue() + inputs[RAND_CV_INPUT + i].getVoltage() * perVolt;
		return clamp((int) std::round(v), lo, hi);
	}

	// The Random settings, the knobs with their CVs (also for the readout).
	orbrand::Settings randomSettings() {
		orbrand::Settings set;
		set.notes = randomValue(0, 10.f, 0, 100);
		set.accent = randomValue(1, 10.f, 0, 100);
		set.slide = randomValue(2, 10.f, 0, 100);
		set.slideRest = randomValue(3, 10.f, 0, 100);
		set.low = randomValue(4, 12.f, 0, orbrand::TOTAL_PITCHES - 1);
		set.high = randomValue(5, 12.f, 0, orbrand::TOTAL_PITCHES - 1);
		// the root wraps by octaves
		int root = (int) std::round(params[RAND_ROOT_PARAM].getValue() + inputs[RAND_CV_INPUT + 6].getVoltage() * 12.f);
		set.root = (root % 12 + 12) % 12;
		set.scale = randomValue(7, 1.f, 0, orbrand::SCALES - 1);
		return set;
	}

	// Fills the pattern being edited from the Random knobs.
	void randomize() {
		orbrand::Settings set = randomSettings();
		if (set.high < set.low)
			std::swap(set.low, set.high);
		orbrand::randomize(seq.patterns[seq.pending], set, rng);
		randomLight.trigger(0.1f);
	}

	// The step inputs: each patched one sets its step's gate, accent or slide in the playing
	// pattern, on while the voltage is above 0 V.
	void applyStepInputs() {
		if (inputs[LEN_INPUT].isConnected()) {
			float v = clamp(inputs[LEN_INPUT].getVoltage(), 0.f, 10.f);
			seq.patterns[seq.current].length = 1 + (int) std::round(v / 10.f * (orbseq::STEPS - 1));
		}
		int target = (int) std::round(params[STEP_TARGET_PARAM].getValue());
		orbseq::Pattern& p = seq.patterns[seq.current];
		for (int i = 0; i < orbseq::STEPS; i++) {
			if (!inputs[STEP_INPUT + i].isConnected())
				continue;
			uint8_t on = inputs[STEP_INPUT + i].getVoltage() > 0.f;
			orbseq::Step& s = p.steps[i];
			switch (target) {
				case 0: s.gate = on; break;
				// up and down exclude each other, as in the editor
				case 1: s.up = on; if (on) s.down = 0; break;
				case 2: s.down = on; if (on) s.up = 0; break;
				case 3: s.accent = on; break;
				default: s.slide = on; break;
			}
		}
	}

	void process(const ProcessArgs& args) override {
		now++;
		updatePattern();
		applyStepInputs();
		bool button = randomButton.process(params[RANDOM_PARAM].getValue() > 0.5f);
		bool trig = randomTrigger.process(inputs[RANDOM_INPUT].getVoltage(), 0.1f, GATE_HIGH);
		if (button || trig)
			randomize();
		// the pattern clipboard, shared with the context menu and every ORB Bass
		if (copyButton.process(params[COPY_PARAM].getValue() > 0.5f)) {
			clipboard = seq.patterns[seq.pending];
			clipboardFull = true;
		}
		if (pasteButton.process(params[PASTE_PARAM].getValue() > 0.5f) && clipboardFull)
			seq.patterns[seq.pending] = clipboard;
		bool seqMode = params[MODE_PARAM].getValue() > 0.5f;
		if (seqMode != lastSeqMode) {
			// whatever the old mode left open closes
			closeNote();
			voiceGate = false;
			seq.gateOut = false;
			lastSeqMode = seqMode;
		}

		bool reset = resetTrigger.process(inputs[RESET_INPUT].getVoltage(), 0.1f, GATE_HIGH);
		seq.pulsesPerStep = PULSES_PER_STEP[pulsesIndex];
		// RUN, while patched: a trigger starts or stops the sequencer, or a gate plays it while
		// high; it goes on where it stopped
		bool running;
		if (inputs[RUN_INPUT].isConnected()) {
			bool edge = runTrigger.process(inputs[RUN_INPUT].getVoltage(), 0.1f, GATE_HIGH);
			// a trigger while the patched clock stands still can only be a start, so the two
			// never end up the wrong way round
			if (edge)
				runState = clockStandsStill() || !runState;
			running = runState && (!runGate || runTrigger.isHigh());
		}
		else {
			runTrigger.reset();
			running = runState;
		}
		if (running != lastRunning) {
			lastRunning = running;
			if (!running) {
				seq.stop();
				if (seqMode)
					closeNote();
			}
		}
		bool clock, clockHigh;
		if (inputs[CLOCK_INPUT].isConnected()) {
			clock = clockTrigger.process(inputs[CLOCK_INPUT].getVoltage(), 0.1f, GATE_HIGH);
			clockHigh = clockTrigger.isHigh();
			if (clock) {
				clockGap = lastClockAt >= 0 ? now - lastClockAt : 0;
				lastClockAt = now;
			}
			ownClock = false;
		}
		else if (!running) {
			// the own clock stops too, and starts again with a pulse that plays a step
			ownClock = false;
			clockTrigger.reset();
			clock = clockHigh = false;
			seq.pulseCount = 0;
		}
		else {
			// the own clock: pulsesPerStep pulses per 16th at the TEMPO knob's tempo; it starts
			// (and RESET restarts it) with a pulse, so step 1 plays at once
			if (!ownClock || reset)
				clockPhase = 1.0;
			ownClock = true;
			clockTrigger.reset();
			double rate = params[TEMPO_PARAM].getValue() / 60.0 * 4.0 * seq.pulsesPerStep;
			clock = clockPhase >= 1.0;
			if (clock)
				clockPhase -= std::floor(clockPhase);
			clockHigh = clockPhase < 0.5;
			clockPhase += rate * args.sampleTime;
		}
		if (clock)
			clockLight.trigger(0.03f);
		outputs[CLOCK_OUTPUT].setVoltage(clockHigh ? 10.f : 0.f);
		seq.shuffle = controlValue(SHUFFLE_PARAM, SHUFFLE_INPUT);

		bool gate;
		if (seqMode) {
			processSeqMode(clock, reset, running);
			gate = seq.gateOut;
		}
		else {
			processGateMode(args);
			gate = voiceGate;
		}

		if (outPos >= outLen)
			refill();
		float y = outPos < outLen ? outBuf[outPos++] : 0.f;
		float out = y * orblimit::GAIN;
		outputs[OUT_OUTPUT].setVoltage(limiter ? orblimit::softLimit(out) : out);
		outputs[SEQ_GATE_OUTPUT].setVoltage(gate ? 10.f : 0.f);
		outputs[SEQ_VOCT_OUTPUT].setVoltage((lastSemitone - ORB_BASS_SEMITONE_C4) / 12.f);
		outputs[SEQ_ACC_OUTPUT].setVoltage(gate && lastAccent ? 10.f : 0.f);

		lights[GATE_LIGHT].setBrightness(gate ? 1.f : 0.f);
		lights[ACC_LIGHT].setBrightness(gate && lastAccent ? 1.f : 0.f);
		lights[SLIDE_LIGHT].setBrightness(lastSlide ? 1.f : 0.f);
		lights[CLOCK_LIGHT].setBrightness(clockLight.process(args.sampleTime) ? 1.f : 0.f);
		lights[RANDOM_LIGHT].setBrightness(randomLight.process(args.sampleTime) ? 1.f : 0.f);
	}

	// The PATTERN CV's offset: it moves a pattern once the voltage is 0.6 of a pattern past the
	// last whole one, so a CV near a boundary does not flicker between two patterns.
	void updatePattern() {
		if (inputs[PATTERN_INPUT].isConnected()) {
			float v = clamp(inputs[PATTERN_INPUT].getVoltage(), -10.f, 10.f) 
				/ (params[PATTERN_SCALE_PARAM].getValue() > 0.5f ? 0.25f : 1.f);
			if (std::fabs(v - cvOffset) > 0.6f)
				cvOffset = (int) std::round(v);
		}
		else {
			cvOffset = 0;
		}
		int p = ((patternKey + cvOffset) % orbseq::PATTERNS + orbseq::PATTERNS) % orbseq::PATTERNS;
		if (p != seq.pending)
			seq.selectPattern(p);
	}

	// A key press selects pattern `p` at the CV as it is now.
	void pressPatternKey(int p) {
		patternKey = ((p - cvOffset) % orbseq::PATTERNS + orbseq::PATTERNS) % orbseq::PATTERNS;
	}

	json_t* dataToJson() override {
		json_t* root = json_object();
		json_object_set_new(root, "pattern", json_integer(patternKey));
		json_object_set_new(root, "pulsesPerStep", json_integer(PULSES_PER_STEP[pulsesIndex]));
		json_object_set_new(root, "minGate", json_boolean(minGate));
		json_object_set_new(root, "runGate", json_boolean(runGate));
		json_object_set_new(root, "running", json_boolean(runState));
		json_object_set_new(root, "limiter", json_boolean(limiter));
		json_object_set_new(root, "display", json_integer(displayStyle));
		json_object_set_new(root, "keypad", json_integer(keypadStyle));
		json_object_set_new(root, "rbsSource", json_integer(rbsSource));
		json_object_set_new(root, "rbsPath", json_string(rbsPath.c_str()));
		themeToJson(root);
		json_t* pats = json_array();
		for (int p = 0; p < orbseq::PATTERNS; p++) {
			const orbseq::Pattern& pat = seq.patterns[p];
			json_t* pj = json_object();
			json_object_set_new(pj, "length", json_integer(pat.length));
			json_object_set_new(pj, "shuffle", json_boolean(pat.shuffle));
			json_t* steps = json_array();
			for (int i = 0; i < orbseq::STEPS; i++) {
				const orbseq::Step& s = pat.steps[i];
				json_t* sj = json_array();
				for (uint8_t b : {s.note, s.up, s.down, s.accent, s.slide, s.gate})
					json_array_append_new(sj, json_integer(b));
				json_array_append_new(steps, sj);
			}
			json_object_set_new(pj, "steps", steps);
			json_array_append_new(pats, pj);
		}
		json_object_set_new(root, "patterns", pats);
		return root;
	}

	void dataFromJson(json_t* root) override {
		json_t* pats = json_object_get(root, "patterns");
		for (int p = 0; p < orbseq::PATTERNS && pats; p++) {
			json_t* pj = json_array_get(pats, p);
			if (!pj)
				break;
			orbseq::Pattern pat;
			if (json_t* l = json_object_get(pj, "length"))
				pat.length = clamp((int) json_integer_value(l), 1, orbseq::STEPS);
			if (json_t* s = json_object_get(pj, "shuffle"))
				pat.shuffle = json_is_true(s);
			json_t* steps = json_object_get(pj, "steps");
			for (int i = 0; i < orbseq::STEPS && steps; i++) {
				json_t* sj = json_array_get(steps, i);
				if (!sj)
					break;
				uint8_t b[6] = {};
				for (int k = 0; k < 6; k++)
					b[k] = (uint8_t) clamp((int) json_integer_value(json_array_get(sj, k)), 0, 1);
				b[0] = (uint8_t) clamp((int) json_integer_value(json_array_get(sj, 0)), 0, 12);
				orbseq::Step& s = pat.steps[i];
				s.note = b[0];
				s.up = b[1];
				s.down = b[2];
				s.accent = b[3];
				s.slide = b[4];
				s.gate = b[5];
			}
			seq.patterns[p] = pat;
		}
		if (json_t* p = json_object_get(root, "pattern")) {
			patternKey = clamp((int) json_integer_value(p), 0, orbseq::PATTERNS - 1);
			seq.current = seq.pending = patternKey;
		}
		if (json_t* pp = json_object_get(root, "pulsesPerStep")) {
			int v = (int) json_integer_value(pp);
			for (int i = 0; i < PULSES_PER_STEP_LEN; i++)
				if (PULSES_PER_STEP[i] == v)
					pulsesIndex = i;
		}
		if (json_t* r = json_object_get(root, "runGate"))
			runGate = json_is_true(r);
		if (json_t* r = json_object_get(root, "running"))
			runState = json_is_true(r);
		if (json_t* l = json_object_get(root, "limiter"))
			limiter = json_is_true(l);
		if (json_t* d = json_object_get(root, "display"))
			displayStyle = clamp((int) json_integer_value(d), 0, orbdisplay::STYLES - 1);
		if (json_t* k = json_object_get(root, "keypad"))
			keypadStyle = clamp((int) json_integer_value(k), 0, 1);
		if (json_t* r = json_object_get(root, "rbsSource"))
			rbsSource = clamp((int) json_integer_value(r), 0, 1);
		if (json_t* r = json_object_get(root, "rbsPath"))
			rbsPath = json_string_value(r) ? json_string_value(r) : "";
		themeFromJson(root);
		if (json_t* m = json_object_get(root, "minGate"))
			minGate = json_is_true(m);
	}
};

// The panel layout in millimetres (54 HP), shared by the widgets, the labels and the editor.
namespace layout {
const float PANEL_W = 294.64f;  // 58 HP
// the voice, left
const float COL3[3] = {11.f, 30.48f, 49.96f};
const float COL4[4] = {8.5f, 22.5f, 38.5f, 52.5f};
const float KNOB_ROW1 = 27.f;
const float KNOB_ROW2 = 46.f;
const float SWITCH_ROW = 62.f;
const float CV_ROW1 = 79.5f;
const float CV_ROW2 = 94.5f;
const float GATE_ROW = 112.f;
// the pattern keypad, between the voice and the sequencer: keys 1-8 in two rows of four, banks
// A-D under them, RUN, SHUF and CLR under those, the PATTERN CV at the bottom
const float PAD_CX = 81.16f;
const float KEY = 7.4f;
const float KEY_X[4] = {67.66f, 76.66f, 85.66f, 94.66f};
const float BANK_Y = 41.f;
const float KEY_Y[2] = {20.f, 30.f};
const float FUNC_Y = 55.f;
const float PAD_TOP = 13.2f, PAD_BOTTOM = 61.8f, PAD_LEFT = 62.9f, PAD_RIGHT = 99.42f;
// the keys' wells in the panel (res/OrbBass.svg): x, y, w, h of the numbers and banks, of RUN/SHUF/CLR
const float WELLS[2][4] = {{62.9f, 14.5f, 36.52f, 32.2f}, {62.9f, 49.4f, 36.52f, 11.2f}};
const float PATCV_Y = 80.5f;
const float PATCV_X = 72.f, PATSW_X = 89.f;  // the CV and its scale switch
const float CLIP_Y = 103.f;  // COPY and PASTE under them
const float OUT_Y = 117.f, OUT_X = 88.f;  // the audio output under them, its label left of it
// the sequencer, right of the keypad
const float SEQ_DX = 40.64f;  // the keypad's width: everything right of it moved by it
const float TOP_ROW = 13.f;
// the transport row: SEQ/GATE, then 10.6 mm apart CLOCK, TEMPO, RUN, RESET, SHUFFLE, its CV, LEN
const float MODE_X = 107.8f;
const float CLOCK_X = 117.4f;
const float TEMPO_X = 128.f;  // the own clock's tempo, while CLOCK is unpatched
const float RUN_X = 138.6f;
const float RESET_X = 149.2f;
const float SHUFFLE_X = 159.8f;
const float SHUFFLE_CV_X = 170.4f;  // the shuffle's CV
const float LEN_X = 181.f;  // the playing pattern's length CV
const float SEQ_OUT_X[3] = {168.f + SEQ_DX, 181.f + SEQ_DX, 194.f + SEQ_DX};
// the step editor's grid
const float GRID_X = 77.f + SEQ_DX;
const float COL_W = 7.6f;
const float LABEL_X = 70.5f + SEQ_DX;
const float EDITOR_X = 64.f + SEQ_DX;  // the editor widget's left edge
const float LEN_Y = 23.f, LEN_H = 4.5f;
const float NOTE_Y = 29.5f, NOTE_H = 3.8f;  // 13 rows, the high C on top
const float FLAG_Y = 80.5f, FLAG_H = 4.4f;  // GATE, UP, DOWN, ACC, SLIDE
// the step CV inputs under the grid, in two staggered rows (odd steps above), and their switch
const float STEP_ROW[2] = {110.3f, 119.5f};
// the selector of what they set: five rows left of them
const float STEP_SEL_X = 104.2f, STEP_SEL_Y = 106.6f, STEP_SEL_W = 12.6f, STEP_SEL_ROW = 3.4f;
const int FLAGS = 5;
// the Random section, right
const float RAND_CX = 228.6f + SEQ_DX;
const float RAND_X[2] = {217.f + SEQ_DX, 240.f + SEQ_DX};
const float RAND_TOP = 23.f;
const float RAND_ROWS[4] = {42.f, 62.f, 82.f, 102.f};
const float CLOCK_OUT_Y = 118.5f;  // the clock output, under the Random section
const float RAND_PAIR_DX = 5.4f;  // each knob and its CV either side of RAND_X
}  // namespace layout

std::shared_ptr<window::Font> panelFont() {
	return APP->window->loadFont(asset::system("res/fonts/ShareTechMono-Regular.ttf"));
}

const NVGcolor TEXT = nvgRGB(0xd8, 0xd8, 0xd8);
const NVGcolor ORANGE = nvgRGB(0xf2, 0x8a, 0x2e);

// The provisional panel's labels, drawn with Rack's own font (Rack's SVG renderer draws no
// text). The final skins will carry their lettering in the SVG.
struct PanelLabels : TransparentWidget {
	struct Label {
		float x, y, size;
		const char* text;
		bool bright;
	};
	std::vector<Label> labels;
	engine::Module* module = nullptr;

	void add(float x, float y, const char* text, float size = 8.f, bool bright = false) {
		labels.push_back({x, y, size, text, bright});
	}

	void draw(const DrawArgs& args) override {
		std::shared_ptr<window::Font> font = panelFont();
		if (!font)
			return;
		nvgFontFaceId(args.vg, font->handle);
		nvgTextAlign(args.vg, NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE);
		for (const Label& l : labels) {
			nvgFontSize(args.vg, l.size);
			nvgFillColor(args.vg, orbtheme::labelColor(module, "OrbBass", l.x, l.y, l.bright));
			nvgText(args.vg, mm2px(l.x), mm2px(l.y), l.text, nullptr);
		}
	}
};

// The step editor: the length row, a one-octave piano
// roll and the GATE/UP/DOWN/ACC/SLIDE rows, 16 columns. Drawn and clicked in panel millimetres.
struct StepEditor : OpaqueWidget {
	OrbBassModule* module = nullptr;
	// a pattern to show in the module browser, where there is no module
	orbseq::Pattern preview = demoPattern();

	static void rect(NVGcontext* vg, float x, float y, float w, float h, NVGcolor c) {
		nvgBeginPath(vg);
		nvgRoundedRect(vg, mm2px(x), mm2px(y), mm2px(w), mm2px(h), mm2px(0.5f));
		nvgFillColor(vg, c);
		nvgFill(vg);
	}

	static void text(NVGcontext* vg, float x, float y, float size, NVGcolor c, const char* s) {
		nvgFontSize(vg, size);
		nvgFillColor(vg, c);
		nvgText(vg, mm2px(x), mm2px(y), s, nullptr);
	}

	orbseq::Pattern* pattern() {
		return module ? &module->seq.patterns[module->seq.pending] : &preview;
	}

	// An LED: its halo, then the lit face. The halo follows Rack's "Light bloom" setting
	// (settings::haloBrightness, 0..1, 0.25 by default) as Rack's own lights do: none at 0,
	// stronger and wider as it rises, added to what is under it (screen blend).
	static void led(NVGcontext* vg, float x, float y, float w, float h, NVGcolor c) {
		float bloom = settings::haloBrightness;
		if (bloom > 0.f) {
			float g = 0.6f + 3.f * bloom;  // the halo's reach, mm: 1.35 at the default
			nvgBeginPath(vg);
			nvgRect(vg, mm2px(x - g), mm2px(y - g), mm2px(w + 2 * g), mm2px(h + 2 * g));
			NVGcolor inner = c;
			inner.a = std::min(1.f, 1.8f * bloom);  // 0.45 at the default
			NVGcolor outer = c;
			outer.a = 0.f;
			nvgFillPaint(vg, nvgBoxGradient(vg, mm2px(x), mm2px(y), mm2px(w), mm2px(h), mm2px(0.8f),
				mm2px(2 * g), inner, outer));
			nvgGlobalCompositeBlendFunc(vg, NVG_ONE_MINUS_DST_COLOR, NVG_ONE);
			nvgFill(vg);
			nvgGlobalCompositeOperation(vg, NVG_SOURCE_OVER);
		}
		rect(vg, x, y, w, h, c);
	}

	void draw(const DrawArgs& args) override {
		paint(args.vg, false);
		Widget::draw(args);
	}

	// Layer 1 is Rack's light layer: it is not dimmed with the room brightness, so the lit
	// steps, the playhead and the active buttons glow in the dark.
	void drawLayer(const DrawArgs& args, int layer) override {
		if (layer == 1)
			paint(args.vg, true);
		Widget::drawLayer(args, layer);
	}

	// The panel part (`lit` false: frames, labels, unlit cells) or the light part.
	void paint(NVGcontext* vg, bool lit) {
		using namespace layout;
		std::shared_ptr<window::Font> font = panelFont();
		if (!font)
			return;
		// draw in panel coordinates
		nvgSave(vg);
		nvgTranslate(vg, -box.pos.x, -box.pos.y);
		nvgFontFaceId(vg, font->handle);
		nvgTextAlign(vg, NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE);
		const orbseq::Pattern& p = *pattern();
		int pos = module && module->params[OrbBassModule::MODE_PARAM].getValue() > 0.5f
			? module->seq.pos : -1;
		// the display style (context menu): the editor's own colors, or one color in shades
		#ifdef ORB_SCREENSHOT_DISPLAY
		int style = module ? module->displayStyle : ORB_SCREENSHOT_DISPLAY;
#else
		int style = module ? module->displayStyle : orbdisplay::COLORS;
#endif
		bool mono = orbdisplay::mono(style);
		auto hue = [&](float shade) { return orbdisplay::hue(style, shade); };
		const NVGcolor TEXT = mono ? hue(0.8f) : ::TEXT;
		const NVGcolor TEXT_DIM = mono ? hue(0.5f) : nvgRGB(0x90, 0x90, 0x90);
		const NVGcolor ORANGE = mono ? hue(1.f) : ::ORANGE;
		const NVGcolor PLAYING = mono ? nvgLerpRGBA(hue(1.f), nvgRGB(0xff, 0xff, 0xff), 0.4f) : nvgRGB(0xff, 0xc0, 0x70);
		NVGcolor glow = ORANGE;
		glow.a = 0x30 / 255.f;
		const NVGcolor CELL = mono ? hue(0.17f) : nvgRGB(0x30, 0x32, 0x3a);
		const NVGcolor CELL_BLACK = mono ? hue(0.11f) : nvgRGB(0x1f, 0x20, 0x25);
		const NVGcolor CELL_OUT = mono ? hue(0.07f) : nvgRGB(0x1a, 0x1a, 0x1e);
		const NVGcolor LEN_IN = mono ? hue(0.26f) : nvgRGB(0x4a, 0x4d, 0x58);
		const NVGcolor LEN_OUT = mono ? hue(0.12f) : nvgRGB(0x26, 0x27, 0x2c);
		const NVGcolor REST = mono ? hue(0.38f) : nvgRGB(0x6a, 0x5a, 0x4a);
		const NVGcolor REST_OUT = mono ? hue(0.26f) : nvgRGB(0x50, 0x44, 0x3a);
		const NVGcolor INK = nvgRGB(0x10, 0x10, 0x10);
		if (!lit && mono) {
			// the tinted glass under the editor's plate
			nvgBeginPath(vg);
			nvgRoundedRect(vg, mm2px(EDITOR_X - 1.f), mm2px(LEN_Y - 1.2f), mm2px(GRID_X + orbseq::STEPS * COL_W + 2.1f - EDITOR_X),
				mm2px(FLAG_Y + FLAGS * FLAG_H - LEN_Y + 2.f), mm2px(1.5f));
			nvgFillColor(vg, orbdisplay::glass(style));
			nvgFill(vg);
		}
		char num[4];

		// the length row: step numbers, click sets the length; the playing step lights up
		if (!lit)
			text(vg, LABEL_X, LEN_Y + LEN_H / 2, 6.5f, TEXT, "LEN");
		for (int i = 0; i < orbseq::STEPS; i++) {
			float x = GRID_X + i * COL_W;
			snprintf(num, sizeof(num), "%d", i + 1);
			if (!lit) {
				rect(vg, x + 0.4f, LEN_Y, COL_W - 0.8f, LEN_H,
					i < p.length ? LEN_IN : LEN_OUT);
				if (i != pos)
					text(vg, x + COL_W / 2, LEN_Y + LEN_H / 2, 6.f, TEXT, num);
			}
			else if (i == pos) {
				led(vg, x + 0.4f, LEN_Y, COL_W - 0.8f, LEN_H, ORANGE);
				text(vg, x + COL_W / 2, LEN_Y + LEN_H / 2, 6.f, INK, num);
			}
		}

		// the playhead: a faint glow down the playing column
		if (lit && pos >= 0) {
			float x = GRID_X + pos * COL_W;
			nvgBeginPath(vg);
			nvgRoundedRect(vg, mm2px(x + 0.2f), mm2px(NOTE_Y), mm2px(COL_W - 0.4f),
				mm2px(FLAG_Y + FLAGS * FLAG_H - NOTE_Y), mm2px(0.6f));
			nvgFillColor(vg, glow);
			nvgFill(vg);
		}

		// the piano roll
		static const char* NAMES[13] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B", "C"};
		static const bool BLACK[13] = {0, 1, 0, 1, 0, 0, 1, 0, 1, 0, 1, 0, 0};
		for (int r = 0; r < 13; r++) {
			int note = 12 - r;
			float y = NOTE_Y + r * NOTE_H;
			if (!lit)
				text(vg, LABEL_X, y + NOTE_H / 2, 6.f, BLACK[note] ? TEXT_DIM : TEXT, NAMES[note]);
			for (int i = 0; i < orbseq::STEPS; i++) {
				float x = GRID_X + i * COL_W;
				bool in = i < p.length;
				const orbseq::Step& s = p.steps[i];
				bool here = s.note == note;
				if (!lit) {
					rect(vg, x + 0.3f, y + 0.3f, COL_W - 0.6f, NOTE_H - 0.6f,
						!in ? CELL_OUT : BLACK[note] ? CELL_BLACK : CELL);
					// rests (gray: a slide rest holds the note) and steps past the length stay unlit
					if (here && !(s.gate && in))
						rect(vg, x + 0.9f, y + 0.8f, COL_W - 1.8f, NOTE_H - 1.6f,
							in ? REST : REST_OUT);
				}
				else if (here && s.gate && in) {
					led(vg, x + 0.9f, y + 0.8f, COL_W - 1.8f, NOTE_H - 1.6f,
						i == pos ? PLAYING : ORANGE);
				}
			}
		}

		// the flag rows
		static const char* FLAG_NAMES[FLAGS] = {"GATE", "UP", "DOWN", "ACC", "SLIDE"};
		static const NVGcolor OWN_FLAG_COLORS[FLAGS] = {
			nvgRGB(0xe0, 0x40, 0x30), nvgRGB(0x40, 0xa0, 0xe0), nvgRGB(0x40, 0xa0, 0xe0),
			nvgRGB(0xf0, 0xd0, 0x30), nvgRGB(0x50, 0xd0, 0x70)};
		static const float FLAG_SHADES[FLAGS] = {1.f, 0.8f, 0.8f, 0.9f, 0.7f};
		NVGcolor FLAG_COLORS[FLAGS];
		for (int f = 0; f < FLAGS; f++)
			FLAG_COLORS[f] = mono ? hue(FLAG_SHADES[f]) : OWN_FLAG_COLORS[f];
		for (int f = 0; f < FLAGS; f++) {
			float y = FLAG_Y + f * FLAG_H;
			if (!lit)
				text(vg, LABEL_X, y + FLAG_H / 2, 6.f, TEXT, FLAG_NAMES[f]);
			for (int i = 0; i < orbseq::STEPS; i++) {
				float x = GRID_X + i * COL_W;
				bool in = i < p.length;
				bool on = flag(p.steps[i], f);
				if (!lit) {
					rect(vg, x + 0.4f, y + 0.4f, COL_W - 0.8f, FLAG_H - 0.8f, in ? CELL : CELL_OUT);
					if (on && !in)
						rect(vg, x + 1.4f, y + 1.2f, COL_W - 2.8f, FLAG_H - 2.4f,
							nvgLerpRGBA(FLAG_COLORS[f], CELL_OUT, 0.6f));
				}
				else if (on && in) {
					led(vg, x + 1.4f, y + 1.2f, COL_W - 2.8f, FLAG_H - 2.4f, FLAG_COLORS[f]);
				}
			}
		}
		nvgRestore(vg);
	}

	static bool flag(const orbseq::Step& s, int f) {
		switch (f) {
			case 0: return s.gate;
			case 1: return s.up;
			case 2: return s.down;
			case 3: return s.accent;
			default: return s.slide;
		}
	}

	void onButton(const ButtonEvent& e) override {
		using namespace layout;
		if (e.action != GLFW_PRESS || e.button != GLFW_MOUSE_BUTTON_LEFT || !module) {
			OpaqueWidget::onButton(e);
			return;
		}
		// e.pos is relative to the widget: back to panel millimetres
		float xmm = (e.pos.x + box.pos.x) * MM_PER_IN / SVG_DPI;
		float ymm = (e.pos.y + box.pos.y) * MM_PER_IN / SVG_DPI;
		int col = (int) std::floor((xmm - GRID_X) / COL_W);
		if (col < 0 || col >= orbseq::STEPS) {
			OpaqueWidget::onButton(e);
			return;
		}
		orbseq::Sequencer& seq = module->seq;
		orbseq::Pattern& p = seq.patterns[seq.pending];
		orbseq::Step& s = p.steps[col];
		bool handled = true;
		if (ymm >= LEN_Y && ymm < LEN_Y + LEN_H) {
			p.length = col + 1;
		}
		else if (ymm >= NOTE_Y && ymm < NOTE_Y + 13 * NOTE_H) {
			int note = 12 - (int) ((ymm - NOTE_Y) / NOTE_H);
			if (s.note == note && s.gate)
				s.gate = 0;  // a second click on the note makes it a rest
			else {
				s.note = (uint8_t) note;
				s.gate = 1;
			}
		}
		else if (ymm >= FLAG_Y && ymm < FLAG_Y + FLAGS * FLAG_H) {
			int f = (int) ((ymm - FLAG_Y) / FLAG_H);
			switch (f) {
				case 0: s.gate = !s.gate; break;
				case 1: s.up = !s.up; if (s.up) s.down = 0; break;
				case 2: s.down = !s.down; if (s.down) s.up = 0; break;
				case 3: s.accent = !s.accent; break;
				default: s.slide = !s.slide; break;
			}
		}
		else {
			handled = false;
		}
		if (handled)
			e.consume(this);
		else
			OpaqueWidget::onButton(e);
	}
};

// The pattern keypad, after OpenRB-338's: keys 1-8 in two rows of four, banks A-D under them, RUN,
// SHUF and CLR under those (RUN lit while the sequencer runs). Pressing a bank keeps the pattern's number. The selected pattern's key is lit red; a red bar under a key marks the
// pattern still playing until the selected one takes over at the end of the bar. Drawn in
// panel millimetres; the keys keep their own colors on every panel, in their dark wells.
// In the display style (context menu) the keys are flat cells in the step editor's colors, the
// wells its glass.
struct PatternKeypad : OpaqueWidget {
	OrbBassModule* module = nullptr;
	int pressed = -1;  // the key under the mouse button, for its pushed-in look (see keyPos)

	// the keys: 0-7 the pattern numbers of the bank, 8-11 the banks A-D, 12 SHUF, 13 CLR, 14 RUN
	static const int BANK_KEY = orbseq::PER_BANK, SHUF_KEY = BANK_KEY + orbseq::BANKS, CLR_KEY = SHUF_KEY + 1,
		RUN_KEY = SHUF_KEY + 2, KEYS = SHUF_KEY + 3;

	static Vec keyPos(int k) {
		using namespace layout;
		if (k < BANK_KEY)
			return Vec(KEY_X[k % 4], KEY_Y[k / 4]);
		if (k < SHUF_KEY)
			return Vec(KEY_X[k - BANK_KEY], BANK_Y);
		// RUN, SHUF, CLR in the middle of the last row
		float step = KEY_X[1] - KEY_X[0];
		return Vec(PAD_CX + (k == RUN_KEY ? -step : k == SHUF_KEY ? 0.f : step), FUNC_Y);
	}

	static int keyAt(Vec mm) {
		using namespace layout;
		for (int k = 0; k < KEYS; k++) {
			Vec c = keyPos(k);
			if (std::fabs(mm.x - c.x) <= KEY / 2 && std::fabs(mm.y - c.y) <= KEY / 2)
				return k;
		}
		return -1;
	}

	static void keycap(NVGcontext* vg, Vec c, bool lit, bool down) {
		using namespace layout;
		float h = KEY / 2;
		float x = mm2px(c.x - h), y = mm2px(c.y - h + (down ? 0.25f : 0.f)), w = mm2px(KEY);
		float r = mm2px(0.9f);
		if (!lit) {
			// its shadow in the well
			nvgBeginPath(vg);
			nvgRoundedRect(vg, x, y + mm2px(down ? 0.2f : 0.5f), w, w, r);
			nvgFillColor(vg, nvgRGBA(0, 0, 0, 0x90));
			nvgFill(vg);
		}
		nvgBeginPath(vg);
		nvgRoundedRect(vg, x, y, w, w, r);
		NVGcolor top = lit ? nvgRGB(0xff, 0xf6, 0xf3) : nvgRGB(0xff, 0xff, 0xff);
		NVGcolor mid = lit ? nvgRGB(0xff, 0xc9, 0xbf) : nvgRGB(0xe4, 0xe6, 0xe8);
		NVGcolor bottom = lit ? nvgRGB(0xff, 0x8c, 0x7c) : nvgRGB(0xb8, 0xbc, 0xc1);
		if (down) {
			top = nvgLerpRGBA(top, mid, 0.5f);
			bottom = nvgLerpRGBA(bottom, nvgRGB(0x80, 0x80, 0x80), 0.15f);
		}
		nvgFillPaint(vg, nvgLinearGradient(vg, x, y, x, y + w * 0.5f, top, mid));
		nvgFill(vg);
		nvgBeginPath(vg);
		nvgRoundedRect(vg, x, y + w * 0.5f, w, w * 0.5f, r);
		nvgFillPaint(vg, nvgLinearGradient(vg, x, y + w * 0.5f, x, y + w, mid, bottom));
		nvgFill(vg);
		// the highlight band across the top
		nvgBeginPath(vg);
		nvgRoundedRect(vg, x + mm2px(0.5f), y + mm2px(0.35f), w - mm2px(1.f), mm2px(1.4f), mm2px(0.6f));
		nvgFillColor(vg, nvgRGBA(0xff, 0xff, 0xff, lit ? 0x70 : 0x90));
		nvgFill(vg);
		nvgBeginPath(vg);
		nvgRoundedRect(vg, x, y, w, w, r);
		nvgStrokeColor(vg, lit ? nvgRGB(0xe5, 0x3b, 0x2d) : nvgRGB(0x5d, 0x61, 0x66));
		nvgStrokeWidth(vg, mm2px(0.25f));
		nvgStroke(vg);
	}

	static void glow(NVGcontext* vg, Vec c) {
		using namespace layout;
		float bloom = settings::haloBrightness;
		if (bloom <= 0.f)
			return;
		float h = KEY / 2, g = 0.6f + 3.f * bloom;
		nvgBeginPath(vg);
		nvgRect(vg, mm2px(c.x - h - g), mm2px(c.y - h - g), mm2px(KEY + 2 * g), mm2px(KEY + 2 * g));
		NVGcolor inner = nvgRGBAf(1.f, 0.23f, 0.18f, std::min(1.f, 1.8f * bloom));
		NVGcolor outer = inner;
		outer.a = 0.f;
		nvgFillPaint(vg, nvgBoxGradient(vg, mm2px(c.x - h), mm2px(c.y - h), mm2px(KEY), mm2px(KEY),
			mm2px(0.9f), mm2px(2 * g), inner, outer));
		nvgGlobalCompositeBlendFunc(vg, NVG_ONE_MINUS_DST_COLOR, NVG_ONE);
		nvgFill(vg);
		nvgGlobalCompositeOperation(vg, NVG_SOURCE_OVER);
	}

	// The display style's colors: the step editor's own (dark cells, orange), or its one color.
	struct Screen {
		int style;
		NVGcolor cell, cellText, lit, litText, playing;
	};

	Screen screen() const {
#ifdef ORB_SCREENSHOT_DISPLAY
		int style = module ? module->displayStyle : ORB_SCREENSHOT_DISPLAY;
#else
		int style = module ? module->displayStyle : orbdisplay::COLORS;
#endif
		if (!orbdisplay::mono(style))
			return {style, nvgRGB(0x30, 0x32, 0x3a), nvgRGB(0x90, 0x90, 0x90), ORANGE, nvgRGB(0x10, 0x10, 0x10),
				nvgRGB(0xff, 0xc0, 0x70)};
		auto hue = [&](float shade) { return orbdisplay::hue(style, shade); };
		return {style, hue(0.17f), hue(0.6f), hue(1.f), nvgRGB(0x10, 0x10, 0x10),
			nvgLerpRGBA(hue(1.f), nvgRGB(0xff, 0xff, 0xff), 0.4f)};
	}

	// a key as a flat cell of the display, its halo when lit
	static void cell(NVGcontext* vg, const Screen& s, Vec c, bool lit, bool down) {
		using namespace layout;
		float h = KEY / 2 - 0.3f;
		if (lit) {
			float bloom = settings::haloBrightness;
			if (bloom > 0.f) {
				float g = 0.6f + 3.f * bloom;
				nvgBeginPath(vg);
				nvgRect(vg, mm2px(c.x - h - g), mm2px(c.y - h - g), mm2px(2 * h + 2 * g), mm2px(2 * h + 2 * g));
				NVGcolor inner = s.lit;
				inner.a = std::min(1.f, 1.8f * bloom);
				NVGcolor outer = s.lit;
				outer.a = 0.f;
				nvgFillPaint(vg, nvgBoxGradient(vg, mm2px(c.x - h), mm2px(c.y - h), mm2px(2 * h), mm2px(2 * h),
					mm2px(0.6f), mm2px(2 * g), inner, outer));
				nvgGlobalCompositeBlendFunc(vg, NVG_ONE_MINUS_DST_COLOR, NVG_ONE);
				nvgFill(vg);
				nvgGlobalCompositeOperation(vg, NVG_SOURCE_OVER);
			}
		}
		NVGcolor f = lit ? s.lit : s.cell;
		if (down)
			f = nvgLerpRGBA(f, nvgRGB(0xff, 0xff, 0xff), 0.15f);
		nvgBeginPath(vg);
		nvgRoundedRect(vg, mm2px(c.x - h), mm2px(c.y - h), mm2px(2 * h), mm2px(2 * h), mm2px(0.6f));
		nvgFillColor(vg, f);
		nvgFill(vg);
	}

	static void ink(NVGcontext* vg, Vec c, bool lit, float size, const char* s) {
		nvgFontSize(vg, size);
		nvgFillColor(vg, lit ? nvgRGB(0xa8, 0x25, 0x1b) : nvgRGB(0x3c, 0x40, 0x46));
		nvgText(vg, mm2px(c.x), mm2px(c.y + 0.3f), s, nullptr);
	}

	void draw(const DrawArgs& args) override {
		paint(args.vg, false);
		Widget::draw(args);
	}

	void drawLayer(const DrawArgs& args, int layer) override {
		if (layer == 1)
			paint(args.vg, true);
		Widget::drawLayer(args, layer);
	}

	// The keys as they are (`lit` false), or the lit keys over them in the light layer.
	void paint(NVGcontext* vg, bool lit) {
		std::shared_ptr<window::Font> font = panelFont();
		if (!font)
			return;
		nvgSave(vg);
		nvgTranslate(vg, -box.pos.x, -box.pos.y);
		nvgFontFaceId(vg, font->handle);
		nvgTextAlign(vg, NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE);
		int pending = module ? module->seq.pending : 0;
		int current = module ? module->seq.current : 0;
		bool shuffle = module && module->seq.patterns[pending].shuffle;
		bool running = !module || module->lastRunning;
		bool flat = module && module->keypadStyle == 1;
		Screen scr = screen();
		if (flat && !lit) {
			// the wells as the display's glass (a one-color style's tint, with its scan lines)
			for (const float* w : layout::WELLS)
				orbdisplay::glassScreen(vg, scr.style, w[0], w[1], w[2], w[3]);
		}
		char num[4];
		for (int k = 0; k < KEYS; k++) {
			Vec c = keyPos(k);
			bool on = k < BANK_KEY ? k == pending % orbseq::PER_BANK
				: k < SHUF_KEY ? k - BANK_KEY == pending / orbseq::PER_BANK
				: k == SHUF_KEY ? shuffle
				: k == RUN_KEY && running;
			bool down = k == pressed;
			if (on != lit)
				continue;
			const char* label = num;
			float size = 11.f;
			if (k < BANK_KEY)
				snprintf(num, sizeof(num), "%d", k + 1);
			else if (k < SHUF_KEY) {
				snprintf(num, sizeof(num), "%c", 'A' + k - BANK_KEY);
				size = 10.f;
			}
			else {
				label = k == SHUF_KEY ? "SHUF" : k == CLR_KEY ? "CLR" : "RUN";
				size = 6.5f;
			}
			if (flat) {
				cell(vg, scr, c, on, down);
				nvgFontSize(vg, size);
				nvgFillColor(vg, on ? scr.litText : scr.cellText);
				nvgText(vg, mm2px(c.x), mm2px(c.y + 0.3f), label, nullptr);
				continue;
			}
			if (lit)
				glow(vg, c);
			keycap(vg, c, on, down);
			ink(vg, c + Vec(0, down ? 0.25f : 0.f), on, size, label);
		}
		// the pattern still playing, when another is selected
		// (on its number key in the same bank, else on its bank's key)
		if (lit && current != pending) {
			bool sameBank = current / orbseq::PER_BANK == pending / orbseq::PER_BANK;
			Vec c = keyPos(sameBank ? current % orbseq::PER_BANK : BANK_KEY + current / orbseq::PER_BANK);
			float h = layout::KEY / 2;
			StepEditor::led(vg, c.x - h + 1.2f, c.y + h - 1.6f, layout::KEY - 2.4f, 0.9f,
				flat ? scr.playing : nvgRGB(0xff, 0x3b, 0x2d));
		}
		nvgRestore(vg);
	}

	Vec toMm(Vec p) {
		return (p + box.pos).mult(MM_PER_IN / SVG_DPI);
	}

	void onButton(const ButtonEvent& e) override {
		if (e.button != GLFW_MOUSE_BUTTON_LEFT || !module) {
			OpaqueWidget::onButton(e);
			return;
		}
		if (e.action == GLFW_RELEASE) {
			pressed = -1;
			e.consume(this);
			return;
		}
		if (e.action != GLFW_PRESS)
			return;
		int k = keyAt(toMm(e.pos));
		if (k < 0) {
			OpaqueWidget::onButton(e);
			return;
		}
		pressed = k;
		orbseq::Pattern& p = module->seq.patterns[module->seq.pending];
		int pending = module->seq.pending;
		if (k < BANK_KEY)
			module->pressPatternKey(pending / orbseq::PER_BANK * orbseq::PER_BANK + k);
		else if (k < SHUF_KEY)
			module->pressPatternKey((k - BANK_KEY) * orbseq::PER_BANK + pending % orbseq::PER_BANK);
		else if (k == SHUF_KEY)
			p.shuffle = !p.shuffle;
		else if (k == CLR_KEY)
			p = orbseq::Pattern();
		else
			module->runState = !module->runState;
		e.consume(this);
	}

	void onDragEnd(const DragEndEvent& e) override {
		pressed = -1;
		OpaqueWidget::onDragEnd(e);
	}
};

// What the step inputs set: five rows (GATE, UP, DOWN, ACC, SLIDE, as the editor's), a click
// picks one; the chosen one's LED is lit in its row's color.
struct StepTargetSelect : app::ParamWidget {
	static constexpr const char* NAMES[5] = {"GATE", "UP", "DOWN", "ACC", "SLIDE"};

	int value() {
		engine::ParamQuantity* q = getParamQuantity();
		return q ? (int) std::round(q->getValue()) : 0;
	}

	static NVGcolor color(int r) {
		static const NVGcolor c[5] = {nvgRGB(0xe0, 0x40, 0x30), nvgRGB(0x40, 0xa0, 0xe0), nvgRGB(0x40, 0xa0, 0xe0),
			nvgRGB(0xf0, 0xd0, 0x30), nvgRGB(0x50, 0xd0, 0x70)};
		return c[r];
	}

	float rowY(int r) {
		return mm2px(0.3f + (r + 0.5f) * layout::STEP_SEL_ROW);
	}

	void draw(const DrawArgs& args) override {
		std::shared_ptr<window::Font> font = panelFont();
		if (!font)
			return;
		nvgFontFaceId(args.vg, font->handle);
		nvgFontSize(args.vg, 5.5f);
		nvgTextAlign(args.vg, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE);
		engine::Module* m = module;
		for (int r = 0; r < 5; r++) {
			float y = rowY(r);
			// the unlit LED
			nvgBeginPath(args.vg);
			nvgCircle(args.vg, mm2px(1.6f), y, mm2px(0.9f));
			nvgFillColor(args.vg, nvgRGB(0x18, 0x18, 0x1a));
			nvgFill(args.vg);
			nvgFillColor(args.vg, orbtheme::labelColor(m, "OrbBass", layout::STEP_SEL_X + 4.f,
				layout::STEP_SEL_Y + 0.3f + (r + 0.5f) * layout::STEP_SEL_ROW, false));
			nvgText(args.vg, mm2px(3.4f), y, NAMES[r], nullptr);
		}
		ParamWidget::draw(args);
	}

	void drawLayer(const DrawArgs& args, int layer) override {
		if (layer == 1) {
			int r = value();
			NVGcolor c = color(clamp(r, 0, 4));
			float x = mm2px(1.6f), y = rowY(clamp(r, 0, 4));
			float bloom = settings::haloBrightness;
			if (bloom > 0.f) {
				NVGcolor inner = c, outer = c;
				inner.a = std::min(1.f, 1.8f * bloom);
				outer.a = 0.f;
				nvgBeginPath(args.vg);
				nvgCircle(args.vg, x, y, mm2px(2.4f));
				nvgFillPaint(args.vg, nvgRadialGradient(args.vg, x, y, mm2px(0.6f), mm2px(2.4f), inner, outer));
				nvgFill(args.vg);
			}
			nvgBeginPath(args.vg);
			nvgCircle(args.vg, x, y, mm2px(0.8f));
			nvgFillColor(args.vg, c);
			nvgFill(args.vg);
		}
		ParamWidget::drawLayer(args, layer);
	}

	void onButton(const ButtonEvent& e) override {
		if (e.action == GLFW_PRESS && e.button == GLFW_MOUSE_BUTTON_LEFT) {
			engine::ParamQuantity* q = getParamQuantity();
			if (q) {
				int r = clamp((int) ((e.pos.y - mm2px(0.3f)) / mm2px(layout::STEP_SEL_ROW)), 0, 4);
				q->setValue((float) r);
			}
			e.consume(this);
			return;
		}
		ParamWidget::onButton(e);
	}
};
constexpr const char* StepTargetSelect::NAMES[5];

// The Random knobs' values under them (percentages, note names, root and scale).
struct RandomReadout : TransparentWidget {
	OrbBassModule* module = nullptr;

	void draw(const DrawArgs& args) override {
		using namespace layout;
		std::shared_ptr<window::Font> font = panelFont();
		if (!font)
			return;
		nvgFontFaceId(args.vg, font->handle);
		nvgTextAlign(args.vg, NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE);
		nvgFontSize(args.vg, 7.f);
		nvgFillColor(args.vg, orbtheme::accentColor(orbtheme::themeOf(module)));
		for (int i = 0; i < 8; i++) {
			int id = OrbBassModule::RAND_NOTES_PARAM + i;
			std::string v;
			if (module) {
				// the knobs with their CVs
				orbrand::Settings set = module->randomSettings();
				static const char* roots[12] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
				const int pct[4] = {set.notes, set.accent, set.slide, set.slideRest};
				if (i < 4)
					v = string::f("%d%%", pct[i]);
				else if (i < 6)
					v = pitchName(i == 4 ? set.low : set.high);
				else if (i == 6)
					v = roots[set.root];
				else
					v = orbrand::scaleName(set.scale);
				(void) id;
			}
			else {
				static const char* defaults[8] = {"75%", "25%", "20%", "15%", "C2", "C3", "C", "Minor"};
				v = defaults[i];
			}
			float x = RAND_X[i % 2];
			float y = RAND_ROWS[i / 2] + 7.5f;
			nvgText(args.vg, mm2px(x), mm2px(y), v.c_str(), nullptr);
		}
	}
};

struct OrbBassWidget : ModuleWidget {
	int shownTheme = -1;

	void step() override {
		orbtheme::updatePanel(this, "OrbBass", &shownTheme);
		ModuleWidget::step();
	}

	OrbBassWidget(OrbBassModule* module) {
		using namespace layout;
		setModule(module);
		setPanel(createPanel(asset::plugin(pluginInstance, "res/OrbBass.svg")));
		orbtheme::updatePanel(this, "OrbBass", &shownTheme);
		addChild(new orbtheme::WoodTrim(module, box.size, "OrbBass"));
		addChildBottom(new orbtheme::GrainBackground(module, box.size));

		addChild(createWidget<ScrewSilver>(Vec(RACK_GRID_WIDTH, 0)));
		addChild(createWidget<ScrewSilver>(Vec(box.size.x - 2 * RACK_GRID_WIDTH, 0)));
		addChild(createWidget<ScrewSilver>(Vec(RACK_GRID_WIDTH, RACK_GRID_HEIGHT - RACK_GRID_WIDTH)));
		addChild(createWidget<ScrewSilver>(
			Vec(box.size.x - 2 * RACK_GRID_WIDTH, RACK_GRID_HEIGHT - RACK_GRID_WIDTH)));

		// the editor covers its own area only (row labels and grid), not the other controls
		StepEditor* editor = createWidget<StepEditor>(mm2px(Vec(EDITOR_X, LEN_Y)));
		editor->module = module;
		editor->box.size = mm2px(Vec(GRID_X + orbseq::STEPS * COL_W - EDITOR_X, FLAG_Y + FLAGS * FLAG_H - LEN_Y));
		addChild(editor);

		PatternKeypad* keypad = createWidget<PatternKeypad>(mm2px(Vec(PAD_LEFT, PAD_TOP)));
		keypad->module = module;
		keypad->box.size = mm2px(Vec(PAD_RIGHT - PAD_LEFT, PAD_BOTTOM - PAD_TOP));
		addChild(keypad);

		PanelLabels* labels = createWidget<PanelLabels>(Vec(0, 0));
		labels->module = module;
		labels->box.size = box.size;
		labels->add(30.48f, 9.f, "ORB BASS", 14.f, true);

		// the pattern keypad's lettering and CV
		labels->add(PAD_CX, 9.f, "PATTERN", 7.f, true);
		addInput(createInputCentered<PJ301MPort>(mm2px(Vec(PATCV_X, PATCV_Y)), module,
			OrbBassModule::PATTERN_INPUT));
		labels->add(PATCV_X, PATCV_Y - 6.8f, "CV", 7.f);
		// the CV's scale: ORB Walk's 0.25 V per pattern, or the default 1 V
		addParam(createParamCentered<CKSS>(mm2px(Vec(PATSW_X, PATCV_Y)), module,
			OrbBassModule::PATTERN_SCALE_PARAM));
		labels->add(PATSW_X, PATCV_Y - 6.8f, "WALK", 6.5f);
		labels->add(PATSW_X, PATCV_Y + 6.8f, "DEFAULT", 6.5f);
		// copy and paste the pattern being edited
		addParam(createParamCentered<VCVButton>(mm2px(Vec(PATCV_X, CLIP_Y)), module, OrbBassModule::COPY_PARAM));
		labels->add(PATCV_X, CLIP_Y - 6.f, "COPY", 6.5f);
		addParam(createParamCentered<VCVButton>(mm2px(Vec(PATSW_X, CLIP_Y)), module, OrbBassModule::PASTE_PARAM));
		labels->add(PATSW_X, CLIP_Y - 6.f, "PASTE", 6.5f);

		// the step inputs under the grid's columns, and what they set
		for (int i = 0; i < orbseq::STEPS; i++)
			addInput(createInputCentered<PJ301MPort>(mm2px(Vec(GRID_X + (i + 0.5f) * COL_W, STEP_ROW[i % 2])), module,
				OrbBassModule::STEP_INPUT + i));
		StepTargetSelect* sel = createParam<StepTargetSelect>(mm2px(Vec(STEP_SEL_X, STEP_SEL_Y)), module,
			OrbBassModule::STEP_TARGET_PARAM);
		sel->box.size = mm2px(Vec(STEP_SEL_W, 5 * STEP_SEL_ROW + 0.6f));
		addChild(sel);

		const int knobs[2][3] = {
			{OrbBassModule::TUNE_PARAM, OrbBassModule::CUTOFF_PARAM, OrbBassModule::RESO_PARAM},
			{OrbBassModule::ENVMOD_PARAM, OrbBassModule::DECAY_PARAM, OrbBassModule::ACCENT_PARAM},
		};
		const char* knobNames[2][3] = {{"TUNE", "CUTOFF", "RESO"}, {"ENV MOD", "DECAY", "ACCENT"}};
		const float knobRows[2] = {KNOB_ROW1, KNOB_ROW2};
		for (int r = 0; r < 2; r++) {
			for (int c = 0; c < 3; c++) {
				addParam(createParamCentered<orbtheme::Knob>(
					mm2px(Vec(COL3[c], knobRows[r])), module, knobs[r][c]));
				labels->add(COL3[c], knobRows[r] - 9.f, knobNames[r][c]);
			}
		}

		addParam(createParamCentered<CKSS>(mm2px(Vec(20.f, SWITCH_ROW)), module,
			OrbBassModule::WAVE_PARAM));
		labels->add(20.f, SWITCH_ROW - 6.5f, "SQR", 7.f);
		labels->add(20.f, SWITCH_ROW + 6.5f, "SAW", 7.f);
		addParam(createParamCentered<CKSS>(mm2px(Vec(41.f, SWITCH_ROW)), module,
			OrbBassModule::SOUND_PARAM));
		labels->add(41.f, SWITCH_ROW - 6.5f, "VINTAGE", 7.f);
		labels->add(41.f, SWITCH_ROW + 6.5f, "2.0", 7.f);

		// the CVs in the knobs' order: TUNE, CUTOFF, RESO above, ENV MOD, DECAY, ACCENT below
		const int cvs[6] = {OrbBassModule::TUNE_INPUT, OrbBassModule::CUTOFF_INPUT,
			OrbBassModule::RESO_INPUT, OrbBassModule::ENVMOD_INPUT, OrbBassModule::DECAY_INPUT,
			OrbBassModule::ACCENT_INPUT};
		const char* cvNames[6] = {"TUNE", "CUT", "RESO", "ENV", "DEC", "ACC"};
		for (int i = 0; i < 6; i++) {
			float x = COL3[i % 3];
			float y = i < 3 ? CV_ROW1 : CV_ROW2;
			addInput(createInputCentered<PJ301MPort>(mm2px(Vec(x, y)), module, cvs[i]));
			labels->add(x, y - 6.f, cvNames[i], 7.f);
		}

		addOutput(createOutputCentered<PJ301MPort>(mm2px(Vec(OUT_X, OUT_Y)), module,
			OrbBassModule::OUT_OUTPUT));
		labels->add(OUT_X - 14.f, OUT_Y, "OUT", 7.f, true);

		const int gates[4] = {OrbBassModule::GATE_INPUT, OrbBassModule::VOCT_INPUT,
			OrbBassModule::ACC_INPUT, OrbBassModule::SLIDE_INPUT};
		const char* gateNames[4] = {"GATE", "V/OCT", "ACC", "SLIDE"};
		for (int i = 0; i < 4; i++) {
			addInput(createInputCentered<PJ301MPort>(mm2px(Vec(COL4[i], GATE_ROW)), module, gates[i]));
			labels->add(COL4[i], GATE_ROW - 6.f, gateNames[i], 7.f);
		}
		addChild(createLightCentered<SmallLight<RedLight>>(mm2px(Vec(COL4[0], GATE_ROW + 6.f)),
			module, OrbBassModule::GATE_LIGHT));
		addChild(createLightCentered<SmallLight<YellowLight>>(mm2px(Vec(COL4[2], GATE_ROW + 6.f)),
			module, OrbBassModule::ACC_LIGHT));
		addChild(createLightCentered<SmallLight<GreenLight>>(mm2px(Vec(COL4[3], GATE_ROW + 6.f)),
			module, OrbBassModule::SLIDE_LIGHT));

		// the sequencer's transport and outputs
		addParam(createParamCentered<CKSS>(mm2px(Vec(MODE_X, TOP_ROW)), module,
			OrbBassModule::MODE_PARAM));
		labels->add(MODE_X, TOP_ROW - 6.f, "SEQ", 7.f, true);
		labels->add(MODE_X, TOP_ROW + 6.5f, "GATE", 7.f);
		addInput(createInputCentered<PJ301MPort>(mm2px(Vec(CLOCK_X, TOP_ROW)), module,
			OrbBassModule::CLOCK_INPUT));
		labels->add(CLOCK_X, TOP_ROW - 6.f, "CLOCK", 7.f);
		addChild(createLightCentered<SmallLight<YellowLight>>(mm2px(Vec(CLOCK_X + 5.5f, TOP_ROW - 3.5f)),
			module, OrbBassModule::CLOCK_LIGHT));
		addInput(createInputCentered<PJ301MPort>(mm2px(Vec(RUN_X, TOP_ROW)), module,
			OrbBassModule::RUN_INPUT));
		labels->add(RUN_X, TOP_ROW - 6.f, "RUN", 7.f);
		addInput(createInputCentered<PJ301MPort>(mm2px(Vec(RESET_X, TOP_ROW)), module,
			OrbBassModule::RESET_INPUT));
		labels->add(RESET_X, TOP_ROW - 6.f, "RESET", 7.f);
		addParam(createParamCentered<orbtheme::SmallKnob>(mm2px(Vec(TEMPO_X, TOP_ROW)), module,
			OrbBassModule::TEMPO_PARAM));
		labels->add(TEMPO_X, TOP_ROW - 6.f, "TEMPO", 7.f);
		addParam(createParamCentered<orbtheme::SmallKnob>(mm2px(Vec(SHUFFLE_X, TOP_ROW)), module,
			OrbBassModule::SHUFFLE_PARAM));
		labels->add(SHUFFLE_X, TOP_ROW - 6.f, "SHUFFLE", 7.f);
		addInput(createInputCentered<PJ301MPort>(mm2px(Vec(SHUFFLE_CV_X, TOP_ROW)), module, OrbBassModule::SHUFFLE_INPUT));
		labels->add(SHUFFLE_CV_X, TOP_ROW - 6.f, "SHUF CV", 7.f);
		addInput(createInputCentered<PJ301MPort>(mm2px(Vec(LEN_X, TOP_ROW)), module, OrbBassModule::LEN_INPUT));
		labels->add(LEN_X, TOP_ROW - 6.f, "LEN", 7.f);

		const int seqOuts[3] = {OrbBassModule::SEQ_GATE_OUTPUT, OrbBassModule::SEQ_VOCT_OUTPUT,
			OrbBassModule::SEQ_ACC_OUTPUT};
		const char* seqOutNames[3] = {"GATE", "V/OCT", "ACC"};
		for (int i = 0; i < 3; i++) {
			addOutput(createOutputCentered<PJ301MPort>(mm2px(Vec(SEQ_OUT_X[i], TOP_ROW)), module, seqOuts[i]));
			labels->add(SEQ_OUT_X[i], TOP_ROW - 6.f, seqOutNames[i], 7.f, true);
		}
		labels->add(SEQ_OUT_X[0] - 11.f, TOP_ROW, "NOTE OUT", 7.f, true);

		// the Random section
		labels->add(RAND_CX, 9.f, "RANDOM", 11.f, true);
		addParam(createParamCentered<VCVButton>(mm2px(Vec(RAND_X[0], RAND_TOP)), module,
			OrbBassModule::RANDOM_PARAM));
		labels->add(RAND_X[0], RAND_TOP - 6.5f, "RAND", 7.f);
		addChild(createLightCentered<SmallLight<YellowLight>>(mm2px(Vec(RAND_X[0] + 5.f, RAND_TOP - 4.f)),
			module, OrbBassModule::RANDOM_LIGHT));
		addInput(createInputCentered<PJ301MPort>(mm2px(Vec(RAND_X[1], RAND_TOP)), module,
			OrbBassModule::RANDOM_INPUT));
		labels->add(RAND_X[1], RAND_TOP - 6.5f, "TRIG", 7.f);
		const char* randNames[8] = {"NOTES", "ACCENT", "SLIDE", "S.REST", "LOW", "HIGH", "ROOT", "SCALE"};
		for (int i = 0; i < 8; i++) {
			float x = RAND_X[i % 2];
			float y = RAND_ROWS[i / 2];
			// the knob left, its CV right
			addParam(createParamCentered<orbtheme::SmallKnob>(mm2px(Vec(x - RAND_PAIR_DX, y)), module,
				OrbBassModule::RAND_NOTES_PARAM + i));
			addInput(createInputCentered<PJ301MPort>(mm2px(Vec(x + RAND_PAIR_DX, y)), module,
				OrbBassModule::RAND_CV_INPUT + i));
			labels->add(x, y - 7.f, randNames[i], 7.f);
		}
		addOutput(createOutputCentered<PJ301MPort>(mm2px(Vec(RAND_X[1], CLOCK_OUT_Y)), module,
			OrbBassModule::CLOCK_OUTPUT));
		labels->add(RAND_X[0], CLOCK_OUT_Y, "CLOCK OUT", 7.f, true);
		RandomReadout* readout = createWidget<RandomReadout>(Vec(0, 0));
		readout->module = module;
		readout->box.size = box.size;
		addChild(readout);

		addChild(labels);
	}

	void appendContextMenu(Menu* menu) override {
		OrbBassModule* module = getModule<OrbBassModule>();
		menu->addChild(new MenuSeparator);
		menu->addChild(orbtheme::themeMenuItem(&module->theme));
		menu->addChild(orbtheme::trimMenuItem(&module->trim));
		menu->addChild(createIndexPtrSubmenuItem("Background", orbtheme::backgroundNames(), &module->grain));
		menu->addChild(createIndexPtrSubmenuItem("Display", orbdisplay::names("Default (the editor's colors)"),
			&module->displayStyle));
		menu->addChild(createIndexPtrSubmenuItem("Pattern keys",
			{"Classic (keycaps)", "Display (the step editor's colors)"}, &module->keypadStyle));
		menu->addChild(createIndexPtrSubmenuItem("Clock pulses per step",
			{"1 (16ths)", "2", "3", "4 (16 PPQN)", "6 (24 PPQN)", "12 (48 PPQN)"}, &module->pulsesIndex));
		menu->addChild(createIndexSubmenuItem("RUN input",
			{"Trigger (each one starts or stops)", "Gate (plays while high)"},
			[=]() { return module->runGate ? 1 : 0; },
			[=](size_t i) { module->runGate = i == 1; }));
		menu->addChild(createBoolPtrMenuItem("Output soft limiter (untouched below 8 V, ceiling 10 V)", "",
			&module->limiter));
		menu->addChild(createBoolPtrMenuItem("GATE mode: gate at least half a step (ReBirth)", "",
			&module->minGate));
		menu->addChild(new MenuSeparator);
		menu->addChild(createMenuLabel("Pattern"));
		menu->addChild(createMenuItem("Copy pattern", "", [=]() {
			clipboard = module->seq.patterns[module->seq.pending];
			clipboardFull = true;
		}));
		menu->addChild(createMenuItem("Paste pattern", "", [=]() {
			module->seq.patterns[module->seq.pending] = clipboard;
		}, !clipboardFull));
		menu->addChild(createMenuItem("Clear pattern", "", [=]() {
			module->seq.patterns[module->seq.pending] = orbseq::Pattern();
		}));

		menu->addChild(new MenuSeparator);
		menu->addChild(createMenuLabel("ReBirth song (.rbs)"));
		menu->addChild(createMenuItem("Load the song's 32 patterns...", "", [=]() {
			std::string dir = module->rbsPath.empty() ? "" : system::getDirectory(module->rbsPath);
			osdialog_filters* filters = osdialog_filters_parse("ReBirth song (.rbs):rbs,RBS");
			char* path = osdialog_file(OSDIALOG_OPEN, dir.empty() ? NULL : dir.c_str(), NULL, filters);
			osdialog_filters_free(filters);
			if (!path)
				return;
			std::string p = path;
			std::free(path);
			loadRbs(p, module->rbsSource);
		}));
		menu->addChild(createIndexSubmenuItem("Patterns from",
			{"TB-303 #1 (the song's first 303)", "TB-303 #2 (the song's second 303)"},
			[=]() { return module->rbsSource; },
			[=](size_t i) {
				if ((int) i == module->rbsSource)
					return;
				// with a song loaded, its other 303's patterns now
				if (module->rbsPath.empty())
					module->rbsSource = (int) i;
				else
					loadRbs(module->rbsPath, (int) i);
			}));
		if (!module->rbsPath.empty())
			menu->addChild(createMenuLabel("Song: " + system::getFilename(module->rbsPath)));
	}

	// Loads the patterns of TB-303 #(tb + 1) of the song into the module, as one undoable
	// change; a warning (and nothing changed) when the file is not a song.
	void loadRbs(const std::string& path, int tb) {
		OrbBassModule* module = getModule<OrbBassModule>();
		history::ModuleChange* h = new history::ModuleChange;
		h->name = "load ReBirth song patterns";
		h->moduleId = module->id;
		h->oldModuleJ = toJson();
		int oldSource = module->rbsSource;
		module->rbsSource = tb;
		std::string err;
		if (!module->loadRbs(path, err)) {
			module->rbsSource = oldSource;
			delete h;
			std::string msg = system::getFilename(path) + ": " + err;
			osdialog_message(OSDIALOG_WARNING, OSDIALOG_OK, msg.c_str());
			return;
		}
		h->newModuleJ = toJson();
		APP->history->push(h);
	}
};

Model* modelOrbBass = createModel<OrbBassModule, OrbBassWidget>("Bass");
