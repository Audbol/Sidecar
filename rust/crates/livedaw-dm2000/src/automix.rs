//! The DM2000's Automix (V2 Owner's Manual chapter 17, pp.193-214): the Input
//! Channels' faders, [ON] keys, pans, AUX sends and their ONs, and EQ, and the
//! scene and library recalls, recorded against timecode and played back. The
//! app's AUTOMIX pages and keys drive one; it is pure, so the host hands it the
//! time and either the engine (`run`: every lane) or the faders and ONs
//! (`tick`), and takes back what playback set and the recalls it asks for. The
//! takes are Sidecar's shared automix (`livedaw_automix`), the lanes of `lane`
//! a channel; the keys, the clocks, the memories and the editors are the
//! DM2000's.
//!
//! - What it records (pp.193, 196): the OVERWRITE groups FADER, ON, PAN, AUX
//!   (the AUX 1-12 send levels), AUX ON (their ONs) and EQ (each band's Q, F
//!   and G, the HPF and LPF switches, EQ ON); scene and library recalls
//!   whatever the groups (`cue`). SURROUND is not here: Sidecar's DM2000 has
//!   no surround pan.
//! - The timecode (`timecode`, pp.194, 201): INTERNAL runs from INT START TIME
//!   while PLAY has it going; MTC and MIDI CLOCK are chased: a pass starts when
//!   timecode comes in and stops when it stops (or STOP is pressed, until it
//!   stops). OFFSET plays the events that much later on the timecode.
//!   Playback stops at the end of the data (p.208).
//! - REC (p.197): Record-Ready (flashing): the next pass records, or during
//!   playback PLAY punches in; while recording, a punch out of every channel.
//!   AUTO REC is REC that stays on: every pass records.
//! - The strip [AUTO] keys (pp.199, 202, 207-208): in Record-Ready they arm a
//!   channel (orange), which a take punches in whole (red); while recording
//!   they punch a channel in or out; otherwise they turn its playback on
//!   (green) or off. TOUCH SENSE: a fader records while held (TOUCH) or from
//!   its first touch on (LATCH: no punch out but [AUTO]), and the other values
//!   from their first move in the take to its end (Sidecar's reading of p.207:
//!   their knobs have no touch to let go of). Nothing armed and no TOUCH SENSE,
//!   a take records only the recalls.
//! - Edit Safe (p.200): a safe channel never records; its data plays and its
//!   controls still work. It can't be changed while a take records.
//! - A punched-in fader's take replaces the existing data as the pass reaches
//!   it (ABSOLUTE), or shifts it by as much as the fader has been moved
//!   (RELATIVE, in dB; Sidecar's reading of p.196's diagram). The other
//!   lanes replace it.
//! - At a punch out the fader stays where it is until the existing data's next
//!   move (Edit Out OFF), glides back to the existing data over the RETURN time
//!   (RETURN), or goes on recording until the existing data meets it (TAKEOVER).
//! - At a stop that ends a take RETURN glides the faders still recording back;
//!   UPDATE TO END (pp.194-195) erases what follows of every lane still
//!   recording, so it stays to the end (with RETURN after its glide; RELATIVE
//!   shifts what follows by the move instead, or with RETURN glides back to the
//!   existing data, which plays on).
//! - ABORT/UNDO aborts a pass (a take thrown away), and undoes while stopped.
//!   NEW starts an Automix with a recall of the last scene at its start.
//! - INSERT (pp.203-205): the current values of the armed channels' OVERWRITE
//!   groups put into the data between IN and OUT, the data's own value back at
//!   OUT. MOTOR (p.200): off, the faders don't follow playback (the host's).
//! - 16 memories with titles (p.173), the Event Job and Event Edit pages
//!   (`edit`, pp.209-214).
//! - The show keeps it (`to_text`): its settings, the safes, the arms, the mix
//!   and the memories.

pub mod edit;

use crate::timecode::{Frames, Reference, Signature, Timecode};
use livedaw_automix::{self as shared, Cue, Lane, Mix, Move as Event};
pub use livedaw_automix::{EditOut, TouchSense, RETURN_TIME_MAX};
use livedaw_dsp::fader::{FADER_MAX, FADER_MIN};
use livedaw_engine::{Engine, Profile, Strip, StripKind};
use std::collections::VecDeque;
use std::sync::atomic::Ordering::Relaxed;
use std::sync::Arc;

/// The Input Channels a fader can be held on.
pub const CHANNELS: usize = 96;
/// The AUX sends of a channel.
pub const AUXES: usize = 12;
/// The buses before the AUX sends in the engine's bus list.
const BUSES: usize = 8;
/// A fader moved by less than this (dB) hasn't moved.
const MOVED_DB: f32 = 0.05;
/// The EQ's values the automix records: the engine's EQ values 1-14.
pub const EQ_VALUES: usize = 14;
/// The first line of the show's copy (`Automix::to_text`).
pub const TEXT_HEADER: &str = "dm2000automix 1";
/// The Automix library's memories (p.173).
pub const MEMORIES: usize = 16;
/// The Capture memories of the Event Job and Event Edit pages (pp.209, 214).
pub const CAPTURES: usize = 8;
/// The memory the current Automix, its undo buffer and the memories share. The
/// manual doesn't give the DM2000's; this is Sidecar's.
pub const CAPACITY: usize = 2048 * 1024;
/// A timecode more than this away from where it should be by a tick has jumped (located).
const JUMP: f64 = 0.5;
/// Playback stops this long after the last event (p.208).
const END_MARGIN: f64 = 1.0;

/// A channel's lanes.
pub mod lane {
    /// The fader (dB).
    pub const FADER: usize = 0;
    /// [ON] (1 on, 0 off).
    pub const ON: usize = 1;
    /// The pan (the engine's -100 to 100).
    pub const PAN: usize = 2;
    /// AUX 1-12's send levels (dB).
    pub const AUX: usize = 3;
    /// AUX 1-12's send ONs.
    pub const AUX_ON: usize = AUX + super::AUXES;
    /// The EQ's values: LOW Q, F, G, then L-MID, H-MID, HIGH, then HPF and
    /// LPF ON (the engine's EQ values 1-14).
    pub const EQ: usize = AUX_ON + super::AUXES;
    pub const EQ_ON: usize = EQ + super::EQ_VALUES;
    pub const COUNT: usize = EQ_ON + 1;
}

/// The OVERWRITE groups (p.196), the lanes'.
pub mod group {
    pub const FADER: usize = 0;
    pub const ON: usize = 1;
    pub const PAN: usize = 2;
    pub const AUX: usize = 3;
    pub const AUX_ON: usize = 4;
    pub const EQ: usize = 5;
    pub const COUNT: usize = 6;
}

/// The recalls an Automix keeps (p.193; the Event Edit's SCENE/LIB): a cue's
/// `kind`; its `number` the scene (0-99) or library memory (from 0), its strip
/// the Input Channel (0-95) or, for an effects library, the effects processor (0-7).
pub mod cue {
    pub const SCENE: u8 = 0;
    pub const CH_LIB: u8 = 1;
    pub const GATE_LIB: u8 = 2;
    pub const COMP_LIB: u8 = 3;
    pub const EQ_LIB: u8 = 4;
    pub const FX_LIB: u8 = 5;
    pub const KINDS: u8 = 6;
}

/// The group of lane `l`.
pub fn group_of(l: usize) -> usize {
    match l {
        lane::FADER => group::FADER,
        lane::ON => group::ON,
        lane::PAN => group::PAN,
        l if l < lane::AUX_ON => group::AUX,
        l if l < lane::EQ => group::AUX_ON,
        _ => group::EQ,
    }
}

