//! The DM2000's Automix (V2 Owner's Manual chapter 17, pp.193-210): the Input
//! Channels' faders, [ON] keys, pans, AUX sends and their ONs, and EQ recorded
//! against a running clock and played back. The app's AUTOMIX pages and keys
//! drive one; it is pure, so the host hands it the time and either the
//! engine (`run`: every lane) or the faders and ONs (`tick`), and takes back
//! what playback set. The takes are Sidecar's shared automix
//! (`livedaw_automix`), the lanes of `lane` a channel; the keys and the clock
//! are the DM2000's.
//!
//! - What it records (pp.193, 196): the OVERWRITE groups FADER (the channel
//!   faders), ON, PAN, AUX (the AUX 1-12 send levels), AUX ON (their ONs) and
//!   EQ (each band's Q, F and G, the HPF and LPF switches, EQ ON). SURROUND is
//!   not here: Sidecar's DM2000 has no surround pan.
//! - REC punches every channel in for the pass; with TOUCH SENSE a fader
//!   records while held (TOUCH) or from its first touch on (LATCH: no punch
//!   out), and the other lanes from their first move in the take to its end
//!   (Sidecar's reading of p.207: their knobs have no touch to let go of).
//! - Edit Safe (p.200): a safe channel never records; its data plays and its
//!   controls still work. It can't be changed while a take records.
//! - A punched-in fader's take replaces the existing data as the pass reaches
//!   it (ABSOLUTE), or shifts it by as much as the fader has been moved
//!   (RELATIVE, in dB; Sidecar's reading of p.196's diagram). The other
//!   lanes replace it.
//! - At a punch out the fader stays where it is until the existing data's next
//!   move (Edit Out OFF), glides back to the existing data over the RETURN time
//!   (RETURN), or goes on recording until the existing data meets it (TAKEOVER).
//!   A punch out is a fader let go, or REC turned off while running.
//! - At a stop that ends a take (RUN off while REC is on) RETURN glides the
//!   faders still recording back; UPDATE TO END (pp.194-195) erases what
//!   follows of every lane still recording, so it stays to the end (with
//!   RETURN after its glide; RELATIVE shifts what follows by the move instead,
//!   or with RETURN glides back to the existing data, which plays on).
//! - AUTO-REC is REC that stays on: every run records (p.197). ABORT/UNDO
//!   aborts a run (a take thrown away), and undoes while stopped.
//! - The show keeps it (`to_text`): its settings, the safes and the mix.

use livedaw_automix::{self as shared, Lane, Mix, Move as Event};
pub use livedaw_automix::{EditOut, TouchSense, RETURN_TIME_MAX};
use livedaw_dsp::fader::{FADER_MAX, FADER_MIN};
use livedaw_engine::{Engine, Profile, Strip, StripKind};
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
    Run,
    Clear,
    /// ABORT/UNDO: aborts a run, else UNDO.
    Undo,
    /// SCENE CLOCK: a scene recall starts the clock again.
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
    /// [RETURN] and the page's RETURN: the Edit Out mode RETURN, or OFF.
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
}

