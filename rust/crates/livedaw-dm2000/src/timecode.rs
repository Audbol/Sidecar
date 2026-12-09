//! The timecode the DM2000's Automix runs on (V2 Owner's Manual pp.194,
//! 201-202, 277-278): the Time Reference's sources and frame rates, the
//! internal generator from its INT START TIME, MTC and MIDI Clock as they come
//! in, and the Time Signature map MIDI Clock's bars and beats are read with.
//!
//! Times are seconds. MIDI Clock's are clocks at a quarter note a half second
//! (120 to the minute) whatever its tempo, so a mix recorded against it plays
//! back with the song at any tempo.

/// TIME REFERENCE (p.201): what the Automix runs on. Sidecar has one MIDI input,
/// the console's, so MTC (the MTC TIME CODE INPUT) and MIDI (MTC on MIDI IN) are
/// both what comes in there; SMPTE has no input here. RECORDER is Sidecar's: the
/// multitrack recorder's play position, as the host hands it over.
#[derive(Clone, Copy, PartialEq, Eq, Debug, Default)]
#[repr(i32)]
pub enum Reference {
    #[default]
    Internal,
    Smpte,
    MidiClock,
    Mtc,
    Midi,
    Recorder,
}

impl Reference {
    pub const ALL: [Reference; 6] =
        [Reference::Internal, Reference::Smpte, Reference::MidiClock, Reference::Mtc, Reference::Midi, Reference::Recorder];

    pub fn from_i32(v: i32) -> Option<Self> {
        usize::try_from(v).ok().and_then(|i| Self::ALL.get(i).copied())
    }

    /// The name the Time Reference page gives it.
    pub fn name(self) -> &'static str {
        match self {
            Reference::Internal => "INTERNAL",
            Reference::Smpte => "SMPTE",
            Reference::MidiClock => "MIDI CLOCK",
            Reference::Mtc => "MTC",
            Reference::Midi => "MIDI",
            Reference::Recorder => "RECORDER",
        }
    }

    /// Whether it comes from outside (the Automix chases it; PLAY can't start it).
    pub fn is_external(self) -> bool {
        self != Reference::Internal
    }

    fn reads_mtc(self) -> bool {
        matches!(self, Reference::Mtc | Reference::Midi)
    }
}

/// FRAMES (p.201): 30, 30D, 29.97, 29.97D, 25 and 24.
#[derive(Clone, Copy, PartialEq, Eq, Debug, Default)]
#[repr(i32)]
pub enum Frames {
    #[default]
    F30,
    F30D,
    F2997,
    F2997D,
    F25,
    F24,
}

impl Frames {
    pub const ALL: [Frames; 6] = [Frames::F30, Frames::F30D, Frames::F2997, Frames::F2997D, Frames::F25, Frames::F24];

    pub fn from_i32(v: i32) -> Option<Self> {
        usize::try_from(v).ok().and_then(|i| Self::ALL.get(i).copied())
    }

