//! The Automix's offline editors (V2 Owner's Manual pp.209-214), for while it
//! is stopped: the Event Job page's ERASE, COPY, MOVE/MERGE and TRIM over the
//! channels and the PARAMETERS picked between IN and OUT, and the Event Edit
//! page's list of events, which can be edited, duplicated, deleted and inserted.
//!
//! Sidecar's DM2000 Automix has the Input Channels only, so the jobs pick from
//! those; the PARAMETERS window's SURR, MATRIX, REMOTE, EFFECT and PLUG-IN
//! buttons and the list's SURR events have nothing to pick.

use super::{cue, lane, Automix, AUXES, CAPTURES, CHANNELS, MEMORIES};
use crate::tables::FADER;
use livedaw_automix::{Cue, Mix, Move, Which};
use livedaw_dsp::dm2000::{FREQS, HIGH_Q, LOW_Q, MID_Q};
use livedaw_dsp::fader::{FADER_MAX, FADER_MIN};

/// The Event Job page's jobs.
#[derive(Clone, Copy, PartialEq, Eq, Debug, Default)]
#[repr(i32)]
pub enum JobKind {
    #[default]
    Erase,
    Copy,
    /// MOVE from the current Automix, MERGE from a memory.
    MoveMerge,
    Trim,
}

impl JobKind {
    pub fn from_i32(v: i32) -> Option<Self> {
        [JobKind::Erase, JobKind::Copy, JobKind::MoveMerge, JobKind::Trim].get(usize::try_from(v).ok()?).copied()
    }
}

/// The PARAMETERS window's buttons (p.212) that pick something here.
pub mod param {
    pub const FADER: usize = 0;
    pub const ON: usize = 1;
    pub const PAN: usize = 2;
    pub const EQ: usize = 3;
    /// LIB CH, GATE, COMP and EQ: the channel library recalls.
    pub const LIB_CH: usize = 4;
    pub const LIB_GATE: usize = 5;
    pub const LIB_COMP: usize = 6;
    pub const LIB_EQ: usize = 7;
    pub const SCENE: usize = 8;
    /// FX LIB 1-8: each effects processor's library recalls.
    pub const FX_LIB: usize = 9;
    /// AUX 1-12's levels, then their ONs.
    pub const AUX: usize = FX_LIB + 8;
    pub const AUX_ON: usize = AUX + super::AUXES;
    pub const COUNT: usize = AUX_ON + super::AUXES;
}

/// The PARAMETERS button that picks lane `l`.
pub fn param_of_lane(l: usize) -> usize {
    match l {
        lane::FADER => param::FADER,
        lane::ON => param::ON,
        lane::PAN => param::PAN,
        l if l < lane::AUX_ON => param::AUX + (l - lane::AUX),
        l if l < lane::EQ => param::AUX_ON + (l - lane::AUX_ON),
        _ => param::EQ,
    }
}

/// The PARAMETERS button that picks a recall.
pub fn param_of_cue(c: &Cue) -> Option<usize> {
    Some(match c.kind {
        cue::SCENE => param::SCENE,
        cue::CH_LIB => param::LIB_CH,
        cue::GATE_LIB => param::LIB_GATE,
        cue::COMP_LIB => param::LIB_COMP,
        cue::EQ_LIB => param::LIB_EQ,
        cue::FX_LIB => param::FX_LIB + c.strip.filter(|&s| s < 8)?,
        _ => return None,
    })
}

/// Whether a recall belongs to a channel (and moves with it), not to the console.
fn on_channel(c: &Cue) -> bool {
    !matches!(c.kind, cue::SCENE | cue::FX_LIB)
}

/// Within `from` to `to`, both included.
fn within(t: f64, from: f64, to: f64) -> bool {
    t >= from - 1e-9 && t <= to + 1e-9
}

/// An Event Job page as set: the job, the channels, the times, and the PARAMETERS.
#[derive(Clone, Debug, PartialEq)]
pub struct Job {
    pub kind: JobKind,
    /// The Input Channels picked.
    pub channels: Vec<bool>,
    /// TIME SETTING's IN and OUT.
    pub from: f64,
    pub to: f64,
    /// SOURCE: None CURRENT, Some(memory 0-15).
    pub source: Option<usize>,
    /// COPY TO / MOVE TO's TIME and CH (the first destination channel).
    pub dest_time: f64,
    pub dest_channel: usize,
    /// The PARAMETERS window's buttons (`param`).
    pub params: Vec<bool>,
    /// TRIM EDIT's IN and OUT (seconds) and LEVEL (dB, -96 to +96).
    pub trim_in: f64,
    pub trim_out: f64,
    pub trim_db: f32,
}

