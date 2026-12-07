//! The C API of ORB FX: orb-engine's distortion ([`Distortion`]), delay ([`Delay`]) and
//! compressor ([`Compressor`]) in series, behind an opaque pointer.
//!
//! The chain is one ReBirth mixer channel with the distortion as its insert, the delay as the
//! song's send effect and the compressor on the master (linked stereo) or, optionally, as a
//! second insert on the channel (mono, before the send). Per block of [`ORB_FX_BLOCK`] samples
//! at 44.1 kHz:
//!
//! 1. every 16 blocks, the mixer update's slot 16 of the inserts (their meter check), then the
//!    meter index advances by 23 (mod 64), as in the mixer block `sub_10013444`;
//! 2. `bus` = the input; the distortion, then (channel position) the compressor, process it;
//! 3. the dry signal goes to both outputs unchanged (the channel at level 127, centred, without
//!    the mixer's gain smoothing);
//! 4. `send += bus * sendGain`, with ReBirth 2.0's `sendGain = f32(T[127] * T[send] + 1e-6)`;
//! 5. the delay reads the send bus, adds its line into L and R and refills the send bus;
//! 6. (master position) the compressor processes L and R linked.
//!
//! Each effect runs the engine's own code. The delay line, process-global in ReBirth, is each
//! chain's own here ([`ProcessState`] per chain). `src/orb_fx.h` is the matching C header; the
//! plugin has its own C++ port (`src/Effects.cpp`), which `test/fx_test.cpp` compares with
//! this one.
//!
//! None of the functions panic. A null `OrbFx*` is ignored (or gives 0).

use orb_engine::comp::{self, Compressor};
use orb_engine::delay::{self, Delay};
use orb_engine::dist::{self, Distortion};
use orb_engine::frame::{BLOCK, Block, BlockContext, GUARD, InsertEffect, SendEffect, SongDevice};
use orb_engine::process::ProcessState;

use crate::tables;

pub const ORB_FX_BLOCK: usize = BLOCK;
pub const ORB_FX_SAMPLE_RATE: u32 = 44_100;

/// The effects, for [`orb_fx_set_param`] and [`orb_fx_get_param`].
pub const ORB_FX_DIST: u8 = 0;
pub const ORB_FX_DELAY: u8 = 1;
pub const ORB_FX_COMP: u8 = 2;

/// Their parameter bytes: orb-engine's indices. Index 0 of each is the on switch.
pub const ORB_FX_ENABLED: u8 = 0;
pub const ORB_FX_DIST_AMOUNT: u8 = dist::AMOUNT as u8;
pub const ORB_FX_DIST_SHAPE: u8 = dist::SHAPE as u8;
pub const ORB_FX_DIST_METER: u8 = dist::METER as u8;
pub const ORB_FX_DELAY_STEPS: u8 = delay::STEPS as u8;
pub const ORB_FX_DELAY_MODE: u8 = delay::MODE as u8;
pub const ORB_FX_DELAY_FEEDBACK: u8 = delay::FEEDBACK as u8;
pub const ORB_FX_DELAY_PAN: u8 = delay::PAN as u8;
pub const ORB_FX_DELAY_METER: u8 = delay::METER as u8;
pub const ORB_FX_COMP_AMOUNT: u8 = comp::AMOUNT as u8;
pub const ORB_FX_COMP_THRESHOLD: u8 = comp::THRESHOLD as u8;
pub const ORB_FX_COMP_GAIN_METER: u8 = comp::GAIN_METER as u8;
pub const ORB_FX_COMP_PEAK_METER: u8 = comp::PEAK_METER as u8;

/// The largest send level.
pub const ORB_FX_SEND_MAX: u8 = 127;
/// The tempo before [`orb_fx_set_tempo`], BPM * 1000.
pub const ORB_FX_DEFAULT_TEMPO: u32 = 120_000;
/// The mixer's update period and meter index step (`frame::UPDATE_PERIOD`, `METER_STEP`).
const UPDATE_PERIOD: u32 = 16;
const METER_STEP: usize = 23;