    pub fn name(self) -> &'static str {
        ["30", "30D", "29.97", "29.97D", "25", "24"][self as usize]
    }

    /// Frames a second as the labels count them.
    pub fn nominal(self) -> i64 {
        match self {
            Frames::F25 => 25,
            Frames::F24 => 24,
            _ => 30,
        }
    }

    /// Frames a second as they run.
    pub fn rate(self) -> f64 {
        match self {
            Frames::F2997 | Frames::F2997D => 30000.0 / 1001.0,
            f => f.nominal() as f64,
        }
    }

    /// Drop-frame labels: frames 0 and 1 skipped at each minute but every tenth.
    pub fn is_drop(self) -> bool {
        matches!(self, Frames::F30D | Frames::F2997D)
    }

    /// The label (((h * 60 + m) * 60 + s) * nominal + f) of the frame `seconds` falls in.
    pub fn label(self, seconds: f64) -> i64 {
        let n = (seconds.max(0.0) * self.rate() + 1e-6).floor() as i64;
        if !self.is_drop() {
            return n;
        }
        let (tens, rest) = (n / 17982, n % 17982);
        n + 18 * tens + if rest < 2 { 0 } else { 2 * ((rest - 2) / 1798) }
    }

    /// Where label `label` starts, in seconds.
    pub fn seconds(self, label: i64) -> f64 {
        let label = label.max(0);
        let frames = if self.is_drop() {
            let minutes = label / 1800;
            label - 2 * (minutes - minutes / 10)
        } else {
            label
        };
        frames as f64 / self.rate()
    }

    /// A label's hours, minutes, seconds and frames.
    pub fn parts(self, label: i64) -> [i64; 4] {
        let fps = self.nominal();
        let (f, s) = (label.max(0) % fps, label.max(0) / fps);
        [(s / 3600) % 24, (s / 60) % 60, s % 60, f]
    }

    /// The label of hours, minutes, seconds and frames.
    pub fn from_parts(self, p: [i64; 4]) -> i64 {
        ((p[0] * 60 + p[1]) * 60 + p[2]) * self.nominal() + p[3]
    }

    /// `seconds` as the counters show it: "hh:mm:ss.ff".
    pub fn text(self, seconds: f64) -> String {
        let [h, m, s, f] = self.parts(self.label(seconds));
        format!("{h:02}:{m:02}:{s:02}.{f:02}")
    }
}

/// The Time Signature map (p.202): from bar `bar` (1 the first) on, `beats` beats a
/// bar of note `note` (2, 4, 8 or 16). The first entry, at bar 1, can't be removed.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub struct Signature {
    pub bar: u32,
    pub beats: u8,
    pub note: u8,
}

/// MIDI Clock's clocks a quarter note.
pub const CLOCKS_PER_QUARTER: i64 = 24;
/// MIDI Clock's clocks in a second of Sidecar's time (a quarter note a half second).
pub const CLOCKS_PER_SECOND: f64 = 48.0;
/// The map's most entries.
pub const SIGNATURES: usize = 32;

/// Incoming timecode older than this has stopped (p.278's Drop Out Time; Sidecar's
/// default: about six frames, in seconds).
pub const DROP_OUT: f64 = 0.2;

#[derive(Clone, Copy, Debug, Default)]
struct Mtc {
    pieces: [u8; 8],
    seen: u8,
    /// The position decoded, the steady clock's time then, and its frame rate.
    pos: f64,
    at: f64,
    /// The last quarter frame's time.
    heard: Option<f64>,
    /// A whole time has been read since the quarter frames started.
    valid: bool,
}

#[derive(Clone, Copy, Debug, Default)]
struct Clock {
    clocks: i64,
    playing: bool,
    at: f64,
    /// Seconds between clocks, smoothed.
    period: f64,
}

/// The Automix's timecode: its settings and what comes in.
#[derive(Clone, Debug)]
pub struct Timecode {
    pub reference: Reference,
    pub frames: Frames,
    /// INT START TIME (p.194): where the internal generator starts.
    pub int_start: f64,
    /// OFFSET (p.194): the events play this much later on the incoming timecode (less than 0: earlier).
    pub offset: f64,
    /// Receive Full Frame Message (p.278): an MTC full frame locates the Automix.
    pub full_frame: bool,
    /// Drop Out Time (p.278), in seconds.
    pub drop_out: f64,
    signatures: Vec<Signature>,
    gen_running: bool,
    gen_from: f64,
    gen_at: f64,
    mtc: Mtc,
    clock: Clock,
    /// The recorder (RECORDER): rolling or not, its position and when the host read it.
    recorder: Option<(f64, f64)>,
}

impl Default for Timecode {
    fn default() -> Self {
        Self {
            reference: Reference::Internal,
            frames: Frames::F30,
            int_start: 0.0,
            offset: 0.0,
            full_frame: true,
            drop_out: DROP_OUT,
            signatures: vec![Signature { bar: 1, beats: 4, note: 4 }],
            gen_running: false,
            gen_from: 0.0,
            gen_at: 0.0,
            mtc: Mtc::default(),
            clock: Clock::default(),
            recorder: None,
        }
    }
}

