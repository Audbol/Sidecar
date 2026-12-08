//! Sidecar's own Q1202USB recorded the way the measurement kit records the real one
//! (`tools/q1202/MEASURING.md`): each take's signal into CH 1, the main mix's L and R recorded,
//! the controls set as the take says (`livedaw_dsp::xenyx1202::measure::TAKES`). The kit's tool
//! writes these takes (`q1202_measure simulate`) and the Q1202 tests analyse them, expecting the
//! table Sidecar runs on back.

use livedaw_dsp::xenyx1202::measure::{Take, TakeSpec, CONTENT_S, LEAD_S, LEVEL_STOPS, MAIN_MARKS, SAMPLE_RATE, TAKES};
use livedaw_engine::config::{ConsoleConfig, Counts};
use livedaw_engine::params::StripKind;
use livedaw_engine::profile::Profile;
use livedaw_engine::Engine;
use std::sync::atomic::Ordering::Relaxed;
use std::sync::Arc;

const BLOCK: usize = 64;
/// The session's GAIN: a full-scale file is 6 dB over the channel's ceiling.
pub const GAIN_DB: f32 = 6.0;
/// The session's CH 1 LEVEL (MAIN MIX at 0): the channel's ceiling 20 dB under the recording's.
pub const LEVEL_DB: f32 = -20.0;
/// How long each stop of a control is held (s).
pub const HOLD_S: f64 = 2.0;

/// A control moved during a take.
#[derive(Clone, Copy, Debug)]
enum Set {
    Main(f32),
    Level(f32),
    Pan(f32),
}

/// One take, as the procedure records it on the mixer.
pub fn render_take(spec: &TakeSpec) -> Take {
    let sr = SAMPLE_RATE as f64;
    let engine = Arc::new(Engine::new(0));
    engine.configure(&ConsoleConfig { profile: Profile::Xenyx1202, counts: Counts::XENYX1202 });
    let (num_ins, num_outs) = (16usize, 12usize);
    let in_map: Vec<i32> = (0..num_ins as i32).collect();
    let out_map: Vec<i32> = (0..num_outs as i32).collect();
    unsafe { engine.prepare(sr, BLOCK, &in_map, &out_map) };
    let main = engine.strips(StripKind::Main)[0].clone();
    let ch = engine.strips(StripKind::Channel)[0].clone();
    let send = ch.main_send(0).expect("CH 1 reaches MAIN MIX");
    send.on.store(true, Relaxed);
    send.level_db.store(0.0);
    ch.params.input.trim_db.store(GAIN_DB);
    ch.params.fader_db.store(LEVEL_DB);
    main.params.fader_db.store(0.0);
    let eq = ch.params.eq();
    eq.on.store(true, Relaxed);
    let comp = ch.params.dynamics();
    comp.on.store(true, Relaxed);
    comp.values[0].store(0.0);
    // The EQ's knobs: HIGH, MID, LOW (`xenyx1202::EQ_MODEL`).
    match spec.name {
        "high+15" => eq.values[0].store(15.0),
        "high-15" => eq.values[0].store(-15.0),
        "mid+15" => eq.values[1].store(15.0),
        "mid-15" => eq.values[1].store(-15.0),
        "low+15" => eq.values[2].store(15.0),
        "low-15" => eq.values[2].store(-15.0),
        "lowcut" => ch.params.filter().low_cut.store(true, Relaxed),
        "times10" => comp.values[0].store(10.0),
        n if n.starts_with("comp") => comp.values[0].store(n[4..].parse::<f32>().expect("comp mark")),
        _ => {}
    }
    // A control turned through its marks: a stop every HOLD_S, then all the way down.
    let spec_law = Profile::Xenyx1202.spec();
    let stops: Vec<Set> = match spec.name {
        "main" => {
            ch.params.fader_db.store(0.0);
            let law = spec_law.fader_for(StripKind::Main);
            MAIN_MARKS.iter().map(|(pos, _)| Set::Main(law.to_db(*pos))).chain([Set::Main(-144.0)]).collect()
        }
        "level" => {
            let law = spec_law.fader_for(StripKind::Channel);
            [Set::Level(0.0)]
                .into_iter()
                .chain(LEVEL_STOPS.iter().map(|pos| Set::Level(law.to_db(*pos))))
                .chain([Set::Level(-144.0)])
                .collect()
        }
        "pan" => {
            ch.params.fader_db.store(0.0);
            vec![Set::Pan(-100.0), Set::Pan(0.0), Set::Pan(100.0), Set::Level(-144.0)]
        }
        _ => Vec::new(),
    };
    let content = LEAD_S + CONTENT_S;
    let times: Vec<f64> = (0..stops.len()).map(|k| if k == 0 { 0.0 } else { content + k as f64 * HOLD_S }).collect();
    let x = spec.signal.render(SAMPLE_RATE);
    let n = if stops.is_empty() { x.len() } else { (((content + stops.len() as f64 * HOLD_S) * sr) as usize).min(x.len()) };

    let mut inputs = vec![vec![0.0f32; BLOCK]; num_ins];
    let mut outputs = vec![vec![0.0f32; BLOCK]; num_outs];
    let (mut left, mut right) = (Vec::with_capacity(n), Vec::with_capacity(n));
    let mut next = 0;
    for start in (0..n).step_by(BLOCK) {
        let t = start as f64 / sr;
        while next < stops.len() && times[next] <= t {
            match stops[next] {
                Set::Main(db) => main.params.fader_db.store(db),
                Set::Level(db) => ch.params.fader_db.store(db),
                Set::Pan(p) => ch.params.pan.store(p),
            }
            next += 1;
        }
        for (i, v) in inputs[0].iter_mut().enumerate() {
            *v = x.get(start + i).copied().unwrap_or(0.0);
        }
        let ins: Vec<*const f32> = inputs.iter().map(|v| v.as_ptr()).collect();
        let outs: Vec<*mut f32> = outputs.iter_mut().map(|v| v.as_mut_ptr()).collect();
        unsafe { engine.process(&ins, &outs, BLOCK) };
        left.extend_from_slice(&outputs[0]);
        right.extend_from_slice(&outputs[1]);
    }
    Take { name: spec.name.to_string(), channels: vec![left, right], sr }
}

/// Every take of the session.
#[allow(dead_code)] // the tool renders them one at a time
pub fn render_all() -> Vec<Take> {
    TAKES.iter().map(render_take).collect()
}
