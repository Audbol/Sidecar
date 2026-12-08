//! A PRO2's solo buses, monitor outputs, headphones, SIP and signal generator (Owner's Manual
//! pp.103-119), end to end through the engine.

use livedaw_engine::config::{ConsoleConfig, Counts};
use livedaw_engine::params::StripKind;
use livedaw_engine::ports::pro2_ports::{MASTER_OUT, MONITOR_OUT, PHONES_OUT, TALK_OUT};
use livedaw_engine::pro2::{generator, output, safe, solo_mode, solo_switch, source, talk_group, MON_A, MON_B};
use livedaw_engine::profile::Profile;
use livedaw_engine::{Engine, Strip};
use std::f32::consts::TAU;
use std::sync::atomic::Ordering::Relaxed;
use std::sync::Arc;

const BLOCK: usize = 128;
const SR: f32 = 48000.0;
const A_L: usize = MONITOR_OUT as usize;
const A_R: usize = MONITOR_OUT as usize + 1;
const B_L: usize = MONITOR_OUT as usize + 2;
const B_R: usize = MONITOR_OUT as usize + 3;
const PH_L: usize = PHONES_OUT as usize;
const TALK: usize = TALK_OUT as usize;
const ST_L: usize = MASTER_OUT as usize;
const ST_R: usize = MASTER_OUT as usize + 1;

struct Rig {
    engine: Arc<Engine>,
    inputs: Vec<Vec<f32>>,
    outputs: Vec<Vec<f32>>,
    /// Per input: the amplitude of its 1 kHz sine (0: silent).
    amps: Vec<f32>,
    t: usize,
}

impl Rig {
    /// A new PRO2 with channels 1-4 at 0 dB on the stereo master (centre), its faders at 0 dB;
    /// input n on channel n.
    fn new() -> Self {
        let engine = Arc::new(Engine::new(0));
        engine.configure(&ConsoleConfig { profile: Profile::MidasPro2, counts: Counts::PRO2 });
        let (num_ins, num_outs) = (60, 34);
        let in_map: Vec<i32> = (0..num_ins as i32).collect();
        let out_map: Vec<i32> = (0..num_outs as i32).collect();
        unsafe { engine.prepare(SR as f64, BLOCK, &in_map, &out_map) };
        engine.controls.output_protection.store(false, Relaxed);
        for kind in [StripKind::Bus, StripKind::Matrix, StripKind::Main] {
            for s in engine.strips(kind) {
                s.params.fader_db.store(0.0);
            }
        }
        let rig = Self {
            engine,
            inputs: vec![vec![0.0; BLOCK]; num_ins],
            outputs: vec![vec![0.0; BLOCK]; num_outs],
            amps: vec![0.0; num_ins],
            t: 0,
        };
        for i in 0..4 {
            rig.ch(i).params.fader_db.store(0.0);
        }
        rig
    }

    fn ch(&self, n: usize) -> Arc<Strip> {
        self.engine.strips(StripKind::Channel)[n].clone()
    }

    /// Runs `blocks` blocks; the last block's samples stay in `outputs`.
    fn run(&mut self, blocks: usize) {
        for _ in 0..blocks {
            for (buf, &a) in self.inputs.iter_mut().zip(&self.amps) {
                for (i, x) in buf.iter_mut().enumerate() {
                    *x = a * (TAU * 1000.0 * (self.t + i) as f32 / SR).sin();
                }
            }
            self.t += BLOCK;
            let ins: Vec<*const f32> = self.inputs.iter().map(|v| v.as_ptr()).collect();
            let outs: Vec<*mut f32> = self.outputs.iter_mut().map(|v| v.as_mut_ptr()).collect();
            unsafe { self.engine.process(&ins, &outs, BLOCK) };
        }
    }

    fn peak(&self, out: usize) -> f32 {
        self.outputs[out].iter().fold(0.0f32, |m, x| m.max(x.abs()))
    }

