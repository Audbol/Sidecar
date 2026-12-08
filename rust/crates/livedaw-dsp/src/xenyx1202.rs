//! The Behringer XENYX Q1202USB's processing blocks, Sidecar's first analog mixer
//! (the surface is `Xenyx1202Surface`).
//!
//! From the panel and the maker's quick start guide (QSG): the mic gain knob's
//! +10 to +60 dB and the line scale's -10 to +40 dB, the low cut (18 dB/oct, -3 dB
//! at 75 Hz), the compressor knob's 0 to 10 and its LED (channels 1-4 only), the
//! British 3-band EQ (HIGH and LOW shelves at 12 kHz and 80 Hz, MID a peak at 2.5
//! kHz, +/-15 dB), the constant-power PAN, and the mixer's most, +22 dBu at its
//! inputs and outputs, which is Sidecar's full scale here ([`DBU_AT_FS`]).
//!
//! The guide gives no curves. **What a real mixer settles is in one table,
//! [`Calibration`]**: the EQ's corners and widths, what the COMP knob does to
//! threshold, ratio and makeup (one control, so one law over all three) and its
//! times, how the soft clip bends into the ceiling, the PAN pot's centre level,
//! and the LEVEL and MAIN MIX laws. [`CAL`] is the table in use: Sidecar's
//! estimates ([`ESTIMATES`]) until the owner's mixer is measured
//! (`tools/q1202/MEASURING.md`; the `q1202_measure` example prints a measured
//! table to put in their place).

use crate::biquad::BiquadCoeffs;
use crate::model::{ModelCategory, ModelSpec, ModelTables, ParamKind, ParamSpec, Params};
use crate::util::{stereo_balance, PanLaw};
use crate::wing::eq::EqDesign;
use crate::wing::FILTER_TOOLS;

pub mod measure;

/// The mixer's most, at its line inputs, its outputs and its 2-track outputs (QSG,
/// specifications: +22 dBu each), is Sidecar's full scale: 0 dBFS here is +22 dBu.
pub const DBU_AT_FS: f32 = 22.0;

/// A level in dBu as dBFS on Sidecar's scale ([`DBU_AT_FS`]).
pub fn dbfs(dbu: f32) -> f32 {
    dbu - DBU_AT_FS
}

/// What the COMP knob sets at one of its marks: the threshold (dBu), the ratio and the makeup.
#[derive(Debug, Clone, Copy, PartialEq)]
pub struct CompPoint {
    pub threshold_dbu: f32,
    pub ratio: f32,
    pub makeup_db: f32,
}

/// Everything about the mixer's sound that only a real one settles. Swap a measured
/// table in by making [`CAL`] it (`q1202_measure analyze` prints one).
#[derive(Debug, Clone, Copy, PartialEq)]
pub struct Calibration {
    /// Where the values come from: Sidecar's estimate, or which mixer was measured and when.
    pub source: &'static str,
    /// LOW: a shelf at `low_hz` (RBJ shelf Q `low_q`); MID: a peak at `mid_hz`, Q `mid_q`;
    /// HIGH: a shelf at `high_hz`, Q `high_q`.
    pub low_hz: f32,
    pub low_q: f32,
    pub mid_hz: f32,
    pub mid_q: f32,
    pub high_hz: f32,
    pub high_q: f32,
    /// What an EQ knob turned fully up gives (dB; the panel prints 15).
    pub eq_range_db: f32,
    /// The COMP knob at 0, 2, 4, 6, 8 and 10; between the marks, the straight line.
    pub comp: [CompPoint; 6],
    /// The compressor's knee (dB wide), attack and release (ms).
    pub comp_knee_db: f32,
    pub comp_attack_ms: f32,
    pub comp_release_ms: f32,
    /// How far under the ceiling (+22 dBu) the soft clip leaves the straight line (dB).
    pub clip_knee_db: f32,
    /// A mono channel's level on each side with PAN at the centre (dB; the law is constant power).
    pub pan_centre_db: f32,
    /// The channels' LEVEL knob: (position 0..1, dB), -oo below the first.
    pub level_law: [(f32, f32); 8],
    /// The MAIN MIX fader: (position 0..1, dB), -oo below the first.
    pub main_law: [(f32, f32); 8],
}

