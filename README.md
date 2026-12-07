# ORB Bass

An acid bass voice for [VCV Rack 2](https://vcvrack.com) with its own 16-step sequencer and a
random pattern generator. The voice is a sample-exact C++ port of the 303-style voice of the
OpenRB-338 engine (`orb-engine`, Rust).

![ORB Bass](docs/orb-bass.png)

## The module (50 HP)

**Voice**

- TUNE, CUTOFF, RESO, ENV MOD, DECAY, ACCENT (0..127), SAW/SQR waveform.
- Sound model: **2.0** (controls once per block, ramped filter coefficients) or **Vintage**
  (controls every 4 samples).
- CV inputs for cutoff, resonance, env mod, decay and accent level (±10 V = ±127).
- OUT: audio. The voice's full scale is 5 V; a soft limiter leaves the signal untouched up to
  8 V and keeps it within ±10 V (it can be turned off in the context menu).

**Two ways to play it** (GATE/SEQ switch)

- **GATE**: GATE, V/OCT (0 V = C4; the voice plays C1..C4, notes outside are folded by
  octaves), ACC and SLIDE inputs. Accent and slide are read at note-on; a slide makes this note
  glide into the next. By default the gate lasts at least half the period between gates, as in
  the original sequencer (context menu), so short triggers do not cut the sound.
- **SEQ**: the internal sequencer, clocked by CLOCK (one pulse per 16th by default; 2, 3, 4, 6
  or 12 pulses per step in the context menu) and RESET (the next clock plays step 1). V/OCT
  transposes the pattern. The gate lasts half a step, measured from the clock.

**Sequencer**

- 8 patterns of 16 steps; a pattern change waits for the end of the playing pattern.
- Per pattern: length (LEN row) and shuffle (SHUF). The SHUFFLE knob sets the amount: it delays
  the second 16th of each 8th.
- Per step: a note C..C, UP/DOWN octave, GATE (off = rest), ACC, SLIDE. Click a note again to
  turn it into a rest. A rest with SLIDE (a "slide rest", gray) holds the previous note.
- The lit steps glow in a dark room and follow Rack's light bloom.
- NOTE OUT: GATE, V/OCT and ACC of the played notes, in both modes.
- Context menu: copy, paste and clear the pattern.

**Random**

- RAND button or TRIG input: fills the pattern being edited, up to its length.
- NOTES, ACCENT, SLIDE, S.REST: the share of steps that play a note, of notes with accent or
  slide, of silent steps that are slide rests.
- LOW/HIGH (range, C1..C4), ROOT and SCALE (chromatic, major, minor, minor pentatonic,
  phrygian).

## Building

The plugin is plain C++ and builds with the Rack SDK like any other plugin:

```sh
# the SDK in sdk/Rack-SDK, or point RACK_DIR at it
make            # the plugin library
make install    # the .vcvplugin into Rack's user plugin folder
```

On Windows, `sh build.sh install` runs the build with MSYS2's tools (it passes `TMP`/`TEMP`,
which MSYS2's runtime drops; without them g++ fails with "Error 3").

`src/Tb303.cpp` must keep IEEE double arithmetic as written: the Makefile compiles it with
`-fno-unsafe-math-optimizations -ffp-contract=off`, overriding Rack's
`-funsafe-math-optimizations`.

## Tests

`sh test/run.sh` runs:

- `test/seq_test.cpp`: the sequencer (`src/Sequencer.hpp`) and the random generator
  (`src/Random.hpp`);
- `test/voice_test.cpp`: the C++ voice against the Rust engine, bit for bit, over 2000 random
  scripts of notes, control changes, sound-model switches and resets (about 50 million samples).
  It needs `orb-bass-core` (below), cargo and the `x86_64-pc-windows-gnu` target; `NO_RUST=1`
  skips it.

## orb-bass-core

`orb-bass-core/` is a small Rust crate with the same C API (`src/orb_bass.h`) over `orb-engine`
itself. It is not part of the plugin: it is the reference the voice test compares against, and
it generates `src/Tb303Tables.cpp` (`cargo test write_cpp_tables -- --ignored`). It expects an
OpenRB-338 checkout at the path in `orb-bass-core/Cargo.toml`.

## License

GPL-3.0-only, as OpenRB-338. See `LICENSE`.
