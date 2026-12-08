//! A XENYX Q1202USB console, end to end: its counts, names and patches, and audio
//! through its blocks (the curves are Sidecar's reading: `livedaw_dsp::xenyx1202`).

#[path = "common/q1202_takes.rs"]
mod q1202_takes;

use livedaw_dsp::xenyx1202::measure;
use livedaw_dsp::xenyx1202::{Calibration, ESTIMATES};
use livedaw_engine::config::{ConsoleConfig, Counts};
use livedaw_engine::monitor::direct_index;
use livedaw_engine::params::{monitor_source_index, StripKind};
use livedaw_engine::ports::xenyx1202_ports::{CTRL_OUT, FX_OUT, MAIN_OUT, PHONES_OUT, TWO_TR_IN, TWO_TR_OUT, USB_OUT};
use livedaw_engine::profile::{DynSlot, Profile};
use livedaw_engine::routing::strip_source_input;
use livedaw_engine::sends::send_mode;
use livedaw_engine::{Engine, Strip};
use std::f32::consts::TAU;
use std::sync::atomic::Ordering::Relaxed;
use std::sync::Arc;

const BLOCK: usize = 128;

struct Rig {
    engine: Arc<Engine>,
    inputs: Vec<Vec<f32>>,
    outputs: Vec<Vec<f32>>,
    t: usize,
}

impl Rig {
    fn new() -> Self {
        let engine = Arc::new(Engine::new(0));
        engine.configure(&ConsoleConfig { profile: Profile::Xenyx1202, counts: Counts::XENYX1202 });
        let (num_ins, num_outs) = (16, 12);
        let in_map: Vec<i32> = (0..num_ins as i32).collect();
        let out_map: Vec<i32> = (0..num_outs as i32).collect();
        unsafe { engine.prepare(48000.0, BLOCK, &in_map, &out_map) };
        engine.strips(StripKind::Main)[0].params.fader_db.store(0.0);
        Self { engine, inputs: vec![vec![0.0; BLOCK]; num_ins], outputs: vec![vec![0.0; BLOCK]; num_outs], t: 0 }
    }

    /// `blocks` blocks of 1 kHz at `amp` on input 1; each output's peak over the last.
    fn run(&mut self, blocks: usize, amp: f32) -> Vec<f32> {
        self.run_on(&[0], blocks, amp)
    }

    /// As `run`, the tone on the inputs `ports` (0-based), the others silent.
    fn run_on(&mut self, ports: &[usize], blocks: usize, amp: f32) -> Vec<f32> {
        let ins: Vec<*const f32> = self.inputs.iter().map(|v| v.as_ptr()).collect();
        let outs: Vec<*mut f32> = self.outputs.iter_mut().map(|v| v.as_mut_ptr()).collect();
        for _ in 0..blocks {
            for (port, input) in self.inputs.iter_mut().enumerate() {
                for (i, x) in input.iter_mut().enumerate() {
                    *x = if ports.contains(&port) { amp * (TAU * 1000.0 * (self.t + i) as f32 / 48000.0).sin() } else { 0.0 };
                }
            }
            self.t += BLOCK;
            unsafe { self.engine.process(&ins, &outs, BLOCK) };
        }
        self.outputs.iter().map(|o| o.iter().fold(0.0f32, |m, x| m.max(x.abs()))).collect()
    }

    fn channel(&self, n: usize) -> Arc<Strip> {
        let ch = self.engine.strips(StripKind::Channel)[n].clone();
        ch.main_send(0).unwrap().on.store(true, Relaxed);
        ch.main_send(0).unwrap().level_db.store(0.0);
        ch
    }
}

fn db(x: f32) -> f32 {
    20.0 * x.log10()
}

#[test]
fn a_new_console_has_the_panels_strips_and_names() {
    let spec = Profile::Xenyx1202.spec();
    assert_eq!(spec.name, "XENYX Q1202USB");
    assert_eq!(Profile::from_id("xenyx1202"), Some(Profile::Xenyx1202));
    assert_eq!(spec.counts, Counts { channels: 8, aux: 1, buses: 1, mains: 1, matrices: 0, dcas: 0, mute_groups: 0, fx: 0 });
    let rig = Rig::new();
    let name = |k, n: usize| rig.engine.strips(k)[n].name();
    assert_eq!((name(StripKind::Channel, 0).as_str(), name(StripKind::Channel, 4).as_str()), ("1", "5/6"));
    assert_eq!(name(StripKind::Channel, 7), "11/12");
    assert_eq!(name(StripKind::Aux, 0), "2-TR/USB");
    assert_eq!(name(StripKind::Bus, 0), "FX SEND");
    assert_eq!(name(StripKind::Main, 0), "MAIN MIX");
    assert!(!rig.channel(0).params.stereo.load(Relaxed) && rig.channel(4).params.stereo.load(Relaxed));
    assert_eq!(rig.channel(7).params.input_left.load(Relaxed), 10, "11/12 on LINE 11/12");
    let ch = rig.channel(0);
    let f = ch.params.filter();
    assert_eq!((f.low_cut_freq.load(), f.low_cut_slope.load(Relaxed)), (75.0, 2));
    assert!(!f.low_cut.load(Relaxed), "the low cut starts out");
}