/// Sidecar's estimates: what the panel and the guide print, the rest Sidecar's reading.
pub const ESTIMATES: Calibration = Calibration {
    source: "Sidecar's estimate (no mixer measured)",
    low_hz: 80.0,
    low_q: std::f32::consts::FRAC_1_SQRT_2,
    mid_hz: 2_500.0,
    // A broad British bell.
    mid_q: 0.8,
    high_hz: 12_000.0,
    high_q: std::f32::consts::FRAC_1_SQRT_2,
    eq_range_db: 15.0,
    // Turning up lowers the threshold from +22 to -3 dBu, raises the ratio from 1:1 to
    // 4:1 and adds makeup up to 3.5 dB, in straight lines.
    comp: [
        CompPoint { threshold_dbu: 22.0, ratio: 1.0, makeup_db: 0.0 },
        CompPoint { threshold_dbu: 17.0, ratio: 1.6, makeup_db: 0.7 },
        CompPoint { threshold_dbu: 12.0, ratio: 2.2, makeup_db: 1.4 },
        CompPoint { threshold_dbu: 7.0, ratio: 2.8, makeup_db: 2.1 },
        CompPoint { threshold_dbu: 2.0, ratio: 3.4, makeup_db: 2.8 },
        CompPoint { threshold_dbu: -3.0, ratio: 4.0, makeup_db: 3.5 },
    ],
    comp_knee_db: 6.0,
    comp_attack_ms: 10.0,
    comp_release_ms: 150.0,
    // Op-amp stages: straight to 3 dB under the rail, then round into it (the guide's
    // 0.005 % distortion leaves no room for colour below that).
    clip_knee_db: 3.0,
    pan_centre_db: 0.0,
    // The LEVEL knob's taper is not published: unity a little past the middle, then a
    // gentle roll-off to -oo.
    level_law: [(0.0, -90.0), (0.06, -60.0), (0.15, -40.0), (0.3, -20.0), (0.5, -8.0), (0.65, -2.0), (0.7, 0.0), (1.0, 15.0)],
    // Where the panel prints MAIN MIX's scale (10, 0, 10, 20, 30, 40, 60, -oo), measured on
    // a straight-on render of the panel (November 2026); the -90 dB end and the -60 dB
    // mark's place are Sidecar's. -25 and -15 dB fall on the lines between their neighbours.
    main_law: [
        (0.0, -90.0),
        (0.05, -60.0),
        (0.103, -40.0),
        (0.182, -30.0),
        (0.361, -20.0),
        (0.572, -10.0),
        (0.786, 0.0),
        (1.0, 10.0),
    ],
};

/// The table in use (see [`Calibration`]).
pub const CAL: Calibration = ESTIMATES;

/// The mic scale of the GAIN knob (dB), and the line scale's.
pub const MIC_GAIN_DB: (f32, f32) = (10.0, 60.0);
pub const LINE_GAIN_DB: (f32, f32) = (-10.0, 40.0);

/// The GAIN knob's gain for a position 0..1 on the mic or the line scale.
pub fn preamp_gain_db(position: f32, line: bool) -> f32 {
    let (lo, hi) = if line { LINE_GAIN_DB } else { MIC_GAIN_DB };
    lo + (hi - lo) * position.clamp(0.0, 1.0)
}

/// The knob position 0..1 of a gain in dB on the mic or line scale.
pub fn preamp_position(db: f32, line: bool) -> f32 {
    let (lo, hi) = if line { LINE_GAIN_DB } else { MIC_GAIN_DB };
    ((db - lo) / (hi - lo)).clamp(0.0, 1.0)
}

/// The low cut: 75 Hz, 18 dB/oct (`FilterSettings::low_cut_slope` 2, a Butterworth: -3 dB at 75 Hz).
pub const LOW_CUT_HZ: f32 = 75.0;
pub const LOW_CUT_SLOPE: i32 = 2;

/// The EQ's centre and corner frequencies (Hz).
pub const EQ_HIGH_HZ: f32 = CAL.high_hz;
pub const EQ_MID_HZ: f32 = CAL.mid_hz;
pub const EQ_LOW_HZ: f32 = CAL.low_hz;
/// The EQ's range (dB), as the panel prints it.
pub const EQ_RANGE_DB: f32 = 15.0;
/// The mid band's Q.
pub const EQ_MID_Q: f64 = CAL.mid_q as f64;