impl Timecode {
    // ---- the internal generator ------------------------------------------------------------

    /// The internal generator starts from INT START TIME at `now`.
    pub fn start_generator(&mut self, now: f64) {
        self.gen_running = true;
        self.gen_from = self.int_start;
        self.gen_at = now;
    }

    pub fn stop_generator(&mut self) {
        self.gen_running = false;
    }

    pub fn is_generator_running(&self) -> bool {
        self.gen_running
    }

    // ---- what comes in ---------------------------------------------------------------------

    /// The recorder's play position (RECORDER): `Some(seconds)` while it rolls, at `now`.
    pub fn recorder_at(&mut self, position: Option<f64>, now: f64) {
        self.recorder = position.map(|p| (p, now));
    }

    /// MTC (quarter frames, full frames) and MIDI Clock (p.201: Song Position
    /// Pointer, F8, FA, FB, FC) received at `now`. True if it was one of them.
    /// An MTC full frame: Some(its position) in `located`, for the Automix to follow.
    pub fn midi_in(&mut self, bytes: &[u8], now: f64) -> (bool, Option<f64>) {
        match bytes {
            [0xF1, d, ..] => {
                let (piece, nibble) = (usize::from(d >> 4) & 7, d & 0x0F);
                if self.mtc.heard.is_none_or(|h| now - h >= self.drop_out) {
                    // Quarter frames again after a silence: the time is read anew.
                    self.mtc.valid = false;
                    self.mtc.seen = 0;
                }
                self.mtc.pieces[piece] = nibble;
                self.mtc.seen = if piece == 0 { 1 } else { self.mtc.seen | 1 << piece };
                self.mtc.heard = Some(now);
                if piece == 7 && self.mtc.seen == 0xFF {
                    let p = self.mtc.pieces;
                    let frames = self.mtc_frames((p[7] >> 1) & 3);
                    let label = frames.from_parts([
                        i64::from(p[6] | (p[7] & 1) << 4),
                        i64::from(p[4] | p[5] << 4),
                        i64::from(p[2] | p[3] << 4),
                        i64::from(p[0] | p[1] << 4),
                    ]);
                    // The eight quarter frames took two frames: the time sent began then.
                    self.mtc.pos = frames.seconds(label) + 2.0 / frames.rate();
                    self.mtc.at = now;
                    self.mtc.valid = true;
                }
                (true, None)
            }
            [0xF0, 0x7F, _, 0x01, 0x01, h, m, s, f, ..] => {
                let frames = self.mtc_frames((h >> 5) & 3);
                self.mtc.pos =
                    frames.seconds(frames.from_parts([i64::from(h & 0x1F), i64::from(*m), i64::from(*s), i64::from(*f)]));
                self.mtc.at = now;
                (true, (self.full_frame && self.reference.reads_mtc()).then_some(self.mtc.pos))
            }
            [0xF8, ..] => {
                if self.clock.playing {
                    let gap = now - self.clock.at;
                    if gap > 0.0 && gap < 0.5 {
                        self.clock.period = if self.clock.period > 0.0 { self.clock.period * 0.8 + gap * 0.2 } else { gap };
                    }
                    self.clock.clocks += 1;
                    self.clock.at = now;
                }
                (true, None)
            }
            [0xFA, ..] => {
                // START: from the beginning.
                self.clock = Clock { clocks: 0, playing: true, at: now, period: self.clock.period };
                (true, None)
            }
            [0xFB, ..] => {
                // CONTINUE: from where it is.
                self.clock.playing = true;
                self.clock.at = now;
                (true, None)
            }
            [0xFC, ..] => {
                self.clock.playing = false;
                (true, None)
            }
            [0xF2, lsb, msb, ..] => {
                // Song Position Pointer: sixteenth notes, six clocks each.
                self.clock.clocks = (i64::from(lsb & 0x7F) | i64::from(msb & 0x7F) << 7) * 6;
                (true, None)
            }
            _ => (false, None),
        }
    }

