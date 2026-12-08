//! The 01V's libraries (Owner's Manual pp.67-74, 130-135, 163, 173-182).
//!
//! * EQ and dynamics: 80 programs each, 1-40 the presets (read only), 41-80
//!   the user's. A program is a model of `livedaw_dsp::y02r` (the 01V's EQ and
//!   dynamics are the 02R's: the same bands, frequencies and types) and its
//!   values in the model's order and units. The presets are the manual's
//!   tables, put in as values; their titles are the 01V's own list's. The EQ
//!   library fits the 4-band EQs only (CH 1-16, the returns, AUX 1-4, STEREO:
//!   p.67); the dynamics library every dynamics processor (CH 1-16, AUX 1-4,
//!   STEREO).
//! * Effects: 99 programs, 1-42 the presets (the 01V's effect types at their
//!   initial values, in its list's order: [`effect_preset`]), 43-99 the user's,
//!   kept here so that the console's memory is in one place. The surface lists
//!   them; MIDI recalls, stores and dumps them by these numbers.
//!
//! The libraries are the console's memory, not a scene's (p.184): Sidecar
//! keeps them in the app's settings, as [`Library::text`].

use crate::params::{self, strip_name};
use livedaw_02r::console::EQ_IDS;
use livedaw_dsp::model::{ModelSpec, ParamKind};
use livedaw_dsp::y02r::{DYN_MODELS, EQ_MODEL, FILTER, Q_VALUES, SHELF};
use livedaw_engine::{Engine, Strip};
use livedaw_promix::console::{param_step, step_param};
use std::collections::BTreeMap;
use std::sync::{Arc, LazyLock};

/// The EQ and dynamics presets, 1-40.
pub const PRESETS: u8 = 40;
/// The EQ and dynamics libraries' last program, and the effects'.
pub const LAST: u8 = 80;
pub const FX_LAST: u8 = 99;
/// A program's title: 12 characters (the bulk dumps' title, p.287).
pub const TITLE: usize = 12;
/// The effects library's presets, 1-42 (p.134; the user's are 43-99).
pub const FX_PRESETS: u8 = 42;

/// Effects preset `number`'s type (1-42): the 01V's types in its list's order
/// (`livedaw_dsp::y01v::fx::FX_MODELS` after NONE and EXT).
pub fn effect_preset(number: u8) -> Option<&'static ModelSpec> {
    use livedaw_dsp::y01v::fx::FX_MODELS;
    (1..=FX_PRESETS).contains(&number).then(|| &FX_MODELS[number as usize + 1])
}

/// The effects preset number of type `token` (1-42), if it is one of the 01V's.
pub fn effect_number(token: &str) -> Option<u8> {
    (1..=FX_PRESETS).find(|&n| effect_preset(n).is_some_and(|m| m.token == token))
}