/// Whether lane `l` is in dB (the fader, the AUX sends: -oo at their bottom).
pub fn is_db(l: usize) -> bool {
    l == lane::FADER || (lane::AUX..lane::AUX_ON).contains(&l)
}

fn lanes() -> Vec<Lane> {
    (0..lane::COUNT)
        .map(|l| match l {
            lane::FADER => Lane::level(FADER_MIN, FADER_MAX, MOVED_DB, group::FADER),
            // The rest punch in by moving them under TOUCH SENSE.
            l => Lane::step(group_of(l)).moved_in(),
        })
        .collect()
}

/// The page's and the surface's keys, by the host's numbers.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
#[repr(i32)]
pub enum Key {
    Enable,
    Rec,
    /// PLAY when stopped, STOP when running.
    Run,
    Clear,
    /// ABORT/UNDO: aborts a pass, else UNDO.
    Undo,
    /// SCENE CLOCK (Sidecar's): a scene recall starts the internal clock again.
    Clock,
    /// OVERWRITE FADER.
    Fader,
    /// OVERWRITE ON.
    On,
    AutoRec,
    /// The page's TOUCH: on (TOUCH SENSE by touch) or off.
    Touch,
    /// The page's LATCH: on (TOUCH SENSE by latch) or off.
    Latch,
    /// The surface's [TOUCH SENSE]: TOUCH or LATCH, whichever was chosen last, on or off.
    TouchSense,
    /// [RELATIVE] and the page's RELATIVE: the Fader Edit mode.
    Relative,
    /// The page's ABSOLUTE.
    Absolute,
    /// The page's RETURN: the Edit Out mode RETURN, or OFF.
    Return,
    /// The page's TAKEOVER: the Edit Out mode TAKEOVER, or OFF.
    Takeover,
    /// OVERWRITE PAN, AUX, AUX ON and EQ.
    Pan,
    Aux,
    AuxOn,
    Eq,
    /// UPDATE TO END.
    UpdateToEnd,
    Play,
    Stop,
    /// NEW (p.197): a new Automix, a recall of the last scene at its start.
    New,
    /// INSERT (p.203): into Insert mode, and again to put the values in (the host asks first).
    Insert,
    /// MOTOR (p.200).
    Motor,
    /// The surface's [RETURN] (p.198): OFF, RETURN (lit), TAKEOVER (flashing), OFF.
    EditOut,
}

impl Key {
    pub const ALL: [Key; 27] = [
        Key::Enable,
        Key::Rec,
        Key::Run,
        Key::Clear,
        Key::Undo,
        Key::Clock,
        Key::Fader,
        Key::On,
        Key::AutoRec,
        Key::Touch,
        Key::Latch,
        Key::TouchSense,
        Key::Relative,
        Key::Absolute,
        Key::Return,
        Key::Takeover,
        Key::Pan,
        Key::Aux,
        Key::AuxOn,
        Key::Eq,
        Key::UpdateToEnd,
        Key::Play,
        Key::Stop,
        Key::New,
        Key::Insert,
        Key::Motor,
        Key::EditOut,
    ];

    pub fn from_i32(k: i32) -> Option<Key> {
        usize::try_from(k).ok().and_then(|k| Self::ALL.get(k).copied())
    }

    /// The OVERWRITE group the key switches.
    fn group(self) -> Option<usize> {
        Some(match self {
            Key::Fader => group::FADER,
            Key::On => group::ON,
            Key::Pan => group::PAN,
            Key::Aux => group::AUX,
            Key::AuxOn => group::AUX_ON,
            Key::Eq => group::EQ,
            _ => return None,
        })
    }
}

/// How a key's lamp or a page's button shows.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
#[repr(i32)]
pub enum Lit {
    Off,
    On,
    Flashing,
}

/// A strip [AUTO] key's lamp (p.199).
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
#[repr(i32)]
pub enum AutoLamp {
    /// Its playback off, or the Automix disabled.
    Off,
    /// Stopped or playing.
    Green,
    /// Armed in Record-Ready.
    Orange,
    /// Recording.
    Red,
    /// TAKEOVER under way.
    RedFlashing,
}

/// One recorded move: Input Channel `strip`'s lane `lane` (`lane::*`; `on` for
/// [ON], 1 on and 0 off) at `t` seconds.
#[derive(Clone, Copy, PartialEq, Debug)]
pub struct Move {
    pub t: f64,
    pub strip: usize,
    pub lane: usize,
    pub on: bool,
    pub value: f32,
}

/// One of the 16 memories (p.173).
#[derive(Clone, Debug, PartialEq, Default)]
pub struct Memory {
    pub title: String,
    pub mix: Mix,
    /// PROTECT: nothing is stored over it, and it isn't cleared.
    pub protect: bool,
}

/// PREFER3's Automix preferences that do something here (pp.277-278).
#[derive(Clone, Copy, Debug, PartialEq)]
pub struct Prefs {
    /// Mix Update Confirmation: a stop that ends a take asks whether to keep it (the host asks).
    pub update_confirm: bool,
    /// Copy Initial Fader: a copied or moved fader starts at its value at IN.
    pub copy_initial_fader: bool,
    /// Auto Inc TC Capture: a capture moves on to the next Capture memory.
    pub auto_inc_capture: bool,
    /// Clear Edit Channel after REC: with AUTO REC, the channels are unarmed at a stop.
    pub clear_after_rec: bool,
    /// Timecode Display Relative: the counters show the timecode less OFFSET.
    pub display_relative: bool,
}

impl Default for Prefs {
    fn default() -> Self {
        // Sidecar's choices: the manual doesn't give the initial settings.
        Self {
            update_confirm: false,
            copy_initial_fader: true,
            auto_inc_capture: false,
            clear_after_rec: false,
            display_relative: false,
        }
    }
}

/// Insert mode (p.203): between `from` and `to`.
#[derive(Clone, Copy, Debug, PartialEq)]
struct Insert {
    from: f64,
    to: f64,
}

/// One Automix, its undo buffer, its memories and its clocks.
#[derive(Clone, Debug)]
pub struct Automix {
    takes: shared::Automix,
    pub tc: Timecode,
    pub prefs: Prefs,
    pub scene_clock: bool,
    auto_rec: bool,
    rec_ready: bool,
    /// UPDATE TO END.
    to_end: bool,
    /// What [TOUCH SENSE] turns on: the page's TOUCH or LATCH, as chosen last.
    touch_choice: TouchSense,
    motor: bool,
    /// The current Automix's title, and the one the undo buffer holds.
    title: String,
    undo_title: String,
    memories: Vec<Memory>,
    /// The Capture memories, and the one chosen.
    pub captures: [f64; CAPTURES],
    pub capture: usize,
    /// The scene last recalled (NEW starts with it).
    last_scene: u16,
    insert: Option<Insert>,
    /// INSERT pressed again: the values go in at the next tick (it reads them).
    commit_insert: bool,
    /// STOP pressed (or the data ended) while an external timecode runs: no pass
    /// until it stops; PLAY starts one again.
    held_off: bool,
    /// A stop ended a take and Mix Update Confirmation asks: keep it or not.
    asking: bool,
    /// A recall changed the values from outside: the next tick notes them, not records them.
    resync: bool,
    /// When the pass's clock was last read.
    last_now: f64,
    /// The lanes' values, kept between ticks (strip by strip, `lane::COUNT` each).
    values: Vec<f32>,
    /// What a stop or Insert mode set back, for the next tick to write: (strip, lane, value).
    pending: Vec<(usize, usize, f32)>,
    /// The recalls due, for the host to do (`take_cue`).
    due: VecDeque<Cue>,
    /// The show's copy is out of date (`to_text`).
    pub dirty: bool,
}

