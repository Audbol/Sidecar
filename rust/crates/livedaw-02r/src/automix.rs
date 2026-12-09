//! The 02R's AUTOMIX (Version 2 Owner's Manual chapter 10, pp.137-156; the
//! Getting Started Guide pp.68-89): the channels' faders, sends, ONs, pans, EQ
//! and surround pans, and the scene and library recalls, recorded against
//! timecode and played back. The takes are Sidecar's shared automix
//! (`livedaw_automix`); the 02R's transport, clocks, memories and editors are
//! here. The host hands it the time; a tick reads the console's values, plays
//! what is due into them and records what the armed channels do.
//!
//! - Its channels (pp.151, 153): MIC/LINE 1-16, LINE 17/18-23/24, TAPE 1-16,
//!   EFF1-2 and STEREO (`STRIPS`, a `Y2Strip::fader_index`).
//! - What it records (pp.138-139, 146): FADER (the faders and the sends),
//!   CH ON, PAN, EQ and SURROUND as the Overwrite boxes allow, on the channels
//!   armed with [SEL] while REC is ready (p.147); the scene and library recalls
//!   whatever the boxes. A channel armed again punches out.
//! - Its transport (p.147): AUTO REC, REC, PLAY, STOP, ABORT; a pass runs while
//!   timecode comes in: SMPTE (Sidecar has no SMPTE input), MTC, the internal
//!   generator (INT, from its start time), MIDI Clock (pp.140-142, 145).
//! - Edit Out (pp.151-152): RET glides a level back to the data over its time
//!   (0.0-3.0 s) when it is dropped out or the pass stops; END rewrites the
//!   data to the end at a stop; ABSOLUTE or RELATIVE fader edits.
//! - The current mix and its UNDO, 16 memories with titles, 480K (pp.139,
//!   148-150); the editors of AUTOMIX 4/7 to 6/7 (pp.153-156).
//!
//! Clean-room: from Yamaha's public 02R guides; no Yamaha firmware or software.

use crate::console::{db_step, step_db, Console, Origin, Y2Strip};
use crate::library::Library;
use crate::params;
use crate::state::MEMBERS;
use livedaw_automix::{self as shared, Cue, EditOut, Lane, Mix, Move, TouchSense, Which};

/// The automix's channels: the members (MIC, LINE, TAPE, EFF) then STEREO.
pub const STRIPS: usize = MEMBERS + 1;
/// The memories (p.139).
pub const MEMORIES: usize = 16;
/// The memory the mixes share (p.139): 480K.
pub const CAPACITY: usize = 480 * 1024;
/// Timecode captures (pp.155-156).
pub const CAPTURES: usize = 8;
/// RET's longest time (p.151).
pub const RETURN_TIME_MAX: f32 = 3.0;

/// A channel's lanes.
pub mod lane {
    pub const FADER: usize = 0;
    pub const ON: usize = 1;
    /// A mono channel's pan, or a stereo one's left.
    pub const PAN: usize = 2;
    pub const PAN_R: usize = 3;
    /// The EQ: LOW F, G, Q, then L-MID, H-MID, HIGH.
    pub const EQ: usize = 4;
    pub const EQ_ON: usize = 16;
    pub const HPF: usize = 17;
    pub const LPF: usize = 18;
    /// The sends to AUX 1-8.
    pub const AUX: usize = 19;
    pub const SUR_X: usize = 27;
    pub const SUR_Y: usize = 28;
    pub const COUNT: usize = 29;
}

/// The Overwrite boxes (p.146), the lanes' groups.
pub mod group {
    pub const FADER: usize = 0;
    pub const CH_ON: usize = 1;
    pub const PAN: usize = 2;
    pub const EQ: usize = 3;
    pub const SURROUND: usize = 4;
    pub const COUNT: usize = 5;
}

/// The recalls an automix keeps (pp.138-139, the Event Edit's Memory column).
pub mod cue {
    pub const SCENE: u8 = 0;
    pub const EQ_LIB: u8 = 1;
    pub const DY_LIB: u8 = 2;
    pub const EF_LIB: u8 = 3;
    pub const CH_LIB: u8 = 4;
    /// A MIDI 5/5 remote's control operated (p.147, p.165): the strip is the
    /// remote (0-3), the number its control's code (`remote::code`) times 128
    /// plus the value it went to (an [ON]'s new state; 1 for MMC's keys).
    pub const REMOTE: u8 = 5;
    pub const KINDS: u8 = 6;
}

/// AUTOMIX 4/7's Parameters (p.153), as bits.
pub mod param {
    pub const FADER: u32 = 1;
    pub const CH_ON: u32 = 1 << 1;
    pub const PAN: u32 = 1 << 2;
    pub const EQ: u32 = 1 << 3;
    pub const SURR: u32 = 1 << 4;
    pub const SCENE: u32 = 1 << 5;
    pub const EQ_LIB: u32 = 1 << 6;
    pub const CH_LIB: u32 = 1 << 7;
    pub const DY_LIB: u32 = 1 << 8;
    pub const EF_LIB: u32 = 1 << 9;
    /// AUX 1-8: bits 10-17; REMOTE 1-4: bits 18-21 (Sidecar's remotes record nothing).
    pub const AUX: u32 = 1 << 10;
    pub const REMOTE: u32 = 1 << 18;
    pub const ALL: u32 = (1 << 22) - 1;
}

/// The Parameter a lane's moves are.
pub fn param_of_lane(l: usize) -> u32 {
    match l {
        lane::FADER => param::FADER,
        lane::ON => param::CH_ON,
        lane::PAN | lane::PAN_R => param::PAN,
        l if (lane::EQ..lane::AUX).contains(&l) => param::EQ,
        l if (lane::AUX..lane::SUR_X).contains(&l) => param::AUX << (l - lane::AUX),
        _ => param::SURR,
    }
}

/// The Parameter a cue is.
pub fn param_of_cue(kind: u8) -> u32 {
    match kind {
        cue::SCENE => param::SCENE,
        cue::EQ_LIB => param::EQ_LIB,
        cue::DY_LIB => param::DY_LIB,
        cue::EF_LIB => param::EF_LIB,
        cue::REMOTE => param::REMOTE,
        _ => param::CH_LIB,
    }
}

/// The Parameter cue `q` is (a remote's own REMOTE 1-4).
pub fn param_of(q: &Cue) -> u32 {
    if q.kind == cue::REMOTE {
        return param::REMOTE << q.strip.unwrap_or(0).min(3);
    }
    param_of_cue(q.kind)
}

/// The automix channel (0-38) of a library cue's strip (an edit buffer strip;
/// an effect's slot is its return's), if it is one.
pub fn channel_of_cue(c: &Cue) -> Option<usize> {
    let s = c.strip?;
    if c.kind == cue::REMOTE {
        return None;
    }
    if c.kind == cue::EF_LIB {
        return Some(MEMBERS - 2 + s.min(1));
    }
    match params::strip(s)? {
        Y2Strip::Stereo => Some(MEMBERS),
        st => st.member(),
    }
}

/// Automix channel `i`'s strip.
pub fn strip_of(i: usize) -> Option<Y2Strip> {
    if i == MEMBERS {
        Some(Y2Strip::Stereo)
    } else {
        Y2Strip::of_member(i)
    }
}

