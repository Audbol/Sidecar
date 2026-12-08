//! The Q1202USB measurement kit: the test signals, and what turns recordings of them into a
//! [`Calibration`] (`tools/q1202/MEASURING.md` is the procedure; the `q1202_measure` example of
//! `livedaw-engine` writes the signals and reads the recordings).
//!
//! Every signal starts with a marker, a 1 kHz burst after half a second of silence, that the
//! analysis finds in a recording; then come [`Segment`]s, steady sines whose level is read in
//! the middle of each, away from the changes. A recording only has to be the mixer's USB
//! output while the signal played: the computer's player and the mixer's clock may differ by
//! the little a take of a minute allows. Every value is read against another take of the same
//! session (the EQ against the flat take, the compressor against COMP 0), so the computer's
//! output and the USB codec's levels cancel.
//!
//! Levels are a sine's peak in dBFS (0 dBFS: a full-scale sine), as the compressor's detector
//! reads them. The anchor is the mixer's ceiling: Sidecar's full scale is where the channel's
//! level steps flatten out (+22 dBu, [`DBU_AT_FS`]), so the levels the compressor works at follow
//! from the steps under it.

use super::{Calibration, CompPoint, DBU_AT_FS, ESTIMATES};
use crate::biquad::BiquadCoeffs;
use std::f64::consts::{PI, TAU};

/// The signals' sample rate.
pub const SAMPLE_RATE: u32 = 48_000;
/// Silence before the marker, the marker (a 1 kHz burst at [`MARKER_DB`]), the silence after it,
/// and the silence at the end (seconds).
pub const LEAD_S: f64 = 0.5;
pub const MARKER_S: f64 = 0.2;
pub const MARKER_DB: f64 = -20.0;
pub const GAP_S: f64 = 0.3;
pub const TAIL_S: f64 = 0.5;
/// Where a signal's segments start, after the marker's start (seconds).
pub const CONTENT_S: f64 = MARKER_S + GAP_S;
/// The level of the steady tone the controls are turned through (dBFS).
pub const TONE_DB: f64 = -40.0;
/// The sweep's level (dBFS).
pub const SWEEP_DB: f64 = -30.0;
/// The jumps' low and high levels (dBFS), and how long each lasts (s).
pub const JUMP_LOW_DB: f64 = -44.0;
pub const JUMP_HIGH_DB: f64 = -14.0;
pub const JUMP_LOW_S: f64 = 2.0;
pub const JUMP_HIGH_S: f64 = 1.0;

/// The test signals.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Signal {
    /// Stepped sines, 20 Hz to 20 kHz in sixths of an octave, at [`SWEEP_DB`]: the EQ and the low cut.
    Sweep,
    /// A 1 kHz staircase from -60 to 0 dBFS in 1 dB steps of 0.3 s: the compressor and the soft clip.
    Levels,
    /// 1 kHz jumping between [`JUMP_LOW_DB`] and [`JUMP_HIGH_DB`]: the compressor's attack and release.
    Jumps,
    /// 1 kHz at [`TONE_DB`] for 90 s, to turn a control through its marks: MAIN MIX, LEVEL, PAN.
    Tone,
    /// 1 kHz at full scale for 30 s, to set the channel's GAIN.
    Gain,
}

impl Signal {
    pub const ALL: [Signal; 5] = [Signal::Sweep, Signal::Levels, Signal::Jumps, Signal::Tone, Signal::Gain];

    /// The signal's file name.
    pub fn file_name(self) -> &'static str {
        match self {
            Signal::Sweep => "sweep.wav",
            Signal::Levels => "levels.wav",
            Signal::Jumps => "jumps.wav",
            Signal::Tone => "tone.wav",
            Signal::Gain => "gain.wav",
        }
    }

    /// The signal's segments, their times from [`CONTENT_S`] after the marker's start.
    pub fn segments(self) -> Vec<Segment> {
        let mut out = Vec::new();
        let mut t = 0.0;
        let mut push = |len: f64, freq: f64, level_db: f64| {
            out.push(Segment { start: t, len, freq, level_db });
            t += len;
        };
        match self {
            Signal::Sweep => {
                for f in sweep_freqs() {
                    push((12.0 / f).max(0.15), f, SWEEP_DB);
                }
            }
            Signal::Levels => {
                for i in 0..=60 {
                    push(0.3, 1000.0, -60.0 + i as f64);
                }
            }
            Signal::Jumps => {
                for _ in 0..3 {
                    push(JUMP_LOW_S, 1000.0, JUMP_LOW_DB);
                    push(JUMP_HIGH_S, 1000.0, JUMP_HIGH_DB);
                }
                push(JUMP_LOW_S, 1000.0, JUMP_LOW_DB);
            }
            Signal::Tone => push(90.0, 1000.0, TONE_DB),
            Signal::Gain => push(30.0, 1000.0, 0.0),
        }
        out
    }

    /// The whole signal at `sr`: lead, marker, gap, the segments, tail.
    pub fn render(self, sr: u32) -> Vec<f32> {
        let sr = sr as f64;
        let at = |t: f64| (t * sr).round() as usize;
        let segs = self.segments();
        let content = at(LEAD_S + CONTENT_S);
        let end = segs.last().map_or(0.0, |s| s.start + s.len);
        let mut x = vec![0.0f32; content + at(end) + at(TAIL_S)];
        // The marker: 1 kHz with 2 ms raised-cosine ends.
        let (m0, mn) = (at(LEAD_S), at(MARKER_S));
        let amp = db_to_amp(MARKER_DB);
        for i in 0..mn {
            x[m0 + i] = (amp * fade(i, mn, at(0.002)) * (TAU * 1000.0 * i as f64 / sr).sin()) as f32;
        }
        let mut phase = 0.0f64;
        let mut prev_amp = 0.0f64;
        for s in &segs {
            let (i0, n) = (content + at(s.start), at(s.start + s.len) - at(s.start));
            let target = db_to_amp(s.level_db);
            let step = TAU * s.freq / sr;
            if self == Signal::Sweep {
                phase = 0.0; // each tone its own, 3 ms in and out
            }
            let ramp = match self {
                Signal::Levels => at(0.002),
                _ => 0,
            };
            for i in 0..n {
                let a = match self {
                    Signal::Sweep => target * fade(i, n, at(0.003)),
                    _ if i < ramp => prev_amp + (target - prev_amp) * (i as f64 / ramp as f64),
                    _ => target,
                };
                x[i0 + i] = (a * phase.sin()) as f32;
                phase = (phase + step) % TAU;
            }
            prev_amp = target;
        }
        x
    }
}

/// One part of a signal: from `start` for `len` seconds (after [`CONTENT_S`]), a sine at `freq`
/// Hz with its peak at `level_db` dBFS.
#[derive(Clone, Copy, Debug, PartialEq)]
pub struct Segment {
    pub start: f64,
    pub len: f64,
    pub freq: f64,
    pub level_db: f64,
}

/// The sweep's frequencies: 20 Hz up in sixths of an octave, and 20 kHz.
pub fn sweep_freqs() -> Vec<f64> {
    let mut f: Vec<f64> = (0..60).map(|i| 20.0 * 2f64.powf(i as f64 / 6.0)).collect();
    f.push(20_000.0);
    f
}

fn db_to_amp(db: f64) -> f64 {
    10f64.powf(db / 20.0)
}

fn amp_to_db(a: f64) -> f64 {
    20.0 * a.max(1e-10).log10()
}

/// A raised-cosine fade over `edge` samples at both ends of `n`.
fn fade(i: usize, n: usize, edge: usize) -> f64 {
    let d = i.min(n.saturating_sub(1 + i));
    if edge == 0 || d >= edge {
        1.0
    } else {
        0.5 - 0.5 * (PI * d as f64 / edge as f64).cos()
    }
}

// ---- reading a recording -------------------------------------------------------------------------

/// The RMS level of each `frame_s` frame of `x` (dB, -200 for silence).
pub fn frame_db(x: &[f32], sr: f64, frame_s: f64) -> Vec<f64> {
    let n = ((sr * frame_s).round() as usize).max(1);
    x.chunks(n)
        .filter(|c| c.len() == n)
        .map(|c| {
            let p = c.iter().map(|v| (*v as f64) * (*v as f64)).sum::<f64>() / n as f64;
            if p > 0.0 {
                (10.0 * p.log10()).max(-200.0)
            } else {
                -200.0
            }
        })
        .collect()
}

