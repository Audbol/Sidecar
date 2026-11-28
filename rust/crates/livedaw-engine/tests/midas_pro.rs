//! A PRO2 console, end to end: its counts, patches and routing, and audio through
//! its order of processing.

use livedaw_engine::chain::Node;
use livedaw_engine::config::{ConsoleConfig, Counts};
use livedaw_engine::params::StripKind;
use livedaw_engine::profile::{DynSlot, Profile};
use livedaw_engine::routing::strip_source_input;
use livedaw_engine::sources::FX_RETURN_SOURCE_BASE;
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
        engine.configure(&ConsoleConfig { profile: Profile::MidasPro2, counts: Counts::PRO2 });
        let (num_ins, num_outs) = (60, 32);
        let in_map: Vec<i32> = (0..num_ins as i32).collect();
        let out_map: Vec<i32> = (0..num_outs as i32).collect();
        unsafe { engine.prepare(48000.0, BLOCK, &in_map, &out_map) };
        Self { engine, inputs: vec![vec![0.0; BLOCK]; num_ins], outputs: vec![vec![0.0; BLOCK]; num_outs], t: 0 }
    }

    /// `blocks` blocks of 1 kHz at -12 dBFS on input 1; each output's peak over the last.
    fn run(&mut self, blocks: usize) -> Vec<f32> {
        let ins: Vec<*const f32> = self.inputs.iter().map(|v| v.as_ptr()).collect();
        let outs: Vec<*mut f32> = self.outputs.iter_mut().map(|v| v.as_mut_ptr()).collect();
        self.engine.collect(); // as the app's timer does: the taps a direct output reads
        for _ in 0..blocks {
            for (i, x) in self.inputs[0].iter_mut().enumerate() {
                *x = 0.25 * (TAU * 1000.0 * (self.t + i) as f32 / 48000.0).sin();
            }
            self.t += BLOCK;
            unsafe { self.engine.process(&ins, &outs, BLOCK) };
        }
        self.outputs.iter().map(|o| o.iter().fold(0.0f32, |m, x| m.max(x.abs()))).collect()
    }

    fn channel(&self, n: usize) -> Arc<Strip> {
        self.engine.strips(StripKind::Channel)[n].clone()
    }
}

#[test]
fn a_new_console_has_the_manuals_counts_and_chains() {
    let spec = Profile::MidasPro2.spec();
    assert_eq!(spec.name, "PRO2");
    assert_eq!(spec.counts, Counts { channels: 56, aux: 8, buses: 16, mains: 2, matrices: 8, dcas: 8, mute_groups: 6, fx: 6 });
    assert_eq!(Profile::from_id("pro2"), Some(Profile::MidasPro2));
    assert_eq!(spec.label_at(StripKind::Bus, 0), ("AUX", 1));
    assert_eq!(spec.label_at(StripKind::Aux, 7), ("AR", 8));
    assert_eq!(spec.label_at(StripKind::Main, 1), ("MST", 2));

    let ch = spec.template_at(StripKind::Channel, 0);
    let at = |n: Node| ch.iter().position(|&x| x == n).unwrap_or_else(|| panic!("no {n:?}"));
    // The Mono input channel signal flow, p.296.
    assert!(at(Node::Input) < at(Node::Filter));
    assert!(at(Node::Filter) < at(Node::Slot(0)));
    assert!(at(Node::Slot(3)) < at(Node::Pfl));
    assert!(at(Node::Pfl) < at(Node::Fader));
    assert_eq!(ch.iter().filter(|n| matches!(n, Node::Slot(_))).count(), 4, "gate, compressor, insert, EQ");
    assert_eq!(spec.process_orders, ["EIGD", "GDIE"], "default EQ/INS/DYN, gate before compressor");
    assert_eq!(spec.pre_fader_order(StripKind::Bus, 0), b"EID");
    assert_eq!(spec.pre_fader_order(StripKind::Main, 1), b"DIE");

    let aux = spec.template_at(StripKind::Aux, 0);
    assert!(aux.contains(&Node::Eq) && aux.contains(&Node::PreInsert), "p.264: an EQ and insert");
    assert!(!aux.contains(&Node::Gate) && !aux.contains(&Node::Dynamics), "no dynamics, p.11");
    assert!(!aux.contains(&Node::Filter));

    let out = spec.template_at(StripKind::Main, 0);
    let out_at = |n: Node| out.iter().position(|&x| x == n).unwrap();
    assert!(out_at(Node::Slot(2)) < out_at(Node::Fader) && out_at(Node::Fader) < out_at(Node::Delay));
    assert!(!out.contains(&Node::Gate));
    assert_eq!(out.iter().filter(|n| matches!(n, Node::Slot(_))).count(), 3);
}