/// A type only Effect 2 runs (p.134: HQ.PITCH and FREEZE; the dual pitch too, as the
/// surface has it, p.119), so a program of it recalls only there.
pub fn effect2_only(token: &str) -> bool {
    matches!(token, "O1HQP" | "O1DUALP" | "O1FRZ")
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Kind {
    Eq = 0,
    Dynamics = 1,
    Effect = 2,
}

impl Kind {
    pub fn of(i: i32) -> Option<Kind> {
        Some(match i {
            0 => Kind::Eq,
            1 => Kind::Dynamics,
            2 => Kind::Effect,
            _ => return None,
        })
    }

    /// Its last program.
    pub fn last(self) -> u8 {
        if self == Kind::Effect {
            FX_LAST
        } else {
            LAST
        }
    }

    /// Its read-only presets here (the effects' are the surface's).
    pub fn presets(self) -> u8 {
        if self == Kind::Effect {
            0
        } else {
            PRESETS
        }
    }
}

/// A program: its title, its model's token and its values (the model's order and units).
#[derive(Clone, Debug, PartialEq)]
pub struct Program {
    pub title: String,
    pub token: String,
    pub values: Vec<f32>,
}

fn title_of(s: &str) -> String {
    s.chars().filter(|c| *c != '|' && *c != '\n' && *c != '\r').take(TITLE).collect()
}

fn nearest(table: &[f32], v: f32) -> usize {
    table.iter().enumerate().min_by(|a, b| (a.1 - v).abs().total_cmp(&(b.1 - v).abs())).map_or(0, |(i, _)| i)
}

/// A program of `spec` on its defaults with `set` (id, value) over them: a `Values`
/// parameter takes the nearest of its values (an index), the rest as they are.
fn program_of(spec: &ModelSpec, title: &str, set: &[(&str, f32)]) -> Program {
    let mut values: Vec<f32> = spec.params.iter().map(|p| p.default).collect();
    for &(id, v) in set {
        let i = spec.param_index(id).unwrap_or_else(|| panic!("{} has no {id}", spec.token));
        values[i] = match spec.params[i].kind {
            ParamKind::Values(table) => nearest(table, v) as f32,
            _ => v,
        };
    }
    Program { title: title_of(title), token: spec.token.into(), values }
}

// ---- the EQ presets ----------------------------------------------------------------------

#[derive(Clone, Copy)]
enum Band {
    /// Peaking: Q, frequency (Hz), gain (dB).
    Pk(f32, f32, f32),
    /// LOW's low shelf, HIGH's high shelf: frequency, gain.
    Sh(f32, f32),
    /// HIGH's LPF at a frequency, on.
    Lpf(f32),
}
use Band::{Lpf, Pk, Sh};

/// pp.71-74, in the 01V's list order and titles (p.67).
const EQ_PRESETS: [(&str, [Band; 4]); 40] = [
    ("Bass Drum 1", [Pk(1.2, 99.0, 3.5), Pk(10.0, 265.0, -3.5), Pk(0.9, 1050.0, 0.0), Sh(5330.0, 4.0)]),
    ("Bass Drum 2", [Pk(1.4, 79.0, 8.0), Pk(4.5, 397.0, -7.0), Pk(2.2, 2520.0, 6.0), Lpf(12600.0)]),
    ("Snare Drum 1", [Pk(1.2, 132.0, -0.5), Pk(4.5, 1000.0, 0.0), Pk(0.11, 3170.0, 3.0), Sh(5040.0, 4.5)]),
    ("Snare Drum 2", [Sh(177.0, 1.5), Pk(10.0, 334.0, -8.5), Pk(0.7, 2370.0, 2.5), Pk(0.1, 4000.0, 4.0)]),
    ("Tom-tom 1", [Pk(1.4, 210.0, 2.0), Pk(10.0, 667.0, -7.5), Pk(1.2, 4490.0, 2.0), Pk(0.28, 6350.0, 1.0)]),
    ("Cymbal", [Sh(105.0, -2.0), Pk(8.0, 420.0, 0.0), Pk(0.9, 1050.0, 0.0), Sh(13400.0, 3.0)]),
    ("High Hat", [Sh(94.0, -4.0), Pk(0.5, 420.0, -2.5), Pk(1.0, 2820.0, 1.0), Sh(7550.0, 0.5)]),
    ("Percussion", [Sh(99.0, -4.5), Pk(4.5, 397.0, 0.0), Pk(0.56, 2820.0, 2.0), Sh(16900.0, 0.0)]),
    ("E.Bass 1", [Sh(35.0, -7.5), Pk(5.0, 111.0, 4.5), Pk(4.5, 2000.0, 2.5), Sh(4000.0, 0.0)]),
    ("E.Bass 2", [Pk(0.1, 111.0, 3.0), Pk(5.0, 111.0, 0.0), Pk(6.3, 2240.0, 2.5), Sh(4000.0, 0.5)]),
    ("Syn.Bass 1", [Pk(0.1, 83.0, 3.5), Pk(8.0, 944.0, 8.5), Pk(4.5, 4000.0, 0.0), Sh(12600.0, 0.0)]),
    ("Syn.Bass 2", [Pk(1.6, 125.0, 2.5), Pk(8.0, 177.0, 0.0), Pk(2.2, 1120.0, 1.5), Sh(12600.0, 0.0)]),
    ("Piano 1", [Sh(94.0, -6.0), Pk(8.0, 944.0, 0.0), Pk(0.9, 3170.0, 2.0), Sh(7550.0, 4.0)]),
    ("Piano 2", [Pk(5.6, 223.0, 3.5), Pk(10.0, 595.0, -8.5), Pk(0.7, 3170.0, 1.5), Sh(5330.0, 3.0)]),
    ("E.G.Clean", [Pk(0.18, 265.0, 2.0), Pk(10.0, 397.0, -5.5), Pk(6.3, 1330.0, 0.5), Sh(4490.0, 2.5)]),
    ("E.G.Crunch 1", [Pk(8.0, 140.0, 4.5), Pk(4.5, 1000.0, 0.0), Pk(0.63, 1880.0, 4.0), Pk(9.0, 5650.0, 2.0)]),
    ("E.G.Crunch 2", [Pk(8.0, 125.0, 2.5), Pk(0.4, 445.0, 1.5), Pk(0.16, 3360.0, 2.5), Sh(19000.0, 0.0)]),
    ("E.G.Dist. 1", [Sh(354.0, 5.0), Pk(9.0, 944.0, 0.0), Pk(10.0, 3360.0, 3.5), Sh(12600.0, 0.0)]),
    ("E.G.Dist. 2", [Sh(315.0, 6.0), Pk(10.0, 1050.0, -8.5), Pk(4.0, 4230.0, 4.5), Sh(12600.0, 4.0)]),
    ("A.G.Stroke 1", [Pk(0.9, 105.0, -2.0), Pk(4.5, 1000.0, 0.0), Pk(3.5, 1880.0, 1.0), Sh(5330.0, 4.0)]),
    ("A.G.Stroke 2", [Sh(297.0, -3.5), Pk(9.0, 749.0, -2.0), Pk(4.5, 2000.0, 0.0), Sh(3560.0, 2.0)]),
    ("A.G.Arpeg. 1", [Sh(223.0, -0.5), Pk(4.5, 1000.0, 0.0), Pk(4.5, 4000.0, 0.0), Pk(0.12, 6720.0, 2.0)]),
    ("A.G.Arpeg. 2", [Sh(177.0, 0.0), Pk(7.0, 354.0, -5.5), Pk(4.5, 4000.0, 0.0), Sh(4230.0, 4.0)]),
    ("Brass Sec.", [Pk(2.8, 88.0, -2.0), Pk(2.0, 841.0, -1.0), Pk(0.7, 2110.0, 1.5), Pk(7.0, 4490.0, 3.0)]),
    ("Male Vocal 1", [Pk(0.11, 187.0, -0.5), Pk(4.5, 1000.0, 0.0), Pk(0.56, 2000.0, 2.0), Pk(0.11, 6720.0, 3.5)]),
    ("Male Vocal 2", [Pk(0.11, 167.0, 2.0), Pk(10.0, 236.0, -5.0), Pk(5.6, 2670.0, -2.5), Sh(6720.0, 4.0)]),
    ("Female Vo. 1", [Pk(0.18, 118.0, -1.0), Pk(0.45, 397.0, 1.0), Pk(0.56, 2670.0, 1.5), Pk(0.14, 5990.0, 2.0)]),
    ("Female Vo. 2", [Sh(111.0, -7.0), Pk(0.16, 334.0, 1.5), Pk(0.2, 2000.0, 1.5), Sh(6720.0, 2.5)]),
    ("Chorus&Harmo", [Pk(2.8, 88.0, -2.0), Pk(2.0, 841.0, -1.0), Pk(0.7, 2110.0, 1.5), Pk(7.0, 4490.0, 3.0)]),
    ("Total EQ 1", [Pk(7.0, 94.0, -0.5), Pk(2.2, 944.0, 0.0), Pk(5.6, 2110.0, 3.0), Sh(16000.0, 6.5)]),
    ("Total EQ 2", [Pk(7.0, 94.0, 4.0), Pk(2.8, 749.0, 1.5), Pk(5.6, 1780.0, 2.0), Sh(17900.0, 6.0)]),
    ("Total EQ 3", [Sh(66.0, 1.5), Pk(0.28, 841.0, 0.5), Pk(0.7, 1880.0, 2.0), Sh(15100.0, 4.0)]),
    ("Bass Drum 3", [Pk(2.0, 118.0, 3.5), Pk(10.0, 315.0, -10.0), Pk(0.4, 4230.0, 3.5), Pk(0.4, 20100.0, 0.0)]),
    ("Snare Drum 3", [Sh(223.0, 0.0), Pk(4.5, 561.0, 2.0), Pk(2.8, 4230.0, 3.5), Pk(0.1, 4000.0, 0.0)]),
    ("Tom-tom 2", [Sh(88.0, -9.0), Pk(4.5, 210.0, 1.5), Pk(1.2, 5330.0, 2.0), Sh(16900.0, 0.0)]),
    ("Piano 3", [Pk(8.0, 99.0, 4.5), Pk(10.0, 472.0, -13.0), Pk(9.0, 2370.0, 4.5), Sh(10000.0, 2.5)]),
    ("Piano Low", [Pk(10.0, 187.0, -5.5), Pk(6.3, 397.0, 1.5), Pk(2.2, 6720.0, 6.0), Sh(12600.0, 0.0)]),
    ("Piano High", [Pk(10.0, 187.0, -5.5), Pk(6.3, 397.0, 1.5), Pk(2.2, 6720.0, 5.0), Pk(0.1, 5650.0, 3.0)]),
    ("Fine-EQ Cass", [Sh(74.0, -1.5), Pk(4.5, 1000.0, -18.0), Pk(1.8, 4000.0, 1.0), Sh(12600.0, 3.0)]),
    ("Narrator", [Pk(4.0, 105.0, -4.0), Pk(7.0, 707.0, -1.0), Pk(0.63, 2520.0, 2.0), Sh(10000.0, 0.0)]),
];

fn eq_preset(title: &str, bands: &[Band; 4]) -> Program {
    let ids = [("lf", "lg", "lq"), ("lmf", "lmg", "lmq"), ("hmf", "hmg", "hmq"), ("hf", "hg", "hq")];
    let mut set = Vec::new();
    for (band, (f_id, g_id, q_id)) in bands.iter().zip(ids) {
        let (f, g, q) = match *band {
            Pk(q, f, g) => (f, g, nearest(&Q_VALUES, q) as f32),
            Sh(f, g) => (f, g, SHELF),
            Lpf(f) => (f, 0.0, FILTER),
        };
        set.extend([(f_id, f), (g_id, g), (q_id, q)]);
    }
    // A band set to HPF or LPF is on (its G row, p.71).
    set.extend([("hpf", 1.0), ("lpf", 1.0)]);
    program_of(&EQ_MODEL, title, &set)
}

// ---- the dynamics presets --------------------------------------------------------------

/// pp.177-181, in the 01V's list order and titles (p.163): the type's token and its
/// values in order: COMP / EXPAND threshold, ratio, attack, out gain, knee (0 hard),
/// release (ms); COMPAND-H / -S threshold, ratio, attack, out gain, width, release;
/// GATE / DUCKING threshold, range, attack, hold (ms), decay (ms). Times as printed
/// (at 44.1 kHz), on the nearest of Sidecar's steps; ratio oo is 1000.
const DYN_PRESETS: [(&str, &str, [f32; 6]); 40] = [
    ("Comp", "Y2CMP", [-8.0, 2.5, 60.0, 0.0, 2.0, 250.0]),
    ("Gate", "Y2GAT", [-26.0, -56.0, 0.0, 2.56, 331.0, 0.0]),
    ("Expand", "Y2EXP", [-23.0, 1.7, 1.0, 3.5, 2.0, 70.0]),
    ("Ducking", "Y2DUK", [-19.0, -22.0, 93.0, 1200.0, 6320.0, 0.0]),
    ("Compander(H)", "Y2CPH", [-10.0, 3.5, 1.0, 0.0, 6.0, 250.0]),
    ("Compander(S)", "Y2CPS", [-8.0, 4.0, 25.0, 0.0, 24.0, 180.0]),
    ("A.Dr.BD", "Y2CMP", [-24.0, 3.0, 9.0, 5.5, 2.0, 58.0]),
    ("A.Dr.BD", "Y2GAT", [-11.0, -53.0, 0.0, 1.93, 400.0, 0.0]),
    ("A.Dr.BD", "Y2CPH", [-11.0, 3.5, 1.0, -1.5, 7.0, 192.0]),
    ("A.Dr.SN", "Y2CMP", [-17.0, 2.5, 8.0, 3.5, 2.0, 12.0]),
    ("A.Dr.SN", "Y2EXP", [-23.0, 2.0, 0.0, 0.5, 2.0, 151.0]),
    ("A.Dr.SN", "Y2GAT", [-8.0, -23.0, 1.0, 0.63, 238.0, 0.0]),
    ("A.Dr.SN", "Y2CPS", [-8.0, 1.7, 11.0, 0.0, 10.0, 128.0]),
    ("A.Dr.Tom", "Y2EXP", [-20.0, 2.0, 2.0, 5.0, 2.0, 749.0]),
    ("A.Dr.OverTop", "Y2CPS", [-24.0, 2.0, 38.0, -3.5, 54.0, 842.0]),
    ("E.B.Finger", "Y2CMP", [-12.0, 2.0, 15.0, 4.5, 2.0, 470.0]),
    ("E.B.Slap", "Y2CMP", [-12.0, 1.7, 6.0, 4.0, 0.0, 133.0]),
    ("Syn.Bass", "Y2CMP", [-10.0, 3.5, 9.0, 3.0, 0.0, 250.0]),
    ("Piano1", "Y2CMP", [-9.0, 2.5, 17.0, 1.0, 0.0, 238.0]),
    ("Piano2", "Y2CMP", [-18.0, 3.5, 7.0, 6.0, 2.0, 174.0]),
    ("E.Guitar", "Y2CMP", [-8.0, 3.5, 7.0, 2.5, 4.0, 261.0]),
    ("A.Guitar", "Y2CMP", [-10.0, 2.5, 5.0, 1.5, 2.0, 238.0]),
    ("Strings1", "Y2CMP", [-11.0, 2.0, 33.0, 1.5, 2.0, 749.0]),
    ("Strings2", "Y2CMP", [-12.0, 1.5, 93.0, 1.5, 4.0, 1350.0]),
    ("Strings3", "Y2CMP", [-17.0, 1.5, 76.0, 2.5, 2.0, 186.0]),
    ("BrassSection", "Y2CMP", [-18.0, 1.7, 18.0, 4.0, 1.0, 226.0]),
    ("Syn.Pad", "Y2CMP", [-13.0, 2.0, 58.0, 2.0, 1.0, 238.0]),
    ("SamplingPerc", "Y2CPS", [-18.0, 1.7, 8.0, -2.5, 18.0, 238.0]),
    ("Sampling BD", "Y2CMP", [-14.0, 2.0, 2.0, 3.5, 4.0, 35.0]),
    ("Sampling SN", "Y2CMP", [-18.0, 4.0, 8.0, 8.0, 0.0, 354.0]),
    ("Hip Comp", "Y2CPS", [-23.0, 20.0, 15.0, 0.0, 15.0, 163.0]),
    ("Solo Vocal1", "Y2CMP", [-20.0, 2.5, 31.0, 2.0, 1.0, 342.0]),
    ("Solo Vocal2", "Y2CMP", [-8.0, 2.5, 26.0, 1.5, 3.0, 331.0]),
    ("Chorus", "Y2CMP", [-9.0, 1.7, 39.0, 2.5, 2.0, 226.0]),
    ("Click Erase", "Y2EXP", [-33.0, 2.0, 1.0, 2.0, 2.0, 284.0]),
    ("Announcer", "Y2CPH", [-14.0, 2.5, 1.0, -2.5, 18.0, 180.0]),
    ("Limiter1", "Y2CPS", [-9.0, 3.0, 20.0, -3.0, 90.0, 3900.0]),
    ("Limiter2", "Y2CMP", [0.0, 1000.0, 0.0, 0.0, 0.0, 319.0]),
    ("Total Comp1", "Y2CMP", [-18.0, 3.5, 94.0, 2.5, 0.0, 447.0]),
    ("Total Comp2", "Y2CMP", [-16.0, 6.0, 11.0, 6.0, 1.0, 180.0]),
];

fn dyn_spec(token: &str) -> Option<&'static ModelSpec> {
    DYN_MODELS.iter().find(|m| m.token == token)
}