/// The lanes: FADER and the sends levels in fader steps (0 is -oo), the rest steps.
fn lanes() -> Vec<Lane> {
    (0..lane::COUNT)
        .map(|l| match l {
            lane::FADER => Lane::level(0.0, 127.0, 0.5, group::FADER),
            l if (lane::AUX..lane::SUR_X).contains(&l) => Lane::level(0.0, 127.0, 0.5, group::FADER),
            lane::ON => Lane::step(group::CH_ON),
            lane::PAN | lane::PAN_R => Lane::step(group::PAN),
            l if (lane::EQ..lane::AUX).contains(&l) => Lane::step(group::EQ),
            _ => Lane::step(group::SURROUND),
        })
        .collect()
}

/// Channel `s`'s lane `l` on the console (None: it has no such value).
pub fn read(c: &Console, s: Y2Strip, l: usize) -> Option<f32> {
    let member = s.member();
    let stereo = s.stereo_index().is_some();
    let v = match l {
        lane::FADER => c.level(s),
        lane::ON => c.on(s) as u16,
        lane::PAN if stereo => c.stereo_pan(s, 0),
        lane::PAN => {
            member?;
            c.pan(s)
        }
        lane::PAN_R if stereo => c.stereo_pan(s, 1),
        lane::PAN_R => return None,
        l if (lane::EQ..lane::EQ_ON).contains(&l) => c.eq_value(s, (l - lane::EQ) / 3, (l - lane::EQ) % 3),
        lane::EQ_ON => c.eq_on(s) as u16,
        lane::HPF => c.eq_filter(s, false) as u16,
        lane::LPF => c.eq_filter(s, true) as u16,
        l if (lane::AUX..lane::SUR_X).contains(&l) => {
            let k = l - lane::AUX;
            if member.is_none() || !Console::sends_to(s, k) {
                return None;
            }
            c.aux_level(s, k)
        }
        lane::SUR_X => c.surround_pan(member?)?.x as u16,
        lane::SUR_Y => c.surround_pan(member?)?.y as u16,
        _ => return None,
    };
    Some(v as f32)
}

/// Sets channel `s`'s lane `l` as a remote would (its pair follows, its groups don't).
pub fn write(c: &mut Console, s: Y2Strip, l: usize, v: f32) {
    let step = v.round().max(0.0) as u16;
    match l {
        lane::FADER => c.set_level(s, step, Origin::Remote),
        lane::ON => c.set_on(s, step != 0, Origin::Remote),
        lane::PAN | lane::PAN_R if s.stereo_index().is_some() => c.set_stereo_pan(s, l - lane::PAN, step.min(32)),
        lane::PAN => c.set_pan(s, step.min(32), Origin::Remote),
        l if (lane::EQ..lane::EQ_ON).contains(&l) => c.set_eq_value(s, (l - lane::EQ) / 3, (l - lane::EQ) % 3, step),
        lane::EQ_ON => c.set_eq_on(s, step != 0),
        lane::HPF => c.set_eq_filter(s, false, step != 0),
        lane::LPF => c.set_eq_filter(s, true, step != 0),
        l if (lane::AUX..lane::SUR_X).contains(&l) => c.set_aux_level(s, l - lane::AUX, step.min(127)),
        lane::SUR_X | lane::SUR_Y => {
            let Some(m) = s.member() else { return };
            let Some(mut p) = c.surround_pan(m) else { return };
            if l == lane::SUR_X {
                p.x = step.min(64) as u8;
            } else {
                p.y = step.min(64) as u8;
            }
            c.set_surround_pan(m, p);
        }
        _ => {}
    }
}

/// The Time Reference (p.145).
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum Reference {
    Smpte,
    Mtc,
    Int,
    Midi,
}

/// The Frames (p.145): 30, 30D (29.97 drop frame), 25, 24.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum Frames {
    F30,
    F30D,
    F25,
    F24,
}

impl Frames {
    pub const ALL: [Frames; 4] = [Frames::F30, Frames::F30D, Frames::F25, Frames::F24];

    /// Frames a second as labelled (30D's 30) and as run (30D's 29.97).
    pub fn nominal(self) -> i64 {
        match self {
            Frames::F30 | Frames::F30D => 30,
            Frames::F25 => 25,
            Frames::F24 => 24,
        }
    }

    pub fn rate(self) -> f64 {
        if self == Frames::F30D {
            30000.0 / 1001.0
        } else {
            self.nominal() as f64
        }
    }

    /// Seconds as the counter's label in frames (((h * 60 + m) * 60 + s) * fps + f).
    pub fn label(self, seconds: f64) -> i64 {
        let n = (seconds.max(0.0) * self.rate() + 1e-6).floor() as i64;
        if self != Frames::F30D {
            return n;
        }
        // Drop frame: frames 0 and 1 skipped at each minute but every tenth.
        let (d, m) = (n / 17982, n % 17982);
        n + 18 * d + if m < 2 { 0 } else { 2 * ((m - 2) / 1798) }
    }

    /// A label in frames as seconds.
    pub fn seconds(self, label: i64) -> f64 {
        let label = label.max(0);
        if self != Frames::F30D {
            return label as f64 / self.rate();
        }
        let minutes = label / 1800;
        (label - 2 * (minutes - minutes / 10)) as f64 / self.rate()
    }

    /// A label as "hh:mm:ss.ff" (p.144).
    pub fn text(self, label: i64) -> String {
        let fps = self.nominal();
        let (f, s) = (label % fps, label / fps);
        format!("{:02}:{:02}:{:02}.{:02}", (s / 3600) % 24, (s / 60) % 60, s % 60, f)
    }
}

/// MTC as it comes in (quarter frames, full frames).
#[derive(Clone, Copy, Debug, Default)]
struct Mtc {
    pieces: [u8; 8],
    seen: u8,
    /// The position decoded, and the steady clock's time then.
    pos: f64,
    at: f64,
    /// The last quarter frame's time.
    heard: Option<f64>,
    /// A whole time has been read since the quarter frames started.
    valid: bool,
}

/// MIDI Clock as it comes in: clocks since the song's start (24 a beat).
#[derive(Clone, Copy, Debug, Default)]
struct MidiClock {
    clocks: i64,
    playing: bool,
    at: f64,
    period: f64,
}

/// One of the 16 memories: its title and mix.
#[derive(Clone, Debug, PartialEq)]
pub struct Memory {
    pub title: String,
    pub mix: Mix,
}

/// A transport icon's state.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
#[repr(i32)]
pub enum Lit {
    Off = 0,
    On = 1,
    Flashing = 2,
}

/// The pages' keys and boxes, by the host's numbers.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
#[repr(i32)]
pub enum Key {
    AutoRec,
    Rec,
    Play,
    Stop,
    Abort,
    Enable,
    /// Overwrite FADER, CH ON, PAN, EQ, SURROUND.
    OverFader,
    OverOn,
    OverPan,
    OverEq,
    OverSurround,
    End,
    Ret,
    Absolute,
    Relative,
    Undo,
    New,
    Motor,
}