    /// MTC's rate bits as a frame rate: 30 drop runs at 29.97, and 30 does when FRAMES is
    /// 29.97 (MTC has no 29.97 non-drop of its own).
    fn mtc_frames(&self, rate: u8) -> Frames {
        match rate & 3 {
            0 => Frames::F24,
            1 => Frames::F25,
            2 => Frames::F2997D,
            _ if self.frames == Frames::F2997 => Frames::F2997,
            _ => Frames::F30,
        }
    }

    /// The timecode at `now` (seconds; MIDI Clock's a quarter note a half second),
    /// or None while none runs.
    pub fn time(&self, now: f64) -> Option<f64> {
        match self.reference {
            Reference::Internal => self.gen_running.then(|| self.gen_from + (now - self.gen_at).max(0.0)),
            Reference::Smpte => None,
            Reference::Mtc | Reference::Midi => {
                let heard = self.mtc.heard?;
                let fresh = self.mtc.valid && now - heard < self.drop_out;
                fresh.then(|| self.mtc.pos + (now - self.mtc.at).clamp(0.0, self.drop_out))
            }
            Reference::MidiClock => {
                let c = &self.clock;
                let fresh = c.playing && now - c.at < 0.5;
                let part = if c.period > 0.0 { ((now - c.at) / c.period).clamp(0.0, 1.0) } else { 0.0 };
                fresh.then(|| (c.clocks as f64 + part) / CLOCKS_PER_SECOND)
            }
            Reference::Recorder => self.recorder.map(|(p, at)| p + (now - at).clamp(0.0, 0.1)),
        }
    }

    /// Where the counter stands while nothing runs: the generator's start, the last MTC, the clock.
    pub fn resting(&self) -> f64 {
        match self.reference {
            Reference::Internal => self.int_start,
            Reference::Mtc | Reference::Midi => self.mtc.pos,
            Reference::MidiClock => self.clock.clocks as f64 / CLOCKS_PER_SECOND,
            Reference::Smpte | Reference::Recorder => 0.0,
        }
    }

    // ---- the Time Signature map ------------------------------------------------------------

    pub fn signatures(&self) -> &[Signature] {
        &self.signatures
    }

    /// Entry `index` set (or added after the last), kept in bar order; the first stays at
    /// bar 1. False when it can't be (a bar taken, too many entries).
    pub fn set_signature(&mut self, index: usize, s: Signature) -> bool {
        let s = Signature {
            bar: if index == 0 { 1 } else { s.bar.clamp(2, 9999) },
            beats: s.beats.clamp(1, 16),
            note: [2u8, 4, 8, 16].into_iter().min_by_key(|n| n.abs_diff(s.note)).unwrap_or(4),
        };
        if index > self.signatures.len() || (index == self.signatures.len() && index >= SIGNATURES) {
            return false;
        }
        if self.signatures.iter().enumerate().any(|(i, x)| i != index && x.bar == s.bar) {
            return false;
        }
        if index == self.signatures.len() {
            self.signatures.push(s);
        } else {
            self.signatures[index] = s;
        }
        self.signatures.sort_by_key(|x| x.bar);
        true
    }

    /// Entry `index` removed (not the first).
    pub fn remove_signature(&mut self, index: usize) -> bool {
        if index == 0 || index >= self.signatures.len() {
            return false;
        }
        self.signatures.remove(index);
        true
    }

    pub fn set_signatures(&mut self, list: Vec<Signature>) {
        self.signatures = vec![Signature { bar: 1, beats: 4, note: 4 }];
        for (i, s) in list.into_iter().enumerate().take(SIGNATURES) {
            let at = if i == 0 { 0 } else { self.signatures.len() };
            self.set_signature(at, s);
        }
    }