/// Where the marker starts in a recording (seconds), from the first 8 s: the first moment the
/// level rises 20 dB over the silence, placed where the burst reaches half its level.
pub fn find_marker(x: &[f32], sr: f64) -> Option<f64> {
    let frame = 0.001;
    let db = frame_db(&x[..x.len().min((sr * 8.0) as usize)], sr, frame);
    if db.len() < 300 {
        return None;
    }
    let mut sorted = db.clone();
    sorted.sort_by(f64::total_cmp);
    let noise = sorted[sorted.len() * 5 / 100];
    let first = db.iter().position(|&d| d > noise + 20.0)?;
    let (a, b) = (first + 20, (first + 180).min(db.len()));
    if a >= b {
        return None;
    }
    let mut burst = db[a..b].to_vec();
    burst.sort_by(f64::total_cmp);
    let half = burst[burst.len() / 2] - 6.0;
    let mut i = first.saturating_sub(5);
    while i < db.len() && db[i] < half {
        i += 1;
    }
    let t = if i > 0 && i < db.len() {
        let (d0, d1) = (db[i - 1], db[i]);
        (i - 1) as f64 + ((half - d0) / (d1 - d0).max(1e-9)).clamp(0.0, 1.0)
    } else {
        i as f64
    };
    // A frame's level is its middle's; half the burst's level is a millisecond into its fade.
    Some(((t + 0.5) * frame - 0.001).max(0.0))
}

/// The peak amplitude (dB) of a sine at `freq` in `x` from `t0` to `t1` seconds (a Hann-windowed
/// transform; with `search`, the best of the frequencies within 0.04 % of it, for a clock that drifts).
pub fn tone_db(x: &[f32], sr: f64, freq: f64, t0: f64, t1: f64, search: bool) -> f64 {
    let i0 = ((t0 * sr).round().max(0.0) as usize).min(x.len());
    let i1 = ((t1 * sr).round().max(0.0) as usize).min(x.len());
    if i1 < i0 + 16 {
        return -200.0;
    }
    let s = &x[i0..i1];
    let n = s.len();
    let window: Vec<f64> = (0..n).map(|k| 0.5 - 0.5 * (TAU * k as f64 / (n - 1) as f64).cos()).collect();
    let wsum: f64 = window.iter().sum();
    let at = |f: f64| {
        let w = TAU * f / sr;
        let (mut re, mut im) = (0.0, 0.0);
        // A rotating phasor, renormalised now and then.
        let (c, sn) = (w.cos(), w.sin());
        let (mut pr, mut pi) = (1.0f64, 0.0f64);
        for (k, (v, h)) in s.iter().zip(&window).enumerate() {
            let a = *v as f64 * h;
            re += a * pr;
            im -= a * pi;
            let (nr, ni) = (pr * c - pi * sn, pr * sn + pi * c);
            (pr, pi) = (nr, ni);
            if k % 1024 == 1023 {
                let m = (pr * pr + pi * pi).sqrt();
                pr /= m;
                pi /= m;
            }
        }
        2.0 * (re * re + im * im).sqrt() / wsum
    };
    let best = if search { (-4..=4).map(|d| at(freq * (1.0 + d as f64 * 1e-4))).fold(0.0, f64::max) } else { at(freq) };
    amp_to_db(best)
}

/// The highest sample (dB) from `t0` to `t1` seconds.
pub fn peak_db(x: &[f32], sr: f64, t0: f64, t1: f64) -> f64 {
    let i0 = ((t0 * sr).round().max(0.0) as usize).min(x.len());
    let i1 = ((t1 * sr).round().max(0.0) as usize).min(x.len());
    amp_to_db(x[i0..i1].iter().fold(0.0f64, |m, v| m.max(v.abs() as f64)))
}

/// What a recording shows at one segment: the sine's level and the highest sample (dB).
#[derive(Clone, Copy, Debug, PartialEq)]
pub struct Reading {
    pub level_db: f64,
    pub peak_db: f64,
}

/// A recording of `signal` read at each segment, over its `from`..`to` fractions; None without a marker.
pub fn read_segments(x: &[f32], sr: f64, signal: Signal, from: f64, to: f64) -> Option<Vec<Reading>> {
    let onset = find_marker(x, sr)?;
    let segs = signal.segments();
    let last = segs.last()?;
    if (onset + CONTENT_S + last.start + last.len * to) * sr > x.len() as f64 + 1.0 {
        return None; // the recording stops early
    }
    Some(
        segs.iter()
            .map(|s| {
                let t0 = onset + CONTENT_S + s.start + s.len * from;
                let t1 = onset + CONTENT_S + s.start + s.len * to;
                Reading { level_db: tone_db(x, sr, s.freq, t0, t1, true), peak_db: peak_db(x, sr, t0, t1) }
            })
            .collect(),
    )
}

/// The level (dB) of each segment's `n`th harmonic, over the same windows as [`read_segments`];
/// -200 where it lies past half the sample rate.
pub fn read_harmonic(x: &[f32], sr: f64, signal: Signal, from: f64, to: f64, n: f64) -> Option<Vec<f64>> {
    let onset = find_marker(x, sr)?;
    let segs = signal.segments();
    let last = segs.last()?;
    if (onset + CONTENT_S + last.start + last.len * to) * sr > x.len() as f64 + 1.0 {
        return None;
    }
    Some(
        segs.iter()
            .map(|s| {
                let (t0, t1) = (onset + CONTENT_S + s.start + s.len * from, onset + CONTENT_S + s.start + s.len * to);
                if s.freq * n < sr * 0.45 {
                    tone_db(x, sr, s.freq * n, t0, t1, true)
                } else {
                    -200.0
                }
            })
            .collect(),
    )
}

// ---- the EQ ----------------------------------------------------------------------------------------

/// The EQ's bands.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Band {
    Low,
    Mid,
    High,
}

/// A band fitted to a measured response: where, how wide, how much, and the worst miss (dB).
#[derive(Clone, Copy, Debug, PartialEq)]
pub struct BandFit {
    pub hz: f64,
    pub q: f64,
    pub gain_db: f64,
    pub worst_db: f64,
}

/// The band's response (dB) at `freq`, as Sidecar makes it at 48 kHz (`xenyx1202::eq_sections`).
pub fn band_db(band: Band, hz: f64, q: f64, gain_db: f64, freq: f64) -> f64 {
    let sr = SAMPLE_RATE as f64;
    let c = match band {
        Band::Low => BiquadCoeffs::low_shelf(sr, hz, q, gain_db),
        Band::Mid => BiquadCoeffs::peak(sr, hz, q, gain_db),
        Band::High => BiquadCoeffs::high_shelf(sr, hz, q, gain_db),
    };
    20.0 * c.magnitude_at(freq, sr).max(1e-9).log10()
}

/// Minimises `err` from `start` by a pattern search: each coordinate up and down by its step
/// (multiplied for the `log` ones), the steps halved when nothing helps.
fn pattern_search(start: &[f64], steps: &[f64], log: &[bool], lo: &[f64], hi: &[f64], err: &dyn Fn(&[f64]) -> f64) -> Vec<f64> {
    let mut p = start.to_vec();
    let mut step = steps.to_vec();
    let mut best = err(&p);
    for _ in 0..400 {
        let mut moved = false;
        for d in 0..p.len() {
            for dir in [1.0, -1.0] {
                let mut q = p.clone();
                q[d] = if log[d] { q[d] * (dir * step[d]).exp2() } else { q[d] + dir * step[d] };
                q[d] = q[d].clamp(lo[d], hi[d]);
                let e = err(&q);
                if e < best - 1e-12 {
                    best = e;
                    p = q;
                    moved = true;
                }
            }
        }
        if !moved {
            if step.iter().zip(steps).all(|(s, s0)| *s <= s0 * 1e-3) {
                break;
            }
            step.iter_mut().for_each(|s| *s *= 0.5);
        }
    }
    p
}