impl Default for Job {
    fn default() -> Self {
        Self {
            kind: JobKind::Erase,
            channels: vec![false; CHANNELS],
            from: 0.0,
            to: 0.0,
            source: None,
            dest_time: 0.0,
            dest_channel: 0,
            params: vec![true; param::COUNT],
            trim_in: 0.0,
            trim_out: 0.0,
            trim_db: 0.0,
        }
    }
}

impl Job {
    fn picked(&self, ch: usize) -> bool {
        self.channels.get(ch).copied().unwrap_or(false)
    }

    fn param(&self, p: usize) -> bool {
        self.params.get(p).copied().unwrap_or(false)
    }

    /// The channels picked, in order.
    pub fn selected(&self) -> Vec<usize> {
        (0..CHANNELS).filter(|&c| self.picked(c)).collect()
    }

    /// Where source channel `ch` goes: the picked channels in order onto the
    /// channels from CH on (p.210); None past the last channel.
    pub fn dest_of(&self, ch: usize) -> Option<usize> {
        let rank = self.selected().iter().position(|&c| c == ch)?;
        Some(self.dest_channel + rank).filter(|&d| d < CHANNELS)
    }

    /// The last destination channel (the page's number in brackets).
    pub fn dest_last(&self) -> Option<usize> {
        let n = self.selected().len();
        (n > 0).then(|| (self.dest_channel + n - 1).min(CHANNELS - 1))
    }

    /// The destination's end time (the page's time in brackets).
    pub fn dest_end(&self) -> f64 {
        self.dest_time + (self.to - self.from).abs()
    }

    /// MOVE/MERGE from a memory: MERGE.
    pub fn is_merge(&self) -> bool {
        self.kind == JobKind::MoveMerge && self.source.is_some()
    }

    fn picks_move(&self, strip: usize, l: usize) -> bool {
        self.picked(strip) && self.param(param_of_lane(l))
    }

    fn picks_cue(&self, c: &Cue) -> bool {
        param_of_cue(c).is_some_and(|p| self.param(p)) && (!on_channel(c) || c.strip.is_some_and(|s| self.picked(s)))
    }

    /// Runs the job on `mix`; `memory` is the SOURCE memory's mix (COPY or MERGE
    /// from MEM). `initial_fader`: Copy Initial Fader (p.277).
    pub fn run(&self, mix: &mut Mix, memory: Option<&Mix>, initial_fader: bool) {
        let (from, to) = (self.from.min(self.to), self.from.max(self.to));
        let moves = |s: usize, l: usize| self.picks_move(s, l);
        let cues = |c: &Cue| self.picks_cue(c);
        let which = Which { moves: &moves, cues: &cues };
        match self.kind {
            JobKind::Erase => mix.erase(from, to, &which),
            JobKind::Trim => {
                let db = self.trim_db.clamp(-96.0, 96.0);
                let fader = |s: usize, l: usize| l == lane::FADER && self.picks_move(s, l);
                let which = Which { moves: &fader, cues: &|_| false };
                let adjust = |_: usize, v: f32, k: f32| if v <= FADER_MIN { v } else { (v + db * k).clamp(FADER_MIN, FADER_MAX) };
                mix.trim(from, to, &which, self.trim_in.max(0.0), self.trim_out.max(0.0), &adjust);
            }
            JobKind::Copy | JobKind::MoveMerge => {
                let src = match self.source {
                    Some(_) => match memory {
                        Some(m) => m.clone(),
                        None => return,
                    },
                    None => mix.clone(),
                };
                let shift = self.dest_time - from;
                let mut new_moves: Vec<Move> = src
                    .moves
                    .iter()
                    .filter(|m| within(m.t, from, to) && self.picks_move(m.strip, m.lane))
                    .filter_map(|m| Some(Move { t: m.t + shift, strip: self.dest_of(m.strip)?, ..*m }))
                    .collect();
                if initial_fader && self.param(param::FADER) {
                    // The fader where the source has it at IN, at the destination's start.
                    for ch in self.selected() {
                        let at_in = src.moves.iter().any(|m| m.strip == ch && m.lane == lane::FADER && within(m.t, from, from));
                        if let (false, Some(v), Some(d)) = (at_in, src.value_at(ch, lane::FADER, from), self.dest_of(ch)) {
                            new_moves.push(Move { t: self.dest_time, strip: d, lane: lane::FADER, value: v });
                        }
                    }
                }
                let new_cues: Vec<Cue> = src
                    .cues
                    .iter()
                    .filter(|c| within(c.t, from, to) && self.picks_cue(c))
                    .filter_map(|c| {
                        let strip = if on_channel(c) { Some(self.dest_of(c.strip?)?) } else { c.strip };
                        Some(Cue { t: c.t + shift, strip, ..*c })
                    })
                    .collect();
                let moving = self.kind == JobKind::MoveMerge && self.source.is_none();
                if moving {
                    mix.erase(from, to, &which);
                }
                if !self.is_merge() {
                    // What the destination had of the same over the same length.
                    let dests: Vec<usize> = self.selected().into_iter().filter_map(|c| self.dest_of(c)).collect();
                    let (d0, d1) = (self.dest_time, self.dest_end());
                    mix.moves.retain(|m| !(within(m.t, d0, d1) && dests.contains(&m.strip) && self.param(param_of_lane(m.lane))));
                    mix.cues.retain(|c| {
                        let picked = param_of_cue(c).is_some_and(|p| self.param(p));
                        let here = !on_channel(c) || c.strip.is_some_and(|s| dests.contains(&s));
                        !(within(c.t, d0, d1) && picked && here)
                    });
                }
                mix.moves.extend(new_moves);
                mix.cues.extend(new_cues);
                mix.moves.retain(|m| m.t >= 0.0);
                mix.cues.retain(|c| c.t >= 0.0);
                mix.sort();
            }
        }
    }
}