#[test]
fn the_normal_foh_state_is_the_manuals() {
    let rig = Rig::new();
    let e = &rig.engine;
    let ch = e.strips(StripKind::Channel);
    let source = |n: usize| ch[n].params.input_left.load(Relaxed);
    assert_eq!(source(0), 0, "DL251 input 1");
    assert_eq!(source(47), 47, "DL251 input 48");
    assert_eq!(source(48), 48, "49-56 on the surface inputs");
    assert_eq!(source(55), 55);
    assert!(ch.iter().all(|c| !c.params.stereo.load(Relaxed)), "mono by default");
    assert!(ch[0].params.fader_db.load() <= -130.0);
    assert_eq!(ch[0].params.process_order.load(Relaxed), 0, "EQ/INS/DYN");
    let aux = e.strips(StripKind::Aux);
    assert_eq!(aux[0].params.input_left.load(Relaxed), FX_RETURN_SOURCE_BASE, "FX 1 L on Aux Return 1");
    assert_eq!(aux[7].params.input_left.load(Relaxed), FX_RETURN_SOURCE_BASE + 7, "FX 4 R on Aux Return 8");
    assert_eq!((aux[0].params.pan.load(), aux[1].params.pan.load()), (-100.0, 100.0));
    assert_eq!(ch[0].name(), "Input 1");
    assert_eq!(aux[3].name(), "Aux Ret 4");
    assert_eq!(e.strips(StripKind::Bus)[15].name(), "Aux Send 16");
    assert_eq!(e.strips(StripKind::Matrix)[7].name(), "Matrix 8");
    assert_eq!(e.strips(StripKind::Main)[0].name(), "Master");
    assert_eq!(e.strips(StripKind::Main)[1].name(), "Mono");
    // Aux 9-16 are groups, routed to the stereo masters; 1-8 not.
    let bus = e.strips(StripKind::Bus);
    assert!(bus[8].main_send(0).unwrap().on.load(Relaxed));
    assert!(!bus[7].main_send(0).unwrap().on.load(Relaxed));
    assert_eq!(bus[8].params.fader_db.load(), 0.0);
    // ... as stereo groups: linked pairs, the odd left and the even right (p.211).
    assert!(bus[8].pro2.linked.load(Relaxed) && bus[9].pro2.linked.load(Relaxed) && !bus[7].pro2.linked.load(Relaxed));
    assert_eq!(bus[8].pro2.mix_mode.load(Relaxed), livedaw_engine::pro2::mix_mode::GROUP);
    // The rack and what feeds it (matrices 1-4).
    let fx = &e.controls.fx;
    let models = e.fx_models();
    let token = |i: usize| models[fx[i].model.load(Relaxed) as usize].token;
    assert_eq!([token(0), token(1), token(2), token(3)], ["MPDN780", "MPDN780", "MPDN780", "MPPIT"]);
    assert_eq!(fx[0].source_left.load(Relaxed), strip_source_input(StripKind::Matrix, 0, 0));
    assert_eq!(fx[3].source_right.load(Relaxed), strip_source_input(StripKind::Matrix, 3, 0));
}