impl Default for Automix {
    fn default() -> Self {
        let mut takes = shared::Automix::new(CHANNELS, lanes(), group::COUNT);
        takes.end_glides = true;
        // A take records the channels the [AUTO] keys armed, and those TOUCH SENSE punches in.
        takes.arm_only = true;
        Self {
            takes,
            tc: Timecode::default(),
            prefs: Prefs::default(),
            scene_clock: false,
            auto_rec: false,
            rec_ready: false,
            to_end: false,
            touch_choice: TouchSense::Touch,
            motor: true,
            title: String::new(),
            undo_title: String::new(),
            memories: vec![Memory::default(); MEMORIES],
            captures: [0.0; CAPTURES],
            capture: 0,
            last_scene: 0,
            insert: None,
            commit_insert: false,
            held_off: false,
            asking: false,
            resync: false,
            last_now: 0.0,
            values: Vec::new(),
            pending: Vec::new(),
            due: VecDeque::new(),
            dirty: false,
        }
    }
}

/// A mix's size in memory (Sidecar's reckoning: 512 bytes and 8 an event; an empty mix none).
pub fn mix_bytes(mix: &Mix) -> usize {
    if mix.is_empty() {
        0
    } else {
        512 + 8 * mix.len()
    }
}

/// The host's side of a tick: the values it reads and writes.
trait Console {
    fn count(&self) -> usize;
    fn read(&self, strip: usize, lane: usize) -> f32;
    fn write(&mut self, strip: usize, lane: usize, value: f32);
}

impl Automix {
    pub fn touch_sense(&self) -> TouchSense {
        self.takes.touch
    }

    pub fn edit_out(&self) -> EditOut {
        self.takes.edit_out
    }

    pub fn is_relative(&self) -> bool {
        self.takes.relative
    }

    pub fn return_time(&self) -> f32 {
        self.takes.return_time()
    }

    pub fn set_return_time(&mut self, seconds: f32) {
        self.takes.set_return_time(seconds);
        self.dirty = true;
    }

    /// The Automix's moves, in time order.
    pub fn moves(&self) -> Vec<Move> {
        self.takes
            .mix()
            .moves
            .iter()
            .map(|m| Move { t: m.t, strip: m.strip, lane: m.lane, on: m.lane == lane::ON, value: m.value })
            .collect()
    }

    /// The current mix.
    pub fn mix(&self) -> &Mix {
        self.takes.mix()
    }

    /// How many moves it holds.
    pub fn events(&self) -> usize {
        self.takes.mix().moves.len()
    }

    /// The pass's position: the timecode (less OFFSET) it last ran at.
    pub fn time(&self) -> f64 {
        self.takes.time()
    }

    /// Whether `key` is lit.
    pub fn is(&self, key: Key) -> bool {
        let t = &self.takes;
        if let Some(g) = key.group() {
            return t.overwrite(g);
        }
        match key {
            Key::Enable => t.enable,
            Key::Rec => t.is_rec(),
            Key::Run | Key::Play => t.is_running(),
            Key::Stop => !t.is_running(),
            Key::Clock => self.scene_clock,
            Key::AutoRec => self.auto_rec,
            Key::Touch => t.touch == TouchSense::Touch,
            Key::Latch => t.touch == TouchSense::Latch,
            Key::TouchSense => t.touch != TouchSense::Off,
            Key::Relative => t.relative,
            Key::Absolute => !t.relative,
            Key::Return => t.edit_out == EditOut::Return,
            Key::Takeover => t.edit_out == EditOut::Takeover,
            Key::EditOut => t.edit_out != EditOut::Off,
            Key::UpdateToEnd => self.to_end,
            Key::Insert => self.insert.is_some(),
            Key::Motor => self.motor,
            _ => false,
        }
    }

    /// How a key's lamp shows (p.198): REC flashes in Record-Ready, [RETURN] for
    /// TAKEOVER, REC and AUTO REC in Insert mode (p.204).
    pub fn lit(&self, key: Key) -> Lit {
        let on = |b: bool| if b { Lit::On } else { Lit::Off };
        match key {
            Key::Rec | Key::AutoRec if self.insert.is_some() => Lit::Flashing,
            Key::Rec if !self.takes.is_rec() && (self.rec_ready || self.auto_rec) => Lit::Flashing,
            Key::EditOut if self.takes.edit_out == EditOut::Takeover => Lit::Flashing,
            Key::EditOut => on(self.takes.edit_out == EditOut::Return),
            k => on(self.is(k)),
        }
    }

    /// Record-Ready: the next pass records.
    pub fn is_rec_ready(&self) -> bool {
        self.rec_ready || self.auto_rec
    }

    /// `key` pressed at `now` (seconds, any steady clock).
    pub fn press(&mut self, key: Key, now: f64) {
        self.dirty = true;
        if let Some(g) = key.group() {
            let on = self.takes.overwrite(g);
            self.takes.set_overwrite(g, !on);
            return;
        }
        match key {
            Key::Enable => {
                self.takes.enable = !self.takes.enable;
                if !self.takes.enable {
                    self.stop(now);
                }
            }
            Key::Clock => self.scene_clock = !self.scene_clock,
            Key::UpdateToEnd => self.to_end = !self.to_end,
            Key::Clear if !self.takes.is_running() => self.takes.clear(),
            Key::Clear => {}
            Key::New if !self.takes.is_running() => {
                // A recall of the last scene at the start (p.197).
                let start = if self.tc.reference == Reference::Internal { self.tc.int_start } else { 0.0 };
                let mix = Mix {
                    moves: Vec::new(),
                    cues: vec![Cue { t: start, kind: cue::SCENE, number: self.last_scene, strip: None }],
                };
                self.takes.replace(mix);
                self.undo_title = std::mem::replace(&mut self.title, "NEW AUTOMIX".into());
            }
            Key::New => {}
            Key::Undo if self.insert.is_some() => self.end_insert(),
            Key::Undo if self.takes.is_running() => {
                // ABORT: the take thrown away (into the undo buffer), the pass stopped (p.197).
                self.takes.abort();
                self.rec_ready = false;
                self.halt_clock(now);
            }
            Key::Undo => {
                self.takes.undo();
                std::mem::swap(&mut self.title, &mut self.undo_title);
            }
            Key::AutoRec => {
                self.auto_rec = !self.auto_rec;
                if self.auto_rec && self.takes.is_running() && !self.takes.is_rec() {
                    self.begin_take();
                } else if !self.auto_rec && self.takes.is_rec() {
                    self.takes.end_take();
                }
            }
            Key::Touch | Key::Latch => {
                let t = &mut self.takes;
                let mode = if key == Key::Touch { TouchSense::Touch } else { TouchSense::Latch };
                t.touch = if t.touch == mode { TouchSense::Off } else { mode };
                self.touch_choice = mode;
            }
            Key::TouchSense => {
                let t = &mut self.takes;
                t.touch = if t.touch == TouchSense::Off { self.touch_choice } else { TouchSense::Off };
            }
            Key::Relative => self.takes.relative = !self.takes.relative,
            Key::Absolute => self.takes.relative = false,
            Key::Return | Key::Takeover => {
                let t = &mut self.takes;
                let mode = if key == Key::Return { EditOut::Return } else { EditOut::Takeover };
                t.edit_out = if t.edit_out == mode { EditOut::Off } else { mode };
            }
            Key::EditOut => {
                let t = &mut self.takes;
                t.edit_out = match t.edit_out {
                    EditOut::Off => EditOut::Return,
                    EditOut::Return => EditOut::Takeover,
                    EditOut::Takeover => EditOut::Off,
                };
            }
            Key::Rec => {
                if self.insert.is_some() {
                    return;
                }
                if self.takes.is_rec() {
                    // Recording stopped; the pass goes on.
                    self.takes.end_take();
                    self.auto_rec = false;
                    self.rec_ready = false;
                } else {
                    // Record-Ready (flashing): the next pass records, or during
                    // playback PLAY punches in (p.197).
                    self.rec_ready = !self.rec_ready;
                }
            }
            Key::Play => {
                if !self.takes.enable || self.insert.is_some() {
                    return;
                }
                if self.tc.reference == Reference::Internal && !self.tc.is_generator_running() {
                    self.tc.start_generator(now);
                }
                self.held_off = false;
                if self.takes.is_running() && self.is_rec_ready() && !self.takes.is_rec() {
                    // A punch in (p.197).
                    self.begin_take();
                }
                // The pass starts now if the timecode runs.
                self.clock(now);
            }
            Key::Stop => self.stop(now),
            Key::Run => {
                let k = if self.takes.is_running() { Key::Stop } else { Key::Play };
                self.press(k, now);
            }
            Key::Insert => {
                if self.insert.is_some() {
                    self.commit_insert = true;
                }
            }
            Key::Motor => {
                // On again whenever a take records, and not off while one does (p.200).
                if !self.takes.is_rec() {
                    self.motor = !self.motor;
                }
            }
            _ => {}
        }
    }

