//! A PRO2's Monitors screen in show files (`livedaw_engine::pro2::Pro2MonitorParams`, Owner's
//! Manual pp.103-119): the monitors' source and output switches, the solo buses' PFL and ADD,
//! the solo mode, the solo system's levels and patches, the headphones, the talk external output
//! and the signal generator. Not part of a scene (p.109: the monitor controls "are not affected
//! by automation"). The monitors' faders, DIM amounts, outputs and delays are the engine's
//! monitor paths, which `<Monitor>` keeps; each strip's B switch is its `monitor_bus`, in its
//! `<Route>`.
//!
//! Sidecar's readings: SIP and the OSC switches aren't kept (a show that opens muting the
//! console, or playing a tone, would surprise), as the talk keys aren't.

use crate::xml::{fmt_f32, Element};
use livedaw_engine::pro2::{generator, Pro2MonitorParams};
use livedaw_engine::{Engine, Profile};
use std::sync::atomic::Ordering::Relaxed;

const TAG: &str = "Pro2Monitor";

/// `<Pro2Monitor>` on a PRO2's `<Console>`.
pub fn capture(engine: &Engine, console: &mut Element) {
    if engine.profile() != Profile::MidasPro2 {
        return;
    }
    let m = &engine.pro2.monitor;
    let x = console.add_new(TAG);
    for (name, v) in ints(m) {
        let mut value = v.load(Relaxed);
        if name == "gen" {
            value &= !(generator::OSC_INT | generator::OSC_EXT);
        }
        x.set(name, value);
    }
    for (name, v) in floats(m) {
        x.set(name, fmt_f32(v.load()));
    }
}

/// Puts back a show's `<Pro2Monitor>`; without one (another console, an older show) the reset
/// engine's stay.
pub fn apply(engine: &Engine, console: &Element) {
    let Some(x) = console.child(TAG) else { return };
    let m = &engine.pro2.monitor;
    for (name, v) in ints(m) {
        if x.has_attr(name) {
            let mut value = x.int_or(name, 0);
            if name == "gen" {
                value = (value & generator::ALL & !(generator::OSC_INT | generator::OSC_EXT))
                    | (v.load(Relaxed) & (generator::OSC_INT | generator::OSC_EXT));
            }
            v.store(value, Relaxed);
        }
    }
    for (name, v) in floats(m) {
        if x.has_attr(name) {
            v.store(x.double_or(name, 0.0) as f32);
        }
    }
}

fn ints(m: &Pro2MonitorParams) -> [(&'static str, &std::sync::atomic::AtomicI32); 17] {
    [
        ("srcA", &m.source[0]),
        ("srcB", &m.source[1]),
        ("outA", &m.output[0]),
        ("outB", &m.output[1]),
        ("soloA", &m.solo[0]),
        ("soloB", &m.solo[1]),
        ("mode", &m.solo_mode),
        ("phonesL", &m.phones_out[0]),
        ("phonesR", &m.phones_out[1]),
        ("talkOut", &m.talk_out),
        ("talkbackIn", &m.talkback_in),
        ("extL", &m.ext_in[0]),
        ("extR", &m.ext_in[1]),
        ("pflIn", &m.pfl_in),
        ("aflL", &m.afl_in[0]),
        ("aflR", &m.afl_in[1]),
        ("gen", &m.generator),
    ]
}

fn floats(m: &Pro2MonitorParams) -> [(&'static str, &livedaw_engine::atomic::AtomicF32); 6] {
    [
        ("pflDb", &m.pfl_db),
        ("aflDb", &m.afl_db),
        ("talkbackDb", &m.talkback_db),
        ("phonesDb", &m.phones_db),
        ("genFreq", &m.gen_freq_hz),
        ("genDb", &m.gen_level_db),
    ]
}