/// The chain.
pub struct OrbFx {
    dist: Distortion,
    delay: Delay,
    comp: Compressor,
    /// The send bus, `GUARD`-filled as the mixer's state starts it.
    send: Block,
    send_level: u8,
    tempo: u32,
    comp_master: bool,
    counter: u32,
    meter_index: usize,
}

impl OrbFx {
    fn new() -> Self {
        OrbFx {
            dist: Distortion::new(),
            delay: Delay::new(ProcessState::new()),
            comp: Compressor::new(),
            send: [GUARD; BLOCK],
            send_level: 0,
            tempo: ORB_FX_DEFAULT_TEMPO,
            comp_master: true,
            counter: 0,
            meter_index: 0,
        }
    }

    fn ctx(&self) -> BlockContext<'static> {
        BlockContext {
            tables: tables(),
            meter_index: self.meter_index,
            tempo: self.tempo,
            tick: 0,
            stack_word: None,
        }
    }

    fn live(&self, effect: u8) -> Option<&[u8]> {
        match effect {
            ORB_FX_DIST => Some(self.dist.live()),
            ORB_FX_DELAY => Some(self.delay.live()),
            ORB_FX_COMP => Some(self.comp.live()),
            _ => None,
        }
    }

    pub(crate) fn process(&mut self, input: &Block, l: &mut Block, r: &mut Block) {
        if self.counter & (UPDATE_PERIOD - 1) == 0 {
            let ctx = self.ctx();
            self.dist.update(&ctx);
            self.comp.update(&ctx);
        }
        self.counter = self.counter.wrapping_add(1);
        self.meter_index = (self.meter_index + METER_STEP) & (BLOCK - 1);
        let ctx = self.ctx();
        let mut bus = *input;
        self.dist.process(&mut bus, &ctx);
        if !self.comp_master {
            self.comp.process(&mut bus, &ctx);
        }
        *l = bus;
        *r = bus;
        let t = &ctx.tables.level;
        let sg = (t[127] as f64 * t[self.send_level as usize] as f64 + GUARD as f64) as f32;
        for (s, &b) in self.send.iter_mut().zip(bus.iter()) {
            *s = (b as f64 * sg as f64 + *s as f64) as f32;
        }
        self.delay.process(&mut self.send, l, r, &ctx);
        if self.comp_master {
            self.comp.process_stereo(l, r, &ctx);
        }
    }
}

/// A new chain: every effect at ReBirth's defaults (all three on), send 0, 120 BPM, the
/// compressor on the master. Free it with [`orb_fx_free`].
#[unsafe(no_mangle)]
pub extern "C" fn orb_fx_new() -> *mut OrbFx {
    Box::into_raw(Box::new(OrbFx::new()))
}

/// Frees a chain from [`orb_fx_new`]. Null is ignored.
///
/// # Safety
/// `f` is null or a pointer from [`orb_fx_new`] not freed yet.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn orb_fx_free(f: *mut OrbFx) {
    if !f.is_null() {
        // SAFETY: the caller passes a live pointer from `Box::into_raw`.
        drop(unsafe { Box::from_raw(f) });
    }
}

/// An effect's set-param, as the song track sets it: the distortion takes controllers 0..2
/// (amount and shape clamped to 127), the delay 0..4 (the pan clamped to 127; steps and mode
/// as given), the compressor 0..2. Anything else is ignored.
///
/// # Safety
/// `f` is null or a live pointer from [`orb_fx_new`].
#[unsafe(no_mangle)]
pub unsafe extern "C" fn orb_fx_set_param(f: *mut OrbFx, effect: u8, ctrl: u8, value: u8) {
    // SAFETY: the caller's contract.
    let Some(f) = (unsafe { f.as_mut() }) else {
        return;
    };
    match effect {
        ORB_FX_DIST => f.dist.set_param(ctrl, value),
        ORB_FX_DELAY => f.delay.set_param(ctrl, value),
        ORB_FX_COMP => f.comp.set_param(ctrl, value),
        _ => {}
    }
}