    /// MIDI Clock's clocks as (bar from 1, beat from 1, clock in the beat).
    pub fn bars(&self, clocks: i64) -> (i64, i64, i64) {
        let clocks = clocks.max(0);
        let mut start = 0i64;
        for (i, s) in self.signatures.iter().enumerate() {
            let per_beat = (CLOCKS_PER_QUARTER * 4 / i64::from(s.note.max(1))).max(1);
            let per_bar = per_beat * i64::from(s.beats.max(1));
            let bars = self.signatures.get(i + 1).map(|n| i64::from(n.bar) - i64::from(s.bar));
            if let Some(b) = bars.filter(|&b| clocks >= start + b * per_bar) {
                start += b * per_bar;
                continue;
            }
            let into = clocks - start;
            return (i64::from(s.bar) + into / per_bar, into % per_bar / per_beat + 1, into % per_beat);
        }
        (1, 1, 0)
    }

    /// Bar, beat and clock as MIDI Clock's clocks.
    pub fn clocks_of(&self, bar: i64, beat: i64, clock: i64) -> i64 {
        let bar = bar.max(1);
        let mut start = 0i64;
        for (i, s) in self.signatures.iter().enumerate() {
            let per_beat = (CLOCKS_PER_QUARTER * 4 / i64::from(s.note.max(1))).max(1);
            let per_bar = per_beat * i64::from(s.beats.max(1));
            let next = self.signatures.get(i + 1).map(|n| i64::from(n.bar));
            if next.is_some_and(|n| bar >= n) {
                start += (next.unwrap_or(0) - i64::from(s.bar)) * per_bar;
                continue;
            }
            let beat = (beat.max(1) - 1).min(i64::from(s.beats.max(1)) - 1);
            return start + (bar - i64::from(s.bar)) * per_bar + beat * per_beat + clock.clamp(0, per_beat - 1);
        }
        0
    }

    // ---- as the pages show it --------------------------------------------------------------