    /// STOP: the pass stopped (a take ends), the internal generator too; an
    /// external timecode still running starts no pass until it stops or PLAY.
    fn stop(&mut self, now: f64) {
        if self.takes.is_running() {
            self.stop_pass();
        }
        self.rec_ready = false;
        self.halt_clock(now);
    }

    fn halt_clock(&mut self, now: f64) {
        if self.tc.reference == Reference::Internal {
            self.tc.stop_generator();
        } else if self.tc.time(now).is_some() {
            self.held_off = true;
        }
    }

    fn begin_take(&mut self) {
        self.takes.begin_take();
        self.undo_title = self.title.clone();
        self.rec_ready = false;
        self.motor = true;
    }

    /// The pass stops: a take ends (RETURN and UPDATE TO END, pp.194-195).
    fn stop_pass(&mut self) {
        let t = &mut self.takes;
        if t.is_rec() {
            let back = t.finish(self.to_end, t.edit_out == EditOut::Return);
            self.pending.extend(back);
            self.asking = self.prefs.update_confirm;
            if self.auto_rec && self.prefs.clear_after_rec {
                for ch in 0..CHANNELS {
                    self.takes.set_armed(ch, false);
                }
            }
        }
        self.takes.stop(); // AUTO-REC stays on for the next pass
        self.dirty = true;
    }

    /// Mix Update Confirmation answered (p.203): keep the take, or the Automix as it was.
    pub fn answer_update(&mut self, keep: bool) {
        if std::mem::take(&mut self.asking) && !keep && !self.takes.is_running() {
            // The Automix as it was; the take in the undo buffer.
            self.takes.undo();
            std::mem::swap(&mut self.title, &mut self.undo_title);
            self.dirty = true;
        }
    }

    /// Whether a stop asks to keep the take (Mix Update Confirmation).
    pub fn is_asking(&self) -> bool {
        self.asking
    }

    /// The pass's position at `now`, or None while none runs: the pass started,
    /// followed and stopped on the timecode.
    fn clock(&mut self, now: f64) -> Option<f64> {
        let Some(t) = self.tc.time(now) else {
            self.held_off = false;
            if self.takes.is_running() {
                self.stop_pass();
            }
            return None;
        };
        let pos = t - self.tc.offset;
        let since = (now - std::mem::replace(&mut self.last_now, now)).max(0.0);
        if !self.takes.is_running() {
            if !self.takes.enable || self.held_off || self.insert.is_some() {
                return None;
            }
            self.takes.start(pos);
            self.chase_cues(pos);
            if self.is_rec_ready() {
                self.begin_take();
            }
            return Some(pos);
        }
        let was = self.takes.time();
        if (pos - (was + since)).abs() > JUMP {
            // Located: the pass from there.
            self.takes.start(pos);
            self.chase_cues(pos);
            return Some(pos);
        }
        // Playback stops at the end of the data (p.208).
        let end = self.takes.mix().end();
        if !self.scene_clock
            && !self.takes.is_rec()
            && !self.is_rec_ready()
            && !self.takes.mix().is_empty()
            && pos > end + END_MARGIN
        {
            self.stop(now);
            return None;
        }
        Some(pos.max(was))
    }

    /// A pass from `pos` on: the last scene recalled before it, then the library recalls after that one.
    fn chase_cues(&mut self, pos: f64) {
        let before = self.takes.cues_before(pos);
        let from = before.iter().rposition(|c| c.kind == cue::SCENE).unwrap_or(0);
        let chase: Vec<Cue> = before[from..].iter().filter(|c| self.cue_plays(c)).copied().collect();
        if self.takes.enable {
            self.due.extend(chase);
        }
    }

    /// A recall plays unless it is a channel's whose playback is off.
    fn cue_plays(&self, c: &Cue) -> bool {
        c.kind == cue::SCENE || c.kind == cue::FX_LIB || c.strip.is_none_or(|s| self.takes.is_playback(s))
    }

    /// The next recall due, for the host to do (it reports back with `recalled`).
    pub fn take_cue(&mut self) -> Option<Cue> {
        self.due.pop_front()
    }

    /// A scene was recalled at `now` (`by_playback`: a cue's, so not recorded and
    /// not starting the clock): kept at the timecode while a take records; with
    /// SCENE CLOCK the internal clock starts again.
    pub fn scene_recalled(&mut self, scene: u16, now: f64, by_playback: bool) {
        self.last_scene = scene;
        self.resync = true;
        if by_playback {
            return;
        }
        if self.takes.record_cue(cue::SCENE, scene, None) {
            self.dirty = true;
        }
        if self.scene_clock && self.takes.is_running() && self.tc.reference == Reference::Internal {
            self.tc.start_generator(now);
            let pos = self.tc.int_start - self.tc.offset;
            self.takes.locate(pos);
            self.last_now = now;
        }
    }

    /// A library program was recalled (`kind` a `cue`, `number` its memory, `strip`
    /// the channel or effects processor); kept while a take records.
    pub fn library_recalled(&mut self, kind: u8, number: u16, strip: Option<usize>, by_playback: bool) {
        self.resync = true;
        if !by_playback && kind < cue::KINDS && self.takes.record_cue(kind, number, strip) {
            self.dirty = true;
        }
    }

    /// MTC or MIDI Clock received at `now` (the console's MIDI input): true if it was one.
    pub fn midi_in(&mut self, bytes: &[u8], now: f64) -> bool {
        self.tc.midi_in(bytes, now).0
    }

    /// The recorder's play position (TIME REFERENCE RECORDER): Some while it rolls.
    pub fn recorder_at(&mut self, position: Option<f64>, now: f64) {
        self.tc.recorder_at(position, now);
    }