// ---- the Event Edit page ----------------------------------------------------------------------

/// The Event select buttons (p.214) that list something here.
#[derive(Clone, Copy, PartialEq, Eq, Debug, Default)]
#[repr(i32)]
pub enum Filter {
    /// Scene and library recalls.
    #[default]
    SceneLib,
    Fader,
    On,
    Pan,
    /// EQ ON, and the HPF and LPF switches.
    EqOn,
    EqFreq,
    EqQ,
    EqGain,
    Aux,
    AuxOn,
}

impl Filter {
    pub const ALL: [Filter; 10] = [
        Filter::SceneLib,
        Filter::Fader,
        Filter::On,
        Filter::Pan,
        Filter::EqOn,
        Filter::EqFreq,
        Filter::EqQ,
        Filter::EqGain,
        Filter::Aux,
        Filter::AuxOn,
    ];

    pub fn from_i32(v: i32) -> Option<Self> {
        Self::ALL.get(usize::try_from(v).ok()?).copied()
    }

    /// Whether it lists lane `l`'s moves.
    pub fn lists(self, l: usize) -> bool {
        let eq = |k: usize| (lane::EQ..lane::EQ + 12).contains(&l) && (l - lane::EQ) % 3 == k;
        match self {
            Filter::SceneLib => false,
            Filter::Fader => l == lane::FADER,
            Filter::On => l == lane::ON,
            Filter::Pan => l == lane::PAN,
            Filter::EqOn => l == lane::EQ_ON || l == lane::EQ + 12 || l == lane::EQ + 13,
            Filter::EqQ => eq(0),
            Filter::EqFreq => eq(1),
            Filter::EqGain => eq(2),
            Filter::Aux => (lane::AUX..lane::AUX_ON).contains(&l),
            Filter::AuxOn => (lane::AUX_ON..lane::EQ).contains(&l),
        }
    }

    /// The lanes it lists, in order (what the list's third column steps through).
    pub fn lanes(self) -> Vec<usize> {
        (0..lane::COUNT).filter(|&l| self.lists(l)).collect()
    }
}

/// An event on the list: a move or a recall, by its place in the mix.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum Item {
    Move(usize),
    Cue(usize),
}

/// The list's columns: TIME CODE, CH, what (AUX, BAND, the recall's kind), and the value.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
#[repr(i32)]
pub enum Column {
    Time,
    Channel,
    What,
    Value,
}

impl Column {
    pub fn from_i32(v: i32) -> Option<Self> {
        [Column::Time, Column::Channel, Column::What, Column::Value].get(usize::try_from(v).ok()?).copied()
    }
}

/// The names the list gives the recalls.
pub const CUE_NAMES: [&str; cue::KINDS as usize] = ["SCENE", "CH LIB", "GATE LIB", "COMP LIB", "EQ LIB", "FX LIB"];

