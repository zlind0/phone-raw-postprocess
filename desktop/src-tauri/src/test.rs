use super::*;
use serde_json::Value;

#[test]
fn raw_extensions() {
    for name in ["a.dng", "b.DNG", "c.cr3", "d.CR3", "e.Cr3"] {
        assert!(supported_extension(Path::new(name)));
    }
    for name in ["a.cr3.jpg", "b.cr2", "c", "d.dng.json"] {
        assert!(!supported_extension(Path::new(name)));
    }
}

fn default_args() -> Vec<f32> {
    let mut args = vec![0.; 34];
    for j in [12, 13, 14, 18, 22, 28, 29, 30] {
        args[j] = 1.;
    }
    args[23] = 75.;
    args[31..].copy_from_slice(&[31., 4., 50.]);
    args
}

#[test]
#[ignore = "set CR3_SAMPLE to an absolute Canon RAW file path"]
fn cr3_sample() {
    let file = PathBuf::from(std::env::var_os("CR3_SAMPLE").unwrap());
    assert!(file.extension().unwrap().eq_ignore_ascii_case("cr3"));
    assert!(list(file.parent().unwrap().into()).unwrap().contains(&file));
    let path = file.to_str().unwrap();
    let meta = String::from_utf8(process(0, path, &[]).unwrap()).unwrap();
    let fields: Vec<_> = meta.split('\t').collect();
    assert!(fields[4].parse::<u32>().unwrap() > 0 && fields[5].parse::<u32>().unwrap() > 0);
    let mut args = default_args();
    args[31] = 28.; // White balance normalization, AHD and lens correction
    let auto: Value = serde_json::from_slice(&process(8, path, &args).unwrap()).unwrap();
    let values: [f32; 3] = serde_json::from_value(auto["values"].clone()).unwrap();
    args[..3].copy_from_slice(&values);
    for op in [1, 2, 3] {
        let jpeg = process(op, path, &args).unwrap();
        assert!(jpeg.starts_with(&[0xff, 0xd8]) && jpeg.ends_with(&[0xff, 0xd9]));
    }
}

#[test]
#[ignore = "set CR3_CHART to an absolute CR3 ColorChecker chart file path"]
fn cr3_chart() {
    let file = PathBuf::from(std::env::var_os("CR3_CHART").unwrap());
    assert!(file.is_file());
    assert!(file.extension().unwrap().eq_ignore_ascii_case("cr3"));
    let path = file.to_str().unwrap();
    // profile() reuses the same pipeline: chart detection (op 4) and CCM fitting
    // (op 5) with its own assertions, then the fitted args drive preview op 2.
    let args = profile(path);
    let jpeg = process(2, path, &args).unwrap();
    assert!(jpeg.starts_with(&[0xff, 0xd8]) && jpeg.ends_with(&[0xff, 0xd9]));
}

const CARDS: [(&str, &str); 4] = [
    ("色卡/IMG20261219172309.dng", "23 mm"),
    ("色卡/IMG20261219172319.dng", "14 mm"),
    ("色卡/IMG20261219172328.dng", "65 mm"),
    ("色卡/IMG20261219172338.dng", "135 mm"),
];

fn source(name: &str) -> String {
    let root = Path::new(env!("CARGO_MANIFEST_DIR")).join("../..");
    let mut path = root.join(name);
    if name.ends_with(".dng") && !path.exists() {
        path = root.join("example_dngs").join(name);
    }
    path.to_string_lossy().into_owned()
}

fn profile(card: &str) -> Vec<f32> {
    let path = source(card);
    let points: Vec<f32> = serde_json::from_slice(&process(4, &path, &[]).unwrap()).unwrap();
    let fit: Value = serde_json::from_slice(&process(5, &path, &points).unwrap()).unwrap();
    assert_eq!(fit["version"], 5);
    assert!(fit["after"].as_f64().unwrap() < fit["before"].as_f64().unwrap());
    let matrix: Vec<f32> = serde_json::from_value(fit["matrix"].clone()).unwrap();
    assert_eq!(matrix.len(), 9);
    assert!(matrix.iter().all(|x| x.is_finite() && x.abs() <= 8.));
    for row in matrix.chunks_exact(3) {
        assert!((row.iter().sum::<f32>() - 1.).abs() < 0.01)
    }
    let neutral: Vec<f32> = serde_json::from_value(fit["neutral"].clone()).unwrap();
    assert_eq!(neutral.len(), 3);
    assert!(neutral.iter().all(|x| *x > 0. && *x <= 20.));
    let mut args = vec![0.; 12];
    args.extend([1., 1.]);
    args.extend(matrix);
    args.extend([0., 0., 0., 0., 0.]);
    args.extend(neutral);
    assert_eq!(args.len(), 31);
    args
}