fn dyn_preset(title: &str, token: &str, v: &[f32; 6]) -> Program {
    let spec = dyn_spec(token).expect("an 01V dynamics type");
    let set: Vec<(&str, f32)> = spec.params.iter().zip(v).map(|(p, &x)| (p.id, x)).collect();
    program_of(spec, title, &set)
}

static PRESET_PROGRAMS: LazyLock<[Vec<Program>; 2]> = LazyLock::new(|| {
    [EQ_PRESETS.iter().map(|(t, b)| eq_preset(t, b)).collect(), DYN_PRESETS.iter().map(|(t, k, v)| dyn_preset(t, k, v)).collect()]
});

/// Preset `number` (1-40) of the EQ or dynamics library.
pub fn preset(kind: Kind, number: u8) -> Option<&'static Program> {
    if kind == Kind::Effect || !(1..=PRESETS).contains(&number) {
        return None;
    }
    PRESET_PROGRAMS[kind as usize].get(number as usize - 1)
}

// ---- the library ---------------------------------------------------------------------------

/// The user programs of the three libraries, by number.
#[derive(Clone, Debug, Default, PartialEq)]
pub struct Library {
    user: [BTreeMap<u8, Program>; 3],
}

impl Library {
    /// Program `number` (1-based): a preset, a user program, or none.
    pub fn program(&self, kind: Kind, number: u8) -> Option<Program> {
        preset(kind, number).cloned().or_else(|| self.user[kind as usize].get(&number).cloned())
    }