/// The memories a recall's number may go to: scenes 0-99, the libraries' own.
fn cue_numbers(kind: u8) -> u16 {
    match kind {
        cue::SCENE => 100,
        cue::CH_LIB => 129,
        cue::EQ_LIB => 200,
        _ => 128,
    }
}

const BANDS: [&str; 4] = ["LOW", "L-MID", "H-MID", "HIGH"];

/// Lane `l`'s value as the list writes it.
pub fn value_text(l: usize, v: f32) -> String {
    let on = |v: f32| if v >= 0.5 { "ON" } else { "OFF" }.to_string();
    match l {
        lane::FADER => db_text(v),
        lane::ON => on(v),
        lane::PAN => {
            let p = (v * 0.63).round() as i32;
            match p {
                0 => "C".into(),
                p if p < 0 => format!("L{}", -p),
                p => format!("R{p}"),
            }
        }
        l if l < lane::AUX_ON => db_text(v),
        l if l < lane::EQ => on(v),
        lane::EQ_ON => on(v),
        l => {
            let k = l - lane::EQ;
            let i = v.round().max(0.0) as usize;
            match (k, k % 3) {
                (12 | 13, _) => on(v),
                (0, 0) => LOW_Q.get(i).copied().unwrap_or("?").into(),
                (9, 0) => HIGH_Q.get(i).copied().unwrap_or("?").into(),
                (_, 0) => MID_Q.get(i).copied().unwrap_or("?").into(),
                (_, 1) => FREQS.get(i).map_or("?".into(), |&hz| {
                    if hz >= 1000.0 {
                        format!("{:.2}k", hz / 1000.0)
                    } else {
                        format!("{hz:.1}")
                    }
                }),
                _ => format!("{v:+.1}"),
            }
        }
    }
}

fn db_text(v: f32) -> String {
    if v <= FADER_MIN + 0.01 {
        "-oo".into()
    } else {
        format!("{v:+.1}")
    }
}

/// Lane `l`'s third column: AUX n, the EQ band, or nothing.
pub fn what_text(l: usize) -> String {
    match l {
        l if (lane::AUX..lane::AUX_ON).contains(&l) => format!("AUX{}", l - lane::AUX + 1),
        l if (lane::AUX_ON..lane::EQ).contains(&l) => format!("AUX{}", l - lane::AUX_ON + 1),
        lane::EQ_ON => "EQ".into(),
        l if l == lane::EQ + 12 => "HPF".into(),
        l if l == lane::EQ + 13 => "LPF".into(),
        l if (lane::EQ..lane::EQ + 12).contains(&l) => BANDS[(l - lane::EQ) / 3].into(),
        _ => String::new(),
    }
}

/// A value stepped `steps` times on lane `l`.
fn step_value(l: usize, v: f32, steps: i32) -> f32 {
    let s = steps as f32;
    match l {
        lane::FADER => step_db(v, steps),
        l if (lane::AUX..lane::AUX_ON).contains(&l) => step_db(v, steps),
        lane::PAN => {
            let p = ((v * 0.63).round() + s).clamp(-63.0, 63.0);
            p * 100.0 / 63.0
        }
        lane::ON | lane::EQ_ON => (if steps % 2 != 0 { 1.0 - v.round() } else { v }).clamp(0.0, 1.0),
        l if (lane::AUX_ON..lane::EQ).contains(&l) => (if steps % 2 != 0 { 1.0 - v.round() } else { v }).clamp(0.0, 1.0),
        l => {
            let k = l - lane::EQ;
            match (k, k % 3) {
                (12 | 13, _) => (if steps % 2 != 0 { 1.0 - v.round() } else { v }).clamp(0.0, 1.0),
                (0 | 9, 0) => (v.round() + s).clamp(0.0, 42.0),
                (_, 0) => (v.round() + s).clamp(0.0, 40.0),
                (_, 1) => (v.round() + s).clamp(0.0, 119.0),
                _ => ((v * 10.0).round() + s).clamp(-180.0, 180.0) / 10.0,
            }
        }
    }
}

/// A level stepped through the fader's 1024 positions (`tables::FADER`).
fn step_db(v: f32, steps: i32) -> f32 {
    let at = FADER.iter().enumerate().min_by(|a, b| (a.1 - v).abs().total_cmp(&(b.1 - v).abs())).map_or(0, |(i, _)| i);
    FADER[(at as i64 + steps as i64).clamp(0, FADER.len() as i64 - 1) as usize]
}

