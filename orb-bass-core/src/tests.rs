use super::*;

/// One event of a test script, applied to both the C API and a bare engine voice.
#[derive(Clone, Copy)]
enum Ev {
    On(i32, bool, bool, bool),
    Off,
    Param(u8, u8),
    Vintage(bool),
    Render(usize),
}

/// A bass line that touches every path: plain notes, accents, a slide chain with a rest,
/// octaves up and down, control changes, both sound models and the square wave.
fn script() -> Vec<Ev> {
    use Ev::*;
    vec![
        Render(2),
        On(0, false, false, false),
        Render(5),
        Off,
        Render(3),
        On(7, false, true, false),
        Render(4),
        Param(ORB_BASS_CUTOFF, 90),
        Param(ORB_BASS_RESONANCE, 120),
        Param(ORB_BASS_ENVMOD, 100),
        Render(3),
        Off,
        On(-5, true, false, false),
        Render(6),
        Off,
        On(19, true, true, false),
        Render(6),
        Off,
        On(12, false, false, true),
        Render(4),
        On(24, false, false, false),
        Render(3),
        Param(ORB_BASS_WAVEFORM, 1),
        Param(ORB_BASS_DECAY, 10),
        Param(ORB_BASS_TUNE, 127),
        On(-12, false, true, false),
        Render(8),
        Off,
        Vintage(true),
        On(3, false, false, false),
        Render(5),
        Off,
        On(5, true, true, false),
        Render(5),
        On(10, false, false, false),
        Render(5),
        Off,
        Render(10),
    ]
}

/// The engine voice driven by hand with the step bytes the API should produce.
fn engine_render(script: &[Ev]) -> Vec<f32> {
    let mut v = Tb303::new();
    let ctx = BlockContext {
        tables: tables(),
        meter_index: 0,
        tempo: 0,
        tick: 0,
        stack_word: None,
    };
    let mut out = Vec::new();
    for ev in script {
        match *ev {
            Ev::On(s, slide, acc, rest) => v.note_on(step_bytes(s, slide, acc, rest)),
            Ev::Off => v.note_off(),
            Ev::Param(w, x) => v.set_param(w, x),
            Ev::Vintage(on) => v.set_sound_model(on),
            Ev::Render(n) => {
                for _ in 0..n {
                    let mut b = [0.0; BLOCK];
                    v.process(&mut b, &ctx);
                    out.extend(b);
                }
            }
        }
    }
    out
}

/// The same script through the C functions.
fn api_render(script: &[Ev]) -> Vec<f32> {
    let b = orb_bass_new();
    let mut out = Vec::new();
    unsafe {
        for ev in script {
            match *ev {
                Ev::On(s, slide, acc, rest) => orb_bass_note_on(b, s, slide, acc, rest),
                Ev::Off => orb_bass_note_off(b),
                Ev::Param(w, x) => orb_bass_set_param(b, w, x),
                Ev::Vintage(on) => orb_bass_set_vintage(b, on),
                Ev::Render(n) => {
                    for _ in 0..n {
                        let mut blk = [0.0f32; ORB_BASS_BLOCK];
                        orb_bass_render_block(b, blk.as_mut_ptr());
                        out.extend(blk);
                    }
                }
            }
        }
        orb_bass_free(b);
    }
    out
}

#[test]
fn bit_identical_to_the_engine() {
    let s = script();
    let api = api_render(&s);
    let eng = engine_render(&s);
    assert_eq!(api.len(), eng.len());
    for (i, (a, e)) in api.iter().zip(&eng).enumerate() {
        assert_eq!(a.to_bits(), e.to_bits(), "sample {i}: {a} != {e}");
    }
    // and it is not silence
    let peak = api.iter().fold(0.0f32, |m, x| m.max(x.abs()));
    assert!(peak > 0.01 && peak.is_finite(), "peak {peak}");
}

#[test]
fn semitones_split_into_note_and_octave() {
    // tune 64 is 0 semitones, so the target pitch is (semis*64 + 3072)*16 (tb303.rs, note-on)
    for s in ORB_BASS_SEMITONE_MIN..=ORB_BASS_SEMITONE_MAX {
        let [note, _, _, up, down, _] = step_bytes(s, false, false, false);
        assert!(note <= 12 && up + down <= 1, "semitone {s}");
        let mut v = Tb303::new();
        v.note_on(step_bytes(s, false, false, false));
        assert_eq!(
            v.pitch_target,
            ((s * 64 + 3072) * 16) as u32,
            "semitone {s}"
        );
    }
    // out of range: clamped
    assert_eq!(
        step_bytes(-100, false, false, false),
        step_bytes(-12, false, false, false)
    );
    assert_eq!(
        step_bytes(100, false, false, false),
        step_bytes(24, false, false, false)
    );
    assert_eq!(step_bytes(3, true, true, true), [3, 1, 1, 0, 0, 1]);
}

