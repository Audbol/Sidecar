//! The Q1202USB measurement kit's tool (`tools/q1202/MEASURING.md`): writes the test signals, lists
//! the takes, and turns a folder of recordings into a calibration table for `livedaw_dsp::xenyx1202`.
//!
//! cargo run --release -p livedaw-engine --example q1202_measure -- signals FOLDER
//! cargo run --release -p livedaw-engine --example q1202_measure -- takes
//! cargo run --release -p livedaw-engine --example q1202_measure -- analyze FOLDER [--source TEXT] [--out FILE]
//! cargo run --release -p livedaw-engine --example q1202_measure -- simulate FOLDER
//!
//! `signals` writes the five signals (24-bit, 48 kHz, the same on L and R). `analyze` reads the
//! takes `FOLDER/<take>.wav` (any of `takes`; 16/24/32-bit or float, any sample rate), prints what
//! it found and the table as Rust source (and writes it to FILE). `simulate` records Sidecar's own
//! Q1202USB into FOLDER the way the procedure records the real one: analysed, it gives Sidecar's
//! table back, which checks the kit end to end.

#[path = "../tests/common/q1202_takes.rs"]
mod q1202_takes;

use livedaw_dsp::xenyx1202::measure::{self, Signal, Take, SAMPLE_RATE, TAKES};
use livedaw_recorder::wav::{SampleFormat, WavReader, WavWriter};
use std::path::{Path, PathBuf};

fn main() {
    let args: Vec<String> = std::env::args().skip(1).collect();
    let result = match args.first().map(String::as_str) {
        Some("signals") => folder(&args).and_then(|d| signals(&d)),
        Some("takes") => {
            takes();
            Ok(())
        }
        Some("analyze") => folder(&args).and_then(|d| analyze(&d, &args[2..])),
        Some("simulate") => folder(&args).and_then(|d| simulate(&d)),
        _ => {
            Err("usage: q1202_measure signals FOLDER | takes | analyze FOLDER [--source TEXT] [--out FILE] | simulate FOLDER"
                .into())
        }
    };
    if let Err(e) = result {
        eprintln!("{e}");
        std::process::exit(1);
    }
}

fn folder(args: &[String]) -> Result<PathBuf, String> {
    args.get(1).map(PathBuf::from).ok_or_else(|| "which folder?".to_string())
}

fn write_wav(path: &Path, channels: &[&[f32]], sr: u32, format: SampleFormat) -> Result<(), String> {
    let err = |e: std::io::Error| format!("{}: {e}", path.display());
    let mut w = WavWriter::create_with_format(path, channels.len(), sr, format).map_err(err)?;
    let n = channels.iter().map(|c| c.len()).min().unwrap_or(0);
    for start in (0..n).step_by(4096) {
        let len = (n - start).min(4096);
        let parts: Vec<&[f32]> = channels.iter().map(|c| &c[start..start + len]).collect();
        w.write_planar(&parts, len).map_err(err)?;
    }
    w.finalize().map_err(err)?;
    Ok(())
}

fn signals(dir: &Path) -> Result<(), String> {
    for s in Signal::ALL {
        let x = s.render(SAMPLE_RATE);
        let path = dir.join(s.file_name());
        write_wav(&path, &[&x, &x], SAMPLE_RATE, SampleFormat::Int24)?;
        println!("{} ({:.0} s)", path.display(), x.len() as f64 / SAMPLE_RATE as f64);
    }
    Ok(())
}

fn takes() {
    for t in TAKES {
        println!("{:<9} play {:<11} {}", t.name, t.signal.file_name(), t.what);
    }
}

fn read_take(path: &Path, name: &str) -> Result<Take, String> {
    let err = |e: std::io::Error| format!("{}: {e}", path.display());
    let mut r = WavReader::open(path).map_err(err)?;
    let info = *r.info();
    let n = info.frames as usize;
    let mut channels = vec![vec![0.0f32; n]; info.channels.max(1)];
    {
        let mut parts: Vec<&mut [f32]> = channels.iter_mut().map(|c| c.as_mut_slice()).collect();
        r.read(0, &mut parts).map_err(err)?;
    }
    Ok(Take { name: name.to_string(), channels, sr: info.sample_rate as f64 })
}

fn analyze(dir: &Path, rest: &[String]) -> Result<(), String> {
    let mut source = "Measured on the owner's Q1202USB (q1202_measure)".to_string();
    let mut out: Option<PathBuf> = None;
    let mut it = rest.iter();
    while let Some(a) = it.next() {
        match a.as_str() {
            "--source" => source = it.next().cloned().ok_or("--source TEXT")?,
            "--out" => out = Some(it.next().map(PathBuf::from).ok_or("--out FILE")?),
            other => return Err(format!("unknown argument {other}")),
        }
    }
    let mut found = Vec::new();
    for t in TAKES {
        let path = dir.join(format!("{}.wav", t.name));
        if path.exists() {
            found.push(read_take(&path, t.name)?);
        }
    }
    if found.is_empty() {
        return Err(format!("no takes in {} (names: q1202_measure takes)", dir.display()));
    }
    let names: Vec<&str> = found.iter().map(|t| t.name.as_str()).collect();
    println!("takes: {}", names.join(", "));
    let missing: Vec<&str> = TAKES.iter().map(|t| t.name).filter(|n| !names.contains(n)).collect();
    if !missing.is_empty() {
        println!("not recorded (their values stay Sidecar's estimates): {}", missing.join(", "));
    }
    let source: &'static str = Box::leak(source.into_boxed_str());
    let report = measure::analyze(&found, source);
    println!();
    for l in &report.lines {
        println!("{l}");
    }
    println!();
    println!("measured: {}", if report.measured.is_empty() { "nothing".to_string() } else { report.measured.join(", ") });
    let text = measure::calibration_source(&report.cal, "MEASURED");
    println!();
    print!("{text}");
    if let Some(path) = out {
        std::fs::write(&path, &text).map_err(|e| format!("{}: {e}", path.display()))?;
        println!("written to {}", path.display());
    }
    Ok(())
}

fn simulate(dir: &Path) -> Result<(), String> {
    for spec in TAKES {
        let take = q1202_takes::render_take(spec);
        let path = dir.join(format!("{}.wav", spec.name));
        let parts: Vec<&[f32]> = take.channels.iter().map(|c| c.as_slice()).collect();
        write_wav(&path, &parts, SAMPLE_RATE, SampleFormat::Float32)?;
        println!("{}", path.display());
    }
    Ok(())
}