#[test]
fn the_normal_foh_patch_reaches_dl251_and_the_master_outs() {
    use livedaw_engine::ports::pro2_ports::{DL251_OUT, MASTER_OUT};
    let mut rig = Rig::new();
    let ch = rig.channel(0);
    ch.params.fader_db.store(0.0);
    // CH1 to Aux Send 2.
    let s = ch.sends.get_or_create(1).unwrap();
    s.enabled.store(true, Relaxed);
    s.level_db.store(0.0);
    rig.engine.strips(StripKind::Bus)[1].params.fader_db.store(0.0);
    for m in rig.engine.strips(StripKind::Main).iter() {
        m.params.fader_db.store(0.0);
    }
    let peaks = rig.run(80);
    assert!(peaks[DL251_OUT as usize + 1] > 0.1, "Aux Send 2 on DL251 output 2: {:?}", &peaks[..18]);
    assert!(peaks[MASTER_OUT as usize] > 0.1, "the masters on their XLRs");
    assert!(peaks[DL251_OUT as usize + 13] > 0.1 && peaks[DL251_OUT as usize + 14] > 0.1, "L and R on 14-15");
    // Output 16 is the mono master, off until a channel is sent to it.
    assert!(peaks[DL251_OUT as usize + 15] < 1e-5);
    ch.main_send(1).unwrap().on.store(true, Relaxed);
    ch.main_send(1).unwrap().level_db.store(0.0);
    let peaks = rig.run(80);
    assert!(peaks[DL251_OUT as usize + 15] > 0.1, "mono master on 16");
}

#[test]
fn the_processing_order_swaps_eq_and_dynamics() {
    let spec = Profile::MidasPro2.spec();
    let rig = Rig::new();
    let ch = rig.channel(0);
    let place = |ch: &Strip, o: i32, node: Node| {
        ch.params.process_order.store(o, Relaxed);
        (0..4).find(|&k| ch.slot_block(k) == Some(node)).unwrap()
    };
    assert_eq!(spec.process_orders.len(), 2);
    assert_eq!(place(&ch, 0, Node::Eq), 0, "EQ first by default");
    assert_eq!(place(&ch, 0, Node::PreInsert), 1);
    assert_eq!(place(&ch, 0, Node::Gate), 2);
    assert_eq!(place(&ch, 0, Node::Dynamics), 3);
    assert_eq!(place(&ch, 1, Node::Gate), 0, "C/O: gate first");
    assert_eq!(place(&ch, 1, Node::Dynamics), 1);
    assert_eq!(place(&ch, 1, Node::PreInsert), 2);
    assert_eq!(place(&ch, 1, Node::Eq), 3);
}

#[test]
fn the_fader_law_prints_the_panels_scale() {
    let spec = Profile::MidasPro2.spec();
    let fader = spec.fader_for(StripKind::Channel);
    assert_eq!(fader.steps, 1024);
    assert_eq!(fader, spec.fader_for(StripKind::Main));
    assert_eq!(fader, spec.fader_for(StripKind::Bus));
    assert_eq!(fader.max_db(), 10.0);
    assert!(fader.to_db(0.0) < -130.0, "the bottom is -oo");
    assert!((fader.to_pos(0.0) - 780.0 / 1023.0).abs() < 1e-3);
    // The scale, against the positions on the press render (p = (1141 - y) / 480).
    for (db, y) in [
        (5.0f32, 718.0f32),
        (-5.0, 834.0),
        (-10.0, 893.0),
        (-20.0, 954.0),
        (-30.0, 1015.0),
        (-40.0, 1047.0),
        (-50.0, 1079.0),
        (-70.0, 1110.0),
    ] {
        let pos = (1141.0 - y) / 480.0;
        assert!((fader.to_db(pos) - db).abs() < 2.5, "{db}: {}", fader.to_db(pos));
    }
}

