//! A WING scene from a console on AES50 inputs, loaded here where the inputs
//! come through Virgil: rerouting a channel the way ROUTING does must bring
//! the Virgil port's signal to the channel (a tester's report: after loading
//! the scene, VIRGIL 16 routed to CH 1 went in as VIRGIL 16/17 and never
//! reached it). The channel takes its new source's mode, from a file or from a
//! remote sending the scene; a channel the scene leaves on its ALT input hears
//! that one (ROUTING patches it: WingUiTests).

use livedaw_engine::sources::{source_index, VIRGIL_SOURCE_BASE};
use livedaw_engine::{Engine, Strip};
use livedaw_wing::json::{self, Json};
use livedaw_wing::snap::{self, ImportOptions};
use livedaw_wing::{schema, Console, Value, WingState};
use std::sync::atomic::Ordering::Relaxed;

const BLOCK: usize = 256;
const VIRGIL_INS: usize = 32;
/// The mic: VIRGIL 16.
const MIC: usize = 15;

/// A WING with 40 channels on Virgil (32 in, 8 out) and nothing else.
fn console() -> Engine {
    let e = Engine::new(0);
    e.set_num_channels(40);
    let in_map: Vec<i32> = (0..VIRGIL_INS as i32).collect();
    let out_map: Vec<i32> = (0..8).collect();
    unsafe { e.prepare_devices(48000.0, BLOCK, &in_map, &out_map, VIRGIL_INS, 8) };
    assert!(!e.board_ports());
    e
}

/// Runs `blocks` blocks with a 1 kHz sine at 0.5 on the mic's Virgil port.
fn run(e: &Engine, blocks: usize) {
    let mut ins = vec![vec![0.0f32; BLOCK]; VIRGIL_INS];
    let mut outs = vec![vec![0.0f32; BLOCK]; 8];
    for b in 0..blocks {
        for (i, x) in ins[MIC].iter_mut().enumerate() {
            let t = (b * BLOCK + i) as f32 / 48000.0;
            *x = 0.5 * (std::f32::consts::TAU * 1000.0 * t).sin();
        }
        let ip: Vec<*const f32> = ins.iter().map(|v| v.as_ptr()).collect();
        let op: Vec<*mut f32> = outs.iter_mut().map(|v| v.as_mut_ptr()).collect();
        unsafe { e.process(&ip, &op, BLOCK) };
    }
}

/// What CH 1 hears now: its input meter, read fresh.
fn heard(e: &Engine, ch: &Strip) -> f32 {
    ch.meters.input_peak[0].store(0.0);
    let src = e.sources().get(source_index(VIRGIL_SOURCE_BASE + MIC as i32).unwrap()).unwrap();
    src.peak.store(0.0);
    run(e, 8);
    ch.meters.input_peak[0].load()
}

fn state(ch: &Strip) -> String {
    let p = &ch.params;
    format!(
        "in {} / {}, stereo {}, alt {} / {} selected {} global {}",
        p.input_left.load(Relaxed),
        p.input_right.load(Relaxed),
        p.stereo.load(Relaxed),
        p.alt_input_left.load(Relaxed),
        p.alt_input_right.load(Relaxed),
        p.alt_selected.load(Relaxed),
        p.src_auto.load(Relaxed),
    )
}

/// ROUTING > CHANNELS patching `port` to the strip's MAIN input
/// (`RoutingPage::assignInput`, HOME > INPUT).
fn route(e: &Engine, ch: &Strip, port: i32) {
    e.patch_input(ch, port);
}

/// A source as a WING saves it.
fn source(mode: &str, gain: f32, name: &str) -> String {
    format!(
        r#"{{"mode": "{mode}", "g": {gain}, "vph": false, "mute": false, "pol": false, "col": 1, "name": "{name}", "icon": 0, "tags": "", "rmt": "OFF", "rcvc": false}}"#
    )
}

/// A channel as a WING saves its input, fader and mute.
fn channel(name: &str, grp: &str, n: i32, altgrp: &str, altin: i32) -> String {
    format!(
        r#"{{"in": {{"set": {{"srcauto": false, "altsrc": false, "inv": false, "trim": 0, "bal": 0, "dlymode": "M", "dly": 0.1, "dlyon": false}},
                   "conn": {{"grp": "{grp}", "in": {n}, "altgrp": "{altgrp}", "altin": {altin}}}}},
             "name": "{name}", "mute": false, "fdr": 0, "pan": 0}}"#
    )
}

/// A scene from a WING on AES50: CH 1 (VOX) on A 1, CH 2 on A 2, A 1 / A 2
/// paired as `pair` (M or ST), their ALT inputs on the module (MOD 1 / 2).
fn scene(pair: &str) -> String {
    format!(
        r#"{{"type": "snapshot.11", "creator_model": "wing-rack", "ae_data": {{
            "io": {{
                "altsw": false, "autoaltovr": true,
                "in": {{
                    "LCL": {{"1": {}, "2": {}}},
                    "A": {{"1": {}, "2": {}}},
                    "MOD": {{"15": {}, "16": {}}}
                }}
            }},
            "ch": {{"1": {}, "2": {}}}
        }}}}"#,
        source("M", 0.0, ""),
        source("M", 0.0, ""),
        source(pair, 32.5, "VOX"),
        source(pair, 32.5, "VOX R"),
        source("M", 0.0, ""),
        source("M", 0.0, ""),
        channel("VOX", "A", 1, "MOD", 1),
        channel("KEYS", "A", 2, "MOD", 2),
    )
}