impl Key {
    pub const ALL: [Key; 18] = [
        Key::AutoRec,
        Key::Rec,
        Key::Play,
        Key::Stop,
        Key::Abort,
        Key::Enable,
        Key::OverFader,
        Key::OverOn,
        Key::OverPan,
        Key::OverEq,
        Key::OverSurround,
        Key::End,
        Key::Ret,
        Key::Absolute,
        Key::Relative,
        Key::Undo,
        Key::New,
        Key::Motor,
    ];

    pub fn from_i32(k: i32) -> Option<Key> {
        usize::try_from(k).ok().and_then(|k| Self::ALL.get(k).copied())
    }
}

/// What AUTOMIX 4/7 works on (p.153): the channels (bits 0-38, `STRIPS`' order)
/// and the Parameters (`param`); a range; where COPY and MOVE put it.
#[derive(Clone, Copy, Debug, Default, PartialEq)]
pub struct Range {
    pub channels: u64,
    pub params: u32,
    pub from: f64,
    pub to: f64,
    pub dest: f64,
    /// COPY's destination channel when one channel is chosen (None: the same).
    pub dest_channel: Option<usize>,
    /// The Source: None the current mix, else a memory (0-15).
    pub source: Option<usize>,
}

/// The automix's preferences (SETUP 4/4, V2 MAN pp.201-202): the app's
/// settings, not the show's (a show loaded keeps them).
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Prefs {
    /// REC Recall Safe Faders: a channel whose fader is Recall Safe records
    /// too. Off, the channel stays out of a take (Sidecar keeps all of its
    /// parameters out, not only the fader).
    pub rec_safe_faders: bool,
    /// Surround X, Y Edit: the surround pans record, and ERASE, COPY and MOVE
    /// work on them.
    pub surround_xy: bool,
    /// Automix Store Undo: 2/7's STORE can be undone (UNDO puts the memory back).
    pub store_undo: bool,
    /// Copy Initial Faders: COPY and MOVE put a fader event at Copy To (RET's
    /// time before it), the fader where the data had it at the In Time.
    pub copy_initial_faders: bool,
    /// Show Compact Size: the memory figures as the compact dump's sizes.
    pub compact_size: bool,
}

impl Default for Prefs {
    /// The factory settings (V2 MAN p.203; Automix Store Undo as the page's picture).
    fn default() -> Self {
        Prefs { rec_safe_faders: false, surround_xy: true, store_undo: true, copy_initial_faders: false, compact_size: false }
    }
}

/// The 02R's automix: its settings, transport, clocks, current mix and memories.
#[derive(Clone, Debug)]
pub struct Automix {
    pub takes: shared::Automix,
    pub enable: bool,
    pub reference: Reference,
    pub frames: Frames,
    /// Offset (p.145): the automix plays this much later on the incoming timecode (may be less than 0).
    pub offset: f64,
    /// INT Start Time (p.144): where the internal generator starts.
    pub int_start: f64,
    /// Edit Out END.
    pub end: bool,
    /// MOTOR ON (p.151): off, the faders don't follow playback (the levels do).
    pub motor: bool,
    /// The Time Signature (7/7): beats a bar and the beat's note.
    pub beats: u8,
    pub note: u8,
    /// The current mix's title, and the one the undo buffer holds.
    pub title: String,
    undo_title: String,
    pub memories: [Option<Memory>; MEMORIES],
    /// Timecode captures (5/7, 6/7), kept with the show (p.155).
    pub captures: [f64; CAPTURES],
    /// The scene last stored or recalled: NEW starts with it (p.150).
    pub last_scene: u8,
    rec_ready: bool,
    auto_rec: bool,
    /// The internal generator: running, from where, since when.
    int_running: bool,
    int_from: f64,
    int_at: f64,
    mtc: Mtc,
    clock: MidiClock,
    /// Timecode was running at the last tick.
    tc_was: bool,
    /// The values were moved from outside (a recall): the next tick notes them.
    resync: bool,
    /// What a run's start still has to recall: the scene first (the host's), then the libraries.
    chase_scene: Option<u8>,
    chase_libs: Vec<Cue>,
    /// The remote moves playback reached, for the host to send (`remote_due`).
    pub remote_due: Vec<Cue>,
    /// The show's copy is out of date (a pass ended, a setting or the mix changed).
    pub dirty: bool,
    pub prefs: Prefs,
    /// The memory the last STORE wrote and what it held (Automix Store Undo).
    last_store: Option<(usize, Option<Memory>)>,
    values: Vec<f32>,
    has: Vec<bool>,
}