    /// A time as the counters show it: "hh:mm:ss.ff", or with MIDI CLOCK "bbb:bb:cc".
    pub fn text(&self, seconds: f64) -> String {
        if self.reference == Reference::MidiClock {
            let (bar, beat, clock) = self.bars((seconds.max(0.0) * CLOCKS_PER_SECOND + 1e-6).floor() as i64);
            return format!("{bar:03}:{beat:02}:{clock:02}");
        }
        self.frames.text(seconds)
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn frame_labels_count_as_the_rates_do() {
        let f = Frames::F25;
        assert_eq!(f.text(3661.5), "01:01:01.12");
        assert_eq!(f.label(f.seconds(1234)), 1234);
        // 29.97 drop: 00:01:00.02 follows 00:00:59.29; every tenth minute keeps its 00 and 01.
        let d = Frames::F2997D;
        let one = d.seconds(d.from_parts([0, 1, 0, 2]));
        assert_eq!(d.text(one), "00:01:00.02");
        assert_eq!(d.text(one - 0.5 / d.rate()), "00:00:59.29");
        let ten = d.seconds(d.from_parts([0, 10, 0, 0]));
        assert_eq!(d.text(ten), "00:10:00.00");
        assert!((ten - 600.0 * 1.0).abs() < 0.01, "drop frame keeps to the clock: {ten}");
        // 29.97 non-drop runs slow of the clock.
        assert!((Frames::F2997.seconds(Frames::F2997.from_parts([0, 10, 0, 0])) - 600.6).abs() < 0.01);
        for f in Frames::ALL {
            for label in [0, 1, 1799, 1800, 17982, 107892] {
                if !f.is_drop() || !(label % 1800 < 2 && (label / 1800) % 10 != 0) {
                    assert_eq!(f.label(f.seconds(label) + 1e-4), label, "{f:?} {label}");
                }
            }
        }
    }

    fn quarter_frames(tc: &mut Timecode, h: u8, m: u8, s: u8, f: u8, rate: u8, now: f64) {
        let pieces = [f & 15, f >> 4, s & 15, s >> 4, m & 15, m >> 4, h & 15, (h >> 4) | rate << 1];
        for (i, p) in pieces.iter().enumerate() {
            tc.midi_in(&[0xF1, (i as u8) << 4 | p], now + i as f64 * 0.008);
        }
    }

    #[test]
    fn mtc_runs_the_clock_and_stops_with_it() {
        let mut tc = Timecode { reference: Reference::Mtc, ..Default::default() };
        assert_eq!(tc.time(0.0), None);
        quarter_frames(&mut tc, 1, 2, 3, 4, 3, 10.0);
        let t = tc.time(10.06).unwrap();
        // 01:02:03.04 at 30, two frames on, as it came in; a few ms later.
        let expect = 3723.0 + 4.0 / 30.0 + 2.0 / 30.0;
        assert!((t - expect).abs() < 0.01, "{t} {expect}");
        assert_eq!(tc.time(11.0), None, "silent: stopped");
        // A full frame locates.
        let (was, at) = tc.midi_in(&[0xF0, 0x7F, 0x7F, 0x01, 0x01, 0x60, 0, 10, 0, 0xF7], 20.0);
        assert!(was && (at.unwrap() - 10.0).abs() < 1e-9);
        tc.full_frame = false;
        assert_eq!(tc.midi_in(&[0xF0, 0x7F, 0x7F, 0x01, 0x01, 0x60, 0, 10, 0, 0xF7], 20.0).1, None);
        // MIDI CLOCK ignores MTC.
        tc.reference = Reference::MidiClock;
        quarter_frames(&mut tc, 0, 0, 1, 0, 3, 30.0);
        assert_eq!(tc.time(30.07), None);
    }

    #[test]
    fn midi_clock_counts_bars_and_beats_on_the_map() {
        let mut tc = Timecode { reference: Reference::MidiClock, ..Default::default() };
        tc.midi_in(&[0xFA], 0.0);
        for k in 1..=96 {
            tc.midi_in(&[0xF8], k as f64 * 0.02);
        }
        let t = tc.time(96.0 * 0.02).unwrap();
        assert!((t - 2.0).abs() < 1e-6, "four quarter notes: two seconds of Sidecar's");
        assert_eq!(tc.text(t), "002:01:00");
        tc.midi_in(&[0xFC], 2.0);
        assert_eq!(tc.time(2.01), None);
        // Song Position Pointer: sixteenth 8, clock 48 (bar 1, beat 3), a second of Sidecar's.
        tc.midi_in(&[0xF2, 8, 0], 3.0);
        assert_eq!(tc.resting(), 1.0);
        // A 3/4 bar from bar 2, then 6/8 from bar 4.
        assert!(tc.set_signature(1, Signature { bar: 2, beats: 3, note: 4 }));
        assert!(tc.set_signature(2, Signature { bar: 4, beats: 6, note: 8 }));
        assert!(!tc.set_signature(3, Signature { bar: 4, beats: 2, note: 4 }), "a bar taken");
        assert_eq!(tc.bars(96), (2, 1, 0));
        assert_eq!(tc.bars(96 + 72), (3, 1, 0));
        assert_eq!(tc.bars(96 + 144), (4, 1, 0));
        assert_eq!(tc.bars(96 + 144 + 12 * 7), (5, 2, 0));
        for (bar, beat, clock) in [(1, 1, 0), (2, 3, 5), (4, 6, 11), (7, 2, 3)] {
            assert_eq!(tc.bars(tc.clocks_of(bar, beat, clock)), (bar, beat, clock));
        }
        assert!(!tc.remove_signature(0) && tc.remove_signature(1));
        assert_eq!(tc.signatures().len(), 2);
    }

    #[test]
    fn the_generator_starts_from_int_start_time() {
        let mut tc = Timecode { int_start: 3600.0, ..Default::default() };
        assert_eq!(tc.time(5.0), None);
        tc.start_generator(5.0);
        assert_eq!(tc.time(7.5), Some(3602.5));
        tc.stop_generator();
        assert_eq!(tc.time(8.0), None);
        tc.reference = Reference::Recorder;
        tc.recorder_at(Some(12.0), 1.0);
        assert!((tc.time(1.05).unwrap() - 12.05).abs() < 1e-9);
        tc.recorder_at(None, 2.0);
        assert_eq!(tc.time(2.0), None);
    }
}