/// A remote app sending a scene to the console, parameter by parameter in the
/// scene's order (as a sync does), instead of the file import.
fn push(c: &Console, j: &Json, path: &str) {
    for (key, val) in j.entries() {
        let p = format!("{path}/{key}");
        match val {
            Json::Obj(_) => push(c, val, &p),
            _ if key.starts_with('$') => {}
            _ => {
                let v = match val {
                    Json::Bool(b) => Value::Int(*b as i32),
                    Json::Num(n) if n.fract() == 0.0 => Value::Int(*n as i32),
                    Json::Num(n) => Value::Float(*n as f32),
                    Json::Str(s) => Value::Str(s.clone()),
                    _ => continue,
                };
                if let Some(node) = schema().resolve(&p, c) {
                    let _ = c.set(node, &v);
                }
            }
        }
    }
}

fn mic() -> i32 {
    VIRGIL_SOURCE_BASE + MIC as i32
}

#[test]
fn a_virgil_port_routed_after_loading_a_scene_reaches_the_channel() {
    let e = console();
    let st = WingState::default();
    let ch1 = e.channel_at(0).unwrap();
    snap::import_text(&e, &st, &scene("M"), &ImportOptions::default()).unwrap();
    assert_eq!(ch1.params.input_left.load(Relaxed), 0, "CH 1 on A 1: {}", state(&ch1));
    assert!(heard(&e, &ch1) == 0.0, "A 1 carries nothing here");
    route(&e, &ch1, mic());
    let h = heard(&e, &ch1);
    assert!(h > 0.4, "CH 1 hears {h} after routing VIRGIL 16: {}", state(&ch1));
}

#[test]
fn a_virgil_port_routed_after_loading_a_scene_on_a_stereo_pair_reaches_the_channel() {
    let e = console();
    let st = WingState::default();
    let ch1 = e.channel_at(0).unwrap();
    snap::import_text(&e, &st, &scene("ST"), &ImportOptions::default()).unwrap();
    assert!(ch1.params.stereo.load(Relaxed), "{}", state(&ch1));
    route(&e, &ch1, mic());
    let h = heard(&e, &ch1);
    assert!(h > 0.4, "CH 1 hears {h} after routing VIRGIL 16: {}", state(&ch1));
    // VIRGIL 16 is MONO: CH 1 takes it alone, as a mono channel.
    assert!(!ch1.params.stereo.load(Relaxed), "{}", state(&ch1));
}

#[test]
fn a_virgil_port_routed_after_a_remote_app_sent_a_scene_reaches_the_channel() {
    for pair in ["M", "ST"] {
        let e = console();
        let st = WingState::default();
        let ch1 = e.channel_at(0).unwrap();
        // CH 1 was stereo before (an earlier show).
        ch1.params.stereo.store(true, Relaxed);
        let c = Console::new(&e, &st);
        let j = json::parse(&scene(pair)).unwrap();
        push(&c, j.get("ae_data").unwrap(), "");
        // The sources' modes came before the patches: CH 1 still takes A 1's.
        assert_eq!(ch1.params.stereo.load(Relaxed), pair == "ST", "{pair}: {}", state(&ch1));
        route(&e, &ch1, mic());
        let h = heard(&e, &ch1);
        assert!(h > 0.4, "{pair}: CH 1 hears {h} after routing VIRGIL 16: {}", state(&ch1));
        assert!(!ch1.params.stereo.load(Relaxed), "{pair}: {}", state(&ch1));
    }
}

#[test]
fn a_virgil_port_routed_after_loading_a_whole_console_snapshot_reaches_the_channel() {
    // A whole console as a snapshot (every parameter), CH 1 on A 1.
    let from = console();
    let st = WingState::default();
    from.channel_at(0).unwrap().params.input_left.store(0, Relaxed);
    let text = snap::export_text(&from, &st);
    let e = console();
    let st = WingState::default();
    let ch1 = e.channel_at(0).unwrap();
    snap::import_text(&e, &st, &text, &ImportOptions::default()).unwrap();
    route(&e, &ch1, mic());
    let h = heard(&e, &ch1);
    assert!(h > 0.4, "CH 1 hears {h} after routing VIRGIL 16: {}", state(&ch1));
    // Twice, as the user did: the scene again, then the route again.
    snap::import_text(&e, &st, &text, &ImportOptions::default()).unwrap();
    route(&e, &ch1, mic());
    let h = heard(&e, &ch1);
    assert!(h > 0.4, "again: CH 1 hears {h}: {}", state(&ch1));
}

#[test]
fn a_scene_that_leaves_a_channel_on_its_alt_input_hears_that_input() {
    // The tester's silence: a scene recalls each channel's MAIN / ALT switch with its
    // patch (CONN). Left on ALT, CH 1 never hears VIRGIL 16 patched to its MAIN input;
    // ROUTING > CHANNELS now shows and patches the input the channel listens to.
    let e = console();
    let st = WingState::default();
    let ch1 = e.channel_at(0).unwrap();
    let text = scene("M").replacen(r#""altsrc": false"#, r#""altsrc": true"#, 1);
    snap::import_text(&e, &st, &text, &ImportOptions::default()).unwrap();
    assert!(ch1.uses_alt_input(), "{}", state(&ch1));
    assert_eq!(ch1.params.alt_input_left.load(Relaxed), VIRGIL_SOURCE_BASE, "ALT on MOD 1 = VIRGIL 1");
    route(&e, &ch1, mic());
    let h = heard(&e, &ch1);
    assert_eq!(h, 0.0, "on ALT, CH 1 doesn't hear its MAIN input: {}", state(&ch1));
    // The patch on the input in use (ROUTING's CHANNEL INPUT on ALT) reaches it.
    ch1.params.alt_input_left.store(mic(), Relaxed);
    let h = heard(&e, &ch1);
    assert!(h > 0.4, "CH 1 hears {h} on its ALT input: {}", state(&ch1));
}