    /// Whether `number` can be written: a user program's number.
    pub fn writable(kind: Kind, number: u8) -> bool {
        number > kind.presets() && number >= 1 && number <= kind.last()
    }

    /// Stores into user program `number`; false on a preset or out of range.
    pub fn store(&mut self, kind: Kind, number: u8, mut p: Program) -> bool {
        if !Self::writable(kind, number) {
            return false;
        }
        p.title = title_of(&p.title);
        self.user[kind as usize].insert(number, p);
        true
    }

    /// Retitles user program `number` (one that holds a program).
    pub fn set_title(&mut self, kind: Kind, number: u8, title: &str) -> bool {
        match self.user[kind as usize].get_mut(&number) {
            Some(p) if Self::writable(kind, number) => {
                p.title = title_of(title);
                true
            }
            _ => false,
        }
    }

    /// The user programs as lines `kind|number|token|v;v;...|title`.
    pub fn text(&self) -> String {
        let mut lines = Vec::new();
        for (k, list) in self.user.iter().enumerate() {
            for (n, p) in list {
                let values: Vec<String> = p.values.iter().map(|v| v.to_string()).collect();
                lines.push(format!("{k}|{n}|{}|{}|{}", p.token, values.join(";"), p.title));
            }
        }
        lines.join("\n")
    }

