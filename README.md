# ORB

Modules for [VCV Rack 2](https://vcvrack.com) ported sample-exactly from the OpenRB-338 engine
(`orb-engine`, Rust):

- **ORB Bass**: an acid bass voice with its own 16-step sequencer and a random pattern
  generator, a C++ port of the engine's 303-style voice.
- **ORB FX**: the engine's distortion, delay and compressor in series.
- **ORB Mix**: the engine's mixer: four channels with level, pan, delay send, mute and a
  distortion switch, the compressor on the master or a channel, and a send and return for the
  delay of ORB FX.
- **ORB PCF**: the engine's pattern controlled filter, a filter whose envelope 55 step
  patterns trigger in time with a clock.
- **ORB Vinyl**: the vinyl simulator of OpenRB-F38's master rack.
- **ORB BCSH**: the F38-BCSH bitcrusher of OpenRB-F38's master rack.

And one module of its own:

- **ORB Walk**: random modulation for ORB Bass.

![ORB Bass, light metal panel](docs/orb-bass.png)

![ORB Bass, dark panel](docs/orb-bass-dark.png)

## Panels

Each module has its own panel, chosen with a right click (**Panel** in the context menu,
which lists the light panels first and the dark ones under a line):

- **Light metal, 303 knobs** (the default, unless Rack's "Prefer dark panels" is on);
- **Dark, 808 knobs** (red caps);
- **Dark, 909 knobs** (dark caps with an orange pointer);
- **Dark, 303 knobs** (the light panel's aluminum knobs, with light ticks);
- **Light metal, ReBirth knobs** and **Dark, ReBirth knobs** (ReBirth 2.0's silver knobs: a scale of
  long and short ticks, a brushed top, a short bar for the pointer);
- **Light metal, bar knobs** and **Dark, bar knobs** (a silver base with a raised bar across it; an
  L notch at the bar's top end marks the value).

**Trim** in the same menu sets the strips along the top and bottom edges and the warm plates
(the outputs, the CV input, the random section, the rows of jacks): orange, a flat color (red,
yellow, green, teal, blue, purple, pink, silver, black: the strips in it, the plates tinted by
it, as the orange ones are), or one of OpenRB-338's woods (original, oak, walnut, cherry,
ebony); the menu lists the colors first and the woods under them. New modules start with the
original wood; patches saved before keep the orange.

**Background** sets the panel's background: plain, or the grain of OpenRB-338's rack panels
(only the background, under the plates), on the panel's own color or on OpenRB-338's blue.

![The eight panels, left to right in the order of the list above](docs/themes.png)

![The trim's orange and flat colors, left to right in the menu's order](docs/trims.png)

**Display** in the context menu of the modules with a screen (ORB Bass's step editor, ORB PCF,
ORB Vinyl, ORB BCSH, ORB Walk) colors it: the module's own colors, or one color in shades, as
a retro green phosphor screen, a CD player's red readout or a stereo's blue one. ORB Bass's
**Pattern keys** can follow the step editor's colors too.

![The grain background](docs/grain.png)

The 303, 808 and 909 knobs are OpenRB-338's own art (its `orb-ui-art` crate draws them in code,
GPL-3.0), adapted for Rack's SVG renderer; the ReBirth and bar knobs are drawn after ReBirth's.
`tools/make_art.py` draws them all, and also makes the light panels from the dark ones. Run it
after changing a dark panel (`res/OrbBass.svg`, `res/OrbFx.svg` ...).

## ORB Bass (58 HP)

Light metal (the default) and dark panel: the two pictures at the top.

**Voice**

- TUNE, CUTOFF, RESO, ENV MOD, DECAY, ACCENT (0..127), SAW/SQR waveform.
- Sound model: **2.0** (controls once per block, ramped filter coefficients) or **Vintage**
  (controls every 4 samples).
- CV inputs for tune, cutoff, resonance, env mod, decay and accent level (±10 V = ±127), in
  the knobs' order.
- OUT (under COPY and PASTE): audio. The voice's full scale is 5 V; a soft limiter leaves the signal untouched up to
  8 V and keeps it within ±10 V (it can be turned off in the context menu).

**Two ways to play it** (GATE/SEQ switch)

- **GATE**: GATE, V/OCT (0 V = C4; the voice plays C1..C4, notes outside are folded by
  octaves), ACC and SLIDE inputs. Accent and slide are read at note-on; a slide makes this note
  glide into the next. By default the gate lasts at least half the period between gates, as in
  the original sequencer (context menu), so short triggers do not cut the sound.
- **SEQ**: the internal sequencer, clocked by CLOCK (one pulse per 16th by default; 2, 3, 4, 6
  or 12 pulses per step in the context menu) and RESET (the next clock plays step 1). V/OCT
  transposes the pattern. The gate lasts half a step, measured from the clock. With CLOCK
  unpatched, the sequencer runs on its own clock at the **TEMPO** knob's tempo (20..300 BPM; it
  starts with step 1, and RESET restarts it).
- **RUN** key (left of SHUF, lit while it runs) switches the sequencer on and off; patches keep
  it. The **RUN** input does the same with each trigger, as the RUN output of Impromptu's Clocked
  sends them; a trigger while the clock patched to CLOCK stands still always switches it on, and
  the key sets it right if the two ever disagree. **RUN input** in the context menu makes the
  input a gate instead: it plays while high (and the key is on). Stopping closes
  the playing note and holds the position; starting goes on from there, or from step 1 after a
  RESET. It also stops the TEMPO knob's clock, and CLOCK OUT with it; a clock
  patched to CLOCK still passes to CLOCK OUT.
- **CLOCK OUT** (under the Random section): the clock the sequencer follows, CLOCK's or the
  TEMPO knob's, at the pulses per step of the context menu, to clock other modules.

**Sequencer**

- 32 patterns of 16 steps in 4 banks (A-D, 8 patterns each), chosen on the PATTERN keypad
  (keys 1-8 in two rows of four, banks A-D under them, after OpenRB-338's). The selected bank and
  key light red; a pattern change waits for the end of the playing pattern, marked meanwhile by
  a red bar on its key.
- PATTERN CV: 1 V per pattern (switch on **DEFAULT**) or 0.25 V, all 32 within 8 V (on **WALK**, for
  ORB Walk), counted from the key last pressed (after A1: 0 V = A1, 1 V = A2,
  8 V = B1 ...; negative volts count down, and it wraps after D8). A voltage must pass 0.6 of a pattern beyond the last
  whole one to move, so a CV near a boundary does not flicker.
- Per pattern: length (LEN row) and shuffle (SHUF key). CLR clears the selected pattern. The
  SHUFFLE knob sets the amount: it delays the second 16th of each 8th.
- SHUF CV (right of SHUFFLE): added to the knob, ±10 V = ±127.
- LEN input (right of SHUF CV): while patched, the playing pattern's length, 0 V = 1 step to
  10 V = 16 steps; it writes into the pattern as the LEN row does.
- Per step: a note C..C, UP/DOWN octave, GATE (off = rest), ACC, SLIDE. Click a note again to
  turn it into a rest. A rest with SLIDE (a "slide rest", gray) holds the previous note.
- The lit steps glow in a dark room and follow Rack's light bloom. **Display** in the
  context menu colors the editor: its own colors, or ORB Walk's retro green, red or blue.
  **Pattern keys** in the context menu: the classic keycaps, or flat keys in the editor's colors
  (its display style).
- STEP inputs (16, under the grid's columns, odd steps in the upper row): while patched, each sets
  its step in the playing pattern, on above 0 V and off at 0 V or below. The selector beside them
  says what they set, click a row: **GATE** (the step plays or rests), **UP**, **DOWN** (an octave;
  turning one on turns the other off, as in the editor), **ACC** or **SLIDE**. They write into the
  pattern, so what they leave stays when unpatched.
- NOTE OUT: GATE, V/OCT and ACC of the played notes, in both modes.
- COPY and PASTE (under the PATTERN CV, also in the context menu): copy the pattern being edited
  and paste it into another, also on another ORB Bass. The context menu can also clear it.
- ReBirth songs (context menu): **Load the song's 32 patterns...** reads a ReBirth song (.rbs,
  ReBirth 2.x or 1.x) and replaces the 32 patterns with those of one of its two 303s, with their
  lengths and shuffle flags; the TEMPO knob takes the song's tempo, and a ReBirth 2.x song
  also sets the SHUFFLE knob to the song's shuffle amount. **Patterns from** picks TB-303 #1 or TB-303 #2; with a song loaded,
  changing it loads the other 303's patterns of the same song. Undo restores the patterns.

**Random**

- RAND button or TRIG input: fills the pattern being edited, up to its length.
- NOTES, ACCENT, SLIDE, S.REST: the share of steps that play a note, of notes with accent or
  slide, of silent steps that are slide rests.
- LOW/HIGH (range, C1..C4), ROOT and SCALE (chromatic, major, minor, minor pentatonic,
  phrygian).
- A CV beside each knob, added to it: ±10 V = ±100 % for the four shares, 1 V/octave for LOW,
  HIGH and ROOT (the root wraps by octaves), 1 V per scale. The readouts show the result.

## ORB FX (20 HP)

![ORB FX](docs/orb-fx.png)

Mono in, stereo out. The three effects run in series as on one channel of the original mixer:
the **distortion** is the channel's insert, the **delay** is fed by the channel's send and
added to the output, and the **compressor** sits on the output after the delay (stereo,
linked) or, from the context menu, on the channel before the delay (mono). The dry signal
passes at unity. Each effect has an ON button; the effects run in 64-sample blocks at
44.1 kHz, as in the original, with the sample rate converted on the way in and out (about
3 to 5 ms of latency).

- **DIST**: AMOUNT and SHAPE (0..127; shape 0 is a hard clip, the rest a family of
  waveshapers). The IN meter shows its input.
- **DELAY**: STEPS (1..32) of 1/16 or of 1/8 triplets (the switch), FEEDBACK, PAN and SEND (the
  input's level into the delay). The delay follows the tempo measured on CLOCK (one pulse per
  16th by default; 2, 3, 4, 6, 12 per step or one per beat in the context menu), or the TEMPO
  knob while nothing is patched to CLOCK. The readout shows the steps and the tempo; the SND
  meter, the send level. Turning the delay off clears its line, as in the original.
- **COMP**: AMOUNT and THRESHOLD. The G meter shows its gain (the fourth segment is unity; it
  fades in at start), the IN meter its input.
- CV inputs for every knob but TEMPO (±10 V = ±127; ±32 for STEPS).
- IN: 5 V is the effects' full scale. OUT L/R: with R unpatched, L carries the mono mix. The
  outputs have the same soft limiter as ORB Bass (context menu).
- **SEND IN**: a second input that goes into the delay alone, at full send, with no dry signal
  and no distortion, as the original mixer's send bus feeds its delay. With IN free, OUT L/R
  carry only the delay's return: patch ORB Mix's SEND here and the outputs into its RET L/R.
  With both patched, the outputs carry IN's dry signal and the delay's return of both.

## ORB Mix (30 HP)

![ORB Mix](docs/orb-mix.png)

The original's mixer, with its one distortion and one compressor. It runs as the original
does, in 64-sample blocks at 44.1 kHz (at that rate its output is the engine's bit for bit),
with the sample rate converted on the way in and out (about 2 to 3 ms of latency). The
controls are read every 16 blocks (about 23 ms) and the levels glide to them, as in the
original.

- **Four channels**: IN (5 V is full scale), SEND (into the delay), PAN, LEVEL (0..127, 100
  by default), **MUTE** and **DIST** (the channel through the distortion), a meter, and CV
  inputs for PAN and LEVEL (±10 V = ±127). The pan law is the original's: full level in the
  centre, the far side cut towards the ends.
- **Master**: MASTER level with its CV, L/R meters, OUT L/R (with R unpatched, L carries the
  mono mix; soft limiter in the context menu).
- **Delay**: SEND carries the send bus; RET L/R bring the delay's return into the master,
  before the compressor and the master level. With ORB FX: ORB Mix's SEND into ORB FX's
  SEND IN (its IN left free), ORB FX's OUT L/R into RET L/R. The delay's PAN on ORB FX places
  the echoes, wherever the channel is panned: a channel panned left with the delay panned
  right echoes on the right, as in the original.
- **DIST**: AMOUNT and SHAPE, each with its CV below it; every channel with DIST on goes
  through the one distortion.
- **COMP**: AMOUNT and THRESHOLD, each with its CV below it, and **COMP ON** for its place:
  off, the master (after the delay's return, stereo linked) or one channel (after its
  distortion). The G meter shows its gain (the fourth segment is unity). It is the original's
  gentle compressor: at its defaults it takes about half a dB off a bass line; AMOUNT high and
  THRESHOLD low make it work harder.
- **Delay send** in the context menu: ReBirth 2.0's (level x send, before the pan) or Vintage
  (after the pan).

## ORB PCF (16 HP)

![ORB PCF](docs/orb-pcf.png)

Mono in, mono out: ReBirth 2.0's PCF, a 2-pole low-pass or band-pass filter whose cutoff
follows an envelope. One of 55 step patterns (the **WAVE**) triggers the envelope: each step
has a level, and odd levels open the filter slowly instead of at once. The steps follow the song
position, which comes from CLOCK (one pulse per 16th by default; 2, 3, 4, 6, 12 per step or one
per beat in the context menu) and RESET (the next pulse plays the pattern's first step), or from
the TEMPO knob while nothing is patched to CLOCK. A pattern has 1 to 32 steps of 1/8, 1/16 or
1/32.

- **WAVE** (1..55) and its CV (±10 V = ±54 waves); **LP/BP**, the filter; the **PCF** button
  turns it off (the input passes unchanged).
- **FREQ**, **RESO**, **AMOUNT** (how far a step opens the filter) and **DECAY** (0..127), each
  with a CV (±10 V = ±127).
- The display shows the wave, its length and resolution, its steps (hollow: a slow attack) with
  the playing one lit, and the envelope under them. **Display** in the context menu colors it: orange, or
  ORB Walk's retro green, red or blue.
- IN: 5 V is the filter's full scale. OUT has the same soft limiter as the other modules. It runs
  in 64-sample blocks at 44.1 kHz like ORB FX, with the same few ms of latency.

## ORB Vinyl (20 HP)

![ORB Vinyl](docs/orb-vinyl.png)

Stereo in, stereo out: the vinyl unit of OpenRB-F38's master rack, a record played on a
turntable.

- **CRACKLE** and **DENSITY** (about 2 to 120 crackles a second), **HISS**, **RUMBLE** (the
  motor's) and **WEAR** (the record's age: more noise, fewer highs, more flutter and grit).
- **CART**: the cartridge, moving magnet, moving coil, ceramic (a portable player: narrow band,
  pushed mids) or shellac (a 78: about 300 Hz to 5 kHz and much noise).
- **WOW** (a slow pitch drift, once per turn of the record: **33/45** sets the turn) and
  **FLUTTER** (a fast wobble, 6.2 and 10.7 Hz); **MIX**, dry to wet.
- A CV for every knob (±10 V = ±100 %; CART: 1 V per cartridge). **RUN**: while patched, the
  record turns only while it is high; its noise and its wow fade in and out over about 150 ms.
- The noise comes from a generator with a fixed seed, as in the original (two runs of the same
  patch are equal); switching the unit on starts it again.
- **Display** in the context menu colors the screen (the record, the arm, the cartridge and the
  speed): orange, or ORB Walk's retro green, red or blue.
- IN R is normalled to IN L; with OUT R unpatched, OUT L carries the mono mix. 5 V is full scale;
  the outputs have the same soft limiter as the other modules. It runs in 64-sample blocks at
  44.1 kHz with the same resampling as ORB FX, plus the unit's own delay of 192 samples (4.4 ms),
  which lets the wow move the sound both ways.

## ORB BCSH (16 HP)

![ORB BCSH](docs/orb-bcsh.png)

Stereo in, stereo out: OpenRB-F38's F38-BCSH bitcrusher.

- **MODE**: **bitcrush** (the signal held at the RATE, then a hard staircase), **high crush**
  (only what is above 250 Hz: the bass stays clean) or **sine crush** (rounded steps, fewer harsh
  harmonics), with a CV (1 V per mode).
- **RATE** (44.1 kHz down to 1 kHz, exponential), **BITS** (16 down to 1; fractional depths step
  smoothly between whole ones), **MIX** and **LEVEL** (-24 to +6 dB), each with a CV
  (±10 V: the whole rate range, ±15 bits, ±100 %, ±30 dB).
- The display shows the mode, the bits and the rate, a sine as the crusher steps it, and the
  crushed signal's peak. **Display** in the context menu colors it: orange, or ORB Walk's retro
  green, red or blue.
- Inputs, outputs, scale, limiter and latency as ORB Vinyl's (without the 192-sample delay).

## ORB Walk (16 HP)

![ORB Walk](docs/orb-walk.png)

Random modulation made for ORB Bass: five smooth random walks, shown over the last 8 seconds,
and a random pattern CV. **Display** in the context menu colors the screen: a color per walk,
retro green phosphor, the bright red of a CD player or the ice blue of a stereo readout (the
walks in shades of it).

- **CUT, RES, ENV, DEC, ACC**: one random output for each of the Bass's CV inputs, with its
  amount (at 100 % it swings ±5 V, which moves the Bass's control ±63 around its knob).
- **RATE** (0.02 to 20 Hz, exponential) and its CV (±10 V = the whole range).
- **TRIG**, and a switch under each amount for what it does to that output: **J**, jump (a
  trigger jumps the walk to a random place), **S**, sample and hold (a trigger takes the walk's
  value and holds it) or **T**, track and hold (the output follows while TRIG is high and holds
  while it is low). With nothing patched the outputs just walk.
- **PATTERN**: patch it to the Bass's PATTERN CV. It gives a random pattern among **RANGE**
  (1..32) patterns counted from the key last pressed on the Bass: after A1 and with RANGE 4,
  patterns A1 to A4. It sends 0.25 V per pattern: put the switch next to the Bass's PATTERN CV
  on **WALK**. A new one comes at each trigger on **NEXT**, or on TRIG while NEXT is unpatched,
  or every four points of the walk with neither. The Bass changes pattern at the end of the one
  playing. The display's corner shows the offset and the range (PAT +2/4).

## Building

The plugin is plain C++ and builds with the Rack SDK like any other plugin:

```sh
# the SDK in sdk/Rack-SDK, or point RACK_DIR at it
make            # the plugin library
make install    # the .vcvplugin into Rack's user plugin folder
```

On Windows, `sh build.sh install` runs the build with MSYS2's tools (it passes `TMP`/`TEMP`,
which MSYS2's runtime drops; without them g++ fails with "Error 3").

`src/Tb303.cpp`, `src/Effects.cpp`, `src/Pcf.cpp`, `src/Master.cpp` and `src/OrbMix.cpp` (which inlines `src/Mixer.hpp`) must keep IEEE double arithmetic as written: the Makefile
compiles them with `-fno-unsafe-math-optimizations -ffp-contract=off`, overriding Rack's
`-funsafe-math-optimizations`.

## Tests

`sh test/run.sh` runs:

- `test/seq_test.cpp`: the sequencer (`src/Sequencer.hpp`) and the random generator
  (`src/Random.hpp`);
- `test/walk_test.cpp`: ORB Walk's random generators (`src/Walk.hpp`);
- `test/rbs_test.cpp`: the ReBirth song reader (`src/Rbs.hpp`) on a made-up song; given song
  paths (`build/test/rbs_test.exe *.rbs`), it prints their patterns, tempo and shuffle amount.
  Over the 210 songs (ReBirth 2.x and 1.x) of OpenRB's collection its patterns, lengths, shuffle
  flags, tempos and shuffle amounts equal those of OpenRB's own reader (`tools/rbs.py`,
  `tools/rb1x.py`);
- `test/voice_test.cpp`: the C++ voice against the Rust engine, bit for bit, over 2000 random
  scripts of notes, control changes, sound-model switches and resets (about 50 million samples).
- `test/fx_test.cpp`: the C++ effects against the Rust engine, bit for bit (outputs, parameter
  and meter bytes), over 1500 random scripts of parameter changes, on/off switches, send
  levels, tempos, compressor positions, resets and random input (about 260 million samples).
- `test/pcf_test.cpp`: the C++ PCF against the Rust engine, bit for bit (output, parameter and
  meter bytes, envelope), over 1500 random scripts of parameter changes, song positions (steady,
  jumps, resets) and inputs (about 24 million samples).
- `test/mix_test.cpp`: ORB Mix's mixer (`src/Mixer.hpp`) against the engine's own mixer
  (`Frame::block`, with its distortion and compressor), bit for bit (master and send bus), over
  40000 blocks of random input, returns and control changes (levels, pans, sends, mutes,
  distortion switches, the compressor's place and controls, the Vintage send).
- `test/master_test.cpp`: the C++ vinyl unit and bitcrusher against OpenRB-F38's master rack,
  bit for bit (outputs, the record's turn, the crusher's peak), over 400 random scripts each of
  parameter changes (also out of range), on/off and run/stop, block lengths and stereo input
  (about 35 million frames). The master rack uses the C library's `sin`, `exp`, `pow` and `tanh`;
  the two match bit for bit where they share it, as the test does.

The bit-for-bit ones need `orb-bass-core` (below), cargo and the `x86_64-pc-windows-gnu` target;
`NO_RUST=1` skips them.

## orb-bass-core

`orb-bass-core/` is a small Rust crate with the same C APIs (`src/orb_bass.h`, `src/orb_fx.h`, `src/orb_pcf.h`,
`src/orb_master.h`) over `orb-engine` itself, and a test-only reference of the mixer (`src/mix.rs`). It is not part of the plugin: it is the reference the tests compare
against, and it generates `src/Tb303Tables.cpp`, `src/EffectsTables.cpp` and `src/PcfTables.cpp`
(`cargo test write_cpp_tables -- --ignored`, `write_cpp_fx_tables`, `write_cpp_pcf_tables`). It expects an
OpenRB-338 checkout at the path in `orb-bass-core/Cargo.toml`.

## License

GPL-3.0-only, as OpenRB-338. See `LICENSE`.
