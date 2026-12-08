//! CH COPY (VIEW page 3, Owner's Manual p.59): copies one input channel's
//! settings onto another, or swaps two channels', by CATEGORY. The channels
//! are CH 1-12, 13/14 and 15/16 (`params`' strips 0-13).
//!
//! What each category takes is Sidecar's reading (the manual names them only):
//! ALL everything a scene holds of a channel (fader, ON, pan, ATT, the
//! switches, delay, routing, EQ, dynamics, the sends); EQ the EQ with its ON,
//! HPF and LPF and the ATT of its page; DELAY the delay with its ON, MIX and
//! FB.GAIN (the engine's, not in the edit buffer's bytes); DYNAMICS
//! the processor with its type and ON; FADER the fader. A pan goes only
//! between channels of a kind (mono or stereo: a stereo channel's two pans
//! have no mono counterpart).

use crate::params::{self, common, dyn_address, eq_address, is_stereo_input, send_address, DYN_LEN, STEREO_CH};
use livedaw_engine::{Engine, StripKind};

/// The channels it works on: CH 1-12, 13/14, 15/16.
pub const CHANNELS: usize = STEREO_CH + 2;

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Category {
    All = 0,
    Eq = 1,
    Delay = 2,
    Dynamics = 3,
    Fader = 4,
}

impl Category {
    pub fn of(i: i32) -> Option<Category> {
        Some(match i {
            0 => Category::All,
            1 => Category::Eq,
            2 => Category::Delay,
            3 => Category::Dynamics,
            4 => Category::Fader,
            _ => return None,
        })
    }
}

/// The switches byte's bits (`params`): phase, delay on, EQ on, dynamics on, to ST, HPF, LPF.
const DELAY_ON: u8 = 1 << 1;
const EQ_BITS: u8 = 1 << 2 | 1 << 5 | 1 << 6;
const DYN_ON: u8 = 1 << 3;

/// Channel `s`'s (address, mask) pairs for `what`, in the order they're set (a
/// dynamics type before its parameters; the switches after the EQ's bands).
fn fields(s: usize, what: Category, other: usize) -> Vec<(usize, u8)> {
    let mut out = Vec::new();
    let all = what == Category::All;
    if all || what == Category::Fader {
        out.push((common(s, 0), 0xff));
    }
    if all {
        out.push((common(s, 1), 0xff));
        if is_stereo_input(s) == is_stereo_input(other) {
            out.push((common(s, 2), 0xff));
            if is_stereo_input(s) {
                out.push((common(s, 3), 0xff));
            }
        }
        out.push((common(s, 8), 0xff));
        out.extend((0..8).filter_map(|n| send_address(s, n)).map(|a| (a, 0xff)));
    }
    if all || what == Category::Eq {
        out.push((common(s, 4), 0xff));
        if let Some(a) = eq_address(s) {
            out.extend((a..a + params::eq_len(s)).map(|a| (a, 0xff)));
        }
    }
    if all || what == Category::Delay {
        out.extend([(common(s, 6), 0xff), (common(s, 7), 0xff)]);
    }
    if all || what == Category::Dynamics {
        if let Some(a) = dyn_address(s) {
            out.extend((a..a + DYN_LEN).map(|a| (a, 0xff)));
        }
    }
    let switches = match what {
        Category::All => 0xff,
        Category::Eq => EQ_BITS,
        Category::Delay => DELAY_ON,
        Category::Dynamics => DYN_ON,
        Category::Fader => 0,
    };
    if switches != 0 {
        out.push((common(s, 5), switches));
    }
    out
}

/// What `fields` reads of channel `s` now.
fn read(c: &Engine, f: &[(usize, u8)]) -> Vec<u8> {
    f.iter().map(|&(a, _)| params::get(c, a)).collect()
}

/// Writes `values` (another channel's, field by field) into `f`'s fields, each under its mask.
fn write(c: &Engine, f: &[(usize, u8)], values: &[u8]) {
    for (&(a, mask), &v) in f.iter().zip(values) {
        let now = if mask == 0xff { 0 } else { params::get(c, a) & !mask };
        params::set(c, a, now | v & mask);
    }
}

/// Channel `s`'s delay MIX and FB.GAIN (none for another category).
fn delay_extras(c: &Engine, s: usize, what: Category) -> Option<[f32; 2]> {
    if !matches!(what, Category::All | Category::Delay) {
        return None;
    }
    let p = c.strip_at(StripKind::Channel, s)?;
    Some([p.params.input.delay_mix.load(), p.params.input.delay_fb.load()])
}