    /// Takes [`Self::text`]'s lines (what isn't a user program's is skipped).
    pub fn set_text(&mut self, text: &str) {
        *self = Library::default();
        for line in text.lines() {
            let parts: Vec<&str> = line.splitn(5, '|').collect();
            let [k, n, token, values, title] = parts[..] else { continue };
            let (Some(kind), Ok(n)) = (k.trim().parse().ok().and_then(Kind::of), n.trim().parse::<u8>()) else { continue };
            let values = values.split(';').filter(|v| !v.is_empty()).map(|v| v.trim().parse::<f32>().unwrap_or(0.0)).collect();
            self.store(kind, n, Program { title: title.into(), token: token.into(), values });
        }
    }
}

// ---- programs on the console ------------------------------------------------------------

fn strip_of(c: &Engine, s: usize) -> Option<Arc<Strip>> {
    let (kind, n) = params::engine_ref(s)?;
    c.strip_at(kind, n)
}

/// Whether strip `s` (`params`' numbering) has a block the library fits: the 4-band EQ
/// (not CH 17-24's two bands) or a dynamics processor.
pub fn fits(c: &Engine, kind: Kind, s: usize) -> bool {
    let Some(st) = strip_of(c, s) else { return false };
    match kind {
        Kind::Eq => {
            params::eq_address(s).is_some()
                && params::eq_len(s) == 12
                && st.params.eq().model_spec().is_some_and(|m| m.token == EQ_MODEL.token)
        }
        Kind::Dynamics => params::dyn_address(s).is_some(),
        Kind::Effect => false,
    }
}