/// What the COMP knob (0 to 10) sets: the threshold in dBFS ([`dbfs`]), the ratio and the makeup.
#[derive(Debug, Clone, Copy, PartialEq)]
pub struct CompSetting {
    pub threshold_db: f32,
    pub ratio: f32,
    pub makeup_db: f32,
}

/// The COMP knob's law ([`Calibration::comp`]): 0 is off (1:1), the marks in between on straight lines.
pub fn comp_setting(knob: f32) -> CompSetting {
    comp_setting_on(&CAL, knob)
}

/// [`comp_setting`] on calibration `cal`.
pub fn comp_setting_on(cal: &Calibration, knob: f32) -> CompSetting {
    let x = knob.clamp(0.0, 10.0) / 2.0;
    let i = (x.floor() as usize).min(cal.comp.len() - 2);
    let t = x - i as f32;
    let (a, b) = (cal.comp[i], cal.comp[i + 1]);
    let mix = |p: f32, q: f32| p + (q - p) * t;
    CompSetting {
        threshold_db: dbfs(mix(a.threshold_dbu, b.threshold_dbu)),
        ratio: mix(a.ratio, b.ratio),
        makeup_db: mix(a.makeup_db, b.makeup_db),
    }
}

/// The COMP LED lights while the compressor takes at least this much off (dB).
pub const COMP_LED_DB: f32 = 0.5;

/// The soft clip's shape for its DRIVE (0..100; 20 is the mixer's, [`Calibration::clip_knee_db`]):
/// the gain into the pentode curve and its knee, so that the curve is straight up to the knee
/// under full scale and flat at full scale. 0 clips hard, higher bends from further down.
pub fn clip_shape(drive: f32) -> (f32, f32) {
    let knee_db = (CAL.clip_knee_db * drive.max(0.0) / 20.0).clamp(0.05, 24.0);
    let straight = 10f32.powf(-knee_db / 20.0);
    let knee = straight / (1.0 - straight);
    (knee + 1.0, knee)
}

/// The PAN pot, constant power as the guide says: `pan` -1 (L) .. +1 (R); each side
/// at [`Calibration::pan_centre_db`] at the centre, 3 dB over it at its own end.
pub fn pan_gains(pan: f32) -> (f32, f32) {
    let theta = (pan.clamp(-1.0, 1.0) + 1.0) * std::f32::consts::FRAC_PI_4;
    let g = 10f32.powf(CAL.pan_centre_db / 20.0) * std::f32::consts::SQRT_2;
    (g * theta.cos(), g * theta.sin())
}

/// The pan law: [`pan_gains`] for the mono channels; BAL on the stereo ones turns the other side
/// down (`stereo_balance`; Sidecar's reading).
pub const PAN_LAW: PanLaw = PanLaw { mono: pan_gains, stereo: stereo_balance };

const fn lin(
    id: &'static str,
    label: &'static str,
    unit: &'static str,
    min: f32,
    max: f32,
    steps: u32,
    default: f32,
) -> ParamSpec {
    ParamSpec { id, label, unit, kind: ParamKind::Linear, min, max, steps, default }
}

static EQ_PARAMS: [ParamSpec; 3] = [
    lin("hg", "HIGH 12 kHz", "dB", -15.0, 15.0, 301, 0.0),
    lin("mg", "MID 2.5 kHz", "dB", -15.0, 15.0, 301, 0.0),
    lin("lg", "LOW 80 Hz", "dB", -15.0, 15.0, 301, 0.0),
];
pub const EQ_MODEL: ModelSpec =
    ModelSpec { token: "XYEQ", name: "British 3-band EQ", category: ModelCategory::Eq, params: &EQ_PARAMS };
pub static EQ: &[ModelSpec] = &[EQ_MODEL];