#[test]
#[ignore = "requires all four ColorChecker DNGs under 色卡/"]
fn charts() {
    fs::create_dir_all(source(".deps/test")).unwrap();
    for (i, (card, _)) in CARDS.iter().enumerate() {
        let path = source(card);
        let args = profile(card);
        let stem = source(&format!(".deps/test/chart{}", i + 1));
        fs::write(format!("{stem}.json"), process(4, &path, &[]).unwrap()).unwrap();
        for op in [2, 3] {
            fs::write(
                format!("{stem}-{op}.jpg"),
                process(op, &path, &args).unwrap(),
            )
            .unwrap();
        }
    }
}

#[test]
#[ignore = "requires the four new chart DNGs and the local OPPO fixture DNGs"]
fn fixtures() {
    fs::create_dir_all(source(".deps/test")).unwrap();
    let base = [
        0., 0., 0., 0., 0., 0., 0., 0., 0., 0., 0., 0., 1., 1., 1., 0., 0., 0., 1., 0., 0., 0., 1.,
    ];
    let _ = profile(CARDS[1].0);
    let _ = profile(CARDS[2].0);
    for (card, name, w, h) in [
        (CARDS[0].0, "IMG20261216102417.dng", 8192, 6144),
        (CARDS[3].0, "IMG20261216163513.dng", 4096, 3072),
    ] {
        let path = source(name);
        let mut adjusted = profile(card);
        adjusted[28..31].fill(1.);
        let preview = process(2, &path, &base).unwrap();
        let rendered = process(2, &path, &adjusted).unwrap();
        assert!(preview != rendered);
        for i in 0..8 {
            let mut a = adjusted.clone();
            a[i] = if i == 0 { 0.3 } else { 35. };
            assert!(
                preview != process(2, &path, &a).unwrap(),
                "slider {i} had no effect"
            );
        }
        for i in 26..28 {
            let mut a = adjusted.clone();
            a[i] = 35.;
            assert!(
                rendered != process(2, &path, &a).unwrap(),
                "slider {i} had no effect"
            );
        }
        adjusted[..14].copy_from_slice(&[
            0.2, 5., -5., -20., 10., 8., -5., 15., 1., 1.5, 0.25, 0.25, 0.5, 0.5,
        ]);
        let jpeg = process(3, &path, &adjusted).unwrap();
        let pos = jpeg.windows(2).position(|x| x == [0xff, 0xc0]).unwrap();
        let size = |offset: usize| u16::from_be_bytes([jpeg[pos + offset], jpeg[pos + offset + 1]]);
        assert_eq!((size(7), size(5)), (w / 2, h / 2));
        fs::write(source(&format!(".deps/test/{name}.jpg")), jpeg).unwrap();
    }
}