/// The 01V's name of a dynamics type, as the library page prints it.
pub fn dyn_type_name(token: &str) -> &'static str {
    match token {
        "Y2CMP" => "COMP",
        "Y2EXP" => "EXPAND",
        "Y2CPH" => "COMPAND-H",
        "Y2CPS" => "COMPAND-S",
        "Y2GAT" => "GATE",
        "Y2DUK" => "DUCKING",
        _ => "",
    }
}

/// Strip `s`'s EQ or dynamics as a program, titled `title` (empty: a default one).
pub fn capture(c: &Engine, kind: Kind, s: usize, title: &str) -> Option<Program> {
    if !fits(c, kind, s) {
        return None;
    }
    let st = strip_of(c, s)?;
    let (spec, values): (&ModelSpec, Vec<f32>) = match kind {
        Kind::Eq => {
            let eq = st.params.eq();
            let spec = eq.model_spec()?;
            (spec, eq.values.iter().take(spec.params.len()).map(|v| v.load()).collect())
        }
        Kind::Dynamics => {
            let d = st.params.dynamics();
            let spec = d.model_spec()?;
            (spec, d.values.iter().take(spec.params.len()).map(|v| v.load()).collect())
        }
        Kind::Effect => return None,
    };
    let title = if title.trim().is_empty() {
        match kind {
            Kind::Eq => format!("{} EQ", strip_name(s)),
            _ => format!("{} {}", strip_name(s), dyn_type_name(spec.token)),
        }
    } else {
        title.to_string()
    };
    Some(Program { title: title_of(&title), token: spec.token.into(), values })
}

/// Recalls a program onto strip `s`: the dynamics take its type; an EQ program goes onto
/// a 4-band EQ only. False if it doesn't fit.
pub fn recall(c: &Engine, kind: Kind, s: usize, p: &Program) -> bool {
    if !fits(c, kind, s) {
        return false;
    }
    let Some(st) = strip_of(c, s) else { return false };
    match kind {
        Kind::Eq => {
            let eq = st.params.eq();
            if eq.model_spec().is_none_or(|m| m.token != p.token) {
                return false;
            }
            for (v, &x) in eq.values.iter().zip(&p.values) {
                v.store(x);
            }
        }
        Kind::Dynamics => {
            let d = st.params.dynamics();
            let Some(model) = d.table().iter().position(|m| m.token == p.token) else { return false };
            if d.model_index() != model {
                d.set_model(model);
            }
            for (v, &x) in d.values.iter().zip(&p.values) {
                v.store(x);
            }
        }
        Kind::Effect => return false,
    }
    true
}

// ---- programs as bytes -------------------------------------------------------------------