    /// The counter (pp.194, 278): the pass's timecode, or where it rests; less
    /// OFFSET with Timecode Display Relative.
    pub fn counter(&self, now: f64) -> f64 {
        let t = self.tc.time(now).unwrap_or_else(|| self.tc.resting());
        if self.prefs.display_relative {
            t - self.tc.offset
        } else {
            t
        }
    }

    /// The counter as text.
    pub fn counter_text(&self, now: f64) -> String {
        let t = self.counter(now);
        let sign = if t < 0.0 { "-" } else { "" };
        format!("{sign}{}", self.tc.text(t.abs()))
    }

    /// A position in the Automix (IN, OUT, a capture, an event) as the counters
    /// show it: its timecode, or with Timecode Display Relative itself.
    pub fn position_text(&self, t: f64) -> String {
        let t = if self.prefs.display_relative { t } else { t + self.tc.offset };
        let sign = if t < 0.0 { "-" } else { "" };
        format!("{sign}{}", self.tc.text(t.abs()))
    }

    /// The scene last recalled (NEW starts with it).
    pub fn last_scene(&self) -> u16 {
        self.last_scene
    }

    /// The timecode settings and preferences by number (the host's): 0 TIME REFERENCE
    /// (`Reference`), 1 FRAMES (`Frames`), 2 INT START TIME, 3 OFFSET (seconds), 4 Receive
    /// Full Frame Message, 5 Drop Out Time (seconds), 6 Mix Update Confirmation, 7 Copy
    /// Initial Fader, 8 Auto Inc TC Capture, 9 Clear Edit Channel after REC, 10 Timecode
    /// Display Relative, 11 the Capture memory chosen (0-7), 12-19 Capture memories 1-8 (seconds).
    pub fn setting(&self, which: i32) -> f64 {
        let b = |v: bool| v as u8 as f64;
        let (tc, p) = (&self.tc, &self.prefs);
        match which {
            0 => tc.reference as i32 as f64,
            1 => tc.frames as i32 as f64,
            2 => tc.int_start,
            3 => tc.offset,
            4 => b(tc.full_frame),
            5 => tc.drop_out,
            6 => b(p.update_confirm),
            7 => b(p.copy_initial_fader),
            8 => b(p.auto_inc_capture),
            9 => b(p.clear_after_rec),
            10 => b(p.display_relative),
            11 => self.capture as f64,
            12..=19 => self.captures[(which - 12) as usize],
            _ => 0.0,
        }
    }

    /// Sets setting `which` (`setting`'s numbers); TIME REFERENCE and FRAMES not while a pass runs.
    pub fn set_setting(&mut self, which: i32, v: f64) {
        if !v.is_finite() {
            return;
        }
        let on = v != 0.0;
        let (tc, p) = (&mut self.tc, &mut self.prefs);
        let running = self.takes.is_running();
        match which {
            0 if !running => tc.reference = Reference::from_i32(v as i32).unwrap_or(tc.reference),
            1 if !running => tc.frames = Frames::from_i32(v as i32).unwrap_or(tc.frames),
            // Up to 23:59:59 (Sidecar's limit).
            2 => tc.int_start = v.clamp(0.0, 86399.0),
            3 => tc.offset = v.clamp(-86399.0, 86399.0),
            4 => tc.full_frame = on,
            5 => tc.drop_out = v.clamp(0.05, 2.0),
            6 => p.update_confirm = on,
            7 => p.copy_initial_fader = on,
            8 => p.auto_inc_capture = on,
            9 => p.clear_after_rec = on,
            10 => p.display_relative = on,
            11 => self.capture = (v as usize).min(CAPTURES - 1),
            12..=19 => self.captures[(which - 12) as usize] = v.max(0.0),
            _ => return,
        }
        self.dirty = true;
    }

    // ---- the strip [AUTO] keys ------------------------------------------------------------

    /// Input Channel `channel`'s [AUTO] pressed (p.199): armed in Record-Ready, punched
    /// in or out while recording, its playback on or off otherwise.
    pub fn press_auto(&mut self, channel: usize) {
        if channel >= CHANNELS || !self.takes.enable {
            return;
        }
        self.dirty = true;
        let t = &mut self.takes;
        if t.is_rec() || self.insert.is_some() {
            if t.is_armed(channel) || t.is_punched(channel) {
                t.punch_out(channel);
            } else {
                t.set_armed(channel, true);
                t.set_playback(channel, true);
            }
        } else if self.rec_ready || self.auto_rec {
            let armed = t.is_armed(channel);
            t.set_armed(channel, !armed);
            t.set_playback(channel, true);
        } else {
            let on = t.is_playback(channel);
            t.set_playback(channel, !on);
        }
    }

    pub fn is_armed(&self, channel: usize) -> bool {
        self.takes.is_armed(channel)
    }

    pub fn set_armed(&mut self, channel: usize, armed: bool) {
        self.takes.set_armed(channel, armed);
        self.dirty = true;
    }

    pub fn is_playback(&self, channel: usize) -> bool {
        self.takes.is_playback(channel)
    }

    /// Input Channel `channel`'s [AUTO] lamp (p.199).
    pub fn auto_lamp(&self, channel: usize) -> AutoLamp {
        let t = &self.takes;
        if channel >= CHANNELS || !t.enable || !t.is_playback(channel) {
            return AutoLamp::Off;
        }
        if t.is_rec() && t.is_punched(channel) {
            return AutoLamp::Red;
        }
        if t.is_running() && t.in_takeover(channel, lane::FADER) {
            return AutoLamp::RedFlashing;
        }
        if self.insert.is_some() && t.is_armed(channel) {
            return AutoLamp::Red;
        }
        if (t.is_rec() || self.is_rec_ready()) && t.is_armed(channel) && !t.is_safe(channel) {
            return AutoLamp::Orange;
        }
        AutoLamp::Green
    }

    /// Input Channel `channel`'s (0-95) fader knob held or let go.
    pub fn hold(&mut self, channel: usize, held: bool) {
        self.takes.hold(channel, held);
    }

    /// Whether Input Channel `channel` (0-95) is safe (Edit Safe, p.200).
    pub fn is_safe(&self, channel: usize) -> bool {
        self.takes.is_safe(channel)
    }

    /// Makes Input Channel `channel` safe or not; refused (false) while a take records.
    pub fn set_safe(&mut self, channel: usize, safe: bool) -> bool {
        if self.takes.is_rec() || channel >= CHANNELS {
            return false;
        }
        self.takes.set_safe(channel, safe);
        self.dirty = true;
        true
    }

    /// Every channel safe or none (the page's double [ENTER]); refused while a take records.
    pub fn set_all_safe(&mut self, safe: bool) -> bool {
        if self.takes.is_rec() {
            return false;
        }
        for ch in 0..CHANNELS {
            self.takes.set_safe(ch, safe);
        }
        self.dirty = true;
        true
    }

    /// While running, the existing data's fader level (dB) of channel `channel`
    /// (the Fader Edit page's arrows, p.199).
    pub fn existing(&self, channel: usize) -> Option<f32> {
        self.takes.existing(channel, lane::FADER)
    }

    /// Whether channel `channel`'s fader records now.
    pub fn is_recording(&self, channel: usize) -> bool {
        self.takes.is_lane_punched(channel, lane::FADER)
    }

    // ---- memories (p.173) ----------------------------------------------------------------

    pub fn title(&self) -> &str {
        &self.title
    }

    pub fn set_title(&mut self, title: &str) {
        self.title = clean_title(title);
        self.dirty = true;
    }