/// An effect's live parameter byte, meters included (0 for an unknown effect or index).
///
/// # Safety
/// `f` is null or a live pointer from [`orb_fx_new`].
#[unsafe(no_mangle)]
pub unsafe extern "C" fn orb_fx_get_param(f: *const OrbFx, effect: u8, index: u8) -> u8 {
    // SAFETY: the caller's contract.
    let Some(f) = (unsafe { f.as_ref() }) else {
        return 0;
    };
    f.live(effect)
        .and_then(|l| l.get(index as usize).copied())
        .unwrap_or(0)
}

/// The send level 0..=[`ORB_FX_SEND_MAX`] (larger is clamped): how much of the channel feeds
/// the delay.
///
/// # Safety
/// `f` is null or a live pointer from [`orb_fx_new`].
#[unsafe(no_mangle)]
pub unsafe extern "C" fn orb_fx_set_send(f: *mut OrbFx, send: u8) {
    // SAFETY: the caller's contract.
    if let Some(f) = unsafe { f.as_mut() } {
        f.send_level = send.min(ORB_FX_SEND_MAX);
    }
}

/// The song's tempo, BPM * 1000, which the delay reads every 16 blocks.
///
/// # Safety
/// `f` is null or a live pointer from [`orb_fx_new`].
#[unsafe(no_mangle)]
pub unsafe extern "C" fn orb_fx_set_tempo(f: *mut OrbFx, milli_bpm: u32) {
    // SAFETY: the caller's contract.
    if let Some(f) = unsafe { f.as_mut() } {
        f.tempo = milli_bpm;
    }
}

/// The compressor's place: `true` on the master after the delay (stereo, linked), `false` on
/// the channel after the distortion (mono, before the send).
///
/// # Safety
/// `f` is null or a live pointer from [`orb_fx_new`].
#[unsafe(no_mangle)]
pub unsafe extern "C" fn orb_fx_set_comp_on_master(f: *mut OrbFx, master: bool) {
    // SAFETY: the caller's contract.
    if let Some(f) = unsafe { f.as_mut() } {
        f.comp_master = master;
    }
}

/// ReBirth's reset (slot 5 of every effect): the delay line refilled with 1e-6; the
/// distortion's and the compressor's are no-ops. Parameters are kept.
///
/// # Safety
/// `f` is null or a live pointer from [`orb_fx_new`].
#[unsafe(no_mangle)]
pub unsafe extern "C" fn orb_fx_reset(f: *mut OrbFx) {
    // SAFETY: the caller's contract.
    if let Some(f) = unsafe { f.as_mut() } {
        f.dist.reset();
        f.delay.reset();
        f.comp.reset();
    }
}

/// Processes one block: [`ORB_FX_BLOCK`] input samples at 44.1 kHz into the left and right
/// outputs. `input` may be one of the outputs. Any null pointer does nothing.
///
/// # Safety
/// `f` is null or a live pointer from [`orb_fx_new`]; `input` is null or points to
/// [`ORB_FX_BLOCK`] readable floats, `out_l` and `out_r` to as many writable floats each.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn orb_fx_process(
    f: *mut OrbFx,
    input: *const f32,
    out_l: *mut f32,
    out_r: *mut f32,
) {
    // SAFETY: the caller's contract.
    let Some(f) = (unsafe { f.as_mut() }) else {
        return;
    };
    if input.is_null() || out_l.is_null() || out_r.is_null() {
        return;
    }
    // SAFETY: `BLOCK` readable floats; copied first, so the outputs may alias it.
    let inp: Block = unsafe { std::ptr::read(input.cast::<Block>()) };
    let mut l = [0.0f32; BLOCK];
    let mut r = [0.0f32; BLOCK];
    f.process(&inp, &mut l, &mut r);
    // SAFETY: `BLOCK` writable floats each.
    unsafe {
        std::ptr::copy(l.as_ptr(), out_l, BLOCK);
        std::ptr::copy(r.as_ptr(), out_r, BLOCK);
    }
}

#[cfg(test)]
mod tests;
