use super::*;

fn run_vinyl(p: *mut OrbVinyl, l: &mut [f32], r: &mut [f32]) {
    unsafe { orb_vinyl_process(p, l.as_mut_ptr(), r.as_mut_ptr(), l.len() as u32) };
}

fn run_bcsh(p: *mut OrbBcsh, l: &mut [f32], r: &mut [f32]) {
    unsafe { orb_bcsh_process(p, l.as_mut_ptr(), r.as_mut_ptr(), l.len() as u32) };
}

fn input(n: usize) -> (Vec<f32>, Vec<f32>) {
    let l = (0..n).map(|i| (i as f32 * 0.031).sin() * 0.5).collect();
    let r = (0..n).map(|i| (i as f32 * 0.017).cos() * 0.4).collect();
    (l, r)
}

#[test]
fn off_is_transparent() {
    let v = orb_vinyl_new();
    let b = orb_bcsh_new();
    let (l0, r0) = input(4096);
    let (mut l, mut r) = (l0.clone(), r0.clone());
    run_vinyl(v, &mut l, &mut r);
    assert_eq!((&l, &r), (&l0, &r0));
    run_bcsh(b, &mut l, &mut r);
    assert_eq!((&l, &r), (&l0, &r0));
    unsafe {
        orb_vinyl_free(v);
        orb_bcsh_free(b);
    }
}

#[test]
fn vinyl_is_delayed_and_noisy() {
    let v = orb_vinyl_new();
    unsafe { orb_vinyl_set_param(v, ORB_VINYL_ENABLED, 1.0) };
    // silence in: the record's noise out
    let (mut l, mut r) = (vec![0.0; 44_100], vec![0.0; 44_100]);
    run_vinyl(v, &mut l, &mut r);
    assert!(l.iter().any(|x| x.abs() > 1e-4));
    // stopped: the noise fades out
    unsafe { orb_vinyl_set_param(v, ORB_VINYL_PLAYING, 0.0) };
    let (mut l, mut r) = (vec![0.0; 44_100], vec![0.0; 44_100]);
    run_vinyl(v, &mut l, &mut r);
    assert!(l[40_000..].iter().all(|x| x.abs() < 1e-3));
    unsafe { orb_vinyl_free(v) };
}

#[test]
fn bcsh_crushes() {
    let b = orb_bcsh_new();
    unsafe {
        orb_bcsh_set_param(b, ORB_BCSH_ENABLED, 1.0);
        orb_bcsh_set_param(b, ORB_BCSH_MIX, 1.0);
        orb_bcsh_set_param(b, ORB_BCSH_RATE, 0.0);
        orb_bcsh_set_param(b, ORB_BCSH_BITS, 2.0);
    }
    let (mut l, mut r) = input(4096);
    run_bcsh(b, &mut l, &mut r);
    // 2 bits: four steps of 0.5 (after the mix's smoothing has settled)
    for x in &l[2000..] {
        assert!((x * 2.0 - (x * 2.0).round()).abs() < 1e-6, "{x}");
    }
    assert!(unsafe { orb_bcsh_peak(b) } > 0.0);
    unsafe { orb_bcsh_free(b) };
}

#[test]
fn header_matches() {
    let h = include_str!("../../../src/orb_master.h");
    let want: &[(&str, i64)] = &[
        ("ORB_MASTER_SAMPLE_RATE", ORB_MASTER_SAMPLE_RATE as i64),
        ("ORB_VINYL_DELAY", ORB_VINYL_DELAY as i64),
        ("ORB_VINYL_ENABLED", ORB_VINYL_ENABLED as i64),
        ("ORB_VINYL_CARTRIDGE", ORB_VINYL_CARTRIDGE as i64),
        ("ORB_VINYL_CRACKLE", ORB_VINYL_CRACKLE as i64),
        ("ORB_VINYL_DENSITY", ORB_VINYL_DENSITY as i64),
        ("ORB_VINYL_HISS", ORB_VINYL_HISS as i64),
        ("ORB_VINYL_RUMBLE", ORB_VINYL_RUMBLE as i64),
        ("ORB_VINYL_WOW", ORB_VINYL_WOW as i64),
        ("ORB_VINYL_FLUTTER", ORB_VINYL_FLUTTER as i64),
        ("ORB_VINYL_WEAR", ORB_VINYL_WEAR as i64),
        ("ORB_VINYL_RPM45", ORB_VINYL_RPM45 as i64),
        ("ORB_VINYL_MIX", ORB_VINYL_MIX as i64),
        ("ORB_VINYL_PLAYING", ORB_VINYL_PLAYING as i64),
        ("ORB_VINYL_PARAMS", ORB_VINYL_PARAMS as i64),
        ("ORB_BCSH_ENABLED", ORB_BCSH_ENABLED as i64),
        ("ORB_BCSH_MODE", ORB_BCSH_MODE as i64),
        ("ORB_BCSH_RATE", ORB_BCSH_RATE as i64),
        ("ORB_BCSH_BITS", ORB_BCSH_BITS as i64),
        ("ORB_BCSH_MIX", ORB_BCSH_MIX as i64),
        ("ORB_BCSH_LEVEL", ORB_BCSH_LEVEL as i64),
        ("ORB_BCSH_PARAMS", ORB_BCSH_PARAMS as i64),
    ];
    for &(name, value) in want {
        let found = h.lines().find_map(|l| {
            let mut w = l.split_whitespace();
            (w.next() == Some("#define") && w.next() == Some(name))
                .then(|| w.next().unwrap().parse::<i64>().unwrap())
        });
        assert_eq!(found, Some(value), "{name}");
    }
}