#[test]
fn params_are_clamped_and_filtered() {
    let b = orb_bass_new();
    unsafe {
        for w in ORB_BASS_TUNE..=ORB_BASS_WAVEFORM {
            orb_bass_set_param(b, w, 255);
            assert_eq!(orb_bass_get_param(b, w), ORB_BASS_PARAM_MAX);
        }
        // the enable and pattern bytes are not controls here
        orb_bass_set_param(b, tb303::ENABLED as u8, 0);
        orb_bass_set_param(b, tb303::PATTERN as u8, 5);
        assert_eq!((*b).voice.live[tb303::ENABLED], 1);
        assert_eq!((*b).voice.live[tb303::PATTERN], 0);
        assert_eq!(orb_bass_get_param(b, 0), 0);
        assert_eq!(orb_bass_get_param(b, 200), 0);
        // the clamped extremes play without a panic in both sound models
        let mut blk = [0.0f32; ORB_BASS_BLOCK];
        for vintage in [false, true] {
            orb_bass_set_vintage(b, vintage);
            orb_bass_note_on(b, ORB_BASS_SEMITONE_MAX, false, true, false);
            orb_bass_render_block(b, blk.as_mut_ptr());
            assert!(blk.iter().all(|x| x.is_finite()));
        }
        orb_bass_free(b);
    }
}

#[test]
fn reset_silences() {
    let b = orb_bass_new();
    let mut blk = [0.0f32; ORB_BASS_BLOCK];
    unsafe {
        orb_bass_note_on(b, 0, true, true, false);
        for _ in 0..4 {
            orb_bass_render_block(b, blk.as_mut_ptr());
        }
        orb_bass_set_param(b, ORB_BASS_CUTOFF, 100);
        orb_bass_reset(b);
        let v = &(*b).voice;
        assert_eq!((v.gate, v.amp, v.env, v.slide), (0.0, 0.0, 0.0, false));
        assert_eq!(orb_bass_get_param(b, ORB_BASS_CUTOFF), 100);
        // ReBirth's reset keeps the 2.0 coefficients, so the first block ramps the old input
        // gain down to 0; the filter's tail then dies out
        for _ in 0..40 {
            orb_bass_render_block(b, blk.as_mut_ptr());
        }
        assert!(blk.iter().all(|x| x.abs() < 1e-4), "{blk:?}");
        orb_bass_free(b);
    }
}

#[test]
fn null_pointers_are_ignored() {
    let mut blk = [1.0f32; ORB_BASS_BLOCK];
    unsafe {
        orb_bass_free(std::ptr::null_mut());
        orb_bass_set_param(std::ptr::null_mut(), ORB_BASS_CUTOFF, 1);
        orb_bass_note_on(std::ptr::null_mut(), 0, false, false, false);
        orb_bass_note_off(std::ptr::null_mut());
        orb_bass_reset(std::ptr::null_mut());
        orb_bass_set_vintage(std::ptr::null_mut(), true);
        orb_bass_render_block(std::ptr::null_mut(), blk.as_mut_ptr());
        assert_eq!(orb_bass_get_param(std::ptr::null(), ORB_BASS_CUTOFF), 0);
        let b = orb_bass_new();
        orb_bass_render_block(b, std::ptr::null_mut());
        orb_bass_free(b);
    }
    assert!(blk.iter().all(|&x| x == 1.0));
}