/// The EQ's three filters for knob settings `[low, mid, high]` in dB (as the panel prints them),
/// on calibration `cal`: a low shelf, a bell and a high shelf, each with the gain it gives.
pub fn eq_sections(cal: &Calibration, sr: f64, knobs_db: [f32; 3]) -> [(f64, BiquadCoeffs); 3] {
    let scale = (cal.eq_range_db / EQ_RANGE_DB) as f64;
    let [lg, mg, hg] = knobs_db.map(|g| g as f64 * scale);
    [
        (lg, BiquadCoeffs::low_shelf(sr, cal.low_hz as f64, cal.low_q as f64, lg)),
        (mg, BiquadCoeffs::peak(sr, cal.mid_hz as f64, cal.mid_q as f64, mg)),
        (hg, BiquadCoeffs::high_shelf(sr, cal.high_hz as f64, cal.high_q as f64, hg)),
    ]
}

/// The EQ's response (dB) at `freq` for knob settings `[low, mid, high]` on calibration `cal`.
pub fn eq_response_db(cal: &Calibration, sr: f64, knobs_db: [f32; 3], freq: f64) -> f64 {
    eq_sections(cal, sr, knobs_db)
        .iter()
        .filter(|(g, _)| g.abs() > 1e-3)
        .map(|(_, c)| 20.0 * c.magnitude_at(freq, sr).max(1e-9).log10())
        .sum()
}

/// The EQ's filters (`k`: MIX / 100), on [`CAL`].
pub(crate) fn design_eq(p: &Params, sr: f64, k: f32, d: &mut EqDesign) {
    let g = |id: &str| p.f(id) * k;
    for (gain, make) in eq_sections(&CAL, sr, [g("lg"), g("mg"), g("hg")]) {
        if gain.abs() > 1e-3 {
            d.push(make);
        }
    }
}

static COMP_PARAMS: [ParamSpec; 1] = [lin("comp", "COMP", "", 0.0, 10.0, 101, 0.0)];
static CLIP_PARAMS: [ParamSpec; 1] = [lin("drive", "DRIVE", "%", 0.0, 100.0, 101, 20.0)];

/// The compressor (the DYNAMICS slot; channels 1-4) and the soft clip (the GATE
/// slot, right after the preamp, on every channel).
pub static DYN_MODELS: &[ModelSpec] = &[
    ModelSpec { token: "XYCMP", name: "One-knob compressor", category: ModelCategory::Compressor, params: &COMP_PARAMS },
    ModelSpec { token: "XYCLIP", name: "Analog soft clip", category: ModelCategory::Special, params: &CLIP_PARAMS },
];

/// Whether `token` is the soft clip (it goes in the GATE slot, the compressor in DYNAMICS).
pub fn is_clip(token: &str) -> bool {
    token == "XYCLIP"
}

/// The FX table every console has (empty slot and EXT first); the Q1202USB has no effects, and its console no slots.
pub static FX_MODELS: [ModelSpec; 2] = [crate::wing::FX_MODELS[0], crate::wing::FX_MODELS[1]];

/// The Q1202USB's models.
pub static MODELS: ModelTables = ModelTables {
    dynamics: DYN_MODELS,
    aux_dynamics: &[],
    eq_channel: EQ,
    eq_bus: EQ,
    filter_tools: FILTER_TOOLS,
    fx: &FX_MODELS,
    fx_premium_first: 0,
    fx_premium_slots: 0,
    gate_default: "XYCLIP",
    comp_default: "XYCMP",
};

#[cfg(test)]
mod tests {
    use super::*;
    use crate::model::model_index;

    #[test]
    fn the_gain_knob_spans_the_two_scales() {
        assert_eq!(preamp_gain_db(0.0, false), 10.0);
        assert_eq!(preamp_gain_db(1.0, false), 60.0);
        assert_eq!(preamp_gain_db(0.0, true), -10.0);
        assert_eq!(preamp_gain_db(1.0, true), 40.0);
        assert!((preamp_position(preamp_gain_db(0.3, true), true) - 0.3).abs() < 1e-6);
        assert_eq!(preamp_gain_db(2.0, false), 60.0);
    }

    #[test]
    fn the_comp_knob_is_off_at_zero_and_works_harder_turned_up() {
        let off = comp_setting_on(&ESTIMATES, 0.0);
        assert_eq!((off.threshold_db, off.ratio, off.makeup_db), (0.0, 1.0, 0.0));
        let (a, b) = (comp_setting_on(&ESTIMATES, 4.0), comp_setting_on(&ESTIMATES, 10.0));
        assert!(b.threshold_db < a.threshold_db && b.ratio > a.ratio && b.makeup_db > a.makeup_db);
        assert!((b.ratio - 4.0).abs() < 1e-6 && (b.threshold_db + 25.0).abs() < 1e-6);
    }

