//! The 01V's own state beyond its strips, as the console text keeps it (shows
//! and scenes: `Engine::console_text`), and what of it the engine plays
//! (`livedaw_engine::console_io`).
//!
//! The text is the surface's: its fader and [ON] groups and pairs first (44
//! numbers after `y01vgroups1`, the surface's own; the engine plays the AUX
//! pairs, the 41st and 42nd, on the AUX buses' `pair_side`), then `key=value`
//! words:
//!
//! * `omni=1,0,0,0` and `omnims=12.5,0,0,0`: OMNI OUT 1-4's delays, on and in
//!   ms (DELAY page 4, p.117);
//! * `st=1,0` and `stms=10,12.5`: the STEREO OUT's left and right delays, each
//!   its own (DELAY page 4, p.91), on the STEREO strip's output delay;
//! * `monitor=<bits>`: MONITOR SETUP's SOURCE switches (p.78), several at once:
//!   bit 0 STEREO OUT, 1 ST CASCADE IN, 2-5 AUX 1-4, 6-9 BUS 1-4; `listen=1`
//!   its LISTEN at PFL (the sources before their faders), 0 or none AFL;
//! * `cascade=1`: STEREO CASCADE's ON/OFF (PAN/ROUT page 4, p.213), and
//!   `flip=1` its FLIP (the analog CH 13/14 jacks onto the stereo bus, the
//!   coaxial input onto CH 13/14).
//!
//! A word the text lacks (an older show) leaves that part alone: no delays,
//! no cascade, the monitor's SOURCE as the show has it, the STEREO's delay one
//! for both sides as the show has it.

use livedaw_engine::params::{monitor_source_index, PORT_SOURCE_BASE};
use livedaw_engine::profile::y01v;
use livedaw_engine::{Engine, StripKind};
use std::sync::atomic::Ordering::Relaxed;

/// OMNI OUT 1's output port (`livedaw_engine::profile`'s 01V output patch).
pub const OMNI_PORT: i32 = 2;
/// The input ports of CH 13/14's jacks and of the coaxial DIGITAL STEREO IN.
pub const CH13_PORT: i32 = 12;
pub const DIGITAL_IN_PORT: i32 = 26;
/// The delay unit the 01V's delays are in: ms (`livedaw_dsp::delay::DELAY_MODES`).
const DELAY_MODE_MS: i32 = 2;

/// Where SETUP page 4's AUX 1/2 and 3/4 pair switches are among the numbers after
/// `y01vgroups1`: after 14 fader groups, 14 [ON] groups, 6 group switches and the six
/// channel pairs.
const AUX_PAIRS_AT: usize = 1 + 14 + 14 + 6 + 6;

/// The monitor's SOURCE switches, as `monitor=` bits.
pub mod monitor {
    pub const STEREO: u32 = 1;
    pub const CASCADE: u32 = 1 << 1;
    /// AUX 1-4 from bit 2, BUS 1-4 from bit 6.
    pub const AUX: u32 = 2;
    pub const BUS: u32 = 6;
    pub const ALL: u32 = 0x3ff;
}

#[derive(Clone, Debug, Default, PartialEq)]
pub struct State {
    pub omni_on: [bool; 4],
    pub omni_ms: [f32; 4],
    /// The STEREO OUT's left and right delays, on and in ms (None: the text doesn't say).
    pub stereo: Option<([bool; 2], [f32; 2])>,
    /// None: the text doesn't say.
    pub monitor: Option<u32>,
    /// MONITOR SETUP's LISTEN at PFL.
    pub listen_pfl: bool,
    pub cascade: bool,
    pub flip: bool,
    /// AUX 1/2 and 3/4 paired (SETUP page 4, p.101).
    pub aux_pairs: [bool; 2],
}

/// A delay word's value: 0-300 ms.
fn ms(v: &str) -> f32 {
    v.parse::<f32>().ok().filter(|x| x.is_finite()).unwrap_or(0.0).clamp(0.0, 300.0)
}