#[test]
#[ignore = "requires both December 3 OPPO landscape files"]
fn landscape() {
    fs::create_dir_all(source(".deps/test")).unwrap();
    for (card, name) in [
        (CARDS[2].0, "IMG20261203150939.dng"),
        (CARDS[0].0, "IMG20261203151009.dng"),
    ] {
        let path = source(name);
        let meta = |name: &str| {
            String::from_utf8(process(0, &source(name), &[]).unwrap())
                .unwrap()
                .split('\t')
                .take(3)
                .collect::<Vec<_>>()
                .join("|")
        };
        assert_eq!(meta(card), meta(name));
        let mut args = profile(card);
        args[28..31].fill(1.);
        let original = process(2, &path, &args).unwrap();
        let mut off = args.clone();
        off[14..23].copy_from_slice(&[1., 0., 0., 0., 1., 0., 0., 0., 1.]);
        assert!(process(2, &path, &off).unwrap() == process(2, &path, &args[..26]).unwrap());
        assert_eq!(
            process(2, &path, &args[..23]).unwrap() == process(2, &path, &args[..26]).unwrap(),
            true
        );
        let mut legacy = args[..26].to_vec();
        legacy.extend_from_slice(&args[28..31]);
        assert_eq!(legacy.len(), 29);
        assert!(process(2, &path, &legacy).unwrap() == original);
        for i in 23..28 {
            args[i] = 65.;
            assert!(process(2, &path, &args).unwrap() != original);
            args[i] = 0.;
        }
        for (label, controls) in [
            ("old", [0., 0., 0.]),
            ("mapped", [75., 0., 0.]),
            ("effects", [75., 30., 40.]),
        ] {
            args[23..26].copy_from_slice(&controls);
            fs::write(
                source(&format!(".deps/test/{name}-{label}.jpg")),
                process(2, &path, &args).unwrap(),
            )
            .unwrap();
        }
        let mut off = args.clone();
        off[14..23].copy_from_slice(&[1., 0., 0., 0., 1., 0., 0., 0., 1.]);
        fs::write(
            source(&format!(".deps/test/{name}-off.jpg")),
            process(3, &path, &off).unwrap(),
        )
        .unwrap();
        let jpeg = process(3, &path, &args).unwrap();
        fs::write(source(&format!(".deps/test/{name}-export.jpg")), jpeg).unwrap();
    }
}

#[test]
#[ignore = "requires local DNGs in example_dngs"]
fn auto_samples() {
    let dir = source(".deps/auto");
    fs::create_dir_all(&dir).unwrap();
    let files: Vec<_> = list(source("example_dngs").into())
        .unwrap()
        .into_iter()
        .filter(|p| p.extension().unwrap().eq_ignore_ascii_case("dng"))
        .collect();
    assert!(!files.is_empty());
    for (i, file) in files.iter().enumerate() {
        let path = file.to_str().unwrap();
        let mut args = default_args();
        let before = process(2, path, &args).unwrap();
        let start = std::time::Instant::now();
        let auto = process(8, path, &args).unwrap();
        let result: Value = serde_json::from_slice(&auto).unwrap();
        let values: [f32; 3] = serde_json::from_value(result["values"].clone()).unwrap();
        #[cfg(windows)]
        {
            assert_eq!(result["ccmnet"], true);
            assert_eq!(result["zeroec"], true);
        }
        println!("{i} {values:?} {:?}", start.elapsed());
        assert!(values[0].abs() <= 4. && values[1..].iter().all(|v| v.abs() <= 100.));
        args[..3].copy_from_slice(&values);
        assert_eq!(auto, process(8, path, &args).unwrap());
        fs::write(format!("{dir}/{i}-0.jpg"), before).unwrap();
        fs::write(format!("{dir}/{i}-1.jpg"), process(2, path, &args).unwrap()).unwrap();
    }
}

#[test]
#[ignore = "requires the four local ColorChecker DNGs"]
fn auto_neutrals() {
    // Diagnostic only. Treat each chart like an ordinary photo without
    // supplying its location or fitted calibration to the estimator.
    let mut totals = [0_f32; 2];
    for (card, lens) in CARDS {
        let calibration = profile(card);
        let mut args = vec![0.; 31];
        for i in [12, 13, 14, 18, 22, 28, 29, 30] {
            args[i] = 1.;
        }
        let result: Value = serde_json::from_slice(&process(8, &source(card), &args).unwrap()).unwrap();
        #[cfg(windows)]
        assert_eq!(result["ccmnet"], true);
        let values: [f32; 3] = serde_json::from_value(result["values"].clone()).unwrap();
        let error = |warmth: f32, tint: f32| {
            let grey = [
                (0.008 * warmth).exp2() / calibration[28],
                (0.006 * tint).exp2() / calibration[29],
                (-0.008 * warmth).exp2() / calibration[30],
            ];
            let norm = grey.iter().map(|x| x * x).sum::<f32>().sqrt();
            let cos = grey.iter().sum::<f32>() / (3_f32.sqrt() * norm);
            cos.clamp(-1., 1.).acos().to_degrees()
        };
        let angle = error(values[1], values[2]);
        assert!(angle.is_finite());
        let baseline = error(0., 0.);
        totals[0] += baseline;
        totals[1] += angle;
        println!("{lens} grey reproduction angle: {baseline:.2} -> {angle:.2} deg");
    }
    #[cfg(windows)]
    assert!(totals[1] < totals[0]);
}