    /// Output `out` against output `of`, sample by sample: the gain between them (0 if `of` is silent).
    fn ratio(&self, out: usize, of: usize) -> f32 {
        let (a, b) = (&self.outputs[out], &self.outputs[of]);
        let i = (0..BLOCK).max_by(|&x, &y| b[x].abs().total_cmp(&b[y].abs())).unwrap();
        if b[i].abs() < 1e-6 {
            0.0
        } else {
            a[i] / b[i]
        }
    }
}

fn near(a: f32, b: f32) -> bool {
    (a - b).abs() <= 0.01 * b.abs().max(0.01)
}

#[test]
fn a_new_pro2_patches_its_monitors_headphones_and_talk_output() {
    let rig = Rig::new();
    let e = rig.engine.clone();
    let m = &e.pro2.monitor;
    let c = &rig.engine.controls;
    assert_eq!((c.monitor_output_left.load(Relaxed), c.monitor_output_right.load(Relaxed)), (MONITOR_OUT, MONITOR_OUT + 1));
    assert_eq!((c.phones.output_left.load(Relaxed), c.phones.output_right.load(Relaxed)), (MONITOR_OUT + 2, MONITOR_OUT + 3));
    assert_eq!((m.phones_out[0].load(Relaxed), m.phones_out[1].load(Relaxed)), (PHONES_OUT, PHONES_OUT + 1));
    assert_eq!(m.talk_out.load(Relaxed), TALK_OUT);
    assert_eq!(m.source[MON_A].load(Relaxed), source::ST);
    assert!(c.monitor.paths.iter().all(|p| p.delay_m.load() == 0.0), "0 ms");
    // Another console leaves them unpatched.
    let wing = Engine::new(0);
    assert_eq!(wing.controls.monitor_output_left.load(Relaxed), -1);
    assert_eq!(wing.pro2.monitor.talk_out.load(Relaxed), -1);
}

#[test]
fn the_monitors_play_the_master_until_a_solo_reaches_them() {
    let mut rig = Rig::new();
    let e = rig.engine.clone();
    let m = &e.pro2.monitor;
    rig.amps[0] = 0.25;
    rig.amps[1] = 0.5;
    rig.ch(1).main_send(0).unwrap().on.store(false, Relaxed);
    rig.run(20);
    assert!(rig.peak(ST_L) > 0.1);
    assert!(near(rig.ratio(A_L, ST_L), 1.0) && near(rig.ratio(B_R, ST_R), 1.0), "ST on both");

    // CH2 (off the master) soloed: PFL by default, on A; the master cut there, B keeps it.
    rig.ch(1).params.solo.store(true, Relaxed);
    rig.run(4);
    assert!(near(rig.peak(A_L), 0.5) && near(rig.peak(A_R), 0.5), "{}", rig.peak(A_L));
    assert!(near(rig.ratio(B_L, ST_L), 1.0), "B isn't soloing");
    assert!(e.controls.any_solo_active.load(Relaxed));

    // Its B switch: the solo goes to B; A plays the master again.
    rig.ch(1).params.monitor_bus.store(1, Relaxed);
    rig.run(4);
    assert!(near(rig.peak(B_L), 0.5) && near(rig.ratio(A_L, ST_L), 1.0));

    // Broadcast: every channel solos to B, A plays the stereo masters.
    rig.ch(1).params.monitor_bus.store(0, Relaxed);
    m.solo_mode.store(solo_mode::BROADCAST, Relaxed);
    m.source[MON_A].store(0, Relaxed);
    rig.run(4);
    assert!(near(rig.peak(B_L), 0.5) && near(rig.ratio(A_L, ST_L), 1.0), "{} {}", rig.peak(B_L), rig.ratio(A_L, ST_L));
}

