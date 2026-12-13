//! The C API of ORB Bass: orb-engine's 303 voice ([`Tb303`]) behind an opaque pointer.
//!
//! Only pointers and numbers cross the boundary. The voice renders blocks of
//! [`ORB_BASS_BLOCK`] mono samples at [`ORB_BASS_SAMPLE_RATE`] Hz, exactly as orb-engine renders
//! them: the wrapper adds no processing of its own. `src/orb_bass.h` is the matching C
//! header; a test checks its constants against these. The plugin uses its own C++ port of the
//! voice; this crate is the reference its tests compare against.
//!
//! None of the functions panic. A null `OrbBass*` is ignored (or gives 0).

use std::sync::OnceLock;

use orb_engine::frame::{BLOCK, Block, BlockContext, ChannelDevice, SongDevice};
use orb_engine::tables::Tables;
use orb_engine::tb303::{self, Tb303};

/// Samples per block.
pub const ORB_BASS_BLOCK: usize = BLOCK;
/// The tables are built for 44.1 kHz only.
pub const ORB_BASS_SAMPLE_RATE: u32 = 44_100;

/// Parameter numbers for [`orb_bass_set_param`]: orb-engine's live byte indices.
pub const ORB_BASS_TUNE: u8 = tb303::TUNE as u8;
pub const ORB_BASS_CUTOFF: u8 = tb303::CUTOFF as u8;
pub const ORB_BASS_RESONANCE: u8 = tb303::RESONANCE as u8;
pub const ORB_BASS_ENVMOD: u8 = tb303::ENVMOD as u8;
pub const ORB_BASS_DECAY: u8 = tb303::DECAY as u8;
pub const ORB_BASS_ACCENT: u8 = tb303::ACCENT as u8;
pub const ORB_BASS_WAVEFORM: u8 = tb303::WAVEFORM as u8;
/// The largest control value.
pub const ORB_BASS_PARAM_MAX: u8 = 127;

/// The lowest and highest semitone [`orb_bass_note_on`] plays: a step's note 0..12 with its
/// octave down or up. Semitone 0 is the step's note 0 with neither.
pub const ORB_BASS_SEMITONE_MIN: i32 = -12;
pub const ORB_BASS_SEMITONE_MAX: i32 = 24;
/// The semitone of C4 (261.63 Hz), Rack's 0 V on a V/OCT input: semitone 0 is C2, so the
/// voice plays C1..=C4 (with the tune control at its centre).
pub const ORB_BASS_SEMITONE_C4: i32 = 24;

/// The tables, built once for every voice.
fn tables() -> &'static Tables {
    static TABLES: OnceLock<Tables> = OnceLock::new();
    TABLES.get_or_init(Tables::new)
}

/// One voice.
pub struct OrbBass {
    voice: Tb303,
}

impl OrbBass {
    fn new() -> Self {
        OrbBass {
            voice: Tb303::new(),
        }
    }

    fn render(&mut self, out: &mut Block) {
        let ctx = BlockContext {
            tables: tables(),
            meter_index: 0,
            tempo: 0,
            tick: 0,
            stack_word: None,
        };
        self.voice.process(out, &ctx);
    }
}

/// A step's six bytes `[note, slide, accent, up, down, rest]` for a semitone, clamped to
/// [`ORB_BASS_SEMITONE_MIN`]..=[`ORB_BASS_SEMITONE_MAX`].
fn step_bytes(semitone: i32, slide: bool, accent: bool, rest: bool) -> [u8; 6] {
    let s = semitone.clamp(ORB_BASS_SEMITONE_MIN, ORB_BASS_SEMITONE_MAX);
    let (note, up, down) = if s < 0 {
        (s + 12, 0, 1)
    } else if s <= 12 {
        (s, 0, 0)
    } else {
        (s - 12, 1, 0)
    };
    [note as u8, slide as u8, accent as u8, up, down, rest as u8]
}

/// A new voice with ReBirth's default controls, silent, in the 2.0 sound. Free it with
/// [`orb_bass_free`]. The first call also builds the shared tables.
#[unsafe(no_mangle)]
pub extern "C" fn orb_bass_new() -> *mut OrbBass {
    Box::into_raw(Box::new(OrbBass::new()))
}

/// Frees a voice from [`orb_bass_new`]. Null is ignored.
///
/// # Safety
/// `b` is null or a pointer from [`orb_bass_new`] not freed yet.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn orb_bass_free(b: *mut OrbBass) {
    if !b.is_null() {
        // SAFETY: the caller passes a live pointer from `Box::into_raw`.
        drop(unsafe { Box::from_raw(b) });
    }
}