/// A program's data bytes in a library dump (Sidecar's layout, the manual's sizes,
/// pp.287-288): EQ 12 bytes, the four bands' F, G, Q steps (a band set to HPF or LPF
/// has its ON in G, as the EQ page works it); dynamics 7, the type then its
/// parameters' steps (as a scene holds a dynamics processor).
pub fn program_bytes(kind: Kind, p: &Program) -> Option<Vec<u8>> {
    match kind {
        Kind::Eq => {
            if p.token != EQ_MODEL.token {
                return None;
            }
            let spec = &EQ_MODEL;
            let value = |id: &str| spec.param_index(id).and_then(|i| p.values.get(i).copied()).unwrap_or(0.0);
            let step = |id: &str| spec.param_index(id).map_or(0, |i| param_step(&spec.params[i], value(id)) as u8);
            let mut out = Vec::with_capacity(12);
            for (band, &[f, g, q]) in EQ_IDS.iter().enumerate() {
                let filter = value(q) == FILTER && (band == 0 || band == 3);
                out.push(step(f));
                out.push(if filter { (value(if band == 0 { "hpf" } else { "lpf" }) != 0.0) as u8 } else { step(g) });
                out.push(step(q));
            }
            Some(out)
        }
        Kind::Dynamics => {
            let t = DYN_MODELS.iter().position(|m| m.token == p.token)?;
            let spec = &DYN_MODELS[t];
            let mut out = vec![t as u8];
            out.extend(spec.params.iter().zip(&p.values).map(|(sp, &v)| param_step(sp, v) as u8));
            out.resize(params::DYN_LEN, 0);
            Some(out)
        }
        Kind::Effect => None,
    }
}