#[test]
fn pfl_and_afl_take_their_own_levels() {
    let mut rig = Rig::new();
    let e = rig.engine.clone();
    let m = &e.pro2.monitor;
    rig.amps[0] = 0.25;
    let ch = rig.ch(0);
    ch.params.fader_db.store(-6.0206);
    ch.params.solo.store(true, Relaxed);
    rig.run(8);
    assert!(near(rig.peak(A_L), 0.25), "PFL: before the fader {}", rig.peak(A_L));
    m.pfl_db.store(6.0206);
    rig.run(4);
    assert!(near(rig.peak(A_L), 0.5), "the pfl level {}", rig.peak(A_L));
    // AFL: the channel's output (the master's side), at the afl level.
    m.solo[MON_A].store(0, Relaxed);
    rig.run(4);
    let afl = rig.peak(A_L);
    assert!(near(afl, rig.peak(ST_L)), "{afl} {}", rig.peak(ST_L));
    m.afl_db.store(-144.0);
    rig.run(4);
    assert!(rig.peak(A_L) < 1e-5, "afl level off");
    // In normal mode B's PFL follows A's.
    m.afl_db.store(0.0);
    m.solo[MON_B].store(solo_switch::PFL, Relaxed);
    ch.params.monitor_bus.store(1, Relaxed);
    rig.run(4);
    assert!(near(rig.peak(B_L), afl), "AFL as A's");
}

#[test]
fn an_inputs_solo_holds_off_the_outputs_and_the_vcas() {
    let mut rig = Rig::new();
    let e = rig.engine.clone();
    rig.amps[0] = 0.25;
    rig.amps[1] = 0.5;
    rig.ch(1).main_send(0).unwrap().on.store(false, Relaxed);
    let master = e.strips(StripKind::Main)[0].clone();
    master.params.solo.store(true, Relaxed);
    rig.run(8);
    assert!(near(rig.peak(A_L), 0.25), "the master's solo {}", rig.peak(A_L));
    // An input's solo holds it off; it comes back after.
    rig.ch(1).params.solo.store(true, Relaxed);
    rig.run(4);
    assert!(near(rig.peak(A_L), 0.5), "{}", rig.peak(A_L));
    rig.ch(1).params.solo.store(false, Relaxed);
    rig.run(4);
    assert!(near(rig.peak(A_L), 0.25));
    master.params.solo.store(false, Relaxed);
    // A VCA's solo (CH1 in VCA 1) gives way to an input's own.
    rig.ch(0).params.dca_mask.set(0, true);
    e.controls.dcas[0].solo.store(true, Relaxed);
    rig.run(4);
    assert!(near(rig.peak(A_L), 0.25));
    rig.ch(1).params.solo.store(true, Relaxed);
    rig.run(4);
    assert!(near(rig.peak(A_L), 0.5), "CH1's solo from its VCA is held off: {}", rig.peak(A_L));
}

#[test]
fn a_direct_outputs_solo_is_an_inputs_and_one_source_a_channel() {
    use livedaw_engine::pro2::direct_solo;
    let mut rig = Rig::new();
    let e = rig.engine.clone();
    let m = &e.pro2.monitor;
    rig.amps[0] = 0.25;
    rig.amps[1] = 0.5;
    let ch = rig.ch(0);
    ch.main_send(0).unwrap().on.store(false, Relaxed);
    ch.pro2.direct_db.store(-6.0206);
    let master = e.strips(StripKind::Main)[0].clone();
    master.params.solo.store(true, Relaxed);
    rig.run(8);
    assert!(near(rig.peak(A_L), 0.5), "the master's solo {}", rig.peak(A_L));
    // The direct output's solo holds the master's off. PFL: its tap before its level.
    ch.pro2.direct_solo.store(direct_solo::ON, Relaxed);
    rig.run(4);
    assert!(near(rig.peak(A_L), 0.25), "PFL {}", rig.peak(A_L));
    assert!(e.pro2_bus_soloed(MON_A));
    // AFL: what the direct output sends, after its level and MUTE.
    m.solo[MON_A].store(0, Relaxed);
    rig.run(4);
    assert!(near(rig.peak(A_L), 0.125), "AFL {}", rig.peak(A_L));
    ch.pro2.direct_mute.store(true, Relaxed);
    rig.run(4);
    assert!(rig.peak(A_L) < 1e-5, "muted {}", rig.peak(A_L));
    ch.pro2.direct_mute.store(false, Relaxed);
    // B sends it to solo bus B.
    ch.pro2.direct_solo.store(direct_solo::ON | direct_solo::B, Relaxed);
    rig.run(4);
    assert!(near(rig.peak(B_L), 0.125), "B {}", rig.peak(B_L));
    ch.pro2.direct_solo.store(0, Relaxed);
    rig.run(4);
    assert!(near(rig.peak(A_L), rig.peak(ST_L)), "the master's again {}", rig.peak(A_L));

    // Pressed with ADD off, it cancels the others; the channel's own solo and it take turns.
    e.pro2_press_direct_solo(&ch);
    assert!(!master.params.solo.load(Relaxed), "self-cancelling");
    ch.params.solo.store(true, Relaxed);
    assert!(e.pro2_solo_added(Some(&*ch), usize::MAX));
    assert_eq!(ch.pro2.direct_solo.load(Relaxed) & direct_solo::ON, 0, "one source a channel");
    e.pro2_press_direct_solo(&ch);
    assert!(!ch.params.solo.load(Relaxed));
    // An output can't solo while it is on; CLEAR ends it.
    master.params.solo.store(true, Relaxed);
    assert!(!e.pro2_solo_added(Some(&*master), usize::MAX));
    e.pro2_clear_solos(MON_A);
    assert_eq!(ch.pro2.direct_solo.load(Relaxed), 0);
    e.pro2_press_direct_solo(&ch);
    e.pro2_press_direct_solo(&ch);
    assert_eq!(ch.pro2.direct_solo.load(Relaxed), 0, "a second press");
}

