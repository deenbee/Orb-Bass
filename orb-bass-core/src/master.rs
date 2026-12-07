//! The C APIs of ORB Vinyl and ORB BCSH: two units of OpenRB-F38's Master Rack
//! ([`MasterRack`]), the vinyl simulator and the F38-BCSH bitcrusher, each behind an opaque
//! pointer.
//!
//! Each object is a whole Master Rack, switched on, with every unit off but its own: the input
//! trim at 0 dB (a gain of exactly 1), no sub-clean, EQ, stereo, saturation, compressor or
//! limiter. What comes out is what the rack does with that one unit, at 44.1 kHz, stereo, in
//! blocks of any length; the settings are read at the start of each block, as the player reads
//! them. `src/orb_master.h` is the matching C header; the plugin has its own C++ port
//! (`src/Master.cpp`), which `test/master_test.cpp` compares with this one.
//!
//! None of the functions panic. A null pointer is ignored (or gives 0).

use orb_engine::master_rack::{
    Cartridge, CrushMode, MasterRack, MasterRackSettings, VINYL_DELAY,
};

pub const ORB_MASTER_SAMPLE_RATE: u32 = 44_100;
/// The vinyl unit's delay, in samples at 44.1 kHz.
pub const ORB_VINYL_DELAY: u32 = VINYL_DELAY as u32;

/// Parameter numbers for [`orb_vinyl_set_param`].
pub const ORB_VINYL_ENABLED: u8 = 0;
pub const ORB_VINYL_CARTRIDGE: u8 = 1;
pub const ORB_VINYL_CRACKLE: u8 = 2;
pub const ORB_VINYL_DENSITY: u8 = 3;
pub const ORB_VINYL_HISS: u8 = 4;
pub const ORB_VINYL_RUMBLE: u8 = 5;
pub const ORB_VINYL_WOW: u8 = 6;
pub const ORB_VINYL_FLUTTER: u8 = 7;
pub const ORB_VINYL_WEAR: u8 = 8;
pub const ORB_VINYL_RPM45: u8 = 9;
pub const ORB_VINYL_MIX: u8 = 10;
pub const ORB_VINYL_PLAYING: u8 = 11;
pub const ORB_VINYL_PARAMS: u8 = 12;

/// Parameter numbers for [`orb_bcsh_set_param`].
pub const ORB_BCSH_ENABLED: u8 = 0;
pub const ORB_BCSH_MODE: u8 = 1;
pub const ORB_BCSH_RATE: u8 = 2;
pub const ORB_BCSH_BITS: u8 = 3;
pub const ORB_BCSH_MIX: u8 = 4;
pub const ORB_BCSH_LEVEL: u8 = 5;
pub const ORB_BCSH_PARAMS: u8 = 6;

/// A rack with every unit off and its input trim at 0 dB.
fn bare_rack() -> MasterRack {
    let mut s = MasterRackSettings {
        active: true,
        input_trim_db: 0.0,
        ..MasterRackSettings::default()
    };
    s.sub_clean.enabled = false;
    s.eq.enabled = false;
    s.stereo.enabled = false;
    s.vinyl.enabled = false;
    s.bitcrush.enabled = false;
    s.saturation.enabled = false;
    s.compressor.enabled = false;
    s.limiter.enabled = false;
    let mut rack = MasterRack::new();
    rack.settings = s;
    rack.recalculate_filters();
    rack
}

/// A switch: on at 0.5 and above.
fn on(v: f32) -> bool {
    v >= 0.5
}

/// A selector's position: `v` rounded, limited to `0..n` (NaN is 0).
fn index(v: f32, n: i32) -> usize {
    (v.round() as i32).clamp(0, n - 1) as usize
}

pub struct OrbVinyl {
    rack: MasterRack,
}

pub struct OrbBcsh {
    rack: MasterRack,
}

/// Runs `n` frames of `left` and `right` through `rack`, in place.
///
/// # Safety
/// `left` and `right` are null or point to `n` readable and writable floats.
unsafe fn process(rack: &mut MasterRack, left: *mut f32, right: *mut f32, n: u32) {
    if left.is_null() || right.is_null() || n == 0 {
        return;
    }
    // SAFETY: the caller's contract; the two buffers may not overlap.
    let (l, r) = unsafe {
        (
            std::slice::from_raw_parts_mut(left, n as usize),
            std::slice::from_raw_parts_mut(right, n as usize),
        )
    };
    rack.process_stereo(l, r);
}

/// A new vinyl unit, off, at the Master Rack's defaults (moving magnet, crackle 0.4, density
/// 0.4, hiss 0.25, rumble 0.2, wow 0.35, flutter 0.3, wear 0.2, 33 rpm, mix 1), playing.
#[unsafe(no_mangle)]
pub extern "C" fn orb_vinyl_new() -> *mut OrbVinyl {
    Box::into_raw(Box::new(OrbVinyl { rack: bare_rack() }))
}

/// # Safety
/// `p` is null or a pointer from [`orb_vinyl_new`] not freed yet.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn orb_vinyl_free(p: *mut OrbVinyl) {
    if !p.is_null() {
        // SAFETY: a live pointer from `Box::into_raw`.
        drop(unsafe { Box::from_raw(p) });
    }
}