impl Default for Automix {
    fn default() -> Self {
        let mut takes = shared::Automix::new(STRIPS, lanes(), group::COUNT);
        // As AUTOMIX 1/7's picture: no Overwrite box checked; RET's time 0.0 (3/7).
        for g in 0..group::COUNT {
            takes.set_overwrite(g, false);
        }
        takes.set_return_max(RETURN_TIME_MAX);
        takes.set_return_time(0.0);
        // Only the channels armed with [SEL] record (p.147).
        takes.touch = TouchSense::Touch;
        Self {
            takes,
            enable: false,
            // Sidecar's choice: INT, Sidecar having no SMPTE input (the picture's SMPTE).
            reference: Reference::Int,
            frames: Frames::F30,
            offset: 0.0,
            int_start: 0.0,
            end: false,
            motor: true,
            beats: 4,
            note: 4,
            title: String::new(),
            undo_title: String::new(),
            memories: Default::default(),
            captures: [0.0; CAPTURES],
            last_scene: 0,
            rec_ready: false,
            auto_rec: false,
            int_running: false,
            int_from: 0.0,
            int_at: 0.0,
            mtc: Mtc::default(),
            clock: MidiClock::default(),
            tc_was: false,
            resync: false,
            chase_scene: None,
            chase_libs: Vec::new(),
            remote_due: Vec::new(),
            dirty: false,
            prefs: Prefs::default(),
            last_store: None,
            values: Vec::new(),
            has: Vec::new(),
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

/// Bytes as the page's kilobytes.
pub fn kilobytes(bytes: usize) -> usize {
    (bytes + 512) / 1024
}

impl Automix {
    // ---- the clocks --------------------------------------------------------------------

    /// The incoming timecode at `now` (seconds; MIDI Clock's as a quarter note
    /// a half second), or None while none comes in.
    pub fn timecode(&self, now: f64) -> Option<f64> {
        match self.reference {
            Reference::Smpte => None,
            Reference::Int => self.int_running.then(|| self.int_from + (now - self.int_at).max(0.0)),
            Reference::Mtc => {
                let heard = self.mtc.heard?;
                (self.mtc.valid && now - heard < 0.25).then(|| self.mtc.pos + (now - self.mtc.at).clamp(0.0, 0.25))
            }
            Reference::Midi => {
                let c = &self.clock;
                let fresh = c.playing && now - c.at < 0.5;
                let part = if c.period > 0.0 { ((now - c.at) / c.period).clamp(0.0, 1.0) } else { 0.0 };
                fresh.then(|| (c.clocks as f64 + part) / 48.0)
            }
        }
    }

    /// The pass's time: the timecode less the Offset.
    pub fn position(&self, now: f64) -> f64 {
        self.timecode(now).map_or(self.takes.time(), |tc| tc - self.offset)
    }

    /// The counter (p.145): hours to frames, or for MIDI Clock bars, beats and clocks.
    pub fn counter_text(&self, now: f64) -> String {
        let tc = self.timecode(now).unwrap_or(match self.reference {
            Reference::Int => self.int_start,
            Reference::Mtc => self.mtc.pos,
            Reference::Midi => self.clock.clocks as f64 / 48.0,
            Reference::Smpte => 0.0,
        });
        self.time_text(tc)
    }

    /// A time as the pages show it.
    pub fn time_text(&self, seconds: f64) -> String {
        if self.reference == Reference::Midi {
            // Bars from 1, beats from 1, clocks (24 a quarter note, the beat's share of them).
            let clocks = (seconds.max(0.0) * 48.0).floor() as i64;
            let per_beat = (96 / i64::from(self.note.max(1))).max(1);
            let beat = clocks / per_beat;
            let bar = beat / i64::from(self.beats.max(1));
            return format!("{:03} {:02} {:02}", bar + 1, beat % i64::from(self.beats.max(1)) + 1, clocks % per_beat);
        }
        self.frames.text(self.frames.label(seconds))
    }

    /// MTC and MIDI Clock (pp.141-142): a message received at `now`. True if it was one.
    pub fn midi_in(&mut self, bytes: &[u8], now: f64) -> bool {
        match bytes {
            [0xf1, d, ..] => {
                let (piece, nib) = ((d >> 4) as usize & 7, d & 0x0f);
                if self.mtc.heard.is_none_or(|h| now - h >= 0.25) {
                    // Timecode again after a silence: its time is read anew.
                    self.mtc.valid = false;
                }
                self.mtc.pieces[piece] = nib;
                self.mtc.seen = if piece == 0 { 1 } else { self.mtc.seen | 1 << piece };
                self.mtc.heard = Some(now);
                if piece == 7 && self.mtc.seen == 0xff {
                    let p = self.mtc.pieces;
                    let (h, rate) = (p[6] | (p[7] & 1) << 4, (p[7] >> 1) & 3);
                    let frames = Self::mtc_frames(rate);
                    // The time sent started two frames ago.
                    self.mtc.pos =
                        Self::mtc_seconds(h, p[4] | p[5] << 4, p[2] | p[3] << 4, p[0] | p[1] << 4, frames) + 2.0 / frames.rate();
                    self.mtc.at = now;
                    self.mtc.valid = true;
                }
                true
            }
            [0xf0, 0x7f, _, 0x01, 0x01, h, m, s, f, ..] => {
                let frames = Self::mtc_frames((h >> 5) & 3);
                self.mtc.pos = Self::mtc_seconds(h & 0x1f, *m, *s, *f, frames);
                self.mtc.at = now;
                true
            }
            [0xf8, ..] => {
                if self.clock.playing {
                    let gap = now - self.clock.at;
                    if gap > 0.0 && gap < 0.5 {
                        self.clock.period = if self.clock.period > 0.0 { self.clock.period * 0.8 + gap * 0.2 } else { gap };
                    }
                    self.clock.clocks += 1;
                    self.clock.at = now;
                }
                true
            }
            [0xfa, ..] => {
                self.clock = MidiClock { clocks: 0, playing: true, at: now, period: self.clock.period };
                true
            }
            [0xfb, ..] => {
                self.clock.playing = true;
                self.clock.at = now;
                true
            }
            [0xfc, ..] => {
                self.clock.playing = false;
                true
            }
            [0xf2, lsb, msb, ..] => {
                // Song Position Pointer: sixteenth notes, six clocks each.
                self.clock.clocks = (i64::from(*lsb & 0x7f) | i64::from(*msb & 0x7f) << 7) * 6;
                true
            }
            _ => false,
        }
    }

    fn mtc_frames(rate: u8) -> Frames {
        [Frames::F24, Frames::F25, Frames::F30D, Frames::F30][(rate & 3) as usize]
    }

    fn mtc_seconds(h: u8, m: u8, s: u8, f: u8, frames: Frames) -> f64 {
        let label = ((i64::from(h) * 60 + i64::from(m)) * 60 + i64::from(s)) * frames.nominal() + i64::from(f);
        frames.seconds(label)
    }

    // ---- the transport -----------------------------------------------------------------

    /// How a key's icon or box shows.
    pub fn lit(&self, key: Key) -> Lit {
        let on = |b: bool| if b { Lit::On } else { Lit::Off };
        let t = &self.takes;
        match key {
            Key::AutoRec => on(self.auto_rec),
            Key::Rec if t.is_rec() => Lit::On,
            Key::Rec => {
                if self.rec_ready {
                    Lit::Flashing
                } else {
                    Lit::Off
                }
            }
            Key::Play => on(t.is_running()),
            Key::Stop => on(!t.is_running()),
            Key::Abort | Key::Undo | Key::New => Lit::Off,
            Key::Enable => on(self.enable),
            Key::OverFader => on(t.overwrite(group::FADER)),
            Key::OverOn => on(t.overwrite(group::CH_ON)),
            Key::OverPan => on(t.overwrite(group::PAN)),
            Key::OverEq => on(t.overwrite(group::EQ)),
            Key::OverSurround => on(t.overwrite(group::SURROUND)),
            Key::End => on(self.end),
            Key::Ret => on(t.edit_out == EditOut::Return),
            Key::Absolute => on(!t.relative),
            Key::Relative => on(t.relative),
            Key::Motor => on(self.motor),
        }
    }

    /// `key` pressed at `now` on the console `c`.
    pub fn press(&mut self, key: Key, c: &mut Console, now: f64) {
        self.dirty = true;
        match key {
            Key::AutoRec => self.auto_rec = !self.auto_rec,
            Key::Rec => {
                if !self.takes.is_rec() {
                    self.rec_ready = !self.rec_ready;
                }
            }
            Key::Play => {
                if self.reference == Reference::Int && !self.int_running {
                    // The internal generator starts (p.145); the pass with it.
                    self.int_running = true;
                    self.int_from = self.int_start;
                    self.int_at = now;
                    self.clock_moved(c, now);
                } else if !self.takes.is_running() {
                    if let Some(tc) = self.timecode(now).filter(|_| self.enable) {
                        self.start_pass(tc);
                    }
                } else if (self.rec_ready || self.auto_rec) && !self.takes.is_rec() {
                    // A punch-in (p.147).
                    self.begin_take();
                }
            }
            Key::Stop | Key::Abort => {
                if self.takes.is_running() {
                    if key == Key::Abort {
                        // The take thrown away, kept for UNDO (p.147).
                        self.takes.abort();
                        self.disarm();
                    } else {
                        self.stop_pass(c);
                    }
                }
                self.int_running = false;
                self.rec_ready = false;
                // An external timecode still running doesn't start the pass again: PLAY does.
                self.tc_was = self.timecode(now).is_some();
            }
            Key::Enable => {
                self.enable = !self.enable;
                if !self.enable && self.takes.is_running() {
                    self.stop_pass(c);
                }
            }
            Key::OverFader | Key::OverOn | Key::OverPan | Key::OverEq | Key::OverSurround => {
                let g = key as usize - Key::OverFader as usize;
                let on = !self.takes.overwrite(g);
                self.takes.set_overwrite(g, on);
            }
            Key::End => self.end = !self.end,
            Key::Ret => self.takes.edit_out = if self.takes.edit_out == EditOut::Return { EditOut::Off } else { EditOut::Return },
            Key::Absolute => self.takes.relative = false,
            Key::Relative => self.takes.relative = true,
            Key::Undo => {
                if let Some((n, was)) = self.last_store.take() {
                    // The last STORE undone (Automix Store Undo, V2 MAN p.202).
                    self.memories[n] = was;
                } else if !self.takes.is_running() {
                    self.takes.undo();
                    std::mem::swap(&mut self.title, &mut self.undo_title);
                }
            }
            Key::New => {
                if !self.takes.is_running() {
                    // A new mix: the current scene at 00:00:00.00 (p.150).
                    let mut mix = Mix::default();
                    mix.cues.push(Cue { t: 0.0, kind: cue::SCENE, number: u16::from(self.last_scene), strip: None });
                    self.takes.replace(mix);
                    self.undo_title = std::mem::replace(&mut self.title, "New Mix".into());
                    self.last_store = None;
                }
            }
            Key::Motor => self.motor = !self.motor,
        }
    }

    /// Whether a key is ready to arm channels: REC ready, AUTO REC, or a take.
    pub fn arming(&self) -> bool {
        self.rec_ready || self.auto_rec || self.takes.is_rec()
    }

    /// [SEL] of automix channel `ch` (p.147): while REC is ready it arms the
    /// channel, or drops it out again. True if it did.
    pub fn sel(&mut self, ch: usize) -> bool {
        if !self.arming() || ch >= STRIPS {
            return false;
        }
        let armed = self.takes.is_held(ch);
        self.takes.hold(ch, !armed);
        true
    }

    /// TOUCH SENSE EDIT (p.201): a fader moved while a take records with FADER
    /// overwrite on arms its channel.
    pub fn touched(&mut self, ch: usize) {
        if self.takes.is_rec() && self.takes.overwrite(group::FADER) && !self.takes.is_held(ch) {
            self.takes.hold(ch, true);
        }
    }

    pub fn is_armed(&self, ch: usize) -> bool {
        self.takes.is_held(ch)
    }

    fn disarm(&mut self) {
        for ch in 0..STRIPS {
            self.takes.hold(ch, false);
        }
    }

    /// A take begins: UNDO brings back the mix it replaces, and its title.
    fn begin_take(&mut self) {
        self.takes.begin_take();
        self.undo_title = self.title.clone();
        self.last_store = None;
    }

    /// A pass from the incoming timecode `tc`: what the mix had by then recalled,
    /// a take with REC ready or AUTO REC.
    fn start_pass(&mut self, tc: f64) {
        let pos = tc - self.offset;
        let before = self.takes.cues_before(pos);
        let last_scene = before.iter().rposition(|q| q.kind == cue::SCENE);
        self.chase_scene = last_scene.map(|i| before[i].number.min(96) as u8);
        self.chase_libs = before[last_scene.map_or(0, |i| i + 1)..].to_vec();
        self.takes.start(pos);
        if self.rec_ready || self.auto_rec {
            self.begin_take();
        }
    }

    /// The pass stopped (STOP, or the timecode): a take is kept, END and RET
    /// rewriting it (p.152); the armed channels drop out.
    fn stop_pass(&mut self, c: &mut Console) {
        if self.takes.is_rec() {
            let ret = self.takes.edit_out == EditOut::Return;
            let end = self.end;
            for (ch, l, v) in self.with_prefs(|t| t.finish(end, ret)) {
                if let Some(s) = strip_of(ch) {
                    write(c, s, l, v);
                }
            }
        }
        self.takes.stop();
        self.disarm();
        self.chase_scene = None;
        self.chase_libs.clear();
        self.dirty = true;
    }

    /// The clock's start and stop: a pass starts when timecode starts coming in
    /// (while enabled), and stops when it stops.
    fn clock_moved(&mut self, c: &mut Console, now: f64) {
        let tc = self.timecode(now);
        if tc.is_some() && !self.tc_was && self.enable && !self.takes.is_running() {
            self.start_pass(tc.unwrap_or(0.0));
        } else if tc.is_none() && self.tc_was && self.takes.is_running() {
            self.stop_pass(c);
            self.rec_ready = false;
        }
        self.tc_was = tc.is_some();
    }

    /// A scene was recalled on the console (memory `scene`): kept by a take, and
    /// the next scene NEW starts with.
    pub fn scene_recalled(&mut self, scene: u8) {
        self.last_scene = scene.min(96);
        if self.takes.record_cue(cue::SCENE, u16::from(self.last_scene), None) {
            self.dirty = true;
        }
        self.resync = true;
    }

    /// A scene was stored into memory `scene`.
    pub fn scene_stored(&mut self, scene: u8) {
        self.last_scene = scene.min(96);
    }

    /// A library program recalled on the console (`kind` a `cue`, `strip` the
    /// edit buffer's strip or the effect's slot): kept by a take.
    pub fn library_recalled(&mut self, kind: u8, number: u16, strip: usize) {
        self.takes.record_cue(kind, number, Some(strip));
        self.resync = true;
    }

    /// REMOTE `r`'s control `code` operated, going to `value` (0-127): a take
    /// keeps it whatever is armed or boxed, as the recalls (p.147).
    pub fn remote_operated(&mut self, r: usize, code: u16, value: u8) {
        if self.takes.record_cue(cue::REMOTE, (code & 0x7f) << 7 | u16::from(value & 0x7f), Some(r.min(3))) {
            self.dirty = true;
        }
    }

    /// The console's lanes into `values` (and which it has).
    fn read_all(&mut self, c: &Console) {
        self.values.clear();
        self.has.clear();
        for ch in 0..STRIPS {
            let s = strip_of(ch);
            for l in 0..lane::COUNT {
                let v = s.and_then(|s| read(c, s, l));
                self.values.push(v.unwrap_or(0.0));
                self.has.push(v.is_some());
            }
        }
    }

    /// Recalls a library cue onto the console.
    fn play_library(c: &mut Console, lib: &mut Library, q: &Cue) {
        let n = q.number as usize;
        let Some(target) = q.strip else { return };
        match q.kind {
            cue::EQ_LIB => {
                if let Some(s) = params::strip(target) {
                    c.recall_eq(lib, s, n);
                }
            }
            cue::DY_LIB => {
                if let Some(s) = params::strip(target) {
                    c.recall_dyn(lib, s, n);
                }
            }
            cue::EF_LIB => {
                c.recall_fx(lib, target, n);
            }
            cue::CH_LIB => {
                if let Some(s) = params::strip(target) {
                    c.recall_channel(lib, s, n);
                }
            }
            _ => {}
        }
    }

    /// Nothing to run at `now`: no pass, no timecode coming in or going away.
    pub fn idle(&self, now: f64) -> bool {
        !self.takes.is_running() && !self.tc_was && self.timecode(now).is_none()
    }

    /// Runs the automix to `now`: its clock, the recalls due (a scene is the
    /// host's: its memory is answered, and the host calls again once it has
    /// recalled it), then the lanes. None when nothing is left for the host.
    pub fn tick(&mut self, c: &mut Console, lib: &mut Library, now: f64) -> Option<u8> {
        self.clock_moved(c, now);
        if !self.takes.is_running() {
            return None;
        }
        if let Some(scene) = self.chase_scene.take() {
            self.resync = true;
            return Some(scene);
        }
        for q in std::mem::take(&mut self.chase_libs) {
            Self::play_library(c, lib, &q);
        }
        let pos = self.position(now);
        while let Some(q) = self.takes.next_cue(pos) {
            if q.kind == cue::SCENE {
                self.last_scene = q.number.min(96) as u8;
                self.resync = true;
                return Some(self.last_scene);
            }
            if q.kind == cue::REMOTE {
                self.remote_due.push(q);
                continue;
            }
            Self::play_library(c, lib, &q);
            self.resync = true;
        }
        self.read_all(c);
        if std::mem::take(&mut self.resync) {
            self.takes.resync(&self.values);
        }
        // REC Recall Safe Faders (p.201): off, a Recall Safe fader's channel stays out of a take.
        for ch in 0..STRIPS {
            let st = &*c.state;
            let safe = !self.prefs.rec_safe_faders && st.recall_safe_on && st.recall_safe.get(ch).copied().unwrap_or(false);
            self.takes.set_safe(ch, safe);
        }
        let before = self.values.clone();
        let mut values = std::mem::take(&mut self.values);
        let wrote = self.with_prefs(|t| t.tick(pos, &mut values));
        self.values = values;
        if wrote {
            for (i, (&v, &was)) in self.values.iter().zip(&before).enumerate() {
                if self.has[i] && v.round() != was.round() {
                    if let Some(s) = strip_of(i / lane::COUNT) {
                        write(c, s, i % lane::COUNT, v);
                    }
                }
            }
        }
        None
    }

    /// `f` on the takes as the preferences have them: Surround X, Y Edit off,
    /// the surround pans play as with their Overwrite box off.
    fn with_prefs<R>(&mut self, f: impl FnOnce(&mut shared::Automix) -> R) -> R {
        let boxed = self.takes.overwrite(group::SURROUND);
        if !self.prefs.surround_xy {
            self.takes.set_overwrite(group::SURROUND, false);
        }
        let r = f(&mut self.takes);
        self.takes.set_overwrite(group::SURROUND, boxed);
        r
    }

    /// The values the Fader Edit page shows (p.151): channel `ch`'s fader now
    /// and, while a pass runs, the existing data's.
    pub fn fader(&self, c: &Console, ch: usize) -> (f32, Option<f32>) {
        let now = strip_of(ch).and_then(|s| read(c, s, lane::FADER)).unwrap_or(0.0);
        (now, self.takes.existing(ch, lane::FADER))
    }

    // ---- memories ----------------------------------------------------------------------

    /// The memory the mixes use (the current one, its UNDO and the memories).
    pub fn used(&self) -> usize {
        mix_bytes(self.takes.mix())
            + mix_bytes(self.takes.undo_mix())
            + self.memories.iter().flatten().map(|m| mix_bytes(&m.mix)).sum::<usize>()
    }

    pub fn free(&self) -> usize {
        CAPACITY.saturating_sub(self.used())
    }

    /// A mix's size as AUTOMIX 1/7 shows it: with Show Compact Size (V2 MAN
    /// p.202), its compact dump's (`midi::mixdump`).
    pub fn shown_size(&self, mix: &Mix) -> usize {
        if self.prefs.compact_size && !mix.is_empty() {
            crate::midi::mixdump::mix_to_bytes(mix, true).len()
        } else {
            mix_bytes(mix)
        }
    }

    /// The memory used as AUTOMIX 1/7 shows it.
    pub fn shown_used(&self) -> usize {
        self.shown_size(self.takes.mix())
            + self.shown_size(self.takes.undo_mix())
            + self.memories.iter().flatten().map(|m| self.shown_size(&m.mix)).sum::<usize>()
    }

    /// STORE the current mix into memory `n` with the current title; false
    /// when the memory is full (p.88's "Memory Full").
    pub fn store(&mut self, n: usize) -> bool {
        if n >= MEMORIES {
            return false;
        }
        let was = self.memories[n].as_ref().map_or(0, |m| mix_bytes(&m.mix));
        if self.used() - was + mix_bytes(self.takes.mix()) > CAPACITY {
            return false;
        }
        let title = if self.title.trim().is_empty() { format!("Automix {}", n + 1) } else { self.title.clone() };
        let was = self.memories[n].replace(Memory { title, mix: self.takes.mix().clone() });
        self.last_store = self.prefs.store_undo.then_some((n, was));
        self.dirty = true;
        true
    }

    /// STORE as another console's link message asks (V2 MAN p.271): the current
    /// mix into memory `n`, under the title it gives ("": as `store`).
    pub fn store_titled(&mut self, n: usize, title: &str) -> bool {
        if !self.store(n) {
            return false;
        }
        if let Some(m) = self.memories[n].as_mut().filter(|_| !title.trim().is_empty()) {
            m.title = title.trim_end().chars().take(16).collect();
        }
        true
    }

    /// A mix received in a bulk dump into memory `n`, titled `title`; false when
    /// it doesn't fit ("Memory Full") or `n` is no memory.
    pub fn put_memory(&mut self, n: usize, title: &str, mix: Mix) -> bool {
        if n >= MEMORIES {
            return false;
        }
        let was = self.memories[n].as_ref().map_or(0, |m| mix_bytes(&m.mix));
        if self.used() - was + mix_bytes(&mix) > CAPACITY {
            return false;
        }
        let title =
            if title.trim().is_empty() { format!("Automix {}", n + 1) } else { title.trim_end().chars().take(16).collect() };
        self.memories[n] = Some(Memory { title, mix });
        self.dirty = true;
        true
    }

    /// RECALL memory `n` into the current mix (the current one to UNDO); false if it is empty.
    pub fn recall(&mut self, n: usize) -> bool {
        let Some(m) = self.memories.get(n).cloned().flatten() else { return false };
        if self.takes.is_running() {
            return false;
        }
        self.takes.replace(m.mix);
        self.undo_title = std::mem::replace(&mut self.title, m.title);
        self.last_store = None;
        self.dirty = true;
        true
    }

    /// CLEAR memory `n`; A.CLR all of them (neither undone, p.150).
    pub fn clear(&mut self, n: usize) -> bool {
        let had = self.memories.get_mut(n).and_then(Option::take).is_some();
        self.dirty |= had;
        had
    }

    pub fn clear_all(&mut self) {
        self.memories = Default::default();
        self.dirty = true;
    }

    // ---- the editors -------------------------------------------------------------------

    /// Whether channel `ch` is in `channels`.
    fn has_channel(channels: u64, ch: usize) -> bool {
        ch < 64 && channels >> ch & 1 != 0
    }

    /// A move and a cue as AUTOMIX 4/7's choice picks them.
    fn picks(channels: u64, params: u32) -> (impl Fn(usize, usize) -> bool, impl Fn(&Cue) -> bool) {
        (
            move |s: usize, l: usize| Self::has_channel(channels, s) && params & param_of_lane(l) != 0,
            move |q: &Cue| {
                params & param_of(q) != 0
                    && (matches!(q.kind, cue::SCENE | cue::REMOTE)
                        || channel_of_cue(q).is_some_and(|ch| Self::has_channel(channels, ch)))
            },
        )
    }

    /// ERASE (p.154).
    pub fn erase(&mut self, r: &Range) {
        let (m, q) = Self::picks(r.channels, self.edit_params(r.params));
        self.undo_title = self.title.clone();
        self.last_store = None;
        self.takes.edit(|mix| mix.erase(r.from, r.to, &Which { moves: &m, cues: &q }));
        self.dirty = true;
    }

    /// COPY, or MOVE (MERGE from a memory) (p.154): false if the Source memory is empty.
    pub fn copy(&mut self, r: &Range, moving: bool) -> bool {
        let (m, q) = Self::picks(r.channels, self.edit_params(r.params));
        let one = (r.channels.count_ones() == 1).then(|| r.channels.trailing_zeros() as usize);
        let strip_to = one.zip(r.dest_channel).filter(|(a, b)| a != b);
        let source = match r.source {
            Some(n) => match self.memories.get(n).cloned().flatten() {
                Some(mem) => Some(mem.mix),
                None => return false,
            },
            None => None,
        };
        // Copy Initial Faders (V2 MAN p.202): each fader where the data had it at the In Time.
        let mut initial = Vec::new();
        if self.prefs.copy_initial_faders && r.params & param::FADER != 0 {
            let from = source.as_ref().unwrap_or(self.takes.mix());
            let at = (r.dest - f64::from(self.takes.return_time())).max(0.0);
            for ch in (0..STRIPS).filter(|&ch| Self::has_channel(r.channels, ch)) {
                let last = from.moves.iter().rfind(|mv| mv.strip == ch && mv.lane == lane::FADER && mv.t <= r.from + 1e-9);
                if let Some(mv) = last {
                    let strip = strip_to.map_or(ch, |(_, to)| to);
                    initial.push(Move { t: at, strip, lane: lane::FADER, value: mv.value });
                }
            }
        }
        self.undo_title = self.title.clone();
        self.last_store = None;
        self.takes.edit(|mix| {
            let which = Which { moves: &m, cues: &q };
            match &source {
                // From a memory: COPY overwrites, MOVE merges (p.154's table).
                Some(src) => mix.copy(Some(src), r.from, r.to, &which, r.dest, strip_to, false, !moving),
                None => mix.copy(None, r.from, r.to, &which, r.dest, strip_to, moving, true),
            }
            if !initial.is_empty() {
                mix.moves.extend(initial);
                mix.sort();
            }
        });
        self.dirty = true;
        true
    }

    /// The Parameters an edit works on: the surround pans only with Surround X, Y Edit.
    fn edit_params(&self, params: u32) -> u32 {
        if self.prefs.surround_xy {
            params
        } else {
            params & !param::SURR
        }
    }

    /// Trim Edit (p.154): the chosen channels' faders and sends moved by `db`,
    /// reached `fade_in` seconds after the In Time and left `fade_out` before the Out Time.
    pub fn trim(&mut self, r: &Range, db: f32, fade_in: f64, fade_out: f64) {
        let channels = r.channels;
        let params = r.params;
        let m = move |s: usize, l: usize| {
            Self::has_channel(channels, s)
                && (l == lane::FADER || (lane::AUX..lane::SUR_X).contains(&l))
                && params & param_of_lane(l) != 0
        };
        let q = |_: &Cue| false;
        // Each move's strip isn't known to `adjust`: the channels' law serves (STEREO's is trimmed on its own).
        let stereo_only = channels == 1 << MEMBERS;
        let law = if stereo_only { Y2Strip::Stereo.law() } else { Y2Strip::Mic(0).law() };
        let adjust = move |_: usize, v: f32, k: f32| {
            let step = v.round().clamp(0.0, 127.0) as u16;
            if step == 0 || k == 0.0 {
                return v;
            }
            db_step(law, step_db(law, step) + db * k).clamp(1, 127) as f32
        };
        self.undo_title = self.title.clone();
        self.last_store = None;
        self.takes.edit(|mix| mix.trim(r.from, r.to, &Which { moves: &m, cues: &q }, fade_in, fade_out, &adjust));
        self.dirty = true;
    }

    /// AUTOMIX 4/7's UNDO and the others' (p.146).
    pub fn undo(&mut self) {
        if !self.takes.is_running() {
            self.last_store = None;
            self.takes.undo();
            std::mem::swap(&mut self.title, &mut self.undo_title);
            self.dirty = true;
        }
    }

    /// The events an Event Edit page lists (5/7 the scenes and library recalls,
    /// 6/7 lane `l`'s moves of `param`), on channel `only` alone if given:
    /// their indexes into the mix's cues or moves.
    pub fn listed(&self, cues: bool, kind: u32, only: Option<usize>) -> Vec<usize> {
        let mix = self.takes.mix();
        if cues {
            return (0..mix.cues.len())
                .filter(|&i| {
                    let q = &mix.cues[i];
                    only.is_none_or(|ch| q.kind != cue::SCENE && channel_of_cue(q) == Some(ch))
                })
                .collect();
        }
        (0..mix.moves.len())
            .filter(|&i| {
                let m = &mix.moves[i];
                Self::listed_lane(kind, m.lane) && only.is_none_or(|ch| m.strip == ch)
            })
            .collect()
    }

    /// 6/7's CH ON, PAN and FADER: which lanes they list.
    fn listed_lane(kind: u32, l: usize) -> bool {
        match kind {
            param::CH_ON => l == lane::ON,
            param::PAN => l == lane::PAN || l == lane::PAN_R,
            _ => l == lane::FADER,
        }
    }

    /// An event moved on a list: its time, channel, kind, number or value
    /// changed (the list re-sorts; p.155); its index after.
    pub fn set_event(&mut self, cues: bool, i: usize, f: impl FnOnce(&mut Move, &mut Cue)) -> usize {
        let mut out = i;
        self.takes.change(|mix| {
            let mut dm = Move { t: 0.0, strip: 0, lane: 0, value: 0.0 };
            let mut dq = Cue { t: 0.0, kind: 0, number: 0, strip: None };
            if cues {
                let Some(q) = mix.cues.get_mut(i) else { return };
                f(&mut dm, q);
                q.t = q.t.max(0.0);
                let q = *q;
                mix.cues.remove(i);
                out = mix.cues.partition_point(|x| x.t <= q.t);
                mix.cues.insert(out, q);
            } else {
                let Some(m) = mix.moves.get_mut(i) else { return };
                f(m, &mut dq);
                m.t = m.t.max(0.0);
                let m = *m;
                mix.moves.remove(i);
                out = mix.moves.partition_point(|x| x.t <= m.t);
                mix.moves.insert(out, m);
            }
        });
        self.dirty = true;
        out
    }

    /// DUPLICATE (a copy after it), DELETE, and INSERT at `t` (a scene recall, or
    /// a move of lane `l` on channel `ch` as the console has it now).
    pub fn duplicate(&mut self, cues: bool, i: usize) {
        self.takes.change(|mix| {
            if cues {
                if let Some(&q) = mix.cues.get(i) {
                    mix.cues.insert(i + 1, q);
                }
            } else if let Some(&m) = mix.moves.get(i) {
                mix.moves.insert(i + 1, m);
            }
        });
        self.dirty = true;
    }

    pub fn delete(&mut self, cues: bool, i: usize) {
        self.takes.change(|mix| {
            if cues {
                if i < mix.cues.len() {
                    mix.cues.remove(i);
                }
            } else if i < mix.moves.len() {
                mix.moves.remove(i);
            }
        });
        self.dirty = true;
    }

    /// INSERT on 5/7: a scene recall (the current scene) at `t`; its index.
    pub fn insert_cue(&mut self, t: f64) -> usize {
        let q = Cue { t: t.max(0.0), kind: cue::SCENE, number: u16::from(self.last_scene), strip: None };
        let mut at = 0;
        self.takes.change(|mix| {
            at = mix.cues.partition_point(|x| x.t <= q.t);
            mix.cues.insert(at, q);
        });
        self.dirty = true;
        at
    }

    /// INSERT on 6/7: a move of lane `l` on channel `ch` at `t`, the console's value now; its index.
    pub fn insert_move(&mut self, c: &Console, t: f64, ch: usize, l: usize) -> usize {
        let value = strip_of(ch).and_then(|s| read(c, s, l)).unwrap_or(0.0);
        let m = Move { t: t.max(0.0), strip: ch, lane: l, value };
        let mut at = 0;
        self.takes.change(|mix| {
            at = mix.moves.partition_point(|x| x.t <= m.t);
            mix.moves.insert(at, m);
        });
        self.dirty = true;
        at
    }

    // ---- the show's copy ---------------------------------------------------------------

    /// All of it as text, for the show (not the undo buffer, nor the pass).
    pub fn to_text(&self) -> String {
        use std::fmt::Write;
        let t = &self.takes;
        let mut s = String::from("automix 1\n");
        let _ = writeln!(
            s,
            "set {} {} {} {} {} {} {} {} {} {} {} {}",
            self.enable as u8,
            self.reference as u8,
            self.frames as u8,
            self.offset,
            self.int_start,
            self.end as u8,
            (t.edit_out == EditOut::Return) as u8,
            t.relative as u8,
            t.return_time(),
            self.motor as u8,
            self.beats,
            self.note
        );
        let over: Vec<String> = (0..group::COUNT).map(|g| (t.overwrite(g) as u8).to_string()).collect();
        let _ = writeln!(s, "over {}", over.join(" "));
        let caps: Vec<String> = self.captures.iter().map(f64::to_string).collect();
        let _ = writeln!(s, "capture {}", caps.join(" "));
        let _ = writeln!(s, "scene {}", self.last_scene);
        let _ = writeln!(s, "title {}", escape(&self.title));
        write_mix(&mut s, t.mix());
        for (n, m) in self.memories.iter().enumerate() {
            if let Some(m) = m {
                let _ = writeln!(s, "memory {} {}", n, escape(&m.title));
                write_mix(&mut s, &m.mix);
            }
        }
        s
    }

    /// Read back from `to_text` (an empty or foreign text: the defaults).
    pub fn from_text(text: &str) -> Self {
        let mut a = Self::default();
        let mut mix = Mix::default();
        let mut memory: Option<(usize, String, Mix)> = None;
        let finish = |a: &mut Self, memory: &mut Option<(usize, String, Mix)>| {
            if let Some((n, title, mut m)) = memory.take() {
                m.sort();
                if n < MEMORIES {
                    a.memories[n] = Some(Memory { title, mix: m });
                }
            }
        };
        for line in text.lines() {
            let mut w = line.split_whitespace();
            let Some(head) = w.next() else { continue };
            let nums: Vec<f64> = line.split_whitespace().skip(1).filter_map(|x| x.parse().ok()).collect();
            let at = |k: usize| nums.get(k).copied().unwrap_or(0.0);
            match head {
                "set" if nums.len() >= 12 => {
                    a.enable = at(0) != 0.0;
                    a.reference = [Reference::Smpte, Reference::Mtc, Reference::Int, Reference::Midi][(at(1) as usize).min(3)];
                    a.frames = Frames::ALL[(at(2) as usize).min(3)];
                    a.offset = at(3);
                    a.int_start = at(4).max(0.0);
                    a.end = at(5) != 0.0;
                    a.takes.edit_out = if at(6) != 0.0 { EditOut::Return } else { EditOut::Off };
                    a.takes.relative = at(7) != 0.0;
                    a.takes.set_return_time(at(8) as f32);
                    a.motor = at(9) != 0.0;
                    a.beats = (at(10) as u8).clamp(1, 16);
                    a.note = [2u8, 4, 8, 16].into_iter().find(|&n| n == at(11) as u8).unwrap_or(4);
                }
                "over" => (0..group::COUNT).for_each(|g| a.takes.set_overwrite(g, at(g) != 0.0)),
                "capture" => (0..CAPTURES).for_each(|k| a.captures[k] = at(k).max(0.0)),
                "scene" => a.last_scene = (at(0) as u8).min(96),
                "title" => a.title = unescape(line.get(6..).unwrap_or("")),
                "memory" => {
                    finish(&mut a, &mut memory);
                    let rest = line.splitn(3, ' ').nth(2).unwrap_or("");
                    memory = Some((at(0) as usize, unescape(rest), Mix::default()));
                }
                "m" | "c" => {
                    let target = match &mut memory {
                        Some((_, _, m)) => m,
                        None => &mut mix,
                    };
                    if head == "m" && nums.len() >= 4 && (at(1) as usize) < STRIPS && (at(2) as usize) < lane::COUNT {
                        target.moves.push(Move {
                            t: at(0).max(0.0),
                            strip: at(1) as usize,
                            lane: at(2) as usize,
                            value: at(3) as f32,
                        });
                    } else if head == "c" && nums.len() >= 3 && at(1) < f64::from(cue::KINDS) {
                        let strip = line.split_whitespace().nth(4).and_then(|x| x.parse().ok());
                        target.cues.push(Cue { t: at(0).max(0.0), kind: at(1) as u8, number: at(2) as u16, strip });
                    }
                }
                _ => {}
            }
        }
        finish(&mut a, &mut memory);
        a.takes.set_mixes(mix, Mix::default());
        a
    }

    /// The show's copy read again (a show loaded): the settings, mixes and
    /// memories it had; a pass running stops.
    pub fn load(&mut self, text: &str) {
        let prefs = self.prefs;
        *self = Self::from_text(text);
        self.prefs = prefs;
    }
}

fn write_mix(s: &mut String, mix: &Mix) {
    use std::fmt::Write;
    for m in &mix.moves {
        let _ = writeln!(s, "m {} {} {} {}", m.t, m.strip, m.lane, m.value);
    }
    for q in &mix.cues {
        match q.strip {
            Some(st) => {
                let _ = writeln!(s, "c {} {} {} {}", q.t, q.kind, q.number, st);
            }
            None => {
                let _ = writeln!(s, "c {} {} {} -", q.t, q.kind, q.number);
            }
        }
    }
}

/// A title on its line: spaces and percent signs as %20 and %25.
fn escape(t: &str) -> String {
    t.chars()
        .map(|c| match c {
            '%' => "%25".to_string(),
            ' ' => "%20".to_string(),
            c if c.is_control() => String::new(),
            c => c.to_string(),
        })
        .collect()
}

fn unescape(t: &str) -> String {
    t.trim().replace("%20", " ").replace("%25", "%").chars().take(16).collect()
}

#[cfg(test)]
mod tests;