/// Fits `band` to a response `resp_db` measured at `freqs`.
pub fn fit_band(band: Band, freqs: &[f64], resp_db: &[f64]) -> BandFit {
    let err = |hz: f64, q: f64, g: f64| -> f64 {
        freqs.iter().zip(resp_db).map(|(f, r)| (band_db(band, hz, q, g, *f) - r).powi(2)).sum()
    };
    let g0 = resp_db.iter().copied().fold(0.0f64, |m, r| if r.abs() > m.abs() { r } else { m });
    let (lo_hz, hi_hz) = match band {
        Band::Low => (20.0, 1_000.0),
        Band::Mid => (200.0, 10_000.0),
        Band::High => (1_000.0, 20_000.0),
    };
    let mut best = (f64::INFINITY, lo_hz, 0.7);
    for i in 0..=120 {
        let hz = 20.0 * 1000f64.powf(i as f64 / 120.0);
        if hz < lo_hz || hz > hi_hz {
            continue;
        }
        for j in 0..=16 {
            let q = 0.25 * 16f64.powf(j as f64 / 16.0);
            let e = err(hz, q, g0);
            if e < best.0 {
                best = (e, hz, q);
            }
        }
    }
    let p = pattern_search(
        &[best.1, best.2, g0],
        &[1.0 / 12.0, 0.25, 1.0],
        &[true, true, false],
        &[lo_hz, 0.1, -30.0],
        &[hi_hz, 10.0, 30.0],
        &|p: &[f64]| err(p[0], p[1], p[2]),
    );
    let worst = freqs.iter().zip(resp_db).map(|(f, r)| (band_db(band, p[0], p[1], p[2], *f) - r).abs()).fold(0.0, f64::max);
    BandFit { hz: p[0], q: p[1], gain_db: p[2], worst_db: worst }
}

/// The low cut's -3 dB frequency and its slope an octave under it (dB per octave), from its response.
pub fn low_cut_corner(freqs: &[f64], resp_db: &[f64]) -> Option<(f64, f64)> {
    let i = (1..freqs.len()).find(|&i| resp_db[i - 1] < -3.0 && resp_db[i] >= -3.0)?;
    let t = (-3.0 - resp_db[i - 1]) / (resp_db[i] - resp_db[i - 1]);
    let corner = freqs[i - 1] * (freqs[i] / freqs[i - 1]).powf(t);
    let at = |f: f64| {
        let j = (1..freqs.len()).find(|&j| freqs[j] >= f)?;
        let t = (f / freqs[j - 1]).ln() / (freqs[j] / freqs[j - 1]).ln();
        Some(resp_db[j - 1] + t * (resp_db[j] - resp_db[j - 1]))
    };
    let slope = at(corner / 2.0)? - at(corner / 4.0)?;
    Some((corner, slope))
}

// ---- the compressor and the soft clip ------------------------------------------------------------------

/// Sidecar's compressor curve: the gain change (dB, <= 0) at `input_db` for threshold `t`, ratio `r`
/// and a knee `w` dB wide (`wing::dynamics`' downward compressor).
pub fn comp_gain_db(input_db: f64, t: f64, r: f64, w: f64) -> f64 {
    let over = input_db - t;
    let o = if w > 0.0 && over.abs() <= w * 0.5 { (over + w * 0.5).powi(2) / (2.0 * w) } else { over.max(0.0) };
    (1.0 / r - 1.0) * o
}

/// A compressor fitted to a measured change of level: threshold (dBFS), ratio, makeup, knee and
/// the worst miss (dB).
#[derive(Clone, Copy, Debug, PartialEq)]
pub struct CompFit {
    pub threshold_db: f64,
    pub ratio: f64,
    pub makeup_db: f64,
    pub knee_db: f64,
    pub worst_db: f64,
}

/// Fits the compressor to `change_db` (a take's level less COMP 0's) at the levels `input_db`
/// (dBFS on Sidecar's scale); the knee `knee` wide, or fitted too.
pub fn fit_comp(input_db: &[f64], change_db: &[f64], knee: Option<f64>) -> CompFit {
    let n = input_db.len().max(1) as f64;
    let makeup =
        |t: f64, r: f64, w: f64| input_db.iter().zip(change_db).map(|(x, c)| c - comp_gain_db(*x, t, r, w)).sum::<f64>() / n;
    let err = |t: f64, r: f64, w: f64| {
        let m = makeup(t, r, w);
        input_db.iter().zip(change_db).map(|(x, c)| (comp_gain_db(*x, t, r, w) + m - c).powi(2)).sum::<f64>()
    };
    let knees: Vec<f64> = match knee {
        Some(k) => vec![k],
        None => (0..=12).map(|k| k as f64).collect(),
    };
    let mut best = (f64::INFINITY, 0.0, 1.0, knees[0]);
    for i in 0..=110 {
        let t = -50.0 + 0.5 * i as f64;
        for j in 0..=40 {
            let r = 40f64.powf(j as f64 / 40.0);
            for &w in &knees {
                let e = err(t, r, w);
                if e < best.0 {
                    best = (e, t, r, w);
                }
            }
        }
    }
    let fixed = knee.is_some();
    let p = pattern_search(
        &[best.1, best.2, best.3],
        &[0.5, 0.1, if fixed { 0.0 } else { 1.0 }],
        &[false, true, false],
        &[-60.0, 1.0, 0.0],
        &[10.0, 100.0, 24.0],
        &|p: &[f64]| err(p[0], p[1], p[2]),
    );
    let (t, r, w) = (p[0], p[1], p[2]);
    let m = makeup(t, r, w);
    let worst = input_db.iter().zip(change_db).map(|(x, c)| (comp_gain_db(*x, t, r, w) + m - c).abs()).fold(0.0, f64::max);
    if r < 1.02 {
        // No compression at these levels: the knob's mark is off.
        return CompFit { threshold_db: 0.0, ratio: 1.0, makeup_db: m, knee_db: w, worst_db: worst };
    }
    CompFit { threshold_db: t, ratio: r, makeup_db: m, knee_db: w, worst_db: worst }
}

/// Sidecar's soft clip (`xenyx1202::clip_shape` on `wing::dynamics`' pentode curve): a sine's peak
/// out for its peak `a` in, both as fractions of the ceiling, with the bend starting `knee_db` under it.
pub fn clip_curve(a: f64, knee_db: f64) -> f64 {
    let straight = db_to_amp(-knee_db.max(0.01));
    let knee = straight / (1.0 - straight);
    let pre = knee + 1.0;
    let u = a.abs() * pre;
    let v = u - knee;
    let y = if v <= 0.0 {
        u
    } else if v >= 1.5 {
        knee + 1.0
    } else {
        u - v * v * v / 6.75
    };
    y / pre
}

/// The fundamental's peak of a sine of peak `a` (a fraction of the ceiling) through the clip.
/// The clip's harmonics are what a converter's or an oversampler's filters change, so the
/// fit reads the fundamental, which they leave alone, rather than the waveform's peaks.
pub fn clip_fundamental(a: f64, knee_db: f64) -> f64 {
    clip_harmonics(a, knee_db).0
}

/// The fundamental's and the third harmonic's peaks of a sine of peak `a` through the clip
/// (fractions of the ceiling). The third is what shows the knee: the fundamental hardly moves
/// with it (0.05 dB between a knee of 3 and 2.25 dB).
pub fn clip_harmonics(a: f64, knee_db: f64) -> (f64, f64) {
    // A quarter cycle is enough: the curve is odd and the sine symmetric (midpoint rule).
    const N: usize = 128;
    let (mut h1, mut h3) = (0.0, 0.0);
    for i in 0..N {
        let th = (i as f64 + 0.5) / N as f64 * std::f64::consts::FRAC_PI_2;
        let y = clip_curve(a * th.sin(), knee_db);
        h1 += y * th.sin();
        h3 += y * (3.0 * th).sin();
    }
    (h1 * 2.0 / N as f64, (h3 * 2.0 / N as f64).abs())
}