#[test]
fn it_may_hold_only_its_own_models_and_the_universal_all() {
    let spec = Profile::Xenyx1202.spec();
    assert!(spec.may_hold(DynSlot::Gate, "XYCLIP") && spec.may_hold(DynSlot::Dynamics, "XYCMP"));
    assert!(!spec.may_hold(DynSlot::Dynamics, "XYCLIP") && !spec.may_hold(DynSlot::Gate, "XYCMP"));
    assert!(spec.models.table(0).iter().all(|m| m.token.starts_with("XY")));
    let u = Profile::Universal.spec();
    assert!(["XYCLIP", "XYCMP"].iter().all(|t| u.models.table(0).iter().any(|m| m.token == *t)));
    assert!(u.models.table(1).iter().any(|m| m.token == "XYEQ"));
}

#[test]
fn the_fader_law_prints_the_panels_scale() {
    let level = Profile::Xenyx1202.spec().fader_for(StripKind::Channel);
    assert_eq!(level.max_db(), 15.0);
    assert!(level.to_db(0.0) < -80.0, "LEVEL's bottom is -oo");
    let fader = Profile::Xenyx1202.spec().fader_for(StripKind::Main);
    assert_eq!(fader.max_db(), 10.0);
    assert!(fader.to_db(0.0) < -80.0, "the bottom is -oo");
    assert!((fader.to_pos(0.0) - 0.786).abs() < 1e-3);
    assert!((fader.to_db(0.572) + 10.0).abs() < 0.1);
}

#[test]
fn a_channel_reaches_the_main_outputs_and_the_gain_knob_raises_it() {
    let mut rig = Rig::new();
    let ch = rig.channel(0);
    ch.params.fader_db.store(0.0);
    let flat = rig.run(60, 0.05)[0];
    assert!(flat > 0.0, "main out 1 hears channel 1");
    ch.params.input.trim_db.store(12.0);
    let louder = rig.run(60, 0.05)[0];
    assert!(db(louder / flat) > 8.0 && db(louder / flat) < 13.0, "{}", db(louder / flat));
}

#[test]
fn the_low_cut_takes_the_lows_and_the_comp_knob_works_on_loud_signals() {
    let mut rig = Rig::new();
    let ch = rig.channel(0);
    ch.params.fader_db.store(0.0);
    let loud = rig.run(80, 0.7)[0];
    // COMP at 10 (one value of the compressor's model) takes the loud tone down.
    let d = ch.params.dynamics();
    assert!(d.on.load(Relaxed));
    d.values[0].store(10.0);
    let squashed = rig.run(80, 0.7)[0];
    assert!(squashed < loud, "{squashed} < {loud}");
    d.values[0].store(0.0);
    // The low cut at 75 Hz: off passes the tone, on leaves a 1 kHz tone alone.
    rig.run(300, 0.1);
    let off = rig.run(60, 0.1)[0];
    ch.params.filter().low_cut.store(true, Relaxed);
    rig.run(100, 0.1);
    let on = rig.run(60, 0.1)[0];
    assert!((db(on / off)).abs() < 0.5);
}

#[test]
fn its_jacks_carry_main_mix_fx_send_ctrl_room_and_phones() {
    let rig = Rig::new();
    let e = &rig.engine;
    let (main, fx, c) = (e.strips(StripKind::Main)[0].clone(), e.strips(StripKind::Bus)[0].clone(), &e.controls);
    assert_eq!((main.params.output_left.load(Relaxed), main.params.output_right.load(Relaxed)), (MAIN_OUT, MAIN_OUT + 1));
    assert_eq!(fx.params.output_left.load(Relaxed), FX_OUT);
    assert_eq!((c.monitor_output_left.load(Relaxed), c.monitor_output_right.load(Relaxed)), (CTRL_OUT, CTRL_OUT + 1));
    assert_eq!((c.phones.output_left.load(Relaxed), c.phones.output_right.load(Relaxed)), (PHONES_OUT, PHONES_OUT + 1));
    let patch = e.output_patch();
    for side in 0..2 {
        let m = strip_source_input(StripKind::Main, 0, side as usize);
        assert_eq!((patch.get(TWO_TR_OUT + side), patch.get(USB_OUT + side)), (m, m), "2-TR OUT and USB copy the main mix");
        assert_eq!(patch.get(MAIN_OUT + side), -1, "MAIN OUT is the main's own output");
        assert_eq!(patch.get(CTRL_OUT + side), -1, "CTRL ROOM is the monitor path, not a copy of the main mix");
    }
}

