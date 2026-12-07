//! A console's own I/O (`console_io`), as a 01V uses it (Owner's Manual pp.78,
//! 117, 213): an OMNI OUT's delay after its selection, the coaxial input onto
//! the stereo bus (STEREO CASCADE), several monitor sources at once.

use livedaw_engine::config::ConsoleConfig;
use livedaw_engine::params::{monitor_source_index, StripKind, PORT_SOURCE_BASE};
use livedaw_engine::profile::{y01v, Profile};
use livedaw_engine::{Counts, Engine};
use std::sync::atomic::Ordering::Relaxed;
use std::sync::Arc;

const BLOCK: usize = 128;
const OMNI1: usize = 2;
const DIGITAL_IN: usize = 26;
const MONITOR: [usize; 2] = [10, 11];

struct Rig {
    engine: Arc<Engine>,
    inputs: Vec<Vec<f32>>,
    outputs: Vec<Vec<f32>>,
}

impl Rig {
    fn new() -> Self {
        let engine = Arc::new(Engine::new(0));
        engine.configure(&ConsoleConfig { profile: Profile::Yamaha01V, counts: Counts::Y01V });
        let (num_ins, num_outs) = (28, 24);
        let in_map: Vec<i32> = (0..num_ins as i32).collect();
        let out_map: Vec<i32> = (0..num_outs as i32).collect();
        unsafe { engine.prepare(48000.0, BLOCK, &in_map, &out_map) };
        // CH 1 to AUX 1 (on OMNI OUT 1 as a new 01V has it), at unity.
        let ch = engine.strips(StripKind::Channel)[0].clone();
        ch.params.mute.store(false, Relaxed);
        ch.params.fader_db.store(0.0);
        let send = ch.sends.get_or_create(y01v::AUX).unwrap();
        send.enabled.store(true, Relaxed);
        send.level_db.store(0.0);
        let aux = engine.strips(StripKind::Bus)[y01v::AUX].clone();
        aux.params.mute.store(false, Relaxed);
        aux.params.fader_db.store(0.0);
        let main = engine.strips(StripKind::Main)[0].clone();
        main.params.mute.store(false, Relaxed);
        main.params.fader_db.store(0.0);
        engine.controls.monitor_output_left.store(MONITOR[0] as i32, Relaxed);
        engine.controls.monitor_output_right.store(MONITOR[1] as i32, Relaxed);
        engine.controls.monitor_level_db.store(0.0);
        Self { engine, inputs: vec![vec![0.0; BLOCK]; num_ins], outputs: vec![vec![0.0; BLOCK]; num_outs] }
    }

    /// Runs `blocks` blocks with `input` held at `level` (0 elsewhere); each output's
    /// samples, all blocks end to end.
    fn run(&mut self, blocks: usize, input: usize, level: f32) -> Vec<Vec<f32>> {
        for (i, v) in self.inputs.iter_mut().enumerate() {
            v.fill(if i == input || (input == DIGITAL_IN && i == DIGITAL_IN + 1) { level } else { 0.0 });
        }
        let ins: Vec<*const f32> = self.inputs.iter().map(|v| v.as_ptr()).collect();
        let mut out = vec![Vec::new(); self.outputs.len()];
        for _ in 0..blocks {
            let outs: Vec<*mut f32> = self.outputs.iter_mut().map(|v| v.as_mut_ptr()).collect();
            unsafe { self.engine.process(&ins, &outs, BLOCK) };
            for (o, v) in out.iter_mut().zip(&self.outputs) {
                o.extend_from_slice(v);
            }
        }
        out
    }
}

fn first_over(v: &[f32], x: f32) -> Option<usize> {
    v.iter().position(|s| s.abs() > x)
}

#[test]
fn an_omni_out_is_delayed_after_its_selection() {
    let mut rig = Rig::new();
    rig.run(8, 0, 0.0);
    let plain = rig.run(20, 0, 0.5);
    let at = first_over(&plain[OMNI1], 0.1).expect("AUX 1 on OMNI OUT 1");
    rig.run(20, 0, 0.0);
    assert!(rig.engine.console_io.set_output_delay(OMNI1 as i32, 10.0));
    rig.run(20, 0, 0.0);
    let delayed = rig.run(20, 0, 0.5);
    assert_eq!(first_over(&delayed[OMNI1], 0.1), Some(at + 480), "10 ms at 48 kHz");
    assert_eq!(first_over(&delayed[OMNI1 + 1], 0.1), first_over(&plain[OMNI1 + 1], 0.1), "OMNI OUT 2 isn't");
}

#[test]
fn the_cascade_feeds_the_stereo_bus() {
    let mut rig = Rig::new();
    rig.run(8, DIGITAL_IN, 0.0);
    let off = rig.run(20, DIGITAL_IN, 0.3);
    assert!(off[0].iter().all(|x| x.abs() < 1e-6), "nothing on STEREO OUT while it's off");
    rig.engine.console_io.set_cascade(DIGITAL_IN as i32, 0, true);
    let on = rig.run(20, DIGITAL_IN, 0.3);
    let level = on[0][on[0].len() - 1];
    assert!((level - 0.3).abs() < 0.01, "at unity on STEREO OUT L: {level}");
    assert!((on[1][on[1].len() - 1] - 0.3).abs() < 0.01, "and R");
    rig.engine.console_io.set_cascade(DIGITAL_IN as i32, 0, false);
    rig.run(4, DIGITAL_IN, 0.3);
    let gone = rig.run(4, DIGITAL_IN, 0.3);
    assert!(gone[0].iter().all(|x| x.abs() < 1e-6), "off again");
}