#[test]
fn the_output_switches_route_mute_dim_and_sum() {
    let mut rig = Rig::new();
    let e = rig.engine.clone();
    let m = &e.pro2.monitor;
    rig.amps[0] = 0.25;
    rig.amps[1] = 0.5;
    rig.ch(0).params.pan.store(-100.0);
    rig.ch(1).params.pan.store(100.0);
    rig.run(20);
    let (l, r) = (rig.peak(ST_L), rig.peak(ST_R));
    assert!(l > 0.1 && r > l * 1.5, "{l} {r}");
    let o = &m.output[MON_A];
    let check = |rig: &mut Rig, bits: i32, al: f32, ar: f32| {
        m.output[MON_A].store(bits, Relaxed);
        rig.run(3);
        assert!(
            near(rig.peak(A_L), al) && near(rig.peak(A_R), ar),
            "{bits:#x}: {} {} (want {al} {ar})",
            rig.peak(A_L),
            rig.peak(A_R)
        );
    };
    check(&mut rig, output::LFT, l, l);
    check(&mut rig, output::RGT, r, r);
    check(&mut rig, output::LFT | output::RGT, r, l);
    check(&mut rig, output::MUTE_L, 0.0, r);
    check(&mut rig, output::MUTE_R | output::RGT, r, 0.0);
    check(&mut rig, output::DIM, l * 0.1, r * 0.1);
    // MON: the sum 3 dB down (the two are in phase).
    check(&mut rig, output::MON, (l + r) * std::f32::consts::FRAC_1_SQRT_2, (l + r) * std::f32::consts::FRAC_1_SQRT_2);
    // PHS: the right reversed.
    m.output[MON_A].store(output::PHS, Relaxed);
    rig.run(3);
    assert!(near(rig.ratio(A_R, ST_R), -1.0) && near(rig.ratio(A_L, ST_L), 1.0));
    o.store(0, Relaxed);
    // The fader is the path's level, B's the second's.
    e.controls.phones.level_db.store(-6.0206);
    rig.run(3);
    assert!(near(rig.ratio(B_L, ST_L), 0.5));
    // The Universal Mixer's monitor keys act on the selected path (here the second, B) too.
    e.controls.solo_bus.store(0, Relaxed);
    e.controls.monitor_mute.store(true, Relaxed);
    rig.run(3);
    assert!(rig.peak(B_L) < 1e-6 && near(rig.ratio(A_L, ST_L), 1.0));
    e.controls.monitor_mute.store(false, Relaxed);
    e.controls.monitor_swap.store(true, Relaxed);
    rig.run(3);
    assert!(near(rig.ratio(B_L, ST_R), 0.5), "swapped");
}