/// One row of the list as text.
#[derive(Clone, Debug, PartialEq, Default)]
pub struct Row {
    pub time: String,
    pub channel: String,
    pub what: String,
    pub value: String,
}

impl Automix {
    /// The Event Job page's job run (the page asked first); false while a pass
    /// runs. UNDO takes it back.
    pub fn run_job(&mut self, job: &Job) -> bool {
        if self.takes.is_running() || job.source.is_some_and(|m| m >= MEMORIES) {
            return false;
        }
        let memory = job.source.map(|m| self.memories[m].mix.clone());
        let initial = self.prefs.copy_initial_fader;
        self.takes.edit(|mix| job.run(mix, memory.as_ref(), initial));
        self.undo_title = self.title.clone();
        self.dirty = true;
        true
    }

    /// The Event Edit list: the events `filter` lists, of `channel` only (SELECTED
    /// CH; the scene and effects library recalls always), in time order.
    pub fn event_list(&self, filter: Filter, channel: Option<usize>) -> Vec<Item> {
        let mix = self.takes.mix();
        if filter == Filter::SceneLib {
            return (0..mix.cues.len())
                .filter(|&i| {
                    let c = &mix.cues[i];
                    channel.is_none() || !on_channel(c) || c.strip == channel
                })
                .map(Item::Cue)
                .collect();
        }
        (0..mix.moves.len())
            .filter(|&i| {
                let m = &mix.moves[i];
                filter.lists(m.lane) && channel.is_none_or(|c| m.strip == c)
            })
            .map(Item::Move)
            .collect()
    }

    /// An event's time.
    pub fn event_time(&self, item: Item) -> Option<f64> {
        let mix = self.takes.mix();
        match item {
            Item::Move(i) => mix.moves.get(i).map(|m| m.t),
            Item::Cue(i) => mix.cues.get(i).map(|c| c.t),
        }
    }

    /// An event as the list writes it.
    pub fn event_row(&self, item: Item) -> Option<Row> {
        let mix = self.takes.mix();
        let time = |t: f64| self.position_text(t);

        match item {
            Item::Move(i) => mix.moves.get(i).map(|m| Row {
                time: time(m.t),
                channel: format!("CH{:02}", m.strip + 1),
                what: what_text(m.lane),
                value: value_text(m.lane, m.value),
            }),
            Item::Cue(i) => mix.cues.get(i).map(|c| {
                let channel = match (c.kind, c.strip) {
                    (cue::SCENE, _) | (_, None) => String::new(),
                    (cue::FX_LIB, Some(s)) => format!("FX{}", s + 1),
                    (_, Some(s)) => format!("CH{:02}", s + 1),
                };
                Row {
                    time: time(c.t),
                    channel,
                    what: CUE_NAMES.get(c.kind as usize).copied().unwrap_or("?").into(),
                    value: format!("{:03}", c.number),
                }
            }),
        }
    }

    /// The list's place nearest `t` (SYNC to the timecode, LOCATE to a Capture memory).
    pub fn event_near(&self, list: &[Item], t: f64) -> usize {
        let after = list.iter().position(|&it| self.event_time(it).is_some_and(|x| x >= t - 1e-9));
        after.unwrap_or(list.len().saturating_sub(1))
    }

    /// The event found again after the mix was sorted: the first like it.
    fn find(&self, item: Item, m: Option<Move>, c: Option<Cue>) -> Option<Item> {
        let mix = self.takes.mix();
        match item {
            Item::Move(_) => mix.moves.iter().position(|x| Some(*x) == m).map(Item::Move),
            Item::Cue(_) => mix.cues.iter().position(|x| Some(*x) == c).map(Item::Cue),
        }
    }