/// Sets a control, `which` one of `ORB_BASS_TUNE`..`ORB_BASS_WAVEFORM`, to `value`. ReBirth's
/// controls run 0..=[`ORB_BASS_PARAM_MAX`] (the waveform: 0 saw, non-zero square); larger
/// values are clamped, because the engine indexes its tune table by `tune >> 2` and its
/// resonance rows by `resonance >> 4`. Other `which` values are ignored. A change reaches the sound at the next block (the
/// decay, the accent and the resonance's accent part at the next note-on, as in ReBirth).
///
/// # Safety
/// `b` is null or a live pointer from [`orb_bass_new`].
#[unsafe(no_mangle)]
pub unsafe extern "C" fn orb_bass_set_param(b: *mut OrbBass, which: u8, value: u8) {
    // SAFETY: the caller's contract.
    let Some(b) = (unsafe { b.as_mut() }) else {
        return;
    };
    if (ORB_BASS_TUNE..=ORB_BASS_WAVEFORM).contains(&which) {
        b.voice.set_param(which, value.min(ORB_BASS_PARAM_MAX));
    }
}

/// The value of a control, 0 for an unknown `which` or a null voice.
///
/// # Safety
/// `b` is null or a live pointer from [`orb_bass_new`].
#[unsafe(no_mangle)]
pub unsafe extern "C" fn orb_bass_get_param(b: *const OrbBass, which: u8) -> u8 {
    // SAFETY: the caller's contract.
    let Some(b) = (unsafe { b.as_ref() }) else {
        return 0;
    };
    if (ORB_BASS_TUNE..=ORB_BASS_WAVEFORM).contains(&which) {
        b.voice.live[which as usize]
    } else {
        0
    }
}

/// The sound model: `false` "ReBirth 2.0" (controls once per block, coefficients ramped),
/// `true` "Vintage" (controls every 4 samples).
///
/// # Safety
/// `b` is null or a live pointer from [`orb_bass_new`].
#[unsafe(no_mangle)]
pub unsafe extern "C" fn orb_bass_set_vintage(b: *mut OrbBass, vintage: bool) {
    // SAFETY: the caller's contract.
    let Some(b) = (unsafe { b.as_mut() }) else {
        return;
    };
    b.voice.set_sound_model(vintage);
}

/// A step: `semitone` from [`ORB_BASS_SEMITONE_MIN`] to [`ORB_BASS_SEMITONE_MAX`] (clamped),
/// split into the step's note and octave up/down. `slide` makes the next step glide and skip
/// this one's note-off; `rest` keeps the gate closed but still sets the pitch and the slide.
///
/// # Safety
/// `b` is null or a live pointer from [`orb_bass_new`].
#[unsafe(no_mangle)]
pub unsafe extern "C" fn orb_bass_note_on(
    b: *mut OrbBass,
    semitone: i32,
    slide: bool,
    accent: bool,
    rest: bool,
) {
    // SAFETY: the caller's contract.
    let Some(b) = (unsafe { b.as_mut() }) else {
        return;
    };
    b.voice.note_on(step_bytes(semitone, slide, accent, rest));
}

/// Closes the gate; does nothing while the last step slides.
///
/// # Safety
/// `b` is null or a live pointer from [`orb_bass_new`].
#[unsafe(no_mangle)]
pub unsafe extern "C" fn orb_bass_note_off(b: *mut OrbBass) {
    // SAFETY: the caller's contract.
    let Some(b) = (unsafe { b.as_mut() }) else {
        return;
    };
    b.voice.note_off();
}

/// ReBirth's reset: the voice's state back to silence (filter, envelopes, pitch, slide). The
/// controls and the sound model are kept.
///
/// # Safety
/// `b` is null or a live pointer from [`orb_bass_new`].
#[unsafe(no_mangle)]
pub unsafe extern "C" fn orb_bass_reset(b: *mut OrbBass) {
    // SAFETY: the caller's contract.
    let Some(b) = (unsafe { b.as_mut() }) else {
        return;
    };
    b.voice.reset();
}

/// Renders the next [`ORB_BASS_BLOCK`] samples at 44.1 kHz into `out`. Null `b` or `out` does
/// nothing.
///
/// # Safety
/// `b` is null or a live pointer from [`orb_bass_new`]; `out` is null or points to
/// [`ORB_BASS_BLOCK`] writable floats.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn orb_bass_render_block(b: *mut OrbBass, out: *mut f32) {
    // SAFETY: the caller's contract.
    let Some(b) = (unsafe { b.as_mut() }) else {
        return;
    };
    // SAFETY: the caller's contract: `BLOCK` writable floats.
    let Some(out) = (unsafe { out.cast::<Block>().as_mut() }) else {
        return;
    };
    b.render(out);
}

pub mod fx;
pub mod master;
pub mod mix;
pub mod pcf;

#[cfg(test)]
mod tests;