/// The channel's soft clip read off the level steps: the gain from the file to the recording
/// under the ceiling, the ceiling (its peak, as the recording's dB), the knee and the worst
/// miss (dB, on the fundamentals).
#[derive(Clone, Copy, Debug, PartialEq)]
pub struct ClipFit {
    pub gain_db: f64,
    pub ceiling_db: f64,
    pub knee_db: f64,
    pub worst_db: f64,
}

/// Fits the soft clip to a recording of [`Signal::Levels`] (`played_db`: each step's level in the
/// file); None if the steps never reach the ceiling (GAIN too low) or the quiet ones are lost.
/// The ceiling and the knee are fitted together on the steps' fundamentals and third harmonics
/// (`h3_db`, [`read_harmonic`]; the highest peak only starts the search). The harmonic counts
/// from 60 dB under the fundamental, so noise and the mixer's own small distortion stay out.
pub fn fit_clip(played_db: &[f64], readings: &[Reading], h3_db: &[f64]) -> Option<ClipFit> {
    let top = played_db.iter().copied().fold(f64::NEG_INFINITY, f64::max);
    let mut gains: Vec<f64> = played_db
        .iter()
        .zip(readings)
        .filter(|(p, r)| **p <= top - 20.0 && **p >= top - 45.0 && r.level_db > -150.0)
        .map(|(p, r)| r.level_db - p)
        .collect();
    if gains.len() < 5 {
        return None;
    }
    gains.sort_by(f64::total_cmp);
    let gain = gains[gains.len() / 2];
    let last = readings.last()?;
    if last.level_db > top + gain - 1.5 {
        return None; // the loudest step isn't squeezed: the ceiling wasn't reached
    }
    let peak = readings.iter().map(|r| r.peak_db).fold(f64::NEG_INFINITY, f64::max);
    // Each step's sine without the clip, and its fundamental and third harmonic with it (dB).
    let pts: Vec<(f64, f64, f64)> = played_db
        .iter()
        .zip(readings)
        .zip(h3_db)
        .map(|((p, r), h3)| (p + gain, r.level_db, *h3))
        .filter(|(x, _, _)| *x >= peak - 12.0)
        .collect();
    let misses = |c: f64, k: f64, x: f64, y: f64, h3: f64| {
        let (m1, m3) = clip_harmonics(db_to_amp(x - c), k);
        let floor = y - 60.0;
        (c + amp_to_db(m1) - y, (c + amp_to_db(m3)).max(floor) - h3.max(floor))
    };
    // A dB on the harmonic weighs a tenth of one on the fundamental.
    let err = |c: f64, k: f64| {
        pts.iter()
            .map(|(x, y, h3)| {
                let (e1, e3) = misses(c, k, *x, *y, *h3);
                e1 * e1 + 0.01 * e3 * e3
            })
            .sum::<f64>()
    };
    let best = |cs: Vec<f64>, ks: Vec<f64>| {
        let mut b = (f64::INFINITY, 0.0, 0.0);
        for &c in &cs {
            for &k in &ks {
                let e = err(c, k);
                if e < b.0 {
                    b = (e, c, k);
                }
            }
        }
        (b.1, b.2)
    };
    // Coarse (0.25 dB), then fine (0.01 dB) around the best.
    let (c, k) = best((-12..=12).map(|i| peak + i as f64 * 0.25).collect(), (1..=48).map(|i| i as f64 * 0.25).collect());
    let (c, k) = best(
        (-25..=25).map(|i| c + i as f64 * 0.01).collect(),
        (-25..=25).map(|i| k + i as f64 * 0.01).filter(|k| *k >= 0.01).collect(),
    );
    let worst = pts.iter().map(|(x, y, h3)| misses(c, k, *x, *y, *h3).0.abs()).fold(0.0, f64::max);
    Some(ClipFit { gain_db: gain, ceiling_db: c, knee_db: k, worst_db: worst })
}

/// The compressor's times read off a recording of [`Signal::Jumps`]: the time the gain takes for
/// 63 % of its change after each jump up (attack) and down (release), and the steady reduction.
#[derive(Clone, Copy, Debug, PartialEq)]
pub struct TimesFit {
    pub attack_ms: f64,
    pub release_ms: f64,
    pub reduction_db: f64,
}

/// What the reading adds to Sidecar's own ATTACK and RELEASE on [`Signal::Jumps`] (ms): its
/// compressor glides in dB at the set times, and [`fit_times`] reads it a little later (the jump
/// reaching the detector, the detector letting go). Taken off a measurement, the rest is the
/// setting that makes Sidecar show the same times; the kit's engine test reads Sidecar's own
/// settings back through it.
pub const SIDECAR_TIMES_LAG_MS: (f64, f64) = (0.75, 4.25);

/// Sidecar's ATTACK and RELEASE (ms) for times read off a recording.
pub fn times_to_settings(f: &TimesFit) -> (f64, f64) {
    ((f.attack_ms - SIDECAR_TIMES_LAG_MS.0).max(0.1), (f.release_ms - SIDECAR_TIMES_LAG_MS.1).max(1.0))
}

pub fn fit_times(x: &[f32], sr: f64) -> Option<TimesFit> {
    let onset = find_marker(x, sr)?;
    let segs = Signal::Jumps.segments();
    let hop = 0.0005;
    // The gain (level out less level in) every half millisecond, over 4 ms windows.
    let gain_at = |t: f64, played: f64| tone_db(x, sr, 1000.0, t - 0.002, t + 0.002, false) - played;
    let base = {
        let s = &segs[0];
        let t = onset + CONTENT_S + s.start + s.len * 0.8;
        gain_at(t, s.level_db)
    };
    let (mut attacks, mut releases, mut depths) = (Vec::new(), Vec::new(), Vec::new());
    for w in segs.windows(2) {
        let (a, b) = (&w[0], &w[1]);
        let t_jump = onset + CONTENT_S + b.start;
        let up = b.level_db > a.level_db;
        // The steady reduction: at the end of the high segment.
        let high = if up { b } else { a };
        let t_high_end = onset + CONTENT_S + high.start + high.len * 0.9;
        let steady = gain_at(t_high_end, high.level_db) - base;
        if steady > -0.5 {
            continue; // no reduction to time
        }
        depths.push(-steady);
        // Attack: from 0 down to `steady`; release: from `steady` back to 0.
        let target = if up { 0.63 * steady } else { 0.37 * steady };
        let limit = b.len * 0.9;
        let mut t = 0.0025;
        let mut found = None;
        let mut last: Option<f64> = None;
        while t < limit {
            let g = gain_at(t_jump + t, b.level_db) - base;
            if (up && g <= target) || (!up && g >= target) {
                // Between this step and the last, where the gain crossed.
                let back = last.filter(|l| (l - g).abs() > 1e-9).map_or(0.0, |l| hop * (target - g) / (l - g));
                found = Some(t - back.clamp(0.0, hop));
                break;
            }
            last = Some(g);
            t += hop;
        }
        if let Some(t) = found {
            if up {
                attacks.push(t * 1000.0);
            } else {
                releases.push(t * 1000.0);
            }
        }
    }
    let mean = |v: &[f64]| if v.is_empty() { None } else { Some(v.iter().sum::<f64>() / v.len() as f64) };
    Some(TimesFit { attack_ms: mean(&attacks)?, release_ms: mean(&releases)?, reduction_db: mean(&depths)? })
}

// ---- controls turned through their marks ---------------------------------------------------------------

/// The 1 kHz level (dB) of every `hop_s` of a recording of [`Signal::Tone`], from its marker on.
pub fn tone_track(x: &[f32], sr: f64, hop_s: f64) -> Vec<f64> {
    let Some(onset) = find_marker(x, sr) else { return Vec::new() };
    tone_track_at(x, sr, hop_s, onset)
}

/// [`tone_track`] from a marker found elsewhere (`onset`, s): the other channel of a stereo take,
/// where this one was silent when the marker played (the pan take starts hard left).
pub fn tone_track_at(x: &[f32], sr: f64, hop_s: f64, onset: f64) -> Vec<f64> {
    let mut out = Vec::new();
    let mut t = onset + CONTENT_S;
    while (t + hop_s) * sr <= x.len() as f64 {
        out.push(tone_db(x, sr, 1000.0, t, t + hop_s, false));
        t += hop_s;
    }
    out
}

