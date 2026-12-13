//! The reference of ORB Mix: orb-engine's own mixer ([`Frame::block`], with its
//! [`Frame::mixer_update`]) running four channels whose sources play given blocks, the engine's
//! distortion and compressor as the inserts, and a send effect that hands out the send bus and adds given returns into the master. ORB Mix's C++
//! port (`src/Mixer.hpp`) is compared with it by `test/mix_test.cpp`; the plugin does not use
//! it.
//!
//! The test-only C API: `orb_mix_ref_new`, `_free`, `_set` (the mixer device's controls),
//! `_insert` (a distortion or compressor control), `_block` (one block of the four inputs and the two returns into L, R and the send bus).

use std::sync::{Arc, Mutex};

use orb_engine::comp::Compressor;
use orb_engine::dist::Distortion;
use orb_engine::frame::{
    BLOCK, Block, BlockContext, ChannelDevice, ChannelParams, Devices, Frame, GUARD, MixerParams,
    SendEffect, SongDevice,
};
use orb_engine::tables::Tables;

/// The blocks the sources play and the send effect returns, and the send bus it saw.
struct Feed {
    input: [Block; 4],
    ret: [Block; 2],
    send: Block,
}

type Shared = Arc<Mutex<Feed>>;

struct Source {
    feed: Shared,
    channel: usize,
}

impl SongDevice for Source {}
impl ChannelDevice for Source {
    fn process(&mut self, bus: &mut Block, _ctx: &BlockContext) {
        *bus = self.feed.lock().unwrap().input[self.channel];
    }
}

struct Return {
    feed: Shared,
}

impl SongDevice for Return {}
impl SendEffect for Return {
    fn process(&mut self, send: &mut Block, l: &mut Block, r: &mut Block, _ctx: &BlockContext) {
        let mut f = self.feed.lock().unwrap();
        f.send = *send;
        for i in 0..BLOCK {
            l[i] = (l[i] as f64 + f.ret[0][i] as f64) as f32;
            r[i] = (r[i] as f64 + f.ret[1][i] as f64) as f32;
        }
        send.fill(GUARD);
    }
}

pub struct OrbMixRef {
    frame: Frame,
    feed: Shared,
}

/// A mixer at the mixer device's defaults, after the song ctor's one update.
#[unsafe(no_mangle)]
pub extern "C" fn orb_mix_ref_new() -> *mut OrbMixRef {
    let feed: Shared = Arc::new(Mutex::new(Feed {
        input: [[0.0; BLOCK]; 4],
        ret: [[0.0; BLOCK]; 2],
        send: [GUARD; BLOCK],
    }));
    let mut devices = Devices::placeholders();
    devices.channels = std::array::from_fn(|c| {
        Box::new(Source {
            feed: feed.clone(),
            channel: c,
        }) as Box<dyn ChannelDevice>
    });
    devices.delay = Box::new(Return { feed: feed.clone() });
    devices.dist = Box::new(Distortion::new());
    devices.comp = Box::new(Compressor::new());
    let mut frame = Frame::new(Arc::new(Tables::new()), devices);
    frame.mixer_update();
    Box::into_raw(Box::new(OrbMixRef { frame, feed }))
}

#[unsafe(no_mangle)]
pub extern "C" fn orb_mix_ref_free(m: *mut OrbMixRef) {
    if !m.is_null() {
        drop(unsafe { Box::from_raw(m) });
    }
}

/// The controls: `levels`, `pans`, `sends`, `enabled` and `dists` (4 bytes each), the master,
/// the compressor's place (0 off, 1 master, 2..5 channel 1..4), the Vintage send. Read at the
/// mixer's next update, as the engine reads them.
#[unsafe(no_mangle)]
pub extern "C" fn orb_mix_ref_set(
    m: *mut OrbMixRef,
    levels: *const u8,
    pans: *const u8,
    sends: *const u8,
    enabled: *const u8,
    dists: *const u8,
    master: u8,
    comp_id: u8,
    vintage: bool,
) {
    let Some(m) = (unsafe { m.as_mut() }) else { return };
    let (lv, pn, sn, en, ds) = unsafe {
        (
            std::slice::from_raw_parts(levels, 4),
            std::slice::from_raw_parts(pans, 4),
            std::slice::from_raw_parts(sends, 4),
            std::slice::from_raw_parts(enabled, 4),
            std::slice::from_raw_parts(dists, 4),
        )
    };
    let mut p = MixerParams::default();
    p.master = master;
    p.comp_id = comp_id;
    for c in 0..4 {
        p.channels[c] = ChannelParams {
            enabled: en[c],
            level: lv[c],
            pan: pn[c],
            send: sn[c],
            dist: ds[c],
        };
    }
    m.frame.devices.mixer.live = p;
    m.frame.vintage = vintage;
}

/// A control of an insert, as a track event sets it: `effect` 0 the distortion, 1 the
/// compressor.
#[unsafe(no_mangle)]
pub extern "C" fn orb_mix_ref_insert(m: *mut OrbMixRef, effect: u8, ctrl: u8, value: u8) {
    let Some(m) = (unsafe { m.as_mut() }) else { return };
    if effect == 0 {
        m.frame.devices.dist.set_param(ctrl, value);
    } else {
        m.frame.devices.comp.set_param(ctrl, value);
    }
}

/// One block: `input` is 4 x 64 samples (channel by channel), `ret_l`/`ret_r` the returns; the
/// master into `l` and `r`, the send bus the delay would read into `send`.
#[unsafe(no_mangle)]
pub extern "C" fn orb_mix_ref_block(
    m: *mut OrbMixRef,
    input: *const f32,
    ret_l: *const f32,
    ret_r: *const f32,
    l: *mut f32,
    r: *mut f32,
    send: *mut f32,
) {
    let Some(m) = (unsafe { m.as_mut() }) else { return };
    {
        let mut f = m.feed.lock().unwrap();
        let inp = unsafe { std::slice::from_raw_parts(input, 4 * BLOCK) };
        for c in 0..4 {
            f.input[c].copy_from_slice(&inp[c * BLOCK..(c + 1) * BLOCK]);
        }
        f.ret[0].copy_from_slice(unsafe { std::slice::from_raw_parts(ret_l, BLOCK) });
        f.ret[1].copy_from_slice(unsafe { std::slice::from_raw_parts(ret_r, BLOCK) });
    }
    let mut bl = [0.0f32; BLOCK];
    let mut br = [0.0f32; BLOCK];
    let _ = m.frame.block(&mut bl, &mut br);
    let f = m.feed.lock().unwrap();
    unsafe {
        std::slice::from_raw_parts_mut(l, BLOCK).copy_from_slice(&bl);
        std::slice::from_raw_parts_mut(r, BLOCK).copy_from_slice(&br);
        std::slice::from_raw_parts_mut(send, BLOCK).copy_from_slice(&f.send);
    }
}