#[test]
fn ctrl_room_and_phones_follow_their_source_and_hear_the_two_track_beside_it() {
    let mut rig = Rig::new();
    let ch = rig.channel(0);
    ch.params.fader_db.store(0.0);
    let (ctrl, phones, two_tr) = (CTRL_OUT as usize, PHONES_OUT as usize, TWO_TR_OUT as usize);
    let out = rig.run(60, 0.1);
    assert!((db(out[ctrl] / out[0])).abs() < 0.5, "CTRL ROOM hears the main mix at 0 dB: {out:?}");
    assert!((db(out[phones] / out[0])).abs() < 0.5 && (db(out[two_tr] / out[0])).abs() < 0.1, "{out:?}");
    // FX TO CTRL: the FX send alone (nothing sent to it yet).
    let engine = rig.engine.clone();
    let c = &engine.controls;
    c.speakers.source.store(monitor_source_index(StripKind::Bus, 0), Relaxed);
    c.phones.source.source.store(monitor_source_index(StripKind::Bus, 0), Relaxed);
    let out = rig.run(60, 0.1);
    assert!(out[ctrl] < 1e-4 && out[phones] < 1e-4 && out[0] > 0.05, "{out:?}");
    // USB/2-TR TO PHONES/CTRL RM: the 2-track return beside the main mix (each path's DIRECT IN).
    for (src, path) in [(&c.speakers, &c.monitor.paths[0]), (&c.phones.source, &c.monitor.paths[1])] {
        src.source.store(monitor_source_index(StripKind::Main, 0), Relaxed);
        path.direct_source.store(direct_index(StripKind::Aux, 0), Relaxed);
        path.direct_level_db.store(0.0);
    }
    ch.params.fader_db.store(-144.0);
    let aux = rig.engine.strips(StripKind::Aux)[0].clone();
    aux.params.fader_db.store(0.0);
    aux.main_send(0).unwrap().on.store(false, Relaxed); // USB/2-TR TO MAIN MIX up
    let out = rig.run_on(&[TWO_TR_IN as usize, TWO_TR_IN as usize + 1], 60, 0.1);
    assert!(out[0] < 1e-4, "{out:?}");
    assert!(out[ctrl] > 0.05 && out[phones] > 0.05, "{out:?}");
}

#[test]
fn pan_is_constant_power_and_hard_left_is_3_db_up() {
    let mut rig = Rig::new();
    let ch = rig.channel(0);
    ch.params.fader_db.store(0.0);
    rig.run(20, 0.1);
    let centre = rig.run(40, 0.1);
    ch.params.pan.store(-100.0);
    rig.run(20, 0.1);
    let left = rig.run(40, 0.1);
    assert!((db(left[0] / centre[0]) - 3.01).abs() < 0.2 && left[1] < 1e-4, "{centre:?} {left:?}");
    ch.params.pan.store(-50.0);
    rig.run(20, 0.1);
    let half = rig.run(40, 0.1);
    let power = |o: &[f32]| o[0] * o[0] + o[1] * o[1];
    assert!((db(power(&half) / power(&centre)) / 2.0).abs() < 0.2, "the same power anywhere: {half:?}");
}

#[test]
fn a_stereo_channels_fx_send_takes_both_sides() {
    let mut rig = Rig::new();
    let fx = rig.engine.strips(StripKind::Bus)[0].clone();
    fx.params.fader_db.store(0.0);
    let ch = rig.channel(4); // 5/6 on LINE 5/6 (inputs 4, 5)
    ch.params.fader_db.store(0.0);
    let send = ch.sends.get_or_create(fx.id() as usize).unwrap();
    send.enabled.store(true, Relaxed);
    send.mode.store(send_mode::POST, Relaxed);
    send.level_db.store(0.0);
    let left = rig.run_on(&[4], 80, 0.1)[FX_OUT as usize];
    let right = rig.run_on(&[5], 80, 0.1)[FX_OUT as usize];
    assert!(left > 0.01 && right > 0.01, "QSG: a mono sum of the stereo input feeds the FX bus: {left} {right}");
    assert!((db(left / right)).abs() < 0.5);
}

