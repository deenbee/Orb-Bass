use super::*;

fn chain() -> *mut OrbFx {
    orb_fx_new()
}

fn run(f: *mut OrbFx, input: &[f32]) -> (Vec<f32>, Vec<f32>) {
    let (mut l, mut r) = (Vec::new(), Vec::new());
    for blk in input.chunks(ORB_FX_BLOCK) {
        let mut i = [0.0f32; ORB_FX_BLOCK];
        i[..blk.len()].copy_from_slice(blk);
        let (mut bl, mut br) = ([0.0f32; ORB_FX_BLOCK], [0.0f32; ORB_FX_BLOCK]);
        unsafe { orb_fx_process(f, i.as_ptr(), bl.as_mut_ptr(), br.as_mut_ptr()) };
        l.extend(bl);
        r.extend(br);
    }
    (l, r)
}

/// With every effect off and no send, the chain passes the input through bit for bit.
#[test]
fn all_off_is_transparent() {
    let f = chain();
    unsafe {
        for e in [ORB_FX_DIST, ORB_FX_DELAY, ORB_FX_COMP] {
            orb_fx_set_param(f, e, ORB_FX_ENABLED, 0);
        }
    }
    let input: Vec<f32> = (0..64 * 40)
        .map(|i| ((i as f32) * 0.37).sin() * 0.8)
        .collect();
    let (l, r) = run(f, &input);
    assert_eq!(l, input);
    assert_eq!(r, input);
    unsafe { orb_fx_free(f) };
}

/// An impulse into the delay alone comes back after `steps` sixteenths of the tempo.
#[test]
fn the_delay_follows_the_tempo() {
    let f = chain();
    unsafe {
        orb_fx_set_param(f, ORB_FX_DIST, ORB_FX_ENABLED, 0);
        orb_fx_set_param(f, ORB_FX_COMP, ORB_FX_ENABLED, 0);
        orb_fx_set_send(f, 127);
        orb_fx_set_tempo(f, 120_000);
    }
    let mut input = vec![0.0f32; 64 * 400];
    input[0] = 1.0;
    let (l, _) = run(f, &input);
    // 3 sixteenths at 120 BPM: 3 * 26460000 / 4800 samples
    let echo = delay::length(120_000, 3, 1) as usize;
    assert_eq!(echo, 16537);
    let peak = (1..l.len())
        .max_by(|&a, &b| l[a].abs().total_cmp(&l[b].abs()))
        .unwrap();
    assert_eq!(peak, echo);
    unsafe { orb_fx_free(f) };
}

/// The defaults play without blowing up, and the meters move.
#[test]
fn defaults_are_finite_and_meter() {
    let f = chain();
    unsafe { orb_fx_set_send(f, 100) };
    let input: Vec<f32> = (0..64 * 200)
        .map(|i| ((i as f32) * 0.05).sin() * 0.5)
        .collect();
    let (l, r) = run(f, &input);
    assert!(l.iter().chain(&r).all(|x| x.is_finite()));
    assert!(l.iter().any(|x| x.abs() > 0.01));
    unsafe {
        assert!(orb_fx_get_param(f, ORB_FX_DIST, ORB_FX_DIST_METER) > 0);
        assert!(orb_fx_get_param(f, ORB_FX_COMP, ORB_FX_COMP_PEAK_METER) > 0);
        assert_eq!(orb_fx_get_param(f, 3, 0), 0);
        assert_eq!(orb_fx_get_param(f, ORB_FX_DELAY, 6), 0);
        orb_fx_free(f);
    }
}

#[test]
fn null_pointers_are_ignored() {
    let mut blk = [1.0f32; ORB_FX_BLOCK];
    let p = blk.as_mut_ptr();
    unsafe {
        orb_fx_free(std::ptr::null_mut());
        orb_fx_set_param(std::ptr::null_mut(), 0, 0, 0);
        orb_fx_set_send(std::ptr::null_mut(), 1);
        orb_fx_set_tempo(std::ptr::null_mut(), 1);
        orb_fx_set_comp_on_master(std::ptr::null_mut(), false);
        orb_fx_reset(std::ptr::null_mut());
        orb_fx_process(std::ptr::null_mut(), p, p, p);
        assert_eq!(orb_fx_get_param(std::ptr::null(), 0, 0), 0);
        let f = orb_fx_new();
        orb_fx_process(f, std::ptr::null(), p, p);
        orb_fx_free(f);
    }
    assert!(blk.iter().all(|&x| x == 1.0));
}