impl Key {
    pub const ALL: [Key; 21] = [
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

/// One Automix and its undo buffer.
#[derive(Clone, Debug)]
pub struct Automix {
    takes: shared::Automix,
    pub scene_clock: bool,
    auto_rec: bool,
    /// UPDATE TO END.
    to_end: bool,
    /// What [TOUCH SENSE] turns on: the page's TOUCH or LATCH, as chosen last.
    touch_choice: TouchSense,
    /// The steady clock's time the run started at.
    start: f64,
    /// The lanes' values, kept between ticks (strip by strip, `lane::COUNT` each).
    values: Vec<f32>,
    /// What a stop set back (RETURN), for the next tick to write: (strip, lane, value).
    pending: Vec<(usize, usize, f32)>,
    /// The show's copy is out of date (`to_text`).
    pub dirty: bool,
}

impl Default for Automix {
    fn default() -> Self {
        let mut takes = shared::Automix::new(CHANNELS, lanes(), group::COUNT);
        takes.end_glides = true;
        Self {
            takes,
            scene_clock: false,
            auto_rec: false,
            to_end: false,
            touch_choice: TouchSense::Touch,
            start: 0.0,
            values: Vec::new(),
            pending: Vec::new(),
            dirty: false,
        }
    }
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

    /// How many moves it holds.
    pub fn events(&self) -> usize {
        self.takes.mix().moves.len()
    }

    /// The clock: seconds since the run started.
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
            Key::Run => t.is_running(),
            Key::Clock => self.scene_clock,
            Key::AutoRec => self.auto_rec,
            Key::Touch => t.touch == TouchSense::Touch,
            Key::Latch => t.touch == TouchSense::Latch,
            Key::TouchSense => t.touch != TouchSense::Off,
            Key::Relative => t.relative,
            Key::Absolute => !t.relative,
            Key::Return => t.edit_out == EditOut::Return,
            Key::Takeover => t.edit_out == EditOut::Takeover,
            Key::UpdateToEnd => self.to_end,
            _ => false,
        }
    }