    pub fn memory(&self, i: usize) -> Option<&Memory> {
        self.memories.get(i)
    }

    /// Whether memory `i` holds an Automix.
    pub fn is_stored(&self, i: usize) -> bool {
        self.memories.get(i).is_some_and(|m| !m.title.is_empty() || !m.mix.is_empty())
    }

    /// STORE: the current Automix into memory `i` as `title`. False when it is
    /// protected, there's no room, or a pass runs.
    pub fn store(&mut self, i: usize, title: &str) -> bool {
        let need = mix_bytes(self.takes.mix());
        let had = self.memories.get(i).map_or(0, |m| mix_bytes(&m.mix));
        let Some(m) = self.memories.get(i) else { return false };
        if m.protect || self.takes.is_running() || need > self.free_bytes() + had {
            return false;
        }
        let title = if title.trim().is_empty() { self.title.clone() } else { clean_title(title) };
        self.memories[i] = Memory { title, mix: self.takes.mix().clone(), protect: false };
        self.dirty = true;
        true
    }

    /// RECALL: memory `i` the current Automix (the one it replaces to the undo buffer).
    pub fn recall(&mut self, i: usize) -> bool {
        if !self.is_stored(i) || self.takes.is_running() {
            return false;
        }
        let m = self.memories[i].clone();
        self.takes.replace(m.mix);
        self.undo_title = std::mem::replace(&mut self.title, m.title);
        self.dirty = true;
        true
    }

    /// CLEAR: memory `i` emptied, unless protected.
    pub fn clear_memory(&mut self, i: usize) -> bool {
        match self.memories.get_mut(i) {
            Some(m) if !m.protect => {
                *m = Memory::default();
                self.dirty = true;
                true
            }
            _ => false,
        }
    }

    pub fn set_memory_title(&mut self, i: usize, title: &str) -> bool {
        match self.memories.get_mut(i) {
            Some(m) if !m.protect && (!m.title.is_empty() || !m.mix.is_empty()) => {
                m.title = clean_title(title);
                self.dirty = true;
                true
            }
            _ => false,
        }
    }

    pub fn set_protect(&mut self, i: usize, on: bool) {
        if let Some(m) = self.memories.get_mut(i) {
            m.protect = on;
            self.dirty = true;
        }
    }

    /// Memory `i` replaced whole (a bulk dump's): false when protected.
    pub fn set_memory(&mut self, i: usize, m: Memory) -> bool {
        match self.memories.get_mut(i) {
            Some(slot) if !slot.protect => {
                *slot = m;
                self.dirty = true;
                true
            }
            _ => false,
        }
    }

    /// The sizes the pages show (bytes): the current Automix, the undo buffer, memory `i`.
    pub fn current_bytes(&self) -> usize {
        mix_bytes(self.takes.mix())
    }

    pub fn undo_bytes(&self) -> usize {
        mix_bytes(self.takes.undo_mix())
    }

    pub fn memory_bytes(&self, i: usize) -> usize {
        self.memories.get(i).map_or(0, |m| mix_bytes(&m.mix))
    }

    /// FREE: what's left of `CAPACITY`.
    pub fn free_bytes(&self) -> usize {
        let used = self.current_bytes() + self.undo_bytes() + self.memories.iter().map(|m| mix_bytes(&m.mix)).sum::<usize>();
        CAPACITY.saturating_sub(used)
    }

    // ---- INSERT (pp.203-205) ---------------------------------------------------------------

    /// Into Insert mode between `from` and `to` (the host asked first): the values
    /// set to what the data has at `from`. False while a pass runs.
    pub fn begin_insert(&mut self, from: f64, to: f64) -> bool {
        if self.takes.is_running() || !self.takes.enable {
            return false;
        }
        let (from, to) = (from.min(to).max(0.0), from.max(to).max(0.0));
        self.insert = Some(Insert { from, to });
        let mix = self.takes.mix();
        let mut seen = std::collections::BTreeMap::new();
        for m in mix.moves.iter().take_while(|m| m.t <= from + 1e-9) {
            seen.insert((m.strip, m.lane), m.value);
        }
        self.pending.extend(seen.into_iter().map(|((s, l), v)| (s, l, v)));
        self.dirty = true;
        true
    }

    /// Insert mode's range, while in it.
    pub fn insert_range(&self) -> Option<(f64, f64)> {
        self.insert.map(|i| (i.from, i.to))
    }

    /// Insert mode left without putting anything in.
    pub fn end_insert(&mut self) {
        self.insert = None;
        self.commit_insert = false;
        self.dirty = true;
    }

    /// The values `values` (strip by strip) of the armed channels' OVERWRITE groups put in.
    fn do_insert(&mut self, values: &[f32]) {
        let Some(Insert { from, to }) = self.insert.take() else { return };
        self.commit_insert = false;
        let n = (values.len() / lane::COUNT).min(CHANNELS);
        let picked: Vec<(usize, usize, f32)> = (0..n)
            .filter(|&s| self.takes.is_armed(s) && !self.takes.is_safe(s))
            .flat_map(|s| (0..lane::COUNT).map(move |l| (s, l)))
            .filter(|&(_, l)| self.takes.overwrite(group_of(l)))
            .map(|(s, l)| (s, l, values[s * lane::COUNT + l]))
            .collect();
        self.takes.edit(|mix| {
            for &(s, l, v) in &picked {
                let prior = mix.value_at(s, l, to);
                mix.moves.retain(|m| !(m.strip == s && m.lane == l && m.t >= from - 1e-9 && m.t <= to + 1e-9));
                mix.moves.push(Event { t: from, strip: s, lane: l, value: v });
                if let Some(p) = prior {
                    mix.moves.push(Event { t: to, strip: s, lane: l, value: p });
                }
            }
        });
        self.undo_title = self.title.clone();
        for s in 0..CHANNELS {
            self.takes.set_armed(s, false);
        }
        self.dirty = true;
    }

    // ---- running ---------------------------------------------------------------------------

    /// One tick on `con`: the clock run to `now`, what is due played into the values,
    /// what the punched-in lanes do recorded. True when it set any.
    fn step(&mut self, now: f64, con: &mut dyn Console) -> bool {
        let n = con.count().min(CHANNELS);
        let pos = self.clock(now);
        let mut wrote = false;
        for (s, l, v) in std::mem::take(&mut self.pending) {
            if s < n {
                con.write(s, l, v);
                wrote = true;
            }
        }
        if self.commit_insert || pos.is_some() {
            self.values.clear();
            for s in 0..n {
                for l in 0..lane::COUNT {
                    self.values.push(con.read(s, l));
                }
            }
        }
        if self.commit_insert {
            let values = std::mem::take(&mut self.values);
            self.do_insert(&values);
            self.values = values;
        }
        let Some(pos) = pos else { return wrote };
        if std::mem::take(&mut self.resync) {
            self.takes.resync(&self.values);
        }
        let before = self.values.clone();
        let played = self.takes.tick(pos, &mut self.values);
        if !self.motor && played {
            // MOTOR off: the faders stay where they are (p.200); the rest plays.
            for s in 0..n {
                let i = s * lane::COUNT + lane::FADER;
                self.values[i] = before[i];
            }
            self.takes.resync(&self.values);
        }
        if played {
            for (i, (&v, &was)) in self.values.iter().zip(&before).enumerate() {
                if v != was {
                    con.write(i / lane::COUNT, i % lane::COUNT, v);
                    wrote = true;
                }
            }
        }
        while let Some(c) = self.takes.next_cue(pos) {
            if self.cue_plays(&c) {
                self.due.push_back(c);
            }
        }
        if self.takes.is_rec() {
            self.dirty |= wrote;
        }
        wrote
    }