impl State {
    pub fn from_text(text: &str) -> State {
        let mut s = State::default();
        let words: Vec<&str> = text.split_whitespace().collect();
        if words.first() == Some(&"y01vgroups1") {
            for (i, on) in s.aux_pairs.iter_mut().enumerate() {
                *on = words.get(AUX_PAIRS_AT + i).is_some_and(|w| w.parse::<i32>().is_ok_and(|v| v != 0));
            }
        }
        for word in words {
            let Some((key, value)) = word.split_once('=') else { continue };
            let list = || value.split(',').map(str::trim);
            match key {
                "omni" => {
                    for (o, v) in s.omni_on.iter_mut().zip(list()) {
                        *o = v == "1";
                    }
                }
                "omnims" => {
                    for (o, v) in s.omni_ms.iter_mut().zip(list()) {
                        *o = ms(v);
                    }
                }
                "st" => {
                    let st = s.stereo.get_or_insert(Default::default());
                    for (o, v) in st.0.iter_mut().zip(list()) {
                        *o = v == "1";
                    }
                }
                "stms" => {
                    let st = s.stereo.get_or_insert(Default::default());
                    for (o, v) in st.1.iter_mut().zip(list()) {
                        *o = ms(v);
                    }
                }
                "monitor" => s.monitor = value.parse::<u32>().ok().map(|m| m & monitor::ALL),
                "listen" => s.listen_pfl = value == "1",
                "cascade" => s.cascade = value == "1",
                "flip" => s.flip = value == "1",
                _ => {}
            }
        }
        s
    }

    /// The cascade's input ports: the coaxial input, or CH 13/14's jacks when flipped.
    pub fn cascade_port(&self) -> i32 {
        if self.flip {
            CH13_PORT
        } else {
            DIGITAL_IN_PORT
        }
    }

    /// The monitor SOURCE indexes the switches select, in the page's order.
    pub fn monitor_sources(&self, mask: u32) -> Vec<i32> {
        let mut out = Vec::new();
        if mask & monitor::STEREO != 0 {
            out.push(monitor_source_index(StripKind::Main, 0));
        }
        if mask & monitor::CASCADE != 0 {
            out.push(PORT_SOURCE_BASE + self.cascade_port());
        }
        for i in 0..4 {
            if mask & 1 << (monitor::AUX + i) != 0 {
                out.push(monitor_source_index(StripKind::Bus, y01v::AUX + i as usize));
            }
        }
        for i in 0..4 {
            if mask & 1 << (monitor::BUS + i) != 0 {
                out.push(monitor_source_index(StripKind::Bus, i as usize));
            }
        }
        out
    }
}