/// A program from a dump's title and data bytes (`program_bytes`' layout).
pub fn program_of_bytes(kind: Kind, title: &str, data: &[u8]) -> Option<Program> {
    match kind {
        Kind::Eq => {
            let spec = &EQ_MODEL;
            let mut values: Vec<f32> = spec.params.iter().map(|p| p.default).collect();
            let set = |values: &mut Vec<f32>, id: &str, step: u8| {
                if let Some(i) = spec.param_index(id) {
                    values[i] = step_param(&spec.params[i], step as u16);
                }
            };
            for (band, &[f, g, q]) in EQ_IDS.iter().enumerate() {
                let b = data.get(band * 3..band * 3 + 3)?;
                set(&mut values, f, b[0]);
                set(&mut values, q, b[2]);
                let filter = (band == 0 || band == 3) && spec.param_index(q).is_some_and(|i| values[i] == FILTER);
                if filter {
                    set(&mut values, if band == 0 { "hpf" } else { "lpf" }, (b[1] != 0) as u8);
                    set(&mut values, g, param_step(&spec.params[spec.param_index(g)?], 0.0) as u8);
                } else {
                    set(&mut values, g, b[1]);
                }
            }
            Some(Program { title: title_of(title), token: spec.token.into(), values })
        }
        Kind::Dynamics => {
            let spec = DYN_MODELS.get(*data.first()? as usize)?;
            let values = spec
                .params
                .iter()
                .enumerate()
                .map(|(k, sp)| step_param(sp, data.get(k + 1).copied().unwrap_or(0) as u16))
                .collect();
            Some(Program { title: title_of(title), token: spec.token.into(), values })
        }
        Kind::Effect => None,
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use livedaw_dsp::y02r::{FREQS, RATIOS, RELEASES};
    use livedaw_engine::config::{ConsoleConfig, Counts};
    use livedaw_engine::Profile;

    fn y01v() -> Engine {
        let e = Engine::new(0);
        e.configure(&ConsoleConfig { profile: Profile::Yamaha01V, counts: Counts::Y01V });
        e
    }

    fn value(p: &Program, spec: &ModelSpec, id: &str) -> f32 {
        p.values[spec.param_index(id).unwrap()]
    }

    #[test]
    fn the_presets_are_the_manuals() {
        let bd1 = preset(Kind::Eq, 1).unwrap();
        assert_eq!(bd1.title, "Bass Drum 1");
        assert!((FREQS[value(bd1, &EQ_MODEL, "lf") as usize] - 99.0).abs() < 2.0);
        assert_eq!(value(bd1, &EQ_MODEL, "lg"), 3.5);
        assert_eq!(Q_VALUES[value(bd1, &EQ_MODEL, "lq") as usize], 1.2);
        assert_eq!(value(bd1, &EQ_MODEL, "hq"), SHELF);
        let bd2 = preset(Kind::Eq, 2).unwrap();
        assert_eq!((value(bd2, &EQ_MODEL, "hq"), value(bd2, &EQ_MODEL, "lpf")), (FILTER, 1.0), "HIGH: LPF ON");
        let cass = preset(Kind::Eq, 39).unwrap();
        assert_eq!((cass.title.as_str(), value(cass, &EQ_MODEL, "lmg")), ("Fine-EQ Cass", -18.0));
        assert_eq!(preset(Kind::Eq, 40).unwrap().title, "Narrator");
        // Every printed frequency is one of the EQ's.
        for (_, bands) in EQ_PRESETS {
            for b in bands {
                let f = match b {
                    Pk(_, f, _) | Sh(f, _) | Lpf(f) => f,
                };
                let at = FREQS[nearest(&FREQS, f)];
                assert!((at - f).abs() / f < 0.02, "{f} Hz");
            }
        }

        let comp = preset(Kind::Dynamics, 1).unwrap();
        assert_eq!((comp.title.as_str(), comp.token.as_str()), ("Comp", "Y2CMP"));
        let cmp = dyn_spec("Y2CMP").unwrap();
        assert_eq!(value(comp, cmp, "thr"), -8.0);
        assert_eq!(RATIOS[value(comp, cmp, "ratio") as usize], 2.5);
        assert!((RELEASES[value(comp, cmp, "rel") as usize] - 250.0).abs() < 5.0, "250 ms at 44.1 kHz");
        let lim = preset(Kind::Dynamics, 38).unwrap();
        assert_eq!(RATIOS[value(lim, cmp, "ratio") as usize], 1000.0, "oo");
        assert_eq!(preset(Kind::Dynamics, 4).unwrap().token, "Y2DUK");
        assert_eq!(preset(Kind::Dynamics, 40).unwrap().title, "Total Comp2");
        assert!(preset(Kind::Dynamics, 41).is_none() && preset(Kind::Effect, 1).is_none());
        for kind in [Kind::Eq, Kind::Dynamics] {
            for n in 1..=PRESETS {
                assert!(preset(kind, n).unwrap().title.len() <= TITLE);
            }
        }
    }

    #[test]
    fn user_programs_are_stored_retitled_and_kept_as_text() {
        let mut lib = Library::default();
        let p = preset(Kind::Eq, 5).unwrap().clone();
        assert!(!lib.store(Kind::Eq, 5, p.clone()), "a preset is read only");
        assert!(!lib.store(Kind::Eq, 81, p.clone()));
        assert!(lib.store(Kind::Eq, 41, Program { title: "Kick | in a very long title".into(), ..p.clone() }));
        assert_eq!(lib.program(Kind::Eq, 41).unwrap().title, "Kick  in a v");
        assert!(lib.set_title(Kind::Eq, 41, "KICK"));
        assert!(!lib.set_title(Kind::Eq, 42, "none"));
        assert!(lib.store(Kind::Effect, 50, Program { title: "Hall".into(), token: "O1HALL".into(), values: vec![1.5, 2.0] }));
        let mut back = Library::default();
        back.set_text(&lib.text());
        assert_eq!(back, lib);
        assert_eq!(back.program(Kind::Eq, 1).unwrap().title, "Bass Drum 1");
    }

    #[test]
    fn programs_recall_onto_the_blocks_they_fit() {
        let e = y01v();
        let p = preset(Kind::Dynamics, 2).unwrap(); // Gate
        assert!(recall(&e, Kind::Dynamics, 0, p));
        assert_eq!(capture(&e, Kind::Dynamics, 0, "").unwrap().values, p.values);
        assert_eq!(capture(&e, Kind::Dynamics, 0, "").unwrap().title, "CH1 GATE");
        let eq = preset(Kind::Eq, 13).unwrap();
        assert!(recall(&e, Kind::Eq, params::STEREO, eq));
        assert_eq!(capture(&e, Kind::Eq, params::STEREO, "MINE").unwrap().values, eq.values);
        assert!(!recall(&e, Kind::Eq, params::OPTION_CH, eq), "CH 17-24 have two bands");
        assert!(!recall(&e, Kind::Dynamics, params::RETURNS, p), "the returns have no dynamics");
        assert!(!fits(&e, Kind::Eq, params::BUSES));
    }

    #[test]
    fn programs_go_through_bytes() {
        for kind in [Kind::Eq, Kind::Dynamics] {
            for n in 1..=PRESETS {
                let p = preset(kind, n).unwrap();
                let bytes = program_bytes(kind, p).unwrap();
                assert_eq!(bytes.len(), if kind == Kind::Eq { 12 } else { 7 });
                let back = program_of_bytes(kind, &p.title, &bytes).unwrap();
                assert_eq!(program_bytes(kind, &back).unwrap(), bytes, "{kind:?} {n}");
                assert_eq!(back.title, p.title);
            }
        }
        let bd2 = program_bytes(Kind::Eq, preset(Kind::Eq, 2).unwrap()).unwrap();
        assert_eq!(bd2[10], 1, "LPF ON in HIGH's G");
    }
}