    /// Runs the clock to `now`: plays what is due into `faders` (dB) and `ons`
    /// (the Input Channels in order) and records what the punched-in ones do;
    /// the other lanes keep what they had. True when it set any.
    pub fn tick(&mut self, now: f64, faders: &mut [f32], ons: &mut [bool]) -> bool {
        let n = faders.len().min(ons.len()).min(CHANNELS);
        let mut rest = std::mem::take(&mut self.values);
        rest.resize(n * lane::COUNT, 0.0);
        let mut con = Faders { faders, ons, rest };
        let wrote = self.step(now, &mut con);
        if self.values.len() != n * lane::COUNT {
            self.values = con.rest;
        }
        wrote
    }

    /// Runs the clock to `now` on `engine`'s Input Channels: plays what is due
    /// into every lane and records what the punched-in ones do. True when it
    /// set any. Nothing while the engine isn't a DM2000.
    pub fn run(&mut self, now: f64, engine: &Engine) -> bool {
        if engine.profile() != Profile::Dm2000 {
            return false;
        }
        let mut c = Channels::new(engine);
        self.step(now, &mut c)
    }

    // ---- the show's copy ------------------------------------------------------------------

    /// Its settings, safes, arms, mix and memories as text, for the show (not the
    /// undo buffer or the transport).
    pub fn to_text(&self) -> String {
        use std::fmt::Write;
        let t = &self.takes;
        let touch = |m: TouchSense| match m {
            TouchSense::Off => 0,
            TouchSense::Touch => 1,
            TouchSense::Latch => 2,
        };
        let edit_out = match t.edit_out {
            EditOut::Off => 0,
            EditOut::Takeover => 1,
            EditOut::Return => 2,
        };
        let mut s = format!("{TEXT_HEADER}\n");
        let _ = writeln!(
            s,
            "set {} {} {} {} {} {} {} {}",
            t.enable as u8,
            self.scene_clock as u8,
            touch(t.touch),
            touch(self.touch_choice),
            t.relative as u8,
            edit_out,
            t.return_time(),
            self.to_end as u8
        );
        let over: Vec<String> = (0..group::COUNT).map(|g| (t.overwrite(g) as u8).to_string()).collect();
        let _ = writeln!(s, "over {}", over.join(" "));
        let bits = |f: &dyn Fn(usize) -> bool| -> String { (0..CHANNELS).map(|ch| if f(ch) { '1' } else { '0' }).collect() };
        let _ = writeln!(s, "safe {}", bits(&|ch| t.is_safe(ch)));
        if (0..CHANNELS).any(|ch| t.is_armed(ch)) {
            let _ = writeln!(s, "arm {}", bits(&|ch| t.is_armed(ch)));
        }
        if (0..CHANNELS).any(|ch| !t.is_playback(ch)) {
            let _ = writeln!(s, "play {}", bits(&|ch| t.is_playback(ch)));
        }
        let tc = &self.tc;
        let _ = writeln!(
            s,
            "tc {} {} {} {} {} {} {}",
            tc.reference as i32, tc.frames as i32, tc.int_start, tc.offset, tc.full_frame as u8, tc.drop_out, self.motor as u8
        );
        for g in tc.signatures().iter().skip(1) {
            let _ = writeln!(s, "sig {} {} {}", g.bar, g.beats, g.note);
        }
        let p = &self.prefs;
        let _ = writeln!(
            s,
            "pref {} {} {} {} {}",
            p.update_confirm as u8,
            p.copy_initial_fader as u8,
            p.auto_inc_capture as u8,
            p.clear_after_rec as u8,
            p.display_relative as u8
        );
        let caps: Vec<String> = self.captures.iter().map(|c| c.to_string()).collect();
        let _ = writeln!(s, "cap {} {}", self.capture, caps.join(" "));
        let _ = writeln!(s, "scene {}", self.last_scene);
        if !self.title.is_empty() {
            let _ = writeln!(s, "title {}", self.title);
        }
        write_mix(&mut s, t.mix(), "");
        for (i, m) in self.memories.iter().enumerate() {
            if m.title.is_empty() && m.mix.is_empty() && !m.protect {
                continue;
            }
            let _ = writeln!(s, "mem {} {} {}", i, m.protect as u8, m.title);
            write_mix(&mut s, &m.mix, "M");
        }
        s
    }

    /// Read back from `to_text` (an empty or foreign text: the defaults).
    pub fn from_text(text: &str) -> Self {
        let mut a = Self::default();
        if !text.starts_with(TEXT_HEADER) {
            return a;
        }
        let mut mix = Mix::default();
        let mut memory: Option<usize> = None;
        let mut sigs = Vec::new();
        let touch = |v: f64| match v as i32 {
            1 => TouchSense::Touch,
            2 => TouchSense::Latch,
            _ => TouchSense::Off,
        };
        for line in text.lines() {
            let mut w = line.split_whitespace();
            let Some(head) = w.next() else { continue };
            let nums: Vec<f64> = line.split_whitespace().skip(1).filter_map(|x| x.parse().ok()).collect();
            let at = |k: usize| nums.get(k).copied().unwrap_or(0.0);
            let rest_after = |k: usize| line.split_whitespace().skip(k).collect::<Vec<_>>().join(" ");
            match head {
                "set" if nums.len() >= 8 => {
                    let t = &mut a.takes;
                    t.enable = at(0) != 0.0;
                    a.scene_clock = at(1) != 0.0;
                    t.touch = touch(at(2));
                    a.touch_choice = if touch(at(3)) == TouchSense::Latch { TouchSense::Latch } else { TouchSense::Touch };
                    t.relative = at(4) != 0.0;
                    t.edit_out = match at(5) as i32 {
                        1 => EditOut::Takeover,
                        2 => EditOut::Return,
                        _ => EditOut::Off,
                    };
                    t.set_return_time(at(6) as f32);
                    a.to_end = at(7) != 0.0;
                }
                "over" => (0..group::COUNT).for_each(|g| a.takes.set_overwrite(g, at(g) != 0.0)),
                "safe" | "arm" | "play" => {
                    for (ch, c) in w.next().unwrap_or("").chars().take(CHANNELS).enumerate() {
                        match head {
                            "safe" => a.takes.set_safe(ch, c == '1'),
                            "arm" => a.takes.set_armed(ch, c == '1'),
                            _ => a.takes.set_playback(ch, c == '1'),
                        }
                    }
                }
                "tc" if nums.len() >= 7 => {
                    a.tc.reference = Reference::from_i32(at(0) as i32).unwrap_or_default();
                    a.tc.frames = Frames::from_i32(at(1) as i32).unwrap_or_default();
                    a.tc.int_start = finite(at(2)).max(0.0);
                    a.tc.offset = finite(at(3));
                    a.tc.full_frame = at(4) != 0.0;
                    a.tc.drop_out = finite(at(5)).clamp(0.05, 2.0);
                    a.motor = at(6) != 0.0;
                }
                "sig" if nums.len() >= 3 => sigs.push(Signature { bar: at(0) as u32, beats: at(1) as u8, note: at(2) as u8 }),
                "pref" if nums.len() >= 5 => {
                    a.prefs = Prefs {
                        update_confirm: at(0) != 0.0,
                        copy_initial_fader: at(1) != 0.0,
                        auto_inc_capture: at(2) != 0.0,
                        clear_after_rec: at(3) != 0.0,
                        display_relative: at(4) != 0.0,
                    };
                }
                "cap" if nums.len() > CAPTURES => {
                    a.capture = (at(0) as usize).min(CAPTURES - 1);
                    for (k, c) in a.captures.iter_mut().enumerate() {
                        *c = finite(at(k + 1)).max(0.0);
                    }
                }
                "scene" => a.last_scene = (at(0) as u16).min(99),
                "title" => a.title = clean_title(&rest_after(1)),
                "mem" if nums.len() >= 2 && (at(0) as usize) < MEMORIES => {
                    let i = at(0) as usize;
                    memory = Some(i);
                    a.memories[i] = Memory { title: clean_title(&rest_after(3)), mix: Mix::default(), protect: at(1) != 0.0 };
                }
                "m" | "c" => read_event(&mut mix, head, &nums),
                "Mm" | "Mc" => {
                    if let Some(i) = memory {
                        read_event(&mut a.memories[i].mix, &head[1..], &nums);
                    }
                }
                _ => {}
            }
        }
        a.tc.set_signatures(std::iter::once(Signature { bar: 1, beats: 4, note: 4 }).chain(sigs).collect());
        for m in &mut a.memories {
            m.mix.sort();
        }
        a.takes.set_mixes(mix, Mix::default());
        a
    }