/// The hand-written header's constants are the crate's.
#[test]
fn header_matches() {
    let h = include_str!("../../src/orb_bass.h");
    let want: &[(&str, i64)] = &[
        ("ORB_BASS_BLOCK", ORB_BASS_BLOCK as i64),
        ("ORB_BASS_SAMPLE_RATE", ORB_BASS_SAMPLE_RATE as i64),
        ("ORB_BASS_PARAM_MAX", ORB_BASS_PARAM_MAX as i64),
        ("ORB_BASS_TUNE", ORB_BASS_TUNE as i64),
        ("ORB_BASS_CUTOFF", ORB_BASS_CUTOFF as i64),
        ("ORB_BASS_RESONANCE", ORB_BASS_RESONANCE as i64),
        ("ORB_BASS_ENVMOD", ORB_BASS_ENVMOD as i64),
        ("ORB_BASS_DECAY", ORB_BASS_DECAY as i64),
        ("ORB_BASS_ACCENT", ORB_BASS_ACCENT as i64),
        ("ORB_BASS_WAVEFORM", ORB_BASS_WAVEFORM as i64),
        ("ORB_BASS_SEMITONE_MIN", ORB_BASS_SEMITONE_MIN as i64),
        ("ORB_BASS_SEMITONE_MAX", ORB_BASS_SEMITONE_MAX as i64),
        ("ORB_BASS_SEMITONE_C4", ORB_BASS_SEMITONE_C4 as i64),
    ];
    for &(name, value) in want {
        let found = h.lines().find_map(|l| {
            let mut w = l.split_whitespace();
            (w.next() == Some("#define") && w.next() == Some(name)).then(|| {
                w.next()
                    .unwrap()
                    .trim_matches(['(', ')'])
                    .parse::<i64>()
                    .unwrap()
            })
        });
        assert_eq!(found, Some(value), "{name}");
    }
    for f in [
        "orb_bass_new",
        "orb_bass_free",
        "orb_bass_set_param",
        "orb_bass_get_param",
        "orb_bass_set_vintage",
        "orb_bass_note_on",
        "orb_bass_note_off",
        "orb_bass_reset",
        "orb_bass_render_block",
    ] {
        assert!(h.contains(&format!("{f}(")), "{f} missing from the header");
    }
}

/// Semitone 0 is C2 and [`ORB_BASS_SEMITONE_C4`] is C4, Rack's 0 V on a V/OCT input.
#[test]
fn semitones_are_concert_pitch() {
    let t = tables();
    let hz = |s: i32| t.tb303_pitch[(s * 64 + 3072) as usize] as f64 * 44100.0 / 2.0;
    let c4 = 440.0 * 2f64.powf(-9.0 / 12.0);
    for s in ORB_BASS_SEMITONE_MIN..=ORB_BASS_SEMITONE_MAX {
        let want = c4 * 2f64.powf((s - ORB_BASS_SEMITONE_C4) as f64 / 12.0);
        assert!(
            (hz(s) / want - 1.0).abs() < 1e-3,
            "semitone {s}: {} Hz",
            hz(s)
        );
    }
}

/// Writes src/Tb303Tables.cpp, the 303 tables of orb-engine as f32 bit patterns, for the
/// plugin's C++ voice. Run: cargo test write_cpp_tables -- --ignored
#[test]
#[ignore]
fn write_cpp_tables() {
    use std::fmt::Write as _;
    let t = tables();
    let mut s = String::new();
    s.push_str(
        "// Generated by orb-bass-core (cargo test write_cpp_tables -- --ignored): orb-engine's\n\
         // 303 tables (tables/mod.rs: tb303_pitch, tb303_filter, tb303_smoother) as f32 bit\n\
         // patterns, so the C++ voice reads exactly the values the Rust engine computes. Do not edit.\n\
         #include \"Tb303Tables.hpp\"\n\nnamespace orb303 {\n\n",
    );
    s.push_str("const uint32_t PITCH_BITS[PITCH_LEN] = {\n");
    for row in t.tb303_pitch.chunks(8) {
        s.push('\t');
        for v in row {
            write!(s, "0x{:08X}u, ", v.to_bits()).unwrap();
        }
        s.push('\n');
    }
    s.push_str("};\n\nconst uint32_t FILTER_BITS[FILTER_ROWS][FILTER_LEN][4] = {\n");
    for row in t.tb303_filter.iter() {
        s.push_str("\t{\n");
        for c in row.iter() {
            write!(
                s,
                "\t\t{{0x{:08X}u, 0x{:08X}u, 0x{:08X}u, 0x{:08X}u}},\n",
                c[0].to_bits(),
                c[1].to_bits(),
                c[2].to_bits(),
                c[3].to_bits()
            )
            .unwrap();
        }
        s.push_str("\t},\n");
    }
    let k = &t.tb303_smoother;
    write!(
        s,
        "}};\n\n// b2, a, g\nconst uint32_t SMOOTHER_BITS[3] = {{0x{:08X}u, 0x{:08X}u, 0x{:08X}u}};\n\n}}  // namespace orb303\n",
        k.b2.to_bits(),
        k.a.to_bits(),
        k.g.to_bits()
    )
    .unwrap();
    std::fs::write("../src/Tb303Tables.cpp", s).unwrap();
}