/// Sets parameter `index` ([`ORB_VINYL_ENABLED`]..[`ORB_VINYL_PLAYING`]). The switches
/// (enabled, 45 rpm, playing) are on at 0.5 and above; the cartridge is 0..=3 (moving magnet,
/// moving coil, ceramic, shellac), rounded; the others are stored as given (the rack limits
/// them to 0..1). Anything else is ignored.
///
/// # Safety
/// `p` is null or a live pointer from [`orb_vinyl_new`].
#[unsafe(no_mangle)]
pub unsafe extern "C" fn orb_vinyl_set_param(p: *mut OrbVinyl, index_: u8, value: f32) {
    // SAFETY: the caller's contract.
    let Some(p) = (unsafe { p.as_mut() }) else {
        return;
    };
    let v = &mut p.rack.settings.vinyl;
    match index_ {
        ORB_VINYL_ENABLED => v.enabled = on(value),
        ORB_VINYL_CARTRIDGE => v.cartridge = Cartridge::ALL[index(value, 4)],
        ORB_VINYL_CRACKLE => v.crackle = value,
        ORB_VINYL_DENSITY => v.density = value,
        ORB_VINYL_HISS => v.hiss = value,
        ORB_VINYL_RUMBLE => v.rumble = value,
        ORB_VINYL_WOW => v.wow = value,
        ORB_VINYL_FLUTTER => v.flutter = value,
        ORB_VINYL_WEAR => v.wear = value,
        ORB_VINYL_RPM45 => v.rpm45 = on(value),
        ORB_VINYL_MIX => v.mix = value,
        ORB_VINYL_PLAYING => p.rack.transport_playing = on(value),
        _ => {}
    }
}

/// Processes `n` stereo frames at 44.1 kHz in place.
///
/// # Safety
/// `p` is null or a live pointer from [`orb_vinyl_new`]; `left` and `right` are null or point
/// to `n` readable and writable floats each, not overlapping.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn orb_vinyl_process(p: *mut OrbVinyl, left: *mut f32, right: *mut f32, n: u32) {
    // SAFETY: the caller's contract.
    if let Some(p) = unsafe { p.as_mut() } {
        // SAFETY: the caller's contract.
        unsafe { process(&mut p.rack, left, right, n) };
    }
}

/// Where the record is in its turn (0 to 1), after the last block.
///
/// # Safety
/// `p` is null or a live pointer from [`orb_vinyl_new`].
#[unsafe(no_mangle)]
pub unsafe extern "C" fn orb_vinyl_turn(p: *const OrbVinyl) -> f32 {
    // SAFETY: the caller's contract.
    unsafe { p.as_ref() }.map_or(0.0, |p| p.rack.meters.vinyl_turn)
}

/// A new bitcrusher, off, at the Master Rack's defaults (bitcrush mode, rate 0.35, 8 bits, mix
/// 0.5, level 0 dB).
#[unsafe(no_mangle)]
pub extern "C" fn orb_bcsh_new() -> *mut OrbBcsh {
    Box::into_raw(Box::new(OrbBcsh { rack: bare_rack() }))
}

/// # Safety
/// `p` is null or a pointer from [`orb_bcsh_new`] not freed yet.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn orb_bcsh_free(p: *mut OrbBcsh) {
    if !p.is_null() {
        // SAFETY: a live pointer from `Box::into_raw`.
        drop(unsafe { Box::from_raw(p) });
    }
}

/// Sets parameter `index` ([`ORB_BCSH_ENABLED`]..[`ORB_BCSH_LEVEL`]). Enabled is on at 0.5 and
/// above; the mode is 0..=2 (bitcrush, high crush, sine crush), rounded; rate (0..1), bits
/// (1..16), mix (0..1) and level (dB, -24..6) are stored as given (the rack limits them).
/// Anything else is ignored.
///
/// # Safety
/// `p` is null or a live pointer from [`orb_bcsh_new`].
#[unsafe(no_mangle)]
pub unsafe extern "C" fn orb_bcsh_set_param(p: *mut OrbBcsh, index_: u8, value: f32) {
    // SAFETY: the caller's contract.
    let Some(p) = (unsafe { p.as_mut() }) else {
        return;
    };
    let b = &mut p.rack.settings.bitcrush;
    match index_ {
        ORB_BCSH_ENABLED => b.enabled = on(value),
        ORB_BCSH_MODE => b.mode = CrushMode::ALL[index(value, 3)],
        ORB_BCSH_RATE => b.rate = value,
        ORB_BCSH_BITS => b.bits = value,
        ORB_BCSH_MIX => b.mix = value,
        ORB_BCSH_LEVEL => b.level_db = value,
        _ => {}
    }
}

/// Processes `n` stereo frames at 44.1 kHz in place.
///
/// # Safety
/// `p` is null or a live pointer from [`orb_bcsh_new`]; `left` and `right` are null or point
/// to `n` readable and writable floats each, not overlapping.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn orb_bcsh_process(p: *mut OrbBcsh, left: *mut f32, right: *mut f32, n: u32) {
    // SAFETY: the caller's contract.
    if let Some(p) = unsafe { p.as_mut() } {
        // SAFETY: the caller's contract.
        unsafe { process(&mut p.rack, left, right, n) };
    }
}

/// The peak of the crushed signal in the last block (linear), for the unit's LEDs.
///
/// # Safety
/// `p` is null or a live pointer from [`orb_bcsh_new`].
#[unsafe(no_mangle)]
pub unsafe extern "C" fn orb_bcsh_peak(p: *const OrbBcsh) -> f32 {
    // SAFETY: the caller's contract.
    unsafe { p.as_ref() }.map_or(0.0, |p| p.rack.meters.crush_peak)
}

#[cfg(test)]
mod tests;