/// Output ports for what a test listens to: the surface's outputs (unpatched on a new console).
const LISTEN: i32 = livedaw_engine::ports::pro2_ports::SURFACE_OUT;
/// DL251 output `n` (1-based): Aux Sends 1-8 on 1-8, the masters on 14-16.
fn dl251(n: i32) -> usize {
    (livedaw_engine::ports::pro2_ports::DL251_OUT + n - 1) as usize
}

impl Rig {
    /// CH1 at 0 dB, the aux sends' and the masters' faders at 0 dB.
    fn ready() -> Self {
        let rig = Self::new();
        rig.channel(0).params.fader_db.store(0.0);
        for kind in [StripKind::Bus, StripKind::Matrix, StripKind::Main] {
            for s in rig.engine.strips(kind) {
                s.params.fader_db.store(0.0);
            }
        }
        rig
    }

    fn bus(&self, n: usize) -> Arc<Strip> {
        self.engine.strips(StripKind::Bus)[n].clone()
    }

    /// Bus or matrix `kind` `n` (0-based), side `side`, heard on LISTEN + `port`.
    fn listen(&self, port: i32, kind: StripKind, n: usize, side: usize) {
        self.engine.output_patch().set(LISTEN + port, strip_source_input(kind, n, side));
    }
}

fn near(a: f32, b: f32) -> bool {
    (a - b).abs() < 0.02 * b.max(0.01)
}

#[test]
fn an_aux_send_is_a_mix_a_group_or_a_mix_minus() {
    use livedaw_engine::pro2::mix_mode;
    use livedaw_engine::sends::send_mode;
    let mut rig = Rig::ready();
    let ch = rig.channel(0);
    let aux1 = rig.bus(0);
    let send = ch.sends.get_or_create(0).unwrap();
    send.enabled.store(true, Relaxed);
    send.level_db.store(-6.0206);
    assert_eq!(aux1.pro2.mix_mode.load(Relaxed), mix_mode::MIX);
    let peak = |rig: &mut Rig| rig.run(40)[dl251(1)];
    assert!(near(peak(&mut rig), 0.125), "a mix: the send's level, {}", peak(&mut rig));
    // Pre fader, the fader doesn't count; post, it does, before the pan (a mono mix).
    ch.params.fader_db.store(-6.0206);
    ch.params.pan.store(100.0);
    assert!(near(peak(&mut rig), 0.125));
    send.mode.store(send_mode::POST, Relaxed);
    assert!(near(peak(&mut rig), 0.0625), "post fader: {}", peak(&mut rig));

    // A group: the fader's level, not the send's (OM p.260).
    rig.engine.pro2_set_mix_mode(&aux1, mix_mode::GROUP);
    assert!(near(peak(&mut rig), 0.125), "a group: {}", peak(&mut rig));
    send.enabled.store(false, Relaxed);
    assert!(peak(&mut rig) < 1e-4, "ON off");

    // Mix minus: every input routed; its switch takes it out.
    let ch2 = rig.channel(1);
    let other = ch2.sends.get_or_create(0).unwrap();
    other.enabled.store(true, Relaxed);
    rig.engine.pro2_set_mix_mode(&aux1, mix_mode::MIX_MINUS);
    assert!(!send.enabled.load(Relaxed) && !other.enabled.load(Relaxed), "all routed (p.77)");
    assert!(near(peak(&mut rig), 0.125), "routed: {}", peak(&mut rig));
    send.enabled.store(true, Relaxed);
    assert!(peak(&mut rig) < 1e-4, "minus: out of the mix");
    // Back to a mix: the switches are as they were left, the level the send's again.
    rig.engine.pro2_set_mix_mode(&aux1, mix_mode::MIX);
    send.mode.store(send_mode::PRE, Relaxed);
    assert!(near(peak(&mut rig), 0.125));
}