#[test]
fn ext_talkback_and_the_direct_inputs_reach_their_monitors() {
    let mut rig = Rig::new();
    let e = rig.engine.clone();
    let m = &e.pro2.monitor;
    for (i, a) in [(50, 0.1), (51, 0.2), (52, 0.3), (53, 0.4), (54, 0.05), (55, 0.15)] {
        rig.amps[i] = a;
    }
    m.ext_in[0].store(50, Relaxed);
    m.ext_in[1].store(51, Relaxed);
    m.talkback_in.store(52, Relaxed);
    m.pfl_in.store(53, Relaxed);
    m.afl_in[0].store(54, Relaxed);
    m.afl_in[1].store(55, Relaxed);
    // B on EXT: the external input's two patches.
    m.press_source(MON_B, source::EXT);
    rig.run(8);
    assert!(near(rig.peak(B_L), 0.1) && near(rig.peak(B_R), 0.2));
    // TALK adds the talkback input on both sides, at the talk back level.
    m.press_source(MON_B, source::TALK);
    m.talkback_db.store(-6.0206);
    rig.run(4);
    assert!(near(rig.peak(B_L), 0.1 + 0.15) && near(rig.peak(B_R), 0.2 + 0.15), "{} {}", rig.peak(B_L), rig.peak(B_R));
    // Solo A's PFL direct input, while A is PFL: on both sides; it doesn't cut the source.
    assert!(near(rig.peak(A_L), 0.4) && near(rig.peak(A_R), 0.4), "{}", rig.peak(A_L));
    // AFL: the AFL direct input's two sides.
    m.solo[MON_A].store(0, Relaxed);
    rig.run(4);
    assert!(near(rig.peak(A_L), 0.05) && near(rig.peak(A_R), 0.15));
    // A solo on B cuts EXT but not TALK.
    rig.amps[3] = 0.2;
    rig.ch(3).params.monitor_bus.store(1, Relaxed);
    rig.ch(3).params.solo.store(true, Relaxed);
    rig.ch(3).main_send(0).unwrap().on.store(false, Relaxed);
    rig.ch(3).params.fader_db.store(-144.0);
    m.solo[MON_A].store(solo_switch::PFL, Relaxed);
    rig.run(4);
    assert!(near(rig.peak(B_L), 0.2 + 0.15), "{}", rig.peak(B_L));
}

#[test]
fn the_headphones_are_monitor_a_before_its_fader() {
    let mut rig = Rig::new();
    let e = rig.engine.clone();
    let m = &e.pro2.monitor;
    rig.amps[0] = 0.25;
    e.controls.monitor_level_db.store(-20.0);
    m.output[MON_A].store(output::DIM | output::MUTE_L, Relaxed);
    rig.run(20);
    assert!(near(rig.ratio(PH_L, ST_L), 1.0) && near(rig.ratio(PH_L + 1, ST_R), 1.0), "{}", rig.ratio(PH_L, ST_L));
    assert_eq!(rig.peak(A_L), 0.0);
    m.phones_db.store(-6.0206);
    rig.run(4);
    assert!(near(rig.ratio(PH_L, ST_L), 0.5));
    assert!(m.phones_peak[0].load() > 0.0);
}

#[test]
fn a_monitor_delays_by_up_to_500_ms() {
    let mut rig = Rig::new();
    let e = rig.engine.clone();
    rig.amps[0] = 0.25;
    let p = &e.controls.monitor.paths[MON_B];
    p.delay_on.store(true, Relaxed);
    p.delay_m.store(livedaw_dsp::delay::SPEED_OF_SOUND * 0.5); // 500 ms
    rig.run(4);
    assert!(rig.peak(ST_L) > 0.1 && rig.peak(B_L) < 1e-5, "nothing yet");
    rig.run((0.52 * SR) as usize / BLOCK);
    assert!(near(rig.peak(B_L), rig.peak(ST_L)), "half a second later");
    // 0 ms with ON: as it is.
    p.delay_m.store(0.0);
    rig.run(4);
    assert!(near(rig.ratio(B_L, ST_L), 1.0));
}