    /// One of an event's columns stepped `steps` times (a time by frames, or
    /// MIDI Clock's clocks): where it is on the list after.
    pub fn event_nudge(&mut self, item: Item, column: Column, steps: i32) -> Option<Item> {
        if self.takes.is_running() || steps == 0 {
            return Some(item);
        }
        let frame =
            if self.tc.reference == crate::timecode::Reference::MidiClock { 1.0 / 48.0 } else { 1.0 / self.tc.frames.rate() };
        let mix = self.takes.mix();
        let (mut m, mut c) = match item {
            Item::Move(i) => (Some(*mix.moves.get(i)?), None),
            Item::Cue(i) => (None, Some(*mix.cues.get(i)?)),
        };
        let shift = |t: f64| (t + frame * steps as f64).max(0.0);
        if let Some(m) = m.as_mut() {
            match column {
                Column::Time => m.t = shift(m.t),
                Column::Channel => m.strip = (m.strip as i64 + steps as i64).clamp(0, CHANNELS as i64 - 1) as usize,
                Column::What => {
                    let lanes = Filter::ALL.iter().find(|f| f.lists(m.lane)).map(|f| f.lanes()).unwrap_or_default();
                    if let Some(at) = lanes.iter().position(|&l| l == m.lane) {
                        let to = (at as i64 + steps as i64).clamp(0, lanes.len() as i64 - 1) as usize;
                        m.lane = lanes[to];
                    }
                }
                Column::Value => m.value = step_value(m.lane, m.value, steps),
            }
        }
        if let Some(c) = c.as_mut() {
            match column {
                Column::Time => c.t = shift(c.t),
                Column::Channel => {
                    if let Some(s) = c.strip {
                        let top = if c.kind == cue::FX_LIB { 8 } else { CHANNELS } as i64;
                        c.strip = Some((s as i64 + steps as i64).clamp(0, top - 1) as usize);
                    }
                }
                Column::What => {
                    // A scene and an effects library keep theirs; the channel libraries step among them.
                    if on_channel(c) {
                        c.kind = (c.kind as i64 + steps as i64).clamp(cue::CH_LIB as i64, cue::EQ_LIB as i64) as u8;
                        c.number = c.number.min(cue_numbers(c.kind) - 1);
                    }
                }
                Column::Value => c.number = (c.number as i64 + steps as i64).clamp(0, cue_numbers(c.kind) as i64 - 1) as u16,
            }
        }
        let (mm, cc) = (m, c);
        self.takes.change(|mix| match item {
            Item::Move(i) => mix.moves[i] = mm.unwrap_or(mix.moves[i]),
            Item::Cue(i) => mix.cues[i] = cc.unwrap_or(mix.cues[i]),
        });
        self.dirty = true;
        self.find(item, m, c)
    }

    /// DUPLICATE: a copy of the event after it; where the copy is.
    pub fn event_duplicate(&mut self, item: Item) -> Option<Item> {
        if self.takes.is_running() {
            return None;
        }
        let at = match item {
            Item::Move(i) => i.checked_add(1).filter(|_| i < self.takes.mix().moves.len())?,
            Item::Cue(i) => i.checked_add(1).filter(|_| i < self.takes.mix().cues.len())?,
        };
        self.takes.edit(|mix| match item {
            Item::Move(i) => {
                let m = mix.moves[i];
                mix.moves.insert(i + 1, m);
            }
            Item::Cue(i) => {
                let c = mix.cues[i];
                mix.cues.insert(i + 1, c);
            }
        });
        self.dirty = true;
        Some(match item {
            Item::Move(_) => Item::Move(at),
            Item::Cue(_) => Item::Cue(at),
        })
    }

    /// DELETE: the event deleted.
    pub fn event_delete(&mut self, item: Item) -> bool {
        if self.takes.is_running() || self.event_time(item).is_none() {
            return false;
        }
        self.takes.edit(|mix| match item {
            Item::Move(i) => {
                mix.moves.remove(i);
            }
            Item::Cue(i) => {
                mix.cues.remove(i);
            }
        });
        self.dirty = true;
        true
    }

    /// INSERT (and DUPLICATE on an empty list): a new event of the kind `filter`
    /// lists at `t`, on `channel`: a recall of the last scene, or the first lane's
    /// `value` (what the channel has now: the host reads it).
    pub fn event_insert(&mut self, filter: Filter, channel: usize, t: f64, value: f32) -> Option<Item> {
        if self.takes.is_running() || channel >= CHANNELS {
            return None;
        }
        let t = t.max(0.0);
        if filter == Filter::SceneLib {
            let c = Cue { t, kind: cue::SCENE, number: self.last_scene, strip: None };
            self.takes.edit(|mix| mix.cues.push(c));
            self.dirty = true;
            return self.find(Item::Cue(0), None, Some(c));
        }
        let l = *filter.lanes().first()?;
        let m = Move { t, strip: channel, lane: l, value: if value.is_finite() { value } else { 0.0 } };
        self.takes.edit(|mix| mix.moves.push(m));
        self.dirty = true;
        self.find(Item::Move(0), Some(m), None)
    }