#[test]
fn a_linked_pair_is_a_stereo_mix_from_the_odd_ones_sends() {
    use livedaw_engine::sends::send_mode;
    let mut rig = Rig::ready();
    let ch = rig.channel(0);
    let (aux3, aux4) = (rig.bus(2), rig.bus(3));
    assert!(rig.engine.pro2_set_linked(&aux4, true), "either of the pair links it");
    assert!(aux3.pro2.linked.load(Relaxed) && aux4.pro2.linked.load(Relaxed));
    let send = ch.sends.get_or_create(2).unwrap();
    send.enabled.store(true, Relaxed);
    send.level_db.store(0.0);
    send.pan_link.store(false, Relaxed);
    send.pan.store(-100.0);
    // The even bus's own send isn't used.
    let even = ch.sends.get_or_create(3).unwrap();
    even.enabled.store(true, Relaxed);
    even.level_db.store(6.0);
    let peaks = rig.run(40);
    let hard = 0.25 * std::f32::consts::SQRT_2; // the pan law's +3 dB
    assert!(near(peaks[dl251(3)], hard), "left: {}", peaks[dl251(3)]);
    assert!(peaks[dl251(4)] < 1e-4, "right: {}", peaks[dl251(4)]);
    send.pan.store(0.0);
    let peaks = rig.run(40);
    assert!(near(peaks[dl251(3)], 0.25) && near(peaks[dl251(4)], 0.25), "centre: {:?}", &peaks[dl251(3)..=dl251(4)]);
    // Post fader, the channel's pan counts too.
    send.mode.store(send_mode::POST, Relaxed);
    ch.params.pan.store(100.0);
    let peaks = rig.run(40);
    assert!(peaks[dl251(3)] < 1e-4 && near(peaks[dl251(4)], hard), "{:?}", &peaks[dl251(3)..=dl251(4)]);
    // Unlinked, each is a mono mix of its own send again.
    assert!(rig.engine.pro2_set_linked(&aux3, false));
    let peaks = rig.run(40);
    assert!(near(peaks[dl251(4)], 0.5), "aux 4 at +6 dB, pre fader: {}", peaks[dl251(4)]);
}

#[test]
fn aux_sends_9_to_16_start_as_stereo_groups() {
    let mut rig = Rig::ready();
    let ch = rig.channel(0);
    let (aux9, aux10) = (rig.bus(8), rig.bus(9));
    assert!(aux9.pro2.linked.load(Relaxed) && aux10.pro2.linked.load(Relaxed));
    rig.listen(0, StripKind::Bus, 8, 0);
    rig.listen(1, StripKind::Bus, 9, 0);
    ch.sends.get_or_create(8).unwrap().enabled.store(true, Relaxed);
    ch.params.pan.store(-100.0);
    let peaks = rig.run(40);
    let hard = 0.25 * std::f32::consts::SQRT_2;
    assert!(near(peaks[LISTEN as usize], hard) && peaks[LISTEN as usize + 1] < 1e-4, "{:?}", &peaks[18..20]);
    // The pair reaches the stereo master as its two sides.
    ch.main_send(0).unwrap().on.store(false, Relaxed);
    let peaks = rig.run(40);
    assert!(near(peaks[dl251(14)], hard) && peaks[dl251(15)] < 1e-4, "{:?}", &peaks[dl251(14)..=dl251(15)]);
    ch.params.pan.store(0.0);
    ch.params.fader_db.store(-6.0206);
    let peaks = rig.run(40);
    assert!(near(peaks[LISTEN as usize], 0.125) && near(peaks[LISTEN as usize + 1], 0.125), "{:?}", &peaks[18..20]);
    assert!(near(peaks[dl251(14)], 0.125) && near(peaks[dl251(15)], 0.125));
}