    #[test]
    fn the_eq_boosts_and_cuts_fifteen_db_at_its_corners() {
        let spec = &EQ_MODEL;
        let at = |id: &str, gain: f32, freq: f64| {
            let mut v = [0.0f32; 3];
            v[spec.param_index(id).unwrap()] = gain;
            let mut d = EqDesign::default();
            design_eq(&Params::new(spec, &v), 48_000.0, 1.0, &mut d);
            d.response_db(freq, 48_000.0)
        };
        assert!((at("hg", 15.0, 20_000.0) - 15.0).abs() < 1.5);
        assert!((at("mg", 15.0, EQ_MID_HZ as f64) - 15.0).abs() < 0.2);
        assert!((at("lg", -15.0, 20.0) + 15.0).abs() < 1.5);
        assert!(at("hg", 15.0, 100.0).abs() < 0.5 && at("lg", 15.0, 10_000.0).abs() < 0.5);
        assert_eq!(at("mg", 0.0, 1000.0), 0.0);
    }

    #[test]
    fn the_comp_law_runs_through_its_marks_in_dbu() {
        // The estimates keep the law Sidecar always had: -2.5 dB of threshold, 0.3 of ratio
        // and 0.35 dB of makeup per step of the knob, from 0 dBFS (+22 dBu).
        for k in [0.0f32, 1.0, 2.5, 5.0, 7.3, 9.9, 10.0] {
            let s = comp_setting_on(&ESTIMATES, k);
            assert!((s.threshold_db + 2.5 * k).abs() < 1e-4, "{k}: {s:?}");
            assert!((s.ratio - (1.0 + 0.3 * k)).abs() < 1e-4 && (s.makeup_db - 0.35 * k).abs() < 1e-4, "{k}: {s:?}");
        }
        assert_eq!(dbfs(DBU_AT_FS), 0.0);
        assert_eq!(comp_setting(-3.0), comp_setting(0.0));
        assert_eq!(comp_setting(12.0), comp_setting(10.0));
    }

    #[test]
    fn the_soft_clip_is_straight_to_its_knee_and_flat_at_full_scale() {
        let (pre, knee) = clip_shape(20.0);
        assert!((knee / pre - 10f32.powf(-CAL.clip_knee_db / 20.0)).abs() < 1e-5, "straight up to the knee");
        assert!(((knee + 1.0) / pre - 1.0).abs() < 1e-6, "flat at full scale");
        let (hard_pre, hard_knee) = clip_shape(0.0);
        assert!(hard_knee / hard_pre > 0.99, "DRIVE 0 clips hard");
        let (soft_pre, soft_knee) = clip_shape(100.0);
        assert!(soft_knee / soft_pre < knee / pre, "more DRIVE bends sooner");
    }

    /// A 1 kHz tone at `amp` through one of the mixer's dynamics models set to `value`.
    fn through(token: &str, value: f32, amp: f32, n: usize) -> Vec<f32> {
        use crate::wing::dynamics::{SidechainSettings, WingDynamics, XoverSettings};
        let m = DYN_MODELS.iter().position(|s| s.token == token).unwrap();
        let mut d = WingDynamics::default();
        d.prepare(48000.0);
        d.set_table(DYN_MODELS);
        let mut buf: Vec<f32> = (0..n).map(|i| amp * (std::f32::consts::TAU * 1000.0 * i as f32 / 48000.0).sin()).collect();
        for c in buf.chunks_mut(128) {
            d.process(&mut [c], None, m, &[value], &SidechainSettings::default(), &XoverSettings::default(), 1.0, 0.0);
        }
        buf
    }