    /// CAPTURE: the timecode now into the Capture memory chosen (then the next, with
    /// Auto Inc TC Capture).
    pub fn capture_now(&mut self, now: f64) {
        let t = if self.takes.is_running() {
            self.takes.time()
        } else {
            self.tc.time(now).map_or(self.tc.resting(), |t| t - self.tc.offset)
        };
        self.captures[self.capture] = t.max(0.0);
        if self.prefs.auto_inc_capture {
            self.capture = (self.capture + 1) % CAPTURES;
        }
        self.dirty = true;
    }

    /// The first lane `filter` lists (what INSERT puts in), or None for the recalls.
    pub fn insert_lane(filter: Filter) -> Option<usize> {
        filter.lanes().first().copied()
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn mix() -> Mix {
        let mut m = Mix::default();
        for (t, s, v) in [(1.0, 0, -10.0), (2.0, 0, -5.0), (3.0, 0, 0.0), (2.0, 1, -20.0), (2.5, 2, -30.0)] {
            m.moves.push(Move { t, strip: s, lane: lane::FADER, value: v });
        }
        m.moves.push(Move { t: 2.0, strip: 0, lane: lane::ON, value: 0.0 });
        m.cues.push(Cue { t: 1.5, kind: cue::SCENE, number: 3, strip: None });
        m.cues.push(Cue { t: 2.2, kind: cue::EQ_LIB, number: 7, strip: Some(1) });
        m.sort();
        m
    }

    fn job(kind: JobKind, chs: &[usize], from: f64, to: f64) -> Job {
        let mut j = Job { kind, from, to, ..Job::default() };
        for &c in chs {
            j.channels[c] = true;
        }
        j
    }

    #[test]
    fn erase_takes_out_only_the_channels_and_parameters_picked() {
        let mut m = mix();
        let mut j = job(JobKind::Erase, &[0], 1.5, 2.5);
        j.params[param::ON] = false;
        j.run(&mut m, None, false);
        assert!(!m.moves.iter().any(|x| x.strip == 0 && x.lane == lane::FADER && x.t == 2.0));
        assert!(m.moves.iter().any(|x| x.strip == 0 && x.lane == lane::ON), "ON wasn't picked");
        assert!(m.moves.iter().any(|x| x.strip == 1), "CH2 wasn't picked");
        // The scene recall is the console's: SCENE picks it whatever the channels.
        assert!(m.cues.iter().all(|c| c.kind != cue::SCENE));
        assert!(m.cues.iter().any(|c| c.kind == cue::EQ_LIB), "CH2's EQ library recall stays");
    }

    #[test]
    fn copy_puts_the_channels_in_order_from_ch_on_and_overwrites_there() {
        let mut m = mix();
        // Something at the destination that the copy replaces.
        m.moves.push(Move { t: 11.0, strip: 5, lane: lane::FADER, value: 6.0 });
        m.sort();
        let mut j = job(JobKind::Copy, &[0, 2], 1.0, 3.0);
        j.dest_time = 10.0;
        j.dest_channel = 5;
        assert_eq!(j.dest_last(), Some(6));
        assert_eq!(j.dest_end(), 12.0);
        j.run(&mut m, None, false);
        let at = |s: usize| {
            m.moves.iter().filter(|x| x.strip == s && x.lane == lane::FADER).map(|x| (x.t, x.value)).collect::<Vec<_>>()
        };
        assert_eq!(at(5), vec![(10.0, -10.0), (11.0, -5.0), (12.0, 0.0)], "CH1 onto CH6, the 6 dB at 11 s gone");
        assert_eq!(at(6), vec![(11.5, -30.0)], "CH3 onto CH7");
        assert_eq!(at(0).len(), 3, "COPY keeps the source");
    }

    #[test]
    fn move_takes_the_source_away_and_merge_keeps_the_destination() {
        let mut m = mix();
        let mut j = job(JobKind::MoveMerge, &[1], 0.0, 5.0);
        j.dest_time = 20.0;
        j.dest_channel = 1;
        j.run(&mut m, None, false);
        assert_eq!(m.moves.iter().filter(|x| x.strip == 1).map(|x| x.t).collect::<Vec<_>>(), vec![22.0]);
        assert!(m.cues.iter().any(|c| c.kind == cue::EQ_LIB && c.t == 22.2 && c.strip == Some(1)), "its recall goes with it");

        let mut cur = mix();
        let mem = mix();
        let mut j = job(JobKind::MoveMerge, &[0], 0.0, 5.0);
        j.source = Some(0);
        j.dest_time = 0.5;
        assert!(j.is_merge());
        j.run(&mut cur, Some(&mem), false);
        let ch1 = cur.moves.iter().filter(|x| x.strip == 0 && x.lane == lane::FADER).count();
        assert_eq!(ch1, 6, "MERGE adds to what is there");
    }

    #[test]
    fn copy_initial_fader_puts_the_fader_at_in_at_the_destination() {
        let mut m = mix();
        let mut j = job(JobKind::Copy, &[0], 1.5, 2.5);
        j.dest_time = 30.0;
        j.dest_channel = 9;
        j.run(&mut m, None, true);
        let ch10: Vec<_> = m.moves.iter().filter(|x| x.strip == 9 && x.lane == lane::FADER).map(|x| (x.t, x.value)).collect();
        assert_eq!(ch10, vec![(30.0, -10.0), (30.5, -5.0)]);
    }

    #[test]
    fn trim_moves_the_faders_and_fades_back_by_out() {
        let mut m = Mix::default();
        m.moves.push(Move { t: 0.0, strip: 0, lane: lane::FADER, value: -10.0 });
        let mut j = job(JobKind::Trim, &[0], 1.0, 5.0);
        j.trim_db = -6.0;
        j.trim_in = 1.0;
        j.trim_out = 1.0;
        j.run(&mut m, None, false);
        assert_eq!(m.value_at(0, lane::FADER, 0.5), Some(-10.0));
        assert!((m.value_at(0, lane::FADER, 3.0).unwrap() + 16.0).abs() < 1e-4);
        assert_eq!(m.value_at(0, lane::FADER, 5.0), Some(-10.0));
    }

    #[test]
    fn the_event_list_lists_by_filter_and_channel_and_steps_values() {
        let mut a = Automix::default();
        a.takes.set_mixes(mix(), Mix::default());
        let faders = a.event_list(Filter::Fader, None);
        assert_eq!(faders.len(), 5);
        assert_eq!(a.event_list(Filter::Fader, Some(1)).len(), 1);
        // SELECTED CH: CH2's EQ library recall and the scene; another channel's only the scene.
        assert_eq!(a.event_list(Filter::SceneLib, Some(1)).len(), 2);
        assert_eq!(a.event_list(Filter::SceneLib, Some(4)).len(), 1);
        let row = a.event_row(faders[0]).unwrap();
        assert_eq!((row.time.as_str(), row.channel.as_str(), row.value.as_str()), ("00:00:01.00", "CH01", "-10.0"));
        let it = a.event_nudge(faders[0], Column::Value, 1).unwrap();
        let up = FADER[FADER.iter().position(|&x| x == -10.0).unwrap() + 1];
        assert_eq!(a.event_row(it).unwrap().value, format!("{up:+.1}"));
        // A frame later at 30 frames.
        let it = a.event_nudge(it, Column::Time, 3).unwrap();
        assert_eq!(a.event_row(it).unwrap().time, "00:00:01.03");
        let dup = a.event_duplicate(it).unwrap();
        assert_eq!(a.event_list(Filter::Fader, None).len(), 6);
        assert!(a.event_delete(dup));
        a.takes.undo();
        assert_eq!(a.event_list(Filter::Fader, None).len(), 6, "UNDO brings the deleted event back");
        let ins = a.event_insert(Filter::Aux, 3, 4.0, -12.0).unwrap();
        let row = a.event_row(ins).unwrap();
        assert_eq!((row.channel.as_str(), row.what.as_str(), row.value.as_str()), ("CH04", "AUX1", "-12.0"));
        let ins = a.event_nudge(ins, Column::What, 2).unwrap();
        assert_eq!(a.event_row(ins).unwrap().what, "AUX3");
    }

    #[test]
    fn eq_values_read_as_the_eq_page_does() {
        assert_eq!(value_text(lane::EQ + 1, 0.0), "21.2");
        assert_eq!(value_text(lane::EQ + 1, 119.0), "20.00k");
        assert_eq!(value_text(lane::EQ, 42.0), "L.SHELF");
        assert_eq!(value_text(lane::EQ + 3, 23.0), "0.70");
        assert_eq!(value_text(lane::EQ + 2, 3.5), "+3.5");
        assert_eq!(value_text(lane::PAN, -100.0), "L63");
        assert_eq!(what_text(lane::EQ + 7), "H-MID");
        assert_eq!(step_value(lane::FADER, FADER_MIN, 1), -138.0);
        assert_eq!(step_value(lane::FADER, -138.0, -1), FADER_MIN);
        assert_eq!(step_value(lane::FADER, FADER_MAX, 5), FADER_MAX);
    }
}