    /// The show's copy read again (a show loaded): what it had; a pass stops.
    pub fn load(&mut self, text: &str) {
        *self = Self::from_text(text);
    }
}

/// Input Channel `strip`'s lane `l` on `engine` as it is now (what an inserted event starts at).
pub fn read_lane(engine: &Engine, strip: usize, l: usize) -> Option<f32> {
    let c = Channels::new(engine);
    (strip < c.count() && l < lane::COUNT).then(|| c.read(strip, l))
}

fn finite(v: f64) -> f64 {
    if v.is_finite() {
        v
    } else {
        0.0
    }
}

/// A title as the pages keep it: one line, 16 characters at most (Sidecar's).
fn clean_title(title: &str) -> String {
    title.chars().filter(|c| !c.is_control()).take(16).collect::<String>().trim().to_string()
}

fn write_mix(s: &mut String, mix: &Mix, prefix: &str) {
    use std::fmt::Write;
    for m in &mix.moves {
        let _ = writeln!(s, "{prefix}m {} {} {} {}", m.t, m.strip, m.lane, m.value);
    }
    for c in &mix.cues {
        let strip = c.strip.map_or(-1, |s| s as i64);
        let _ = writeln!(s, "{prefix}c {} {} {} {}", c.t, c.kind, c.number, strip);
    }
}

fn read_event(mix: &mut Mix, head: &str, nums: &[f64]) {
    let at = |k: usize| nums.get(k).copied().unwrap_or(f64::NAN);
    if nums.len() < 4 || !at(0).is_finite() {
        return;
    }
    if head == "m" {
        let value = at(3) as f32;
        if (at(1) as usize) < CHANNELS && (at(2) as usize) < lane::COUNT && at(1) >= 0.0 && at(2) >= 0.0 && value.is_finite() {
            mix.moves.push(Event { t: at(0).max(0.0), strip: at(1) as usize, lane: at(2) as usize, value });
        }
    } else if (at(1) as u8) < cue::KINDS && at(1) >= 0.0 && at(2) >= 0.0 {
        let strip = (at(3) >= 0.0 && (at(3) as usize) < CHANNELS).then_some(at(3) as usize);
        mix.cues.push(Cue { t: at(0).max(0.0), kind: at(1) as u8, number: at(2) as u16, strip });
    }
}

/// The unattached host's values: the faders and ONs it hands over, the rest kept here.
struct Faders<'a> {
    faders: &'a mut [f32],
    ons: &'a mut [bool],
    rest: Vec<f32>,
}

impl Console for Faders<'_> {
    fn count(&self) -> usize {
        self.faders.len().min(self.ons.len())
    }

    fn read(&self, s: usize, l: usize) -> f32 {
        match l {
            lane::FADER => self.faders[s],
            lane::ON => self.ons[s] as u8 as f32,
            l => self.rest.get(s * lane::COUNT + l).copied().unwrap_or(0.0),
        }
    }

    fn write(&mut self, s: usize, l: usize, v: f32) {
        match l {
            lane::FADER => self.faders[s] = v,
            lane::ON => self.ons[s] = v >= 0.5,
            l => {
                if let Some(x) = self.rest.get_mut(s * lane::COUNT + l) {
                    *x = v;
                }
            }
        }
    }
}

/// The engine's Input Channels and AUX sends, looked up once a tick.
struct Channels {
    inputs: Vec<Arc<Strip>>,
    aux_slots: [Option<usize>; AUXES],
}

impl Channels {
    fn new(engine: &Engine) -> Self {
        let buses = engine.strips(StripKind::Bus);
        let mut aux_slots = [None; AUXES];
        for (k, slot) in aux_slots.iter_mut().enumerate() {
            *slot = buses.get(BUSES + k).and_then(|b| usize::try_from(b.id()).ok());
        }
        Self { inputs: engine.strips(StripKind::Channel), aux_slots }
    }
}

impl Console for Channels {
    fn count(&self) -> usize {
        self.inputs.len()
    }

    /// Channel `s`'s lane `l` (an AUX send never set: -oo and on, as the MIDI reads it).
    fn read(&self, s: usize, l: usize) -> f32 {
        let Some(st) = self.inputs.get(s) else { return 0.0 };
        let p = &st.params;
        let on = |b: bool| if b { 1.0 } else { 0.0 };
        match l {
            lane::FADER => p.fader_db.load(),
            lane::ON => on(!p.mute.load(Relaxed)),
            lane::PAN => p.pan.load(),
            l if l < lane::AUX_ON => {
                let send = self.aux_slots[l - lane::AUX].and_then(|b| st.sends.find(b));
                send.map_or(FADER_MIN, |x| x.level_db.load())
            }
            l if l < lane::EQ => {
                let send = self.aux_slots[l - lane::AUX_ON].and_then(|b| st.sends.find(b));
                on(send.is_none_or(|x| x.enabled.load(Relaxed)))
            }
            lane::EQ_ON => on(p.eq().on.load(Relaxed)),
            l => p.eq().values[1 + l - lane::EQ].load(),
        }
    }

    /// Sets channel `s`'s lane `l`.
    fn write(&mut self, s: usize, l: usize, v: f32) {
        let Some(st) = self.inputs.get(s) else { return };
        let p = &st.params;
        match l {
            lane::FADER => p.fader_db.store(v.clamp(FADER_MIN, FADER_MAX)),
            lane::ON => p.mute.store(v < 0.5, Relaxed),
            lane::PAN => p.pan.store(v.clamp(-100.0, 100.0)),
            l if l < lane::AUX_ON => {
                if let Some(x) = self.aux_slots[l - lane::AUX].and_then(|b| st.sends.get_or_create(b)) {
                    x.level_db.store(v.clamp(FADER_MIN, FADER_MAX));
                }
            }
            l if l < lane::EQ => {
                if let Some(x) = self.aux_slots[l - lane::AUX_ON].and_then(|b| st.sends.get_or_create(b)) {
                    x.enabled.store(v >= 0.5, Relaxed);
                }
            }
            lane::EQ_ON => p.eq().on.store(v >= 0.5, Relaxed),
            l => p.eq().values[1 + l - lane::EQ].store(v),
        }
    }
}

#[cfg(test)]
mod tests;