/// The levels a track stays at for `min_frames` frames or more (within `tol_db` either way),
/// in order; frames under `floor_db` belong to none. A stop held twice counts once.
pub fn plateaus(track: &[f64], min_frames: usize, tol_db: f64, floor_db: f64) -> Vec<f64> {
    let mut out: Vec<f64> = Vec::new();
    let mut run: Vec<f64> = Vec::new();
    let flush = |run: &mut Vec<f64>, out: &mut Vec<f64>| {
        if run.len() >= min_frames {
            let mut s = run.clone();
            s.sort_by(f64::total_cmp);
            let m = s[s.len() / 2];
            if out.last().is_none_or(|l| (l - m).abs() > 2.0 * tol_db) {
                out.push(m);
            }
        }
        run.clear();
    };
    for &v in track {
        if v < floor_db {
            flush(&mut run, &mut out);
            continue;
        }
        let (lo, hi) = run.iter().fold((v, v), |(a, b), x| (a.min(*x), b.max(*x)));
        if hi - lo > 2.0 * tol_db {
            flush(&mut run, &mut out);
        }
        run.push(v);
    }
    flush(&mut run, &mut out);
    out
}

/// The MAIN MIX fader's printed marks the main fader take stops at, top to bottom: where each is
/// on the travel (`ESTIMATES.main_law`) and what the panel prints.
pub const MAIN_MARKS: [(f32, &str); 7] =
    [(1.0, "+10"), (0.786, "0"), (0.572, "10"), (0.361, "20"), (0.182, "30"), (0.103, "40"), (0.05, "60")];

/// The LEVEL take's stops after the 0 mark: fully up, then each hour from 4 o'clock down to 8 o'clock
/// (the knob turns 300 degrees, 7 to 5 o'clock: an hour is a tenth of it).
pub const LEVEL_STOPS: [f32; 10] = [1.0, 0.9, 0.8, 0.7, 0.6, 0.5, 0.4, 0.3, 0.2, 0.1];

/// Up to [`crate::fader::FaderLaw::MAX_POINTS`] points of a law, `(0, -90)` first: the measured
/// points thinned, keeping the ends, by dropping the one the straight line between its neighbours
/// misses least.
pub fn law_points(measured: &[(f32, f32)]) -> [(f32, f32); 8] {
    let mut pts: Vec<(f32, f32)> = vec![(0.0, -90.0)];
    let mut m = measured.to_vec();
    m.sort_by(|a, b| a.0.total_cmp(&b.0));
    pts.extend(m.into_iter().filter(|p| p.0 > 0.0));
    while pts.len() > 8 {
        let (i, _) = (1..pts.len() - 1)
            .map(|i| {
                let (a, b, c) = (pts[i - 1], pts[i], pts[i + 1]);
                let t = (b.0 - a.0) / (c.0 - a.0);
                (i, (a.1 + t * (c.1 - a.1) - b.1).abs())
            })
            .min_by(|x, y| x.1.total_cmp(&y.1))
            .unwrap();
        pts.remove(i);
    }
    while pts.len() < 8 {
        // Fewer points than the table holds: the top one again, a hair further.
        let last = *pts.last().unwrap();
        let before = pts[pts.len() - 2];
        let mid = ((before.0 + last.0) * 0.5, (before.1 + last.1) * 0.5);
        let at = pts.len() - 1;
        pts.insert(at, mid);
    }
    std::array::from_fn(|i| pts[i])
}

// ---- the whole session -------------------------------------------------------------------------------

/// One take of the session: its name (what was set, [`TAKES`]) and what was recorded.
pub struct Take {
    pub name: String,
    pub channels: Vec<Vec<f32>>,
    pub sr: f64,
}

impl Take {
    /// The louder channel (the channel is panned to the centre: both carry it).
    fn mono(&self) -> &[f32] {
        let power = |c: &Vec<f32>| c.iter().map(|v| (*v as f64).powi(2)).sum::<f64>();
        self.channels.iter().max_by(|a, b| power(a).total_cmp(&power(b))).map_or(&[][..], |c| c.as_slice())
    }

    /// Whether the recording itself hits its full scale (the USB codec clipped).
    fn clipped(&self) -> bool {
        self.channels.iter().any(|c| c.iter().filter(|v| v.abs() >= 0.999).count() > 4)
    }
}

/// A take the session records: its name, the signal it plays and what to set for it.
#[derive(Clone, Copy, Debug, PartialEq)]
pub struct TakeSpec {
    pub name: &'static str,
    pub signal: Signal,
    pub what: &'static str,
}

pub const TAKES: &[TakeSpec] = &[
    TakeSpec { name: "flat", signal: Signal::Sweep, what: "EQ knobs at their centre, LOW CUT out, COMP 0" },
    TakeSpec { name: "low+15", signal: Signal::Sweep, what: "LOW fully up" },
    TakeSpec { name: "low-15", signal: Signal::Sweep, what: "LOW fully down" },
    TakeSpec { name: "mid+15", signal: Signal::Sweep, what: "MID fully up" },
    TakeSpec { name: "mid-15", signal: Signal::Sweep, what: "MID fully down" },
    TakeSpec { name: "high+15", signal: Signal::Sweep, what: "HIGH fully up" },
    TakeSpec { name: "high-15", signal: Signal::Sweep, what: "HIGH fully down" },
    TakeSpec { name: "lowcut", signal: Signal::Sweep, what: "LOW CUT in" },
    TakeSpec { name: "comp0", signal: Signal::Levels, what: "COMP 0" },
    TakeSpec { name: "comp2", signal: Signal::Levels, what: "COMP 2" },
    TakeSpec { name: "comp4", signal: Signal::Levels, what: "COMP 4" },
    TakeSpec { name: "comp6", signal: Signal::Levels, what: "COMP 6" },
    TakeSpec { name: "comp8", signal: Signal::Levels, what: "COMP 8" },
    TakeSpec { name: "comp10", signal: Signal::Levels, what: "COMP 10" },
    TakeSpec { name: "times10", signal: Signal::Jumps, what: "COMP 10" },
    TakeSpec { name: "main", signal: Signal::Tone, what: "MAIN MIX: +10, 0, 10, 20, 30, 40, 60, three seconds at each" },
    TakeSpec {
        name: "level",
        signal: Signal::Tone,
        what: "CH 1 LEVEL: its 0 mark, fully up, then each hour from 4 down to 8 o'clock, three seconds at each",
    },
    TakeSpec { name: "pan", signal: Signal::Tone, what: "CH 1 PAN: hard left, centre, hard right, three seconds at each" },
];

/// What a session's takes give: the table (measured where there were takes, the estimates
/// elsewhere), a line for each finding, and which of the table's values were measured.
#[derive(Clone, Debug)]
pub struct Report {
    pub cal: Calibration,
    pub lines: Vec<String>,
    pub measured: Vec<&'static str>,
}