#[test]
fn sip_mutes_the_input_channels_not_soloed_to_a() {
    let mut rig = Rig::new();
    let e = rig.engine.clone();
    let m = &e.pro2.monitor;
    rig.amps[..4].fill(0.1);
    rig.run(10);
    let all = rig.peak(ST_L);
    let one = all / 4.0;
    assert!(all > 0.1);
    m.sip.store(true, Relaxed);
    rig.run(4);
    assert!(near(rig.peak(ST_L), all), "SIP alone mutes nothing");
    // CH1 soloed: CH2 muted; CH3's MUTE safe and CH4's B switch keep them.
    rig.ch(0).params.solo.store(true, Relaxed);
    rig.ch(2).pro2.safes.store(safe::MUTE, Relaxed);
    rig.ch(3).params.monitor_bus.store(1, Relaxed);
    rig.run(4);
    assert!(near(rig.peak(ST_L), 3.0 * one), "{} {}", rig.peak(ST_L), one);
    assert!(e.controls.sip_active.load(Relaxed));
    // A channel's own mute stays and comes back to SIP's.
    rig.ch(1).params.mute.store(true, Relaxed);
    rig.run(2);
    rig.ch(1).params.mute.store(false, Relaxed);
    rig.run(4);
    assert!(near(rig.peak(ST_L), 3.0 * one));
    // A solo only on B mutes nothing; nor does broadcast (every channel on B).
    rig.ch(0).params.monitor_bus.store(1, Relaxed);
    rig.run(4);
    assert!(near(rig.peak(ST_L), all) && !e.controls.sip_active.load(Relaxed));
    rig.ch(0).params.monitor_bus.store(0, Relaxed);
    m.solo_mode.store(solo_mode::BROADCAST, Relaxed);
    rig.run(4);
    assert!(near(rig.peak(ST_L), all));
    // SIP off: the mutes go, the solo stays.
    m.solo_mode.store(solo_mode::NORMAL, Relaxed);
    rig.run(4);
    assert!(near(rig.peak(ST_L), 3.0 * one));
    m.sip.store(false, Relaxed);
    rig.run(4);
    assert!(near(rig.peak(ST_L), all) && rig.ch(0).params.solo.load(Relaxed));
}

#[test]
fn the_generator_plays_where_talk_is_on_and_on_the_talk_output() {
    let mut rig = Rig::new();
    let e = rig.engine.clone();
    let m = &e.pro2.monitor;
    let aux1_out = livedaw_engine::ports::pro2_ports::DL251_OUT as usize;
    let tone = 10f32.powf(-21.0 / 20.0); // 0 dB: 0 dBu, 21 dB under full scale
    e.controls.talk.paths[0].buses.set(0, true); // Aux Send 1's TALK
    rig.run(4);
    assert!(rig.peak(aux1_out) < 1e-6 && rig.peak(TALK) < 1e-6, "both OSC off");
    e.pro2_set_internal(true, true);
    rig.run(4);
    assert!(near(rig.peak(aux1_out), tone), "{}", rig.peak(aux1_out));
    assert!(rig.peak(aux1_out + 1) < 1e-6 && rig.peak(TALK) < 1e-6, "only where TALK is on");
    // OSC (external): on the talk output too; the level, the 1K and PNK switches.
    m.generator.fetch_or(generator::OSC_EXT, Relaxed);
    m.gen_level_db.store(10.0);
    rig.run(4);
    assert!(near(rig.peak(TALK), tone * 10f32.powf(0.5)), "{}", rig.peak(TALK));
    m.gen_freq_hz.store(100.0);
    rig.run(2);
    let zero_crossings = |x: &[f32]| x.windows(2).filter(|w| w[0] <= 0.0 && w[1] > 0.0).count();
    rig.run(1);
    assert!(zero_crossings(&rig.outputs[TALK]) <= 1, "100 Hz: about a cycle in a block");
    m.generator.fetch_or(generator::K1, Relaxed);
    rig.run(2);
    assert!(zero_crossings(&rig.outputs[TALK]) >= 2, "1 kHz: 2.7 cycles in a block");
    m.generator.fetch_or(generator::PINK, Relaxed);
    rig.run(2);
    assert!(rig.peak(TALK) > 0.0);
    // Both internal switches off: the internal routing is cancelled (p.117).
    e.pro2_set_internal(true, false);
    assert!(!e.controls.talk.paths[0].buses.contains(0));
    rig.run(4);
    assert!(rig.peak(aux1_out) < 1e-6 && rig.peak(TALK) > 0.0);
}

