//! The C API of ORB PCF: orb-engine's PCF insert ([`Pcf`]), ReBirth 2.0's pattern controlled
//! filter, behind an opaque pointer.
//!
//! The PCF is one mixer channel's insert. Per block of [`ORB_PCF_BLOCK`] samples at 44.1 kHz:
//!
//! 1. every 16 blocks, the mixer update's slot 16 (its meter check), then the meter index
//!    advances by 23 (mod 64), as in the mixer block `sub_10013444`;
//! 2. the PCF processes the block in place, its pattern step following `tick`, the song
//!    position in ticks (48 per 16th) that the caller passes.
//!
//! The wave (the pattern) is limited to the 55 patterns, 0..=54: past them the original reads
//! the bytes after its pattern data, and 17 of those waves divide by zero. The other controllers
//! are limited to 0..=127, as ReBirth's song loader limits them. `src/orb_pcf.h` is the
//! matching C header; the plugin has its own C++ port (`src/Pcf.cpp`), which
//! `test/pcf_test.cpp` compares with this one.
//!
//! None of the functions panic. A null `OrbPcf*` is ignored (or gives 0).

use orb_engine::frame::{BLOCK, Block, BlockContext, InsertEffect, SongDevice};
use orb_engine::pcf::{self, Pcf};

use crate::tables;

pub const ORB_PCF_BLOCK: usize = BLOCK;
pub const ORB_PCF_SAMPLE_RATE: u32 = 44_100;

/// The parameter bytes: orb-engine's indices.
pub const ORB_PCF_ENABLED: u8 = pcf::ENABLED as u8;
pub const ORB_PCF_FREQUENCY: u8 = pcf::FREQUENCY as u8;
pub const ORB_PCF_RESONANCE: u8 = pcf::RESONANCE as u8;
pub const ORB_PCF_AMOUNT: u8 = pcf::AMOUNT as u8;
pub const ORB_PCF_WAVE: u8 = pcf::WAVE as u8;
pub const ORB_PCF_DECAY: u8 = pcf::DECAY as u8;
pub const ORB_PCF_MODE: u8 = pcf::MODE as u8;
pub const ORB_PCF_METER: u8 = pcf::METER as u8;
/// The number of patterns ([`ORB_PCF_WAVE`] 0..ORB_PCF_WAVES).
pub const ORB_PCF_WAVES: u8 = 55;
/// The ticks of one 16th.
pub const ORB_PCF_TICKS_PER_STEP: i32 = 48;
/// The mixer's update period and meter index step (`frame::UPDATE_PERIOD`, `METER_STEP`).
const UPDATE_PERIOD: u32 = 16;
const METER_STEP: usize = 23;

/// The PCF with its mixer counters.
pub struct OrbPcf {
    pcf: Pcf,
    counter: u32,
    meter_index: usize,
}

impl OrbPcf {
    fn new() -> Self {
        OrbPcf {
            pcf: Pcf::new(),
            counter: 0,
            meter_index: 0,
        }
    }

    fn ctx(&self, tick: i32) -> BlockContext<'static> {
        BlockContext {
            tables: tables(),
            meter_index: self.meter_index,
            tempo: 120_000,
            tick,
            stack_word: None,
        }
    }

    pub(crate) fn process(&mut self, bus: &mut Block, tick: i32) {
        if self.counter & (UPDATE_PERIOD - 1) == 0 {
            let ctx = self.ctx(tick);
            self.pcf.update(&ctx);
        }
        self.counter = self.counter.wrapping_add(1);
        self.meter_index = (self.meter_index + METER_STEP) & (BLOCK - 1);
        let ctx = self.ctx(tick);
        self.pcf.process(bus, &ctx);
    }
}

/// A new PCF at ReBirth's defaults (on, frequency 70, resonance 64, amount 40, wave 24, decay
/// 90, low-pass). Free it with [`orb_pcf_free`].
#[unsafe(no_mangle)]
pub extern "C" fn orb_pcf_new() -> *mut OrbPcf {
    Box::into_raw(Box::new(OrbPcf::new()))
}