/// Analyses a session's takes (any of [`TAKES`]; unknown names are noted and left out).
pub fn analyze(takes: &[Take], source: &'static str) -> Report {
    let mut cal = Calibration { source, ..ESTIMATES };
    let mut lines = Vec::new();
    let mut measured = Vec::new();
    let take = |name: &str| takes.iter().find(|t| t.name == name);
    for t in takes {
        if !TAKES.iter().any(|s| s.name == t.name) {
            lines.push(format!("{}: not a take of the session, left out", t.name));
        }
        if t.clipped() {
            lines.push(format!(
                "{}: the recording reaches its full scale (the USB codec clipped): pull MAIN MIX down and record it again",
                t.name
            ));
        }
    }

    // The EQ and the low cut, against the flat take.
    let sweep = |t: &Take| read_segments(t.mono(), t.sr, Signal::Sweep, 0.4, 0.95);
    let flat = take("flat").and_then(sweep);
    if take("flat").is_some() && flat.is_none() {
        lines.push("flat: no marker found, or the recording stops early".into());
    }
    if let Some(flat) = &flat {
        let freqs = sweep_freqs();
        let loudest = flat.iter().map(|r| r.level_db).fold(f64::NEG_INFINITY, f64::max);
        let response = |name: &str| -> Option<(Vec<f64>, Vec<f64>)> {
            let r = sweep(take(name)?)?;
            let (f, d): (Vec<f64>, Vec<f64>) = freqs
                .iter()
                .zip(flat.iter().zip(&r))
                .filter(|(_, (a, b))| a.level_db > loudest - 40.0 && b.level_db > -150.0)
                .map(|(f, (a, b))| (*f, b.level_db - a.level_db))
                .unzip();
            (f.len() > 10).then_some((f, d))
        };
        let mut ranges = Vec::new();
        for (band, name) in [(Band::Low, "low"), (Band::Mid, "mid"), (Band::High, "high")] {
            let fits: Vec<BandFit> = ["+15", "-15"]
                .iter()
                .filter_map(|s| {
                    let (f, d) = response(&format!("{name}{s}"))?;
                    let fit = fit_band(band, &f, &d);
                    lines.push(format!(
                        "{name}{s}: {:.0} Hz, Q {:.2}, {:+.1} dB (worst miss {:.2} dB)",
                        fit.hz, fit.q, fit.gain_db, fit.worst_db
                    ));
                    Some(fit)
                })
                .collect();
            if fits.is_empty() {
                continue;
            }
            let k = fits.len() as f64;
            let hz = (fits.iter().map(|f| f.hz.ln()).sum::<f64>() / k).exp() as f32;
            let q = (fits.iter().map(|f| f.q.ln()).sum::<f64>() / k).exp() as f32;
            ranges.extend(fits.iter().map(|f| f.gain_db.abs()));
            match band {
                Band::Low => (cal.low_hz, cal.low_q) = (hz, q),
                Band::Mid => (cal.mid_hz, cal.mid_q) = (hz, q),
                Band::High => (cal.high_hz, cal.high_q) = (hz, q),
            }
            measured.push(match band {
                Band::Low => "low_hz, low_q",
                Band::Mid => "mid_hz, mid_q",
                Band::High => "high_hz, high_q",
            });
        }
        if !ranges.is_empty() {
            cal.eq_range_db = (ranges.iter().sum::<f64>() / ranges.len() as f64) as f32;
            measured.push("eq_range_db");
        }
        if let Some((f, d)) = response("lowcut") {
            match low_cut_corner(&f, &d) {
                Some((corner, slope)) => lines.push(format!(
                    "lowcut: -3 dB at {corner:.0} Hz, {slope:.1} dB an octave under it (Sidecar: 75 Hz, 18 dB/oct)"
                )),
                None => lines.push("lowcut: no -3 dB point in the sweep".into()),
            }
        }
    }

    // The soft clip and the compressor, against COMP 0.
    let levels = |t: &Take| read_segments(t.mono(), t.sr, Signal::Levels, 0.55, 0.95);
    let played: Vec<f64> = Signal::Levels.segments().iter().map(|s| s.level_db).collect();
    if let Some(zero) = take("comp0").and_then(levels) {
        let h3 = take("comp0")
            .and_then(|t| read_harmonic(t.mono(), t.sr, Signal::Levels, 0.55, 0.95, 3.0))
            .unwrap_or_else(|| vec![-200.0; zero.len()]);
        match fit_clip(&played, &zero, &h3) {
            None => lines.push(
                "comp0: the steps don't reach the mixer's ceiling (turn GAIN up, record again) or the quiet ones are lost".into(),
            ),
            Some(clip) => {
                lines.push(format!(
                    "comp0: the ceiling {:.1} dB in the recording, {:.1} dB over the file under it; the soft clip bends {:.1} dB under the ceiling (worst miss {:.2} dB)",
                    clip.ceiling_db, clip.gain_db, clip.knee_db, clip.worst_db
                ));
                cal.clip_knee_db = clip.knee_db as f32;
                measured.push("clip_knee_db");
                // Each step on Sidecar's scale: 0 dBFS is the ceiling.
                let inputs: Vec<f64> = played.iter().map(|p| p + clip.gain_db - clip.ceiling_db).collect();
                let change = |name: &str| -> Option<(Vec<f64>, Vec<f64>)> {
                    let r = levels(take(name)?)?;
                    Some(
                        inputs
                            .iter()
                            .zip(zero.iter().zip(&r))
                            .filter(|(x, (z, _))| **x <= -3.0 && **x >= -55.0 && z.level_db > -150.0)
                            .map(|(x, (z, k))| (*x, k.level_db - z.level_db))
                            .unzip(),
                    )
                };
                // The knee from the hardest setting found, the others on it.
                let mut knee = None;
                for mark in [10usize, 8, 6, 4, 2] {
                    if let Some((x, c)) = change(&format!("comp{mark}")) {
                        if x.len() < 10 {
                            continue;
                        }
                        let fit = fit_comp(&x, &c, knee);
                        knee.get_or_insert(fit.knee_db);
                        lines.push(format!(
                            "comp{mark}: threshold {:+.1} dBu, {:.2}:1, makeup {:+.1} dB, knee {:.0} dB (worst miss {:.2} dB)",
                            fit.threshold_db + DBU_AT_FS as f64,
                            fit.ratio,
                            fit.makeup_db,
                            fit.knee_db,
                            fit.worst_db
                        ));
                        cal.comp[mark / 2] = CompPoint {
                            threshold_dbu: (fit.threshold_db + DBU_AT_FS as f64) as f32,
                            ratio: fit.ratio as f32,
                            makeup_db: fit.makeup_db as f32,
                        };
                        measured.push(["comp[0]", "comp[1]", "comp[2]", "comp[3]", "comp[4]", "comp[5]"][mark / 2]);
                    }
                }
                if let Some(k) = knee {
                    cal.comp_knee_db = k as f32;
                    measured.push("comp_knee_db");
                }
            }
        }
    }
    if let Some(t) = take("times10") {
        match fit_times(t.mono(), t.sr) {
            Some(f) => {
                let (attack, release) = times_to_settings(&f);
                lines.push(format!(
                    "times10: attack {:.1} ms, release {:.0} ms (63 % of the change; {:.1} dB of reduction); Sidecar's settings for them: {:.1} and {:.0} ms",
                    f.attack_ms, f.release_ms, f.reduction_db, attack, release
                ));
                cal.comp_attack_ms = attack as f32;
                cal.comp_release_ms = release as f32;
                measured.push("comp_attack_ms, comp_release_ms");
            }
            None => lines.push("times10: no reduction to time (COMP at 10? GAIN as for the comp takes?)".into()),
        }
    }

    // Controls turned through their marks.
    let stops = |t: &Take| {
        let track = tone_track(t.mono(), t.sr, 0.05);
        let top = track.iter().copied().fold(f64::NEG_INFINITY, f64::max);
        plateaus(&track, 20, 0.15, top - 75.0)
    };
    if let Some(t) = take("main") {
        let p = stops(t);
        if p.len() >= MAIN_MARKS.len() && p.windows(2).take(MAIN_MARKS.len() - 1).all(|w| w[1] < w[0]) {
            let zero = p[1];
            let pts: Vec<(f32, f32)> = MAIN_MARKS.iter().zip(&p).map(|((pos, _), v)| (*pos, (v - zero) as f32)).collect();
            lines.push(format!(
                "main: {}",
                MAIN_MARKS
                    .iter()
                    .zip(&pts)
                    .map(|((_, mark), (_, db))| format!("{mark} -> {db:+.1}"))
                    .collect::<Vec<_>>()
                    .join(", ")
            ));
            cal.main_law = law_points(&pts);
            measured.push("main_law");
        } else {
            lines.push(format!("main: {} stops found, falling, {} wanted", p.len(), MAIN_MARKS.len()));
        }
    }
    if let Some(t) = take("level") {
        let p = stops(t);
        if p.len() >= 7 && p[1..].windows(2).all(|w| w[1] < w[0]) {
            let zero = p[0];
            let pts: Vec<(f32, f32)> = LEVEL_STOPS.iter().zip(&p[1..]).map(|(pos, v)| (*pos, (v - zero) as f32)).collect();
            lines.push(format!(
                "level: {}",
                pts.iter().map(|(pos, db)| format!("{pos:.1} -> {db:+.1}")).collect::<Vec<_>>().join(", ")
            ));
            cal.level_law = law_points(&pts);
            measured.push("level_law");
        } else {
            lines.push(format!("level: {} stops found, the 0 mark and then falling, 8 to 11 wanted", p.len()));
        }
    }
    if let Some(t) = take("pan") {
        // One marker for both sides: it plays hard left, so the right side has none of its own.
        let onset = t.channels.iter().find_map(|c| find_marker(c, t.sr));
        let read = |c: usize| match (t.channels.get(c), onset) {
            (Some(x), Some(onset)) => tone_track_at(x, t.sr, 0.05, onset),
            _ => Vec::new(),
        };
        let (l, r) = (read(0), read(1));
        // The stops: where the balance (L less R, within 60 dB) holds still while the tone plays.
        // Hard left is the most left, and so on.
        let level: Vec<f64> = l.iter().zip(&r).map(|(a, b)| a.max(*b)).collect();
        let top = level.iter().copied().fold(f64::NEG_INFINITY, f64::max);
        let balance: Vec<f64> = l
            .iter()
            .zip(&r)
            .zip(&level)
            .map(|((a, b), v)| if *v > top - 30.0 { (a - b).clamp(-60.0, 60.0) } else { -10_000.0 })
            .collect();
        let held = plateaus(&balance, 20, 0.15, -1_000.0);
        if held.len() >= 3 && top > -150.0 {
            let pick = |want: f64| {
                // The frames whose balance is that stop's: their median L and R.
                let mut ls = Vec::new();
                let mut rs = Vec::new();
                for i in 0..balance.len() {
                    if (balance[i] - want).abs() < 0.3 && level[i] > top - 30.0 {
                        ls.push(l[i]);
                        rs.push(r[i]);
                    }
                }
                ls.sort_by(f64::total_cmp);
                rs.sort_by(f64::total_cmp);
                (ls.get(ls.len() / 2).copied().unwrap_or(-200.0), rs.get(rs.len() / 2).copied().unwrap_or(-200.0))
            };
            let most_left = held.iter().copied().fold(f64::NEG_INFINITY, f64::max);
            let most_right = held.iter().copied().fold(f64::INFINITY, f64::min);
            let centre = held.iter().copied().min_by(|a, b| a.abs().total_cmp(&b.abs())).unwrap();
            let ((hl, hr), (cl, cr), (rl, rr)) = (pick(most_left), pick(centre), pick(most_right));
            lines.push(format!(
                "pan: hard left is {:.1} dB over the centre on L, hard right {:.1} dB over it on R (constant power: 3.0); the other side {:.0} and {:.0} dB under",
                hl - cl,
                rr - cr,
                hl - hr,
                rr - rl
            ));
        } else {
            lines.push("pan: the three stops weren't found (both channels recorded?)".into());
        }
    }
    Report { cal, lines, measured }
}

