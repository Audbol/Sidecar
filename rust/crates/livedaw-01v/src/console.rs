//! The 01V's own state beyond its strips, as the console text keeps it (shows
//! and scenes: `Engine::console_text`), and what of it the engine plays
//! (`livedaw_engine::console_io`).
//!
//! The text is the surface's: its fader and [ON] groups and pairs first (44
//! numbers after `y01vgroups1`, the surface's own), then `key=value` words:
//!
//! * `omni=1,0,0,0` and `omnims=12.5,0,0,0`: OMNI OUT 1-4's delays, on and in
//!   ms (DELAY page 4, p.117);
//! * `monitor=<bits>`: MONITOR SETUP's SOURCE switches (p.78), several at once:
//!   bit 0 STEREO OUT, 1 ST CASCADE IN, 2-5 AUX 1-4, 6-9 BUS 1-4;
//! * `cascade=1`: STEREO CASCADE's ON/OFF (PAN/ROUT page 4, p.213), and
//!   `flip=1` its FLIP (the analog CH 13/14 jacks onto the stereo bus, the
//!   coaxial input onto CH 13/14).
//!
//! A word the text lacks (an older show) leaves that part alone: no delays,
//! no cascade, the monitor's SOURCE as the show has it.

use livedaw_engine::params::{monitor_source_index, PORT_SOURCE_BASE};
use livedaw_engine::profile::y01v;
use livedaw_engine::{Engine, StripKind};
use std::sync::atomic::Ordering::Relaxed;

/// OMNI OUT 1's output port (`livedaw_engine::profile`'s 01V output patch).
pub const OMNI_PORT: i32 = 2;
/// The input ports of CH 13/14's jacks and of the coaxial DIGITAL STEREO IN.
pub const CH13_PORT: i32 = 12;
pub const DIGITAL_IN_PORT: i32 = 26;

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
    /// None: the text doesn't say.
    pub monitor: Option<u32>,
    pub cascade: bool,
    pub flip: bool,
}

impl State {
    pub fn from_text(text: &str) -> State {
        let mut s = State::default();
        for word in text.split_whitespace() {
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
                        *o = v.parse::<f32>().ok().filter(|x| x.is_finite()).unwrap_or(0.0).clamp(0.0, 300.0);
                    }
                }
                "monitor" => s.monitor = value.parse::<u32>().ok().map(|m| m & monitor::ALL),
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
/// cascade, the monitor's sources (the first as both paths' SOURCE, the rest
/// as extras: the phones carry the monitor's signal, p.77).
pub fn apply(e: &Engine, text: &str) {
    let s = State::from_text(text);
    let io = &e.console_io;
    for i in 0..4 {
        io.set_output_delay(OMNI_PORT + i as i32, if s.omni_on[i] { s.omni_ms[i] } else { 0.0 });
    }
    io.set_cascade(s.cascade_port(), 0, s.cascade);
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
        apply(&e, &format!("{groups} omni=0,1,0,1 omnims=5,12.5,7,400 monitor=73 cascade=1 flip=0"));
        let io = &e.console_io;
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
        assert_eq!(io.output_delay(3), 0.0);
        assert!(!io.cascade_on.load(Relaxed));
        assert_eq!(e.controls.speakers.source.load(Relaxed), PORT_SOURCE_BASE + CH13_PORT, "ST CASCADE IN, flipped");

        // An older show's text: the monitor as the show has it.
        e.controls.speakers.source.store(7, Relaxed);
        apply(&e, groups);
        assert_eq!(e.controls.speakers.source.load(Relaxed), 7);
        assert_eq!(io.monitor_sources[0].load(Relaxed), -1);
    }
}
