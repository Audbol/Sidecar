//! The DM2000's Automix (V2 Owner's Manual chapter 17, pp.193-200): the Input
//! Channels' faders and [ON] keys recorded against a running clock and played
//! back. The app's AUTOMIX page and keys drive one; it is pure, so the host
//! hands it the time and the faders and ONs, and takes back what playback set.
//! The takes are Sidecar's shared automix (`livedaw_automix`), two lanes a
//! channel: the fader (dB) and ON; the keys and the clock are the DM2000's.
//!
//! - REC punches every channel in for the pass; with TOUCH SENSE only the
//!   faders held (TOUCH), or touched once in the pass (LATCH: no punch out).
//! - A punched-in fader's take replaces the existing data as the pass reaches
//!   it (ABSOLUTE), or shifts it by as much as the fader has been moved
//!   (RELATIVE, in dB; Sidecar's reading of p.196's diagram).
//! - At a punch out the fader stays where it is until the existing data's next
//!   move (Edit Out OFF), glides back to the existing data over the RETURN time
//!   (RETURN), or goes on recording until the existing data meets it (TAKEOVER).
//!   A punch out is a fader let go, or REC turned off while running.
//! - AUTO-REC is REC that stays on: every run records (p.197).
//! - Events past the point a pass stops stay (UPDATE TO END off).

use livedaw_automix::{self as shared, Lane};
pub use livedaw_automix::{EditOut, TouchSense, RETURN_TIME_MAX};
use livedaw_dsp::fader::{FADER_MAX, FADER_MIN};

/// The Input Channels a fader can be held on.
pub const CHANNELS: usize = 96;
/// A fader moved by less than this (dB) hasn't moved.
const MOVED_DB: f32 = 0.05;
/// The lanes of a channel, and their overwrite groups (OVERWRITE FADER, ON).
const FADER: usize = 0;
const ON: usize = 1;

/// The page's and the surface's keys, by the host's numbers.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
#[repr(i32)]
pub enum Key {
    Enable,
    Rec,
    Run,
    Clear,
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
}

impl Key {
    pub const ALL: [Key; 16] = [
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
    ];

    pub fn from_i32(k: i32) -> Option<Key> {
        usize::try_from(k).ok().and_then(|k| Self::ALL.get(k).copied())
    }
}

/// One recorded move: Input Channel `strip`'s fader (dB) or ON (1 on, 0 off) at `t` seconds.
#[derive(Clone, Copy, PartialEq, Debug)]
pub struct Move {
    pub t: f64,
    pub strip: usize,
    pub on: bool,
    pub value: f32,
}

/// One Automix and its undo buffer.
#[derive(Clone, Debug)]
pub struct Automix {
    takes: shared::Automix,
    pub scene_clock: bool,
    auto_rec: bool,
    /// What [TOUCH SENSE] turns on: the page's TOUCH or LATCH, as chosen last.
    touch_choice: TouchSense,
    /// The steady clock's time the run started at.
    start: f64,
    /// The faders and ONs as the shared automix's lanes, kept between ticks.
    values: Vec<f32>,
}

impl Default for Automix {
    fn default() -> Self {
        let lanes = vec![Lane::level(FADER_MIN, FADER_MAX, MOVED_DB, FADER), Lane::step(ON)];
        Self {
            takes: shared::Automix::new(CHANNELS, lanes, 2),
            scene_clock: false,
            auto_rec: false,
            touch_choice: TouchSense::Touch,
            start: 0.0,
            values: Vec::new(),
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
    }

    /// The Automix's moves, in time order.
    pub fn moves(&self) -> Vec<Move> {
        self.takes.mix().moves.iter().map(|m| Move { t: m.t, strip: m.strip, on: m.lane == ON, value: m.value }).collect()
    }

    /// The clock: seconds since the run started.
    pub fn time(&self) -> f64 {
        self.takes.time()
    }

    /// Whether `key` is lit.
    pub fn is(&self, key: Key) -> bool {
        let t = &self.takes;
        match key {
            Key::Enable => t.enable,
            Key::Rec => t.is_rec(),
            Key::Run => t.is_running(),
            Key::Clock => self.scene_clock,
            Key::Fader => t.overwrite(FADER),
            Key::On => t.overwrite(ON),
            Key::AutoRec => self.auto_rec,
            Key::Touch => t.touch == TouchSense::Touch,
            Key::Latch => t.touch == TouchSense::Latch,
            Key::TouchSense => t.touch != TouchSense::Off,
            Key::Relative => t.relative,
            Key::Absolute => !t.relative,
            Key::Return => t.edit_out == EditOut::Return,
            Key::Takeover => t.edit_out == EditOut::Takeover,
            Key::Clear | Key::Undo => false,
        }
    }

    /// `key` pressed at `now` (seconds, any steady clock).
    pub fn press(&mut self, key: Key, now: f64) {
        let t = &mut self.takes;
        match key {
            Key::Enable => t.enable = !t.enable,
            Key::Fader => t.set_overwrite(FADER, !t.overwrite(FADER)),
            Key::On => t.set_overwrite(ON, !t.overwrite(ON)),
            Key::Clock => self.scene_clock = !self.scene_clock,
            Key::Clear => t.clear(),
            // The take before the last one back; the one undone goes to the buffer (p.197).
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
                    t.stop(); // AUTO-REC stays on for the next run
                }
            }
        }
    }

    /// Input Channel `channel`'s (0-95) fader knob held or let go.
    pub fn hold(&mut self, channel: usize, held: bool) {
        self.takes.hold(channel, held);
    }

    /// A scene was recalled at `now`: with SCENE CLOCK the clock starts again.
    pub fn scene_recalled(&mut self, now: f64) {
        if self.scene_clock && self.takes.is_running() {
            self.start = now;
            self.takes.locate(0.0);
        }
    }

    /// Runs the clock to `now`: plays what is due into `faders` (dB) and `ons`
    /// (the Input Channels in order) and records what the punched-in ones do.
    /// True when it set any of them.
    pub fn tick(&mut self, now: f64, faders: &mut [f32], ons: &mut [bool]) -> bool {
        if !self.takes.is_running() {
            return false;
        }
        let n = faders.len().min(ons.len());
        self.values.clear();
        for i in 0..n {
            self.values.push(faders[i]);
            self.values.push(if ons[i] { 1.0 } else { 0.0 });
        }
        if !self.takes.tick(now - self.start, &mut self.values) {
            return false;
        }
        for i in 0..n {
            faders[i] = self.values[2 * i];
            ons[i] = self.values[2 * i + 1] >= 0.5;
        }
        true
    }
}

#[cfg(test)]
mod tests;