    /// `key` pressed at `now` (seconds, any steady clock).
    pub fn press(&mut self, key: Key, now: f64) {
        self.dirty = true;
        if let Some(g) = key.group() {
            let on = self.takes.overwrite(g);
            self.takes.set_overwrite(g, !on);
            return;
        }
        let t = &mut self.takes;
        match key {
            Key::Enable => t.enable = !t.enable,
            Key::Clock => self.scene_clock = !self.scene_clock,
            Key::UpdateToEnd => self.to_end = !self.to_end,
            Key::Clear => t.clear(),
            // A run aborted: a take is thrown away (into the undo buffer). Stopped, the take
            // before the last one back; the one undone goes to the buffer (p.197).
            Key::Undo if t.is_running() => t.abort(),
            Key::Undo => t.undo(),
            Key::AutoRec => {
                // REC that stays on: on now, records this run (and every run after it).
                self.auto_rec = !self.auto_rec;
                if self.auto_rec != self.takes.is_rec() {
                    self.press(Key::Rec, now);
                }
            }
            Key::Touch | Key::Latch => {
                let mode = if key == Key::Touch { TouchSense::Touch } else { TouchSense::Latch };
                t.touch = if t.touch == mode { TouchSense::Off } else { mode };
                self.touch_choice = mode;
            }
            Key::TouchSense => {
                t.touch = if t.touch == TouchSense::Off { self.touch_choice } else { TouchSense::Off };
            }
            Key::Relative => t.relative = !t.relative,
            Key::Absolute => t.relative = false,
            Key::Return | Key::Takeover => {
                let mode = if key == Key::Return { EditOut::Return } else { EditOut::Takeover };
                t.edit_out = if t.edit_out == mode { EditOut::Off } else { mode };
            }
            Key::Rec => {
                if !t.is_rec() {
                    // UNDO brings back what this pass replaces.
                    t.begin_take();
                    if !t.is_running() {
                        self.press(Key::Run, now);
                    }
                } else {
                    t.end_take();
                    self.auto_rec = false;
                }
            }
            Key::Run => {
                if !t.is_running() {
                    self.start = now;
                    t.start(0.0);
                    // AUTO-REC: every run records.
                    if self.auto_rec && !t.is_rec() {
                        self.press(Key::Rec, now);
                    }
                } else {
                    // A take stopped: RETURN and UPDATE TO END (pp.194-195).
                    if t.is_rec() {
                        let back = t.finish(self.to_end, t.edit_out == EditOut::Return);
                        self.pending.extend(back);
                    }
                    t.stop(); // AUTO-REC stays on for the next run
                }
            }
            _ => {}
        }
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

    /// A scene was recalled at `now`: with SCENE CLOCK the clock starts again.
    pub fn scene_recalled(&mut self, now: f64) {
        if self.scene_clock && self.takes.is_running() {
            self.start = now;
            self.takes.locate(0.0);
        }
    }

    /// Runs the clock to `now`: plays what is due into `faders` (dB) and `ons`
    /// (the Input Channels in order) and records what the punched-in ones do;
    /// the other lanes keep what they had. True when it set any of them.
    pub fn tick(&mut self, now: f64, faders: &mut [f32], ons: &mut [bool]) -> bool {
        let n = faders.len().min(ons.len()).min(CHANNELS);
        let mut wrote = false;
        for (s, l, v) in std::mem::take(&mut self.pending) {
            if s < n && l == lane::FADER {
                faders[s] = v;
                wrote = true;
            }
        }
        if !self.takes.is_running() {
            return wrote;
        }
        self.values.resize(n * lane::COUNT, 0.0);
        for i in 0..n {
            self.values[i * lane::COUNT + lane::FADER] = faders[i];
            self.values[i * lane::COUNT + lane::ON] = if ons[i] { 1.0 } else { 0.0 };
        }
        if !self.takes.tick(now - self.start, &mut self.values[..n * lane::COUNT]) {
            return wrote;
        }
        for i in 0..n {
            faders[i] = self.values[i * lane::COUNT + lane::FADER];
            ons[i] = self.values[i * lane::COUNT + lane::ON] >= 0.5;
        }
        true
    }

    /// Runs the clock to `now` on `engine`'s Input Channels: plays what is due
    /// into every lane and records what the punched-in ones do. True when it
    /// set any. Nothing while the engine isn't a DM2000.
    pub fn run(&mut self, now: f64, engine: &Engine) -> bool {
        if (self.pending.is_empty() && !self.takes.is_running()) || engine.profile() != Profile::Dm2000 {
            return false;
        }
        let c = Channels::new(engine);
        let n = c.inputs.len().min(CHANNELS);
        let mut wrote = false;
        for (s, l, v) in std::mem::take(&mut self.pending) {
            if s < n {
                c.write(s, l, v);
                wrote = true;
            }
        }
        if !self.takes.is_running() {
            return wrote;
        }
        self.values.clear();
        for s in 0..n {
            for l in 0..lane::COUNT {
                self.values.push(c.read(s, l));
            }
        }
        let before = self.values.clone();
        if self.takes.tick(now - self.start, &mut self.values) {
            for (i, (&v, &was)) in self.values.iter().zip(&before).enumerate() {
                if v != was {
                    c.write(i / lane::COUNT, i % lane::COUNT, v);
                }
            }
            wrote = true;
        }
        wrote
    }

    // ---- the show's copy ------------------------------------------------------------------

    /// Its settings, safes and mix as text, for the show (not the undo
    /// buffer, the transport or AUTO-REC).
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
        let safe: String = (0..CHANNELS).map(|ch| if t.is_safe(ch) { '1' } else { '0' }).collect();
        let _ = writeln!(s, "safe {safe}");
        for m in &t.mix().moves {
            let _ = writeln!(s, "m {} {} {} {}", m.t, m.strip, m.lane, m.value);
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
                "safe" => {
                    for (ch, c) in w.next().unwrap_or("").chars().take(CHANNELS).enumerate() {
                        a.takes.set_safe(ch, c == '1');
                    }
                }
                "m" if nums.len() >= 4 && (at(1) as usize) < CHANNELS && (at(2) as usize) < lane::COUNT => {
                    let value = at(3) as f32;
                    if value.is_finite() && at(0).is_finite() {
                        mix.moves.push(Event { t: at(0).max(0.0), strip: at(1) as usize, lane: at(2) as usize, value });
                    }
                }
                _ => {}
            }
        }
        a.takes.set_mixes(mix, Mix::default());
        a
    }

    /// The show's copy read again (a show loaded): what it had; a run stops.
    pub fn load(&mut self, text: &str) {
        *self = Self::from_text(text);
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
    fn write(&self, s: usize, l: usize, v: f32) {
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