/// Frees a PCF from [`orb_pcf_new`]. Null is ignored.
///
/// # Safety
/// `p` is null or a pointer from [`orb_pcf_new`] not freed yet.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn orb_pcf_free(p: *mut OrbPcf) {
    if !p.is_null() {
        // SAFETY: the caller passes a live pointer from `Box::into_raw`.
        drop(unsafe { Box::from_raw(p) });
    }
}

/// Sets controller `ctrl` (0..=6, [`ORB_PCF_ENABLED`]..[`ORB_PCF_MODE`]): the wave clamped to
/// 0..=54, the others to 0..=127; the mode is low-pass at 1, band-pass otherwise. Anything else
/// is ignored.
///
/// # Safety
/// `p` is null or a live pointer from [`orb_pcf_new`].
#[unsafe(no_mangle)]
pub unsafe extern "C" fn orb_pcf_set_param(p: *mut OrbPcf, ctrl: u8, value: u8) {
    // SAFETY: the caller's contract.
    let Some(p) = (unsafe { p.as_mut() }) else {
        return;
    };
    let v = if ctrl == ORB_PCF_WAVE {
        value.min(ORB_PCF_WAVES - 1)
    } else {
        value.min(127)
    };
    p.pcf.set_param(ctrl, v);
}

/// A live parameter byte, the meter included (0 for an unknown index).
///
/// # Safety
/// `p` is null or a live pointer from [`orb_pcf_new`].
#[unsafe(no_mangle)]
pub unsafe extern "C" fn orb_pcf_get_param(p: *const OrbPcf, index: u8) -> u8 {
    // SAFETY: the caller's contract.
    let Some(p) = (unsafe { p.as_ref() }) else {
        return 0;
    };
    p.pcf.live().get(index as usize).copied().unwrap_or(0)
}

/// The envelope (0..511, the filter table's index), for a display.
///
/// # Safety
/// `p` is null or a live pointer from [`orb_pcf_new`].
#[unsafe(no_mangle)]
pub unsafe extern "C" fn orb_pcf_envelope(p: *const OrbPcf) -> f32 {
    // SAFETY: the caller's contract.
    unsafe { p.as_ref() }.map_or(0.0, |p| p.pcf.env)
}

/// Processes one block of [`ORB_PCF_BLOCK`] samples at 44.1 kHz in place, at song position
/// `tick` (48 ticks per 16th). A null pointer does nothing.
///
/// # Safety
/// `p` is null or a live pointer from [`orb_pcf_new`]; `buf` is null or points to
/// [`ORB_PCF_BLOCK`] readable and writable floats.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn orb_pcf_process(p: *mut OrbPcf, buf: *mut f32, tick: i32) {
    // SAFETY: the caller's contract.
    let Some(p) = (unsafe { p.as_mut() }) else {
        return;
    };
    if buf.is_null() {
        return;
    }
    // SAFETY: `BLOCK` floats, read and written back.
    let mut bus: Block = unsafe { std::ptr::read(buf.cast::<Block>()) };
    p.process(&mut bus, tick);
    // SAFETY: as above.
    unsafe { std::ptr::copy(bus.as_ptr(), buf, BLOCK) };
}

/// The length (in steps) and resolution (steps per bar: 8, 16 or 32) of a wave (clamped to
/// 0..=54).
#[unsafe(no_mangle)]
pub extern "C" fn orb_pcf_pattern(wave: u8, length: *mut u16, resolution: *mut u16) {
    let (l, r) = pcf::pattern(wave.min(ORB_PCF_WAVES - 1));
    // SAFETY: null or writable, the caller's contract.
    unsafe {
        if let Some(x) = length.as_mut() {
            *x = l;
        }
        if let Some(x) = resolution.as_mut() {
            *x = r;
        }
    }
}

#[cfg(test)]
mod tests;