#[test]
fn a_new_solo_cancels_the_ones_before_it_unless_add_is_on() {
    let rig = Rig::new();
    let e = rig.engine.clone();
    let (c1, c2, c3) = (rig.ch(0), rig.ch(1), rig.ch(2));
    let master = e.strips(StripKind::Main)[0].clone();
    c1.params.solo.store(true, Relaxed);
    assert!(e.pro2_solo_added(Some(&c1), 0));
    c2.params.solo.store(true, Relaxed);
    assert!(e.pro2_solo_added(Some(&c2), 0));
    assert!(!c1.params.solo.load(Relaxed) && c2.params.solo.load(Relaxed), "self-cancelling");
    // Normal: A and B are one bus, so CH3 on B cancels CH2 on A too.
    c3.params.monitor_bus.store(1, Relaxed);
    c3.params.solo.store(true, Relaxed);
    e.pro2_solo_added(Some(&c3), 0);
    assert!(!c2.params.solo.load(Relaxed));
    // ADD: they add up.
    e.pro2.monitor.solo[MON_A].store(solo_switch::ADD, Relaxed);
    c1.params.solo.store(true, Relaxed);
    e.pro2_solo_added(Some(&c1), 0);
    assert!(c1.params.solo.load(Relaxed) && c3.params.solo.load(Relaxed));
    assert!(e.pro2_bus_soloed(MON_A) && e.pro2_bus_soloed(MON_B));
    // An output can't solo while an input does.
    master.params.solo.store(true, Relaxed);
    assert!(!e.pro2_solo_added(Some(&master), 0) && !master.params.solo.load(Relaxed));
    // Broadcast: the buses apart, their own ADD and CLEAR.
    e.pro2.monitor.solo_mode.store(solo_mode::BROADCAST, Relaxed);
    e.pro2_clear_solos(MON_B);
    assert!(!c1.params.solo.load(Relaxed) && !c3.params.solo.load(Relaxed), "every channel is on B");
    assert!(!e.pro2_bus_soloed(MON_B));
    master.params.solo.store(true, Relaxed);
    assert!(e.pro2_solo_added(Some(&master), 0));
    e.controls.dcas[0].solo.store(true, Relaxed);
    assert!(e.pro2_solo_added(None, 0));
    assert!(!master.params.solo.load(Relaxed), "B's ADD is off: the VCA's solo cancels the master's");
    // Normal again: CLEAR clears them all.
    e.pro2.monitor.solo_mode.store(solo_mode::NORMAL, Relaxed);
    c2.params.solo.store(true, Relaxed);
    e.pro2_clear_solos(MON_A);
    assert!(!c2.params.solo.load(Relaxed) && !e.controls.dcas[0].solo.load(Relaxed));
}

#[test]
fn a_talk_group_switches_its_outputs_talk_while_an_internal_switch_is_on() {
    let rig = Rig::new();
    let e = rig.engine.clone();
    let p = &e.controls.talk.paths[0];
    assert!(!e.pro2_talk_group(talk_group::AUX), "TALK and OSC (internal) off");
    e.pro2_set_internal(false, true);
    assert!(e.pro2_talk_group(talk_group::AUX) && e.pro2_talk_group_on(talk_group::AUX));
    assert!((0..16).all(|i| p.buses.contains(i)) && p.matrices.is_empty());
    assert!(!e.pro2_talk_group_on(talk_group::ALL));
    assert!(e.pro2_talk_group(talk_group::ALL) && p.mains.contains(1) && p.matrices.contains(7));
    assert!(e.pro2_talk_group(talk_group::MTX) && p.matrices.is_empty() && p.buses.contains(3), "lit: off");
    assert!(!e.pro2_talk_group(talk_group::INP), "not Sidecar's");
    e.pro2_set_internal(true, true);
    e.pro2_set_internal(false, false);
    assert!(p.buses.contains(3), "OSC (internal) still on");
    e.pro2_set_internal(true, false);
    assert!(p.buses.is_empty() && p.mains.is_empty());
}