/// The hand-written header's constants are the crate's.
#[test]
fn header_matches() {
    let h = include_str!("../../../src/orb_fx.h");
    let want: &[(&str, i64)] = &[
        ("ORB_FX_BLOCK", ORB_FX_BLOCK as i64),
        ("ORB_FX_SAMPLE_RATE", ORB_FX_SAMPLE_RATE as i64),
        ("ORB_FX_DIST", ORB_FX_DIST as i64),
        ("ORB_FX_DELAY", ORB_FX_DELAY as i64),
        ("ORB_FX_COMP", ORB_FX_COMP as i64),
        ("ORB_FX_ENABLED", ORB_FX_ENABLED as i64),
        ("ORB_FX_DIST_AMOUNT", ORB_FX_DIST_AMOUNT as i64),
        ("ORB_FX_DIST_SHAPE", ORB_FX_DIST_SHAPE as i64),
        ("ORB_FX_DIST_METER", ORB_FX_DIST_METER as i64),
        ("ORB_FX_DELAY_STEPS", ORB_FX_DELAY_STEPS as i64),
        ("ORB_FX_DELAY_MODE", ORB_FX_DELAY_MODE as i64),
        ("ORB_FX_DELAY_FEEDBACK", ORB_FX_DELAY_FEEDBACK as i64),
        ("ORB_FX_DELAY_PAN", ORB_FX_DELAY_PAN as i64),
        ("ORB_FX_DELAY_METER", ORB_FX_DELAY_METER as i64),
        ("ORB_FX_COMP_AMOUNT", ORB_FX_COMP_AMOUNT as i64),
        ("ORB_FX_COMP_THRESHOLD", ORB_FX_COMP_THRESHOLD as i64),
        ("ORB_FX_COMP_GAIN_METER", ORB_FX_COMP_GAIN_METER as i64),
        ("ORB_FX_COMP_PEAK_METER", ORB_FX_COMP_PEAK_METER as i64),
        ("ORB_FX_SEND_MAX", ORB_FX_SEND_MAX as i64),
        ("ORB_FX_DEFAULT_TEMPO", ORB_FX_DEFAULT_TEMPO as i64),
    ];
    for &(name, value) in want {
        let found = h.lines().find_map(|l| {
            let mut w = l.split_whitespace();
            (w.next() == Some("#define") && w.next() == Some(name)).then(|| {
                w.next()
                    .unwrap()
                    .trim_matches(['(', ')'])
                    .trim_end_matches('u')
                    .parse::<i64>()
                    .unwrap()
            })
        });
        assert_eq!(found, Some(value), "{name}");
    }
    for f in [
        "orb_fx_new",
        "orb_fx_free",
        "orb_fx_set_param",
        "orb_fx_get_param",
        "orb_fx_set_send",
        "orb_fx_set_tempo",
        "orb_fx_set_comp_on_master",
        "orb_fx_reset",
        "orb_fx_process",
    ] {
        assert!(h.contains(&format!("{f}(")), "{f} missing from the header");
    }
}

fn hex_rows(s: &mut String, vals: impl Iterator<Item = f32>, per_row: usize, indent: &str) {
    use std::fmt::Write as _;
    let v: Vec<f32> = vals.collect();
    for row in v.chunks(per_row) {
        s.push_str(indent);
        for x in row {
            write!(s, "0x{:08X}u, ", x.to_bits()).unwrap();
        }
        s.push('\n');
    }
}

/// Writes src/EffectsTables.cpp, the tables the effects read (tables/mod.rs: the level curve,
/// the level-127 pan row, the distortion's waveshaper) as f32 bit patterns, for the plugin's
/// C++ effects. Run: cargo test write_cpp_fx_tables -- --ignored
#[test]
#[ignore]
fn write_cpp_fx_tables() {
    let t = tables();
    let mut s = String::new();
    s.push_str(
        "// Generated by orb-bass-core (cargo test write_cpp_fx_tables -- --ignored): orb-engine's\n\
         // tables for the effects (tables/mod.rs: level, pan[127], dist_shaper) as f32 bit\n\
         // patterns, so the C++ effects read exactly the values the Rust engine computes. Do not edit.\n\
         #include \"EffectsTables.hpp\"\n\nnamespace orbfx {\n\n",
    );
    s.push_str("const uint32_t LEVEL_BITS[LEVEL_LEN] = {\n");
    hex_rows(&mut s, t.level.iter().copied(), 8, "\t");
    s.push_str("};\n\nconst uint32_t PAN127_BITS[LEVEL_LEN][2] = {\n");
    for p in t.pan[127].iter() {
        s.push_str(&format!(
            "\t{{0x{:08X}u, 0x{:08X}u}},\n",
            p[0].to_bits(),
            p[1].to_bits()
        ));
    }
    s.push_str("};\n\nconst uint32_t SHAPER_BITS[SHAPER_ROWS][SHAPER_LEN] = {\n");
    for row in t.dist_shaper.iter() {
        s.push_str("\t{\n");
        hex_rows(&mut s, row.iter().copied(), 8, "\t\t");
        s.push_str("\t},\n");
    }
    s.push_str("};\n\n}  // namespace orbfx\n");
    std::fs::write("../src/EffectsTables.cpp", s).unwrap();
}