#[test]
fn a_linked_matrix_pair_is_stereo_too() {
    let mut rig = Rig::ready();
    let ch = rig.channel(0);
    let mtx6 = rig.engine.strips(StripKind::Matrix)[5].clone();
    assert!(rig.engine.pro2_set_linked(&mtx6, true));
    rig.listen(0, StripKind::Matrix, 5, 0);
    let send = ch.matrix_send(4).unwrap();
    send.on.store(true, Relaxed);
    send.pre.store(true, Relaxed);
    send.level_db.store(0.0);
    send.pan.store(100.0);
    let peaks = rig.run(40);
    let hard = 0.25 * std::f32::consts::SQRT_2;
    assert!(peaks[dl251(13)] < 1e-4 && near(peaks[LISTEN as usize], hard), "{} {}", peaks[dl251(13)], peaks[LISTEN as usize]);
    // Unlinked, a mono matrix: the channel before its pan, whatever the send's pan.
    rig.engine.pro2_set_linked(&mtx6, false);
    ch.params.pan.store(100.0);
    send.pre.store(false, Relaxed);
    assert!(near(rig.run(40)[dl251(13)], 0.25));
}

#[test]
fn mca_levels_sit_on_top_of_a_vcas_members_sends() {
    let mut rig = Rig::ready();
    let ch = rig.channel(0);
    let aux1 = rig.bus(0);
    let mtx1 = rig.engine.strips(StripKind::Matrix)[0].clone();
    rig.listen(0, StripKind::Matrix, 0, 0);
    let send = ch.sends.get_or_create(0).unwrap();
    send.enabled.store(true, Relaxed);
    send.level_db.store(0.0);
    let ms = ch.matrix_send(0).unwrap();
    ms.on.store(true, Relaxed);
    ms.pre.store(true, Relaxed);
    ms.level_db.store(0.0);
    aux1.pro2.mca_db[2].store(-6.0206);
    mtx1.pro2.mca_db[2].store(-12.0412);
    let peaks = rig.run(40);
    assert!(near(peaks[dl251(1)], 0.25) && near(peaks[LISTEN as usize], 0.25), "not in VCA 3");
    ch.params.dca_mask.set(2, true);
    rig.engine.controls.dcas[2].fader_db.store(0.0);
    let peaks = rig.run(40);
    assert!(near(peaks[dl251(1)], 0.125), "aux 1's MCA 3: {}", peaks[dl251(1)]);
    assert!(near(peaks[LISTEN as usize], 0.0625), "matrix 1's MCA 3: {}", peaks[LISTEN as usize]);
    // A group has no level of its own for an MCA to trim (p.260).
    rig.engine.pro2_set_mix_mode(&aux1, livedaw_engine::pro2::mix_mode::GROUP);
    let group = rig.run(40)[dl251(1)];
    assert!(near(group, 0.25), "a group: {group}");
}

#[test]
fn a_direct_output_takes_its_tap_off_point_level_and_mute() {
    use livedaw_engine::pro2::direct_mode;
    use livedaw_engine::routing::DirectSource;
    let mut rig = Rig::new();
    let ch = rig.channel(0);
    let code = DirectSource { kind: StripKind::Channel, number: 1, side: 0, post: false }.code();
    rig.engine.output_patch().set(LISTEN, code);
    let peak = |rig: &mut Rig| rig.run(40)[LISTEN as usize];
    // A new channel: fader at -oo, the direct output after the processing at 0 dB.
    assert_eq!(ch.pro2.direct_mode.load(Relaxed), direct_mode::POST_PROCESSING);
    assert!(near(peak(&mut rig), 0.25), "pre fader: {}", peak(&mut rig));
    ch.params.mute.store(true, Relaxed);
    assert!(near(peak(&mut rig), 0.25), "pre mute");
    ch.pro2.direct_db.store(-6.0206);
    assert!(near(peak(&mut rig), 0.125), "its level");
    ch.pro2.direct_db.store(20.0);
    assert!(near(peak(&mut rig), 0.25 * 3.1623), "up to +10 dB: {}", peak(&mut rig));
    ch.pro2.direct_db.store(0.0);
    // Post fade and mute.
    ch.pro2.direct_mode.store(direct_mode::POST_FADE, Relaxed);
    assert!(peak(&mut rig) < 1e-4, "muted");
    ch.params.mute.store(false, Relaxed);
    ch.params.fader_db.store(-6.0206);
    assert!(near(peak(&mut rig), 0.125), "the fader: {}", peak(&mut rig));
    // A closed gate: after the processing it's gone, before, it isn't.
    let gate = ch.params.gate();
    gate.on.store(true, Relaxed);
    gate.param("thr").unwrap().store(25.0);
    gate.param("range").unwrap().store(-100.0);
    ch.pro2.direct_mode.store(direct_mode::POST_PROCESSING, Relaxed);
    rig.run(200); // the gate's release
    assert!(peak(&mut rig) < 1e-3, "post processing, gated: {}", peak(&mut rig));
    ch.pro2.direct_mode.store(direct_mode::PRE_PROCESSING, Relaxed);
    assert!(near(peak(&mut rig), 0.25), "pre processing: {}", peak(&mut rig));
    // Its own MUTE.
    ch.pro2.direct_mute.store(true, Relaxed);
    assert!(peak(&mut rig) < 1e-4);
}