/// Sets what the engine plays for the 01V's text: the OMNI OUTs' delays, the
/// STEREO OUT's, the cascade, the monitor's sources (the first as both paths'
/// SOURCE, the rest as extras: the phones carry the monitor's signal, p.77).
pub fn apply(e: &Engine, text: &str) {
    let s = State::from_text(text);
    let io = &e.console_io;
    for i in 0..4 {
        io.set_output_delay(OMNI_PORT + i as i32, if s.omni_on[i] { s.omni_ms[i] } else { 0.0 });
    }
    // The STEREO OUT's two sides apart: the STEREO strip's output delay, the left in its
    // own delay, the right in `delay_right`; a side switched off is undelayed.
    if let Some(main) = e.strip_at(StripKind::Main, 0) {
        match s.stereo {
            Some((on, ms)) => {
                let side = |i: usize| if on[i] { ms[i] } else { 0.0 };
                let input = &main.params.input;
                input.delay_mode.store(DELAY_MODE_MS, Relaxed);
                input.delay.store(side(0));
                main.delay_right.store(side(1));
                input.delay_on.store(on[0] || on[1], Relaxed);
            }
            None => main.delay_right.store(-1.0),
        }
    }
    // The AUX pairs: the left bus and the right of a stereo image (`Strip::pair_side`).
    for (pair, &on) in s.aux_pairs.iter().enumerate() {
        for side in 0..2 {
            if let Some(bus) = e.strip_at(StripKind::Bus, y01v::AUX + 2 * pair + side) {
                bus.pair_side.store(if on { side as u32 + 1 } else { 0 }, Relaxed);
            }
        }
    }
    io.set_cascade(s.cascade_port(), 0, s.cascade);
    io.monitor_pfl.store(s.listen_pfl, Relaxed);
    match s.monitor {
        Some(mask) => {
            let sources = s.monitor_sources(mask);
            let first = sources.first().copied().unwrap_or(-1);
            e.controls.speakers.source.store(first, Relaxed);
            e.controls.phones.source.source.store(first, Relaxed);
            io.set_monitor_sources(sources.get(1..).unwrap_or(&[]));
        }
        None => io.set_monitor_sources(&[]),
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use livedaw_engine::config::{ConsoleConfig, Counts};
    use livedaw_engine::Profile;

    fn y01v() -> Engine {
        let e = Engine::new(0);
        e.configure(&ConsoleConfig { profile: Profile::Yamaha01V, counts: Counts::Y01V });
        e
    }

    #[test]
    fn the_text_sets_the_delays_the_cascade_and_the_monitor() {
        let e = y01v();
        let groups = "y01vgroups1 0 0 0";
        apply(&e, &format!("{groups} omni=0,1,0,1 omnims=5,12.5,7,400 monitor=73 listen=1 cascade=1 flip=0"));
        let io = &e.console_io;
        assert!(io.monitor_pfl.load(Relaxed), "LISTEN at PFL");
        assert_eq!((io.output_delay(2), io.output_delay(3), io.output_delay(5)), (0.0, 12.5, 300.0));
        assert!(io.cascade_on.load(Relaxed));
        assert_eq!(io.cascade_port.load(Relaxed), DIGITAL_IN_PORT);
        // 73: STEREO OUT, AUX 2, BUS 1.
        assert_eq!(e.controls.speakers.source.load(Relaxed), monitor_source_index(StripKind::Main, 0));
        assert_eq!(e.controls.phones.source.source.load(Relaxed), monitor_source_index(StripKind::Main, 0));
        assert_eq!(io.monitor_sources[0].load(Relaxed), monitor_source_index(StripKind::Bus, y01v::AUX + 1));
        assert_eq!(io.monitor_sources[1].load(Relaxed), monitor_source_index(StripKind::Bus, 0));
        assert_eq!(io.monitor_sources[2].load(Relaxed), -1);

        apply(&e, &format!("{groups} monitor=2 flip=1"));
        assert!(!io.monitor_pfl.load(Relaxed), "AFL");
        assert_eq!(io.output_delay(3), 0.0);
        assert!(!io.cascade_on.load(Relaxed));
        assert_eq!(e.controls.speakers.source.load(Relaxed), PORT_SOURCE_BASE + CH13_PORT, "ST CASCADE IN, flipped");

        // An older show's text: the monitor as the show has it.
        e.controls.speakers.source.store(7, Relaxed);
        apply(&e, groups);
        assert_eq!(e.controls.speakers.source.load(Relaxed), 7);
        assert_eq!(io.monitor_sources[0].load(Relaxed), -1);
    }

    #[test]
    fn the_aux_pairs_make_their_buses_a_pair() {
        let e = y01v();
        let side = |aux: usize| e.strip_at(StripKind::Bus, y01v::AUX + aux).unwrap().pair_side.load(Relaxed);
        // 34 group numbers, the six channel pairs, then AUX 1/2 on, AUX 3/4 off, the BUS pairs.
        let groups = |a: u8, b: u8| format!("y01vgroups1 {}{a} {b} 0 0", "0 ".repeat(40));
        apply(&e, &groups(1, 0));
        assert_eq!(State::from_text(&groups(1, 0)).aux_pairs, [true, false]);
        assert_eq!([side(0), side(1), side(2), side(3)], [1, 2, 0, 0]);
        apply(&e, &groups(0, 1));
        assert_eq!([side(0), side(1), side(2), side(3)], [0, 0, 1, 2]);
        // A short or foreign text: no pairs.
        assert_eq!(State::from_text("y01vgroups1 1 1").aux_pairs, [false, false]);
        assert_eq!(State::from_text(&groups(1, 1).replace("y01vgroups1", "x")).aux_pairs, [false, false]);
    }

    #[test]
    fn the_stereo_outs_sides_delay_apart() {
        let e = y01v();
        let main = e.strip_at(StripKind::Main, 0).unwrap();
        let input = &main.params.input;
        apply(&e, "y01vgroups1 st=1,1 stms=10,25.5");
        assert!(input.delay_on.load(Relaxed));
        assert_eq!((input.delay_mode.load(Relaxed), input.delay.load(), main.delay_right.load()), (DELAY_MODE_MS, 10.0, 25.5));
        // The left off: undelayed, the right on.
        apply(&e, "y01vgroups1 st=0,1 stms=10,25.5");
        assert!(input.delay_on.load(Relaxed));
        assert_eq!((input.delay.load(), main.delay_right.load()), (0.0, 25.5));
        apply(&e, "y01vgroups1 st=0,0 stms=10,999");
        assert!(!input.delay_on.load(Relaxed));
        assert_eq!(State::from_text("st=1,1 stms=10,999").stereo, Some(([true, true], [10.0, 300.0])));
        // An older show's text: the STEREO's one delay, as the show has it.
        input.delay_on.store(true, Relaxed);
        input.delay.store(40.0);
        apply(&e, "y01vgroups1 omni=0,0,0,0");
        assert_eq!((input.delay_on.load(Relaxed), input.delay.load(), main.delay_right.load()), (true, 40.0, -1.0));
    }
}