#[test]
fn the_monitor_takes_several_sources() {
    let mut rig = Rig::new();
    let c = &rig.engine.controls;
    c.speakers.source.store(monitor_source_index(StripKind::Main, 0), Relaxed);
    rig.run(8, 0, 0.0);
    let main_alone = rig.run(20, 0, 0.5);
    let base = main_alone[MONITOR[0]][main_alone[MONITOR[0]].len() - 1].abs();
    // AUX 1 besides STEREO OUT: the monitor plays both.
    rig.engine.console_io.set_monitor_sources(&[monitor_source_index(StripKind::Bus, y01v::AUX)]);
    let both = rig.run(20, 0, 0.5);
    let sum = both[MONITOR[0]][both[MONITOR[0]].len() - 1].abs();
    assert!(sum > base + 0.2, "STEREO OUT and AUX 1: {base} then {sum}");
    // A port pair (the cascade's input) as a source.
    rig.engine.console_io.set_monitor_sources(&[PORT_SOURCE_BASE + DIGITAL_IN as i32]);
    rig.run(4, DIGITAL_IN, 0.25);
    let port = rig.run(4, DIGITAL_IN, 0.25);
    assert!((port[MONITOR[0]][port[MONITOR[0]].len() - 1] - 0.25).abs() < 0.01);
    rig.engine.reset();
    assert_eq!(rig.engine.console_io.monitor_sources[0].load(Relaxed), -1, "a reset clears them");
}

#[test]
fn the_stereo_outs_sides_delay_apart() {
    let mut rig = Rig::new();
    rig.run(8, 0, 0.0);
    let plain = rig.run(20, 0, 0.5);
    let at = [0, 1].map(|side| first_over(&plain[side], 0.1).expect("CH 1 on STEREO OUT"));
    let main = rig.engine.strips(StripKind::Main)[0].clone();
    let input = &main.params.input;
    input.delay_mode.store(2, Relaxed); // ms
    input.delay.store(10.0);
    main.delay_right.store(25.0);
    input.delay_on.store(true, Relaxed);
    rig.run(40, 0, 0.0);
    let apart = rig.run(20, 0, 0.5);
    assert_eq!(first_over(&apart[0], 0.1), Some(at[0] + 480), "L: 10 ms at 48 kHz");
    assert_eq!(first_over(&apart[1], 0.1), Some(at[1] + 1200), "R: 25 ms");
    // A side at 0 is undelayed; back to one delay, both sides by the left's.
    input.delay.store(0.0);
    rig.run(40, 0, 0.0);
    let left_none = rig.run(20, 0, 0.5);
    assert_eq!(first_over(&left_none[0], 0.1), Some(at[0]));
    main.delay_right.store(-1.0);
    input.delay.store(10.0);
    rig.run(40, 0, 0.0);
    let one = rig.run(20, 0, 0.5);
    assert_eq!((first_over(&one[0], 0.1), first_over(&one[1], 0.1)), (Some(at[0] + 480), Some(at[1] + 480)));
}

#[test]
fn the_monitors_listen_takes_its_sources_before_their_faders() {
    let mut rig = Rig::new();
    let c = &rig.engine.controls;
    c.speakers.source.store(monitor_source_index(StripKind::Main, 0), Relaxed);
    let main = rig.engine.strips(StripKind::Main)[0].clone();
    main.params.fader_db.store(-90.0);
    rig.run(8, 0, 0.0);
    let afl = rig.run(20, 0, 0.5);
    let tail = |v: &Vec<Vec<f32>>| v[MONITOR[0]][v[MONITOR[0]].len() - 1].abs();
    assert!(tail(&afl) < 1e-3, "AFL: the STEREO fader down, nothing: {}", tail(&afl));
    rig.engine.console_io.monitor_pfl.store(true, Relaxed);
    let switching = rig.run(1, 0, 0.5);
    let steps = switching[MONITOR[0]].windows(2).map(|w| (w[1] - w[0]).abs()).fold(0.0f32, f32::max);
    assert!(steps < 0.05, "it crossfades: {steps}");
    let pfl = rig.run(20, 0, 0.5);
    assert!(tail(&pfl) > 0.2, "PFL: the STEREO before its fader: {}", tail(&pfl));
    // Its extras too: AUX 1, its master down.
    let aux = rig.engine.strips(StripKind::Bus)[y01v::AUX].clone();
    aux.params.fader_db.store(-90.0);
    rig.engine.console_io.set_monitor_sources(&[monitor_source_index(StripKind::Bus, y01v::AUX)]);
    let both = rig.run(20, 0, 0.5);
    assert!(tail(&both) > tail(&pfl) + 0.2, "and AUX 1's before its master: {} then {}", tail(&pfl), tail(&both));
    rig.engine.reset();
    assert!(!rig.engine.console_io.monitor_pfl.load(Relaxed), "a reset takes it back to AFL");
}