impl Rig {
    /// The peak of output `out` over `blocks` blocks of `hz` at -12 dBFS on input 1, after
    /// a second to settle.
    fn peak_at(&mut self, hz: f32, out: usize, blocks: usize) -> f32 {
        let ins: Vec<*const f32> = self.inputs.iter().map(|v| v.as_ptr()).collect();
        let outs: Vec<*mut f32> = self.outputs.iter_mut().map(|v| v.as_mut_ptr()).collect();
        self.engine.collect();
        let settle = 48000 / BLOCK;
        let mut peak = 0.0f32;
        for b in 0..settle + blocks {
            for (i, x) in self.inputs[0].iter_mut().enumerate() {
                *x = 0.25 * (TAU * hz * ((self.t + i) % 48000) as f32 / 48000.0).sin();
            }
            self.t += BLOCK;
            unsafe { self.engine.process(&ins, &outs, BLOCK) };
            if b >= settle {
                peak = self.outputs[out].iter().fold(peak, |m, x| m.max(x.abs()));
            }
        }
        peak
    }
}

#[test]
fn the_30_hz_filter_takes_out_what_is_below_it() {
    use livedaw_engine::pro2::{direct_mode, flag};
    use livedaw_engine::routing::DirectSource;
    let mut rig = Rig::new();
    let ch = rig.channel(0);
    // Heard on the direct output before the processing: after the input's gain (OM p.249).
    rig.engine.output_patch().set(LISTEN, DirectSource { kind: StripKind::Channel, number: 1, side: 0, post: false }.code());
    ch.pro2.direct_mode.store(direct_mode::PRE_PROCESSING, Relaxed);
    let out = LISTEN as usize;
    assert!(near(rig.peak_at(10.0, out, 400), 0.25), "off: all of it");
    ch.pro2.flags.store(flag::HP30, Relaxed);
    // 12 dB/oct at 30 Hz: a third of the corner is 19 dB down, three times it all there.
    let low = rig.peak_at(10.0, out, 400);
    assert!(near(low, 0.25 * 0.1104), "10 Hz: {low}");
    assert!(near(rig.peak_at(90.0, out, 100), 0.25 * 0.9939), "90 Hz");
    assert!(near(rig.peak_at(1000.0, out, 40), 0.25), "1 kHz");
    ch.pro2.flags.store(0, Relaxed);
    assert!(near(rig.peak_at(10.0, out, 400), 0.25), "off again");
}