    #[test]
    fn the_soft_clip_block_passes_clean_signals_and_stops_at_full_scale() {
        let n = 48_000;
        let peak = |x: &[f32]| x[n / 2..].iter().fold(0.0f32, |m, v| m.max(v.abs()));
        // -12 dBFS (+10 dBu) is untouched; +12 dBFS stops at full scale (+22 dBu), not 5 dB under it.
        let quiet = through("XYCLIP", 20.0, 0.25, n);
        assert!((peak(&quiet) / 0.25 - 1.0).abs() < 0.01, "{}", peak(&quiet));
        let loud = through("XYCLIP", 20.0, 4.0, n);
        assert!(peak(&loud) > 0.9 && peak(&loud) < 1.12, "{}", peak(&loud));
    }

    #[test]
    fn the_compressor_runs_on_the_tables_law() {
        let mut out = [0.0f32; 2];
        assert!(crate::wing::dynamics::static_curve_in(DYN_MODELS, 0, &[10.0], &[-5.0, -40.0], &mut out));
        // COMP 10 of the table in use: its threshold, ratio and makeup, the table's knee.
        let s = comp_setting(10.0);
        for (x, o) in [-5.0f64, -40.0].iter().zip(out) {
            let want = x
                + measure::comp_gain_db(*x, s.threshold_db as f64, s.ratio as f64, CAL.comp_knee_db as f64)
                + s.makeup_db as f64;
            assert!((o as f64 - want).abs() < 0.1, "{x}: {o} vs {want}");
        }
        // The estimates' COMP 10: -25 dBFS, 4:1, 3.5 dB makeup: 20 dB over loses 15.
        let e = comp_setting_on(&ESTIMATES, 10.0);
        let at = |x: f64| x + measure::comp_gain_db(x, e.threshold_db as f64, e.ratio as f64, 6.0) + e.makeup_db as f64;
        assert!((at(-5.0) + 16.5).abs() < 0.1 && (at(-40.0) + 36.5).abs() < 0.1);
    }

    #[test]
    fn pan_is_constant_power() {
        let (l, r) = pan_gains(0.0);
        assert!((l - 1.0).abs() < 1e-6 && (r - 1.0).abs() < 1e-6, "unity at the centre");
        let (l, r) = pan_gains(-1.0);
        assert!((20.0 * l.log10() - 3.0103).abs() < 1e-3 && r.abs() < 1e-6, "+3 dB at the end, the other side off");
        for p in [-0.8f32, -0.3, 0.2, 0.5, 0.9] {
            let (l, r) = pan_gains(p);
            assert!((l * l + r * r - 2.0).abs() < 1e-5, "{p}: constant power");
        }
        assert_eq!((PAN_LAW.stereo)(0.0), (1.0, 1.0));
    }

    #[test]
    fn the_eq_response_follows_the_calibration() {
        let wide = Calibration { mid_q: 0.4, eq_range_db: 12.0, ..ESTIMATES };
        let at = |cal: &Calibration, f: f64| eq_response_db(cal, 48_000.0, [0.0, 15.0, 0.0], f);
        assert!((at(&ESTIMATES, 2500.0) - 15.0).abs() < 0.1);
        assert!((at(&wide, 2500.0) - 12.0).abs() < 0.1, "the knob's full turn gives the range");
        assert!(at(&wide, 600.0) / 12.0 > at(&ESTIMATES, 600.0) / 15.0, "a lower Q is wider");
        let mut d = EqDesign::default();
        let spec = &EQ_MODEL;
        let mut v = [0.0f32; 3];
        v[spec.param_index("lg").unwrap()] = -6.0;
        v[spec.param_index("hg").unwrap()] = 9.0;
        design_eq(&Params::new(spec, &v), 48_000.0, 1.0, &mut d);
        for f in [50.0, 300.0, 3000.0, 15_000.0] {
            assert!((d.response_db(f, 48_000.0) - eq_response_db(&CAL, 48_000.0, [-6.0, 0.0, 9.0], f)).abs() < 1e-6);
        }
    }

    #[test]
    fn the_models_are_named_and_placed() {
        assert!(model_index(DYN_MODELS, MODELS.gate_default).is_some() && model_index(DYN_MODELS, MODELS.comp_default).is_some());
        assert!(is_clip("XYCLIP") && !is_clip("XYCMP"));
        for m in DYN_MODELS {
            let mut v = [9.0f32; 4];
            m.defaults_into(&mut v);
            assert_eq!(v[0], m.params[0].default);
        }
    }
}