fn set_delay_extras(c: &Engine, s: usize, v: Option<[f32; 2]>) {
    if let (Some([mix, fb]), Some(p)) = (v, c.strip_at(StripKind::Channel, s)) {
        p.params.input.delay_mix.store(mix);
        p.params.input.delay_fb.store(fb);
    }
}

/// Copies channel `from`'s `what` onto channel `to`. False for a channel out of range.
pub fn copy(c: &Engine, from: usize, to: usize, what: Category) -> bool {
    if from >= CHANNELS || to >= CHANNELS {
        return false;
    }
    if from != to {
        let values = read(c, &fields(from, what, to));
        write(c, &fields(to, what, from), &values);
        set_delay_extras(c, to, delay_extras(c, from, what));
    }
    true
}

/// Swaps channels `a`' and `b`'s `what`.
pub fn swap(c: &Engine, a: usize, b: usize, what: Category) -> bool {
    if a >= CHANNELS || b >= CHANNELS {
        return false;
    }
    if a != b {
        let (fa, fb) = (fields(a, what, b), fields(b, what, a));
        let (va, vb) = (read(c, &fa), read(c, &fb));
        write(c, &fb, &va);
        write(c, &fa, &vb);
        let (xa, xb) = (delay_extras(c, a, what), delay_extras(c, b, what));
        set_delay_extras(c, b, xa);
        set_delay_extras(c, a, xb);
    }
    true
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
    fn a_category_copies_only_its_own() {
        let e = y01v();
        let eq = eq_address(0).unwrap();
        params::set(&e, common(0, 0), 90); // CH1's fader
        params::set(&e, eq + 1, 50); // its LOW G
        params::set(&e, common(0, 5), 0b0000_0110); // delay on, EQ on
        params::set(&e, common(0, 7), 33);
        params::set(&e, dyn_address(0).unwrap(), 4); // a gate
        params::set(&e, common(3, 5), 0b0000_0001); // CH4: phase
        let input = |s: usize| e.strip_at(StripKind::Channel, s).unwrap();
        input(0).params.input.delay_mix.store(-50.0);
        input(0).params.input.delay_fb.store(30.0);
        assert!(copy(&e, 0, 3, Category::Eq));
        assert_eq!(input(3).params.input.delay_fb.load(), 0.0, "not the delay's FB.GAIN");
        assert_eq!(params::get(&e, eq_address(3).unwrap() + 1), 50);
        assert_eq!(params::get(&e, common(3, 5)), 0b0000_0101, "EQ on, the phase kept, no delay");
        assert_ne!(params::get(&e, common(3, 0)), 90, "not the fader");
        assert!(copy(&e, 0, 3, Category::Delay));
        assert_eq!((params::get(&e, common(3, 7)), params::get(&e, common(3, 5)) & DELAY_ON), (33, DELAY_ON));
        let x = &input(3).params.input;
        assert_eq!((x.delay_mix.load(), x.delay_fb.load()), (-50.0, 30.0), "MIX and FB.GAIN with it");
        assert!(copy(&e, 0, 3, Category::Fader));
        assert_eq!(params::get(&e, common(3, 0)), 90);
        assert_ne!(params::get(&e, dyn_address(3).unwrap()), 4);
        assert!(copy(&e, 0, 3, Category::Dynamics));
        assert_eq!(params::get(&e, dyn_address(3).unwrap()), 4);
        assert!(!copy(&e, 0, CHANNELS, Category::All));
    }

    #[test]
    fn all_and_swap() {
        let e = y01v();
        params::set(&e, common(1, 0), 70);
        params::set(&e, common(1, 2), 4); // CH2 pan L12
        params::set(&e, send_address(1, 4).unwrap(), 99);
        params::set(&e, common(STEREO_CH, 2), 6);
        assert!(copy(&e, 1, 5, Category::All));
        assert_eq!((params::get(&e, common(5, 0)), params::get(&e, common(5, 2))), (70, 4));
        assert_eq!(params::get(&e, send_address(5, 4).unwrap()), 99);
        // Mono onto stereo: the pans stay.
        assert!(copy(&e, 1, STEREO_CH, Category::All));
        assert_eq!((params::get(&e, common(STEREO_CH, 0)), params::get(&e, common(STEREO_CH, 2))), (70, 6));

        params::set(&e, common(7, 0), 20);
        let before = (params::bytes(&e)[common(1, 0)], params::bytes(&e)[common(7, 0)]);
        assert!(swap(&e, 1, 7, Category::Fader));
        assert_eq!((params::get(&e, common(1, 0)), params::get(&e, common(7, 0))), (before.1, before.0));
    }
}