#[test]
fn sis_feeds_left_centre_and_right_over_st_and_mon() {
    use livedaw_engine::pro2::sis_gains;
    let mut rig = Rig::ready();
    let ch = rig.channel(0);
    let mono = dl251(16);
    ch.pro2.sis.store(true, Relaxed);
    // SIS overrides the ST and MON switches (OM p.261).
    ch.main_send(0).unwrap().on.store(false, Relaxed);
    ch.main_send(1).unwrap().on.store(false, Relaxed);
    ch.pro2.sis_image.store(100.0);
    let peaks = rig.run(40);
    assert!(peaks[dl251(14)] < 1e-4 && peaks[dl251(15)] < 1e-4, "full LCR, centre pan: no L or R");
    assert!(near(peaks[mono], 0.25), "all in C: {}", peaks[mono]);
    ch.pro2.sis_image.store(0.0);
    let peaks = rig.run(40);
    assert!(near(peaks[dl251(14)], 0.25) && near(peaks[dl251(15)], 0.25) && peaks[mono] < 1e-4, "stereo");
    ch.pro2.sis_image.store(50.0);
    ch.params.pan.store(-40.0);
    let peaks = rig.run(40);
    let (l, c, r) = sis_gains(livedaw_dsp::util::wing_mono_pan, -0.4, 0.5);
    assert!(near(peaks[dl251(14)], 0.25 * l) && near(peaks[mono], 0.25 * c) && near(peaks[dl251(15)], 0.25 * r));
    // SIS off: ST and MON again.
    ch.pro2.sis.store(false, Relaxed);
    let peaks = rig.run(40);
    assert!(peaks[dl251(14)] < 1e-4 && peaks[mono] < 1e-4);
}

#[test]
fn it_may_hold_only_its_own_models_and_the_universal_all() {
    let spec = Profile::MidasPro2.spec();
    assert!(spec.may_hold(DynSlot::Gate, "MPGAT"));
    assert!(spec.may_hold(DynSlot::Dynamics, "MPCMP"));
    assert!(!spec.may_hold(DynSlot::Gate, "MPCMP"), "a compressor isn't a gate");
    assert!(!spec.may_hold(DynSlot::Dynamics, "MPGAT"));
    // Shimmer only on the outputs.
    assert!(spec.may_hold_on(StripKind::Channel, DynSlot::Dynamics, "MPCMP"));
    assert!(!spec.may_hold_on(StripKind::Channel, DynSlot::Dynamics, "MPCMPO"), "the inputs have four modes");
    assert!(spec.may_hold_on(StripKind::Bus, DynSlot::Dynamics, "MPCMPO"));
    assert!(!spec.may_hold_on(StripKind::Main, DynSlot::Dynamics, "MPCMP"));
    assert!(!spec.models.table(0).iter().any(|m| m.token == "GATE"), "only its own models");
    assert!(spec.models.table(0).iter().all(|m| m.token.starts_with("MP")));
    let u = Profile::Universal.spec();
    for token in ["MPGAT", "MPCMP", "MPCMPO"] {
        assert!(u.models.table(0).iter().any(|m| m.token == token), "{token}");
        assert!(u.may_hold(DynSlot::Dynamics, token));
    }
    assert!(u.models.table(1).iter().any(|m| m.token == "MPEQ4"));
    assert!(u.models.table(2).iter().any(|m| m.token == "MPGEQ"));
    assert!(u.models.table(4).iter().any(|m| m.token == "MPDN780"));
    // A new output's compressor is the outputs' model, an input's the inputs'.
    let rig = Rig::new();
    let token = |s: &Strip| {
        let d = s.params.dynamics();
        d.table()[d.model_index()].token
    };
    assert_eq!(token(&rig.channel(0)), "MPCMP");
    assert_eq!(token(&rig.engine.strips(StripKind::Bus)[0]), "MPCMPO");
    assert_eq!(token(&rig.engine.strips(StripKind::Matrix)[0]), "MPCMPO");
    assert_eq!(token(&rig.engine.strips(StripKind::Main)[0]), "MPCMPO");
    assert_eq!(rig.channel(0).params.filter().low_cut_slope.load(Relaxed), 1, "12 dB/oct");
    assert_eq!(rig.channel(0).params.filter().high_cut_slope.load(Relaxed), 0, "6 dB/oct");
}