/// A table as Rust source, to paste into `xenyx1202.rs` as `name`.
pub fn calibration_source(cal: &Calibration, name: &str) -> String {
    let n = |x: f32| {
        let s = format!("{:.3}", x);
        let s = s.trim_end_matches('0');
        if s.ends_with('.') {
            format!("{s}0")
        } else {
            s.to_string()
        }
    };
    let law = |l: &[(f32, f32); 8]| l.iter().map(|(p, d)| format!("({}, {})", n(*p), n(*d))).collect::<Vec<_>>().join(", ");
    let mut s = format!("pub const {name}: Calibration = Calibration {{\n");
    s += &format!("    source: {:?},\n", cal.source);
    for (k, v) in [
        ("low_hz", cal.low_hz),
        ("low_q", cal.low_q),
        ("mid_hz", cal.mid_hz),
        ("mid_q", cal.mid_q),
        ("high_hz", cal.high_hz),
        ("high_q", cal.high_q),
        ("eq_range_db", cal.eq_range_db),
    ] {
        s += &format!("    {k}: {},\n", n(v));
    }
    s += "    comp: [\n";
    for c in &cal.comp {
        s += &format!(
            "        CompPoint {{ threshold_dbu: {}, ratio: {}, makeup_db: {} }},\n",
            n(c.threshold_dbu),
            n(c.ratio),
            n(c.makeup_db)
        );
    }
    s += "    ],\n";
    for (k, v) in [
        ("comp_knee_db", cal.comp_knee_db),
        ("comp_attack_ms", cal.comp_attack_ms),
        ("comp_release_ms", cal.comp_release_ms),
        ("clip_knee_db", cal.clip_knee_db),
        ("pan_centre_db", cal.pan_centre_db),
    ] {
        s += &format!("    {k}: {},\n", n(v));
    }
    s += &format!("    level_law: [{}],\n", law(&cal.level_law));
    s += &format!("    main_law: [{}],\n", law(&cal.main_law));
    s += "};\n";
    s
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::biquad::Biquad;

    const SR: f64 = SAMPLE_RATE as f64;

    /// `x` with `before` seconds of silence in front (a recorder started early) and its level moved by `gain_db`.
    fn recorded(x: &[f32], before: f64, gain_db: f64) -> Vec<f32> {
        let g = db_to_amp(gain_db) as f32;
        let mut out = vec![0.0f32; (before * SR) as usize];
        out.extend(x.iter().map(|v| v * g));
        out
    }

    #[test]
    fn the_signals_start_with_the_marker_and_hold_their_levels() {
        for s in Signal::ALL {
            let x = s.render(SAMPLE_RATE);
            let t = find_marker(&recorded(&x, 0.37, -12.0), SR).expect("marker");
            assert!((t - 0.37 - LEAD_S).abs() < 0.0015, "{s:?}: {t}");
            let r = read_segments(&x, SR, s, 0.4, 0.95).unwrap();
            for (seg, r) in s.segments().iter().zip(&r) {
                assert!((r.level_db - seg.level_db).abs() < 0.05, "{s:?} {seg:?}: {r:?}");
            }
            assert!(x.iter().all(|v| v.abs() <= 1.0));
        }
        let f = sweep_freqs();
        assert_eq!((f.len(), f[0], f[60]), (61, 20.0, 20_000.0));
        assert!((f[6] - 40.0).abs() < 1e-9);
    }

    #[test]
    fn a_band_is_found_again_from_its_own_response() {
        let freqs = sweep_freqs();
        for (band, hz, q, g) in [(Band::Low, 95.0, 0.8, 13.0), (Band::Mid, 2_100.0, 1.3, -12.0), (Band::High, 9_500.0, 0.6, 14.0)]
        {
            let resp: Vec<f64> = freqs.iter().map(|f| band_db(band, hz, q, g, *f)).collect();
            let fit = fit_band(band, &freqs, &resp);
            assert!(
                (fit.hz / hz - 1.0).abs() < 0.01 && (fit.q / q - 1.0).abs() < 0.02 && (fit.gain_db - g).abs() < 0.05,
                "{band:?}: {fit:?}"
            );
            assert!(fit.worst_db < 0.05);
        }
    }

    #[test]
    fn a_sweep_through_a_filter_reads_as_its_response() {
        // The flat take and one through a 2.5 kHz bell, as the mixer's MID would make it.
        let x = Signal::Sweep.render(SAMPLE_RATE);
        let mut y = x.clone();
        let mut b = Biquad::default();
        b.set_coefficients(BiquadCoeffs::peak(SR, 2500.0, 0.8, 15.0));
        b.process(&mut y, 0);
        let flat = read_segments(&recorded(&x, 0.2, -6.0), SR, Signal::Sweep, 0.4, 0.95).unwrap();
        let mid = read_segments(&recorded(&y, 0.05, -6.0), SR, Signal::Sweep, 0.4, 0.95).unwrap();
        let resp: Vec<f64> = flat.iter().zip(&mid).map(|(a, b)| b.level_db - a.level_db).collect();
        let fit = fit_band(Band::Mid, &sweep_freqs(), &resp);
        assert!(
            (fit.hz / 2500.0 - 1.0).abs() < 0.01 && (fit.q / 0.8 - 1.0).abs() < 0.03 && (fit.gain_db - 15.0).abs() < 0.1,
            "{fit:?}"
        );
    }

    #[test]
    fn the_compressor_curve_is_sidecars_and_fits_back() {
        // The same curve as the compressor's static one (COMP 10 of the estimates).
        let s = super::super::comp_setting(10.0);
        let mut out = [0.0f32; 3];
        crate::wing::dynamics::static_curve_in(super::super::DYN_MODELS, 0, &[10.0], &[-40.0, -25.0, -5.0], &mut out);
        for (x, o) in [-40.0f64, -25.0, -5.0].iter().zip(out) {
            let ours =
                x + comp_gain_db(*x, s.threshold_db as f64, s.ratio as f64, ESTIMATES.comp_knee_db as f64) + s.makeup_db as f64;
            assert!((ours - o as f64).abs() < 0.01, "{x}: {ours} vs {o}");
        }
        let x: Vec<f64> = (0..50).map(|i| -55.0 + i as f64).collect();
        let c: Vec<f64> = x.iter().map(|v| comp_gain_db(*v, -18.0, 3.0, 4.0) + 2.0).collect();
        let fit = fit_comp(&x, &c, None);
        assert!(
            (fit.threshold_db + 18.0).abs() < 0.2 && (fit.ratio - 3.0).abs() < 0.05 && (fit.makeup_db - 2.0).abs() < 0.05,
            "{fit:?}"
        );
        assert!((fit.knee_db - 4.0).abs() < 0.5);
        let none = fit_comp(&x, &vec![0.5; x.len()], Some(6.0));
        assert_eq!((none.ratio, none.threshold_db), (1.0, 0.0));
        assert!((none.makeup_db - 0.5).abs() < 1e-9);
    }

    #[test]
    fn the_clip_curve_is_straight_to_its_knee_and_flat_at_the_ceiling() {
        assert!((clip_curve(0.5, 3.0) - 0.5).abs() < 1e-12);
        assert!((clip_curve(10.0, 3.0) - 1.0).abs() < 1e-12);
        assert!(clip_curve(0.8, 3.0) < 0.8 && (clip_curve(0.8, 1.0) - 0.8).abs() < 1e-12);
        // The fundamental: the sine itself under the knee, 4/pi of the ceiling far past it.
        assert!((clip_fundamental(0.5, 3.0) - 0.5).abs() < 1e-12);
        assert!((clip_fundamental(1000.0, 3.0) - 4.0 / std::f64::consts::PI).abs() < 0.01);
        // The levels staircase through a clip 4 dB in, recorded 20 dB down: found again.
        let played: Vec<f64> = Signal::Levels.segments().iter().map(|s| s.level_db).collect();
        let readings: Vec<Reading> = played
            .iter()
            .map(|p| {
                let a = db_to_amp(p + 6.0);
                Reading { level_db: amp_to_db(clip_fundamental(a, 4.0)) - 20.0, peak_db: amp_to_db(clip_curve(a, 4.0)) - 20.0 }
            })
            .collect();
        let h3: Vec<f64> = played.iter().map(|p| amp_to_db(clip_harmonics(db_to_amp(p + 6.0), 4.0).1) - 20.0).collect();
        let fit = fit_clip(&played, &readings, &h3).unwrap();
        assert!((fit.gain_db + 14.0).abs() < 1e-6 && (fit.ceiling_db + 20.0).abs() < 0.02, "{fit:?}");
        assert!((fit.knee_db - 4.0).abs() < 0.03 && fit.worst_db < 0.01, "{fit:?}");
        // A filtered recording (the peaks 0.5 dB high): the fundamentals still give the clip.
        let filtered: Vec<Reading> =
            readings.iter().map(|r| Reading { level_db: r.level_db, peak_db: r.peak_db + 0.5 }).collect();
        let fit = fit_clip(&played, &filtered, &h3).unwrap();
        assert!((fit.ceiling_db + 20.0).abs() < 0.02 && (fit.knee_db - 4.0).abs() < 0.03, "{fit:?}");
        // Never reaching the ceiling: nothing to read.
        let clean: Vec<Reading> = played.iter().map(|p| Reading { level_db: p - 30.0, peak_db: p - 30.0 }).collect();
        assert!(fit_clip(&played, &clean, &vec![-200.0; clean.len()]).is_none());
        // The third harmonic: none under the knee, and it tells the knee apart where the
        // fundamental hardly does.
        assert!(clip_harmonics(0.5, 3.0).1 < 1e-12);
        let h3_at = |k: f64| amp_to_db(clip_harmonics(1.0, k).1);
        assert!(h3_at(3.0) - h3_at(2.25) > 2.0, "{} {}", h3_at(3.0), h3_at(2.25));
    }

    #[test]
    fn plateaus_and_laws() {
        let mut track = Vec::new();
        for (v, n) in [(-10.0, 40), (-12.0, 5), (-20.0, 60), (-20.05, 30), (-35.0, 25), (-200.0, 40), (-40.0, 10)] {
            track.extend(std::iter::repeat_n(v, n));
        }
        assert_eq!(plateaus(&track, 20, 0.15, -100.0), vec![-10.0, -20.0, -35.0]);
        let law = law_points(&[
            (1.0, 15.0),
            (0.9, 10.0),
            (0.8, 6.0),
            (0.7, 2.0),
            (0.6, -1.0),
            (0.5, -5.0),
            (0.4, -10.0),
            (0.3, -18.0),
            (0.2, -28.0),
            (0.1, -45.0),
        ]);
        assert_eq!(law[0], (0.0, -90.0));
        assert_eq!(law[7], (1.0, 15.0));
        assert!(law.windows(2).all(|w| w[1].0 > w[0].0 && w[1].1 > w[0].1));
        let short = law_points(&[(0.5, -5.0), (1.0, 10.0)]);
        assert!(short.windows(2).all(|w| w[1].0 > w[0].0) && short[7] == (1.0, 10.0));
    }

    #[test]
    fn the_estimates_print_as_source_that_reads_back() {
        let s = calibration_source(&ESTIMATES, "MEASURED");
        assert!(s.starts_with("pub const MEASURED: Calibration = Calibration {"));
        assert!(s.contains("mid_hz: 2500.0,") && s.contains("CompPoint { threshold_dbu: -3.0, ratio: 4.0, makeup_db: 3.5 }"));
        assert!(s.contains("main_law: [(0.0, -90.0), (0.05, -60.0)"));
    }

    #[test]
    fn the_times_are_read_off_a_gain_that_glides_in_db() {
        // A compressor gliding in dB, 10 ms down and 150 ms back, 4:1 over -30 dBFS on the
        // jumps: 63 % of an exponential's change takes 0.994 of its time.
        let sr = SAMPLE_RATE as f64;
        let x = Signal::Jumps.render(SAMPLE_RATE);
        let segs = Signal::Jumps.segments();
        let (ka, kr) = ((-1.0 / (0.010 * sr)).exp(), (-1.0 / (0.150 * sr)).exp());
        let mut g = 0.0f64;
        let y: Vec<f32> = x
            .iter()
            .enumerate()
            .map(|(i, v)| {
                let t = i as f64 / sr - LEAD_S - CONTENT_S;
                let level = segs.iter().find(|s| t >= s.start && t < s.start + s.len).map(|s| s.level_db);
                let target = level.map_or(0.0, |l| -(l + 30.0).max(0.0) * 0.75);
                g = target + (g - target) * if target < g { ka } else { kr };
                (*v as f64 * db_to_amp(g)) as f32
            })
            .collect();
        let f = fit_times(&y, sr).unwrap();
        assert!((f.attack_ms - 9.94).abs() < 0.3 && (f.release_ms / 149.1 - 1.0).abs() < 0.01, "{f:?}");
        assert!((f.reduction_db - 12.0).abs() < 0.3, "{f:?}");
        // Sidecar's settings for them: less the lag its own compressor shows on this reading.
        let (a, r) = times_to_settings(&f);
        assert!(
            (f.attack_ms - a - SIDECAR_TIMES_LAG_MS.0).abs() < 1e-9 && (f.release_ms - r - SIDECAR_TIMES_LAG_MS.1).abs() < 1e-9
        );
    }
}