#[test]
fn the_channel_stops_at_the_mixers_ceiling() {
    let mut rig = Rig::new();
    let ch = rig.channel(0);
    ch.params.fader_db.store(0.0);
    ch.params.input.trim_db.store(24.0);
    // MAIN MIX 12 dB down, so the outputs' own safety clip stays out of it.
    rig.engine.strips(StripKind::Main)[0].params.fader_db.store(-12.0);
    let out = rig.run(200, 0.5); // 0.5 and 24 dB: 18 dB past full scale before the clip
    assert!(out[0] > 0.21 && out[0] < 0.29, "the soft clip holds the channel at full scale (+22 dBu): {}", out[0]);
    rig.engine.strips(StripKind::Main)[0].params.fader_db.store(0.0);
    ch.params.input.trim_db.store(0.0);
    rig.run(50, 0.25);
    let clean = rig.run(50, 0.25)[0];
    assert!((clean / 0.25 - 1.0).abs() < 0.02, "-12 dBFS passes untouched: {clean}");
}

/// A law's dB at `pos` (straight lines between its points).
fn law_db(law: &[(f32, f32); 8], pos: f32) -> f32 {
    let i = law.iter().rposition(|p| p.0 <= pos).unwrap_or(0).min(law.len() - 2);
    let (a, b) = (law[i], law[i + 1]);
    a.1 + (b.1 - a.1) * ((pos - a.0) / (b.0 - a.0)).clamp(0.0, 1.0)
}

#[test]
fn the_measurement_kit_reads_sidecars_own_mixer_back() {
    // Sidecar's Q1202USB recorded as the procedure records the real one, then analysed:
    // the table it runs on comes back.
    let takes = q1202_takes::render_all();
    let report = measure::analyze(&takes, "Sidecar's own Q1202USB");
    for l in &report.lines {
        println!("{l}");
    }
    let (got, want): (Calibration, Calibration) = (report.cal, ESTIMATES);
    println!("{}", measure::calibration_source(&got, "SIDECAR"));
    let near = |a: f32, b: f32, tol: f32, what: &str| assert!((a - b).abs() <= tol, "{what}: {a} vs {b}");
    let rel = |a: f32, b: f32, tol: f32, what: &str| assert!((a / b - 1.0).abs() <= tol, "{what}: {a} vs {b}");
    rel(got.low_hz, want.low_hz, 0.03, "low_hz");
    rel(got.low_q, want.low_q, 0.05, "low_q");
    rel(got.mid_hz, want.mid_hz, 0.02, "mid_hz");
    rel(got.mid_q, want.mid_q, 0.05, "mid_q");
    rel(got.high_hz, want.high_hz, 0.03, "high_hz");
    rel(got.high_q, want.high_q, 0.05, "high_q");
    near(got.eq_range_db, want.eq_range_db, 0.2, "eq_range_db");
    near(got.clip_knee_db, want.clip_knee_db, 0.6, "clip_knee_db");
    for (i, (g, w)) in got.comp.iter().zip(&want.comp).enumerate().skip(2) {
        // COMP 2 hardly compresses: its threshold and ratio trade against each other.
        near(g.threshold_dbu, w.threshold_dbu, 1.0, &format!("comp[{i}] threshold"));
        near(g.ratio, w.ratio, 0.25, &format!("comp[{i}] ratio"));
        near(g.makeup_db, w.makeup_db, 0.3, &format!("comp[{i}] makeup"));
    }
    near(got.comp_knee_db, want.comp_knee_db, 2.0, "comp_knee_db");
    assert!(
        got.comp_attack_ms > want.comp_attack_ms * 0.4 && got.comp_attack_ms < want.comp_attack_ms * 2.5,
        "attack {}",
        got.comp_attack_ms
    );
    assert!(
        got.comp_release_ms > want.comp_release_ms * 0.4 && got.comp_release_ms < want.comp_release_ms * 2.5,
        "release {}",
        got.comp_release_ms
    );
    for pos in [0.05f32, 0.1, 0.2, 0.36, 0.5, 0.57, 0.79, 1.0] {
        near(law_db(&got.main_law, pos), law_db(&want.main_law, pos), 0.3, &format!("main law at {pos}"));
    }
    for pos in [0.1f32, 0.2, 0.3, 0.5, 0.6, 0.7, 0.85, 1.0] {
        near(law_db(&got.level_law, pos), law_db(&want.level_law, pos), 1.5, &format!("level law at {pos}"));
    }
    for what in [
        "low_hz, low_q",
        "mid_hz, mid_q",
        "high_hz, high_q",
        "eq_range_db",
        "clip_knee_db",
        "comp[5]",
        "comp_knee_db",
        "main_law",
        "level_law",
    ] {
        assert!(report.measured.contains(&what), "{what} measured: {:?}", report.measured);
    }
    let pan = report.lines.iter().find(|l| l.starts_with("pan:")).expect("pan read");
    assert!(pan.contains("3.0 dB over the centre on L, hard right 3.0 dB"), "{pan}");
    assert!(report.lines.iter().any(|l| l.starts_with("lowcut: -3 dB at 7")), "{:?}", report.lines);
}
