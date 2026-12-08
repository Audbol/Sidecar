//! Sidecar's timecode automix, shared by the consoles that have one (the
//! DM2000's, `livedaw_dm2000::automix`; the 02R's, `livedaw_02r::automix`): a
//! console's values recorded against a running clock and played back. It is
//! pure: the host hands it the clock's position and the values, and takes
//! back what playback set. The consoles' own keys and clocks are theirs.
//!
//! A console has strips, each with the same lanes: a lane is a level (a
//! fader, a send) or a value that steps (an ON, a pan, an EQ value), and is in
//! an overwrite group (the console's OVERWRITE FADER, ON...): a pass records a
//! lane only while its group is on.
//!
//! - A take punches strips in for the pass: every strip, or with TOUCH SENSE
//!   only those held (TOUCH), or held once in the pass (LATCH: no punch out).
//!   A lane may instead punch in by being moved (`Lane::by_moving`: the
//!   DM2000's pans, sends and EQ, which have no knob to hold): with TOUCH
//!   SENSE it records from its first move in the take to the take's end. A
//!   safe strip (the DM2000's Edit Safe) never punches in; its data plays.
//!   An armed strip (the DM2000's [AUTO] keys, `set_armed`) is punched in
//!   whole while a take records; with `arm_only` only those do without TOUCH
//!   SENSE. A strip's playback may be turned off (`set_playback`).
//! - A punched-in lane's take replaces the existing data as the pass reaches
//!   it (ABSOLUTE); a level's may instead shift it by as much as it has been
//!   moved (RELATIVE).
//! - At a punch out a level stays where it is until the existing data's next
//!   move (Edit Out OFF), glides back to the existing data over the RETURN time
//!   (RETURN), or goes on recording until the existing data meets it (TAKEOVER).
//!   A punch out is a strip let go, or the take ended while running.
//! - A take ended by a stop may rewrite the data to the end (`finish`: the
//!   02R's END, the DM2000's UPDATE TO END), or glide its levels back (RET,
//!   RETURN); with both a level goes back at once (the 02R) or over RETURN's
//!   time (`end_glides`: the DM2000), then stays.
//! - Cues (a scene or a library program recalled) are recorded at their time
//!   whatever the groups, and played back for the host to do.
//! - Events past the point a pass stops stay. UNDO swaps the mix with the one
//!   before the last take or edit.

pub mod mix;

pub use mix::{Cue, Mix, Move, Which};

/// The DM2000's RETURN TIME's range (V2 Owner's Manual p.200): 0.0 to 30.0 seconds.
pub const RETURN_TIME_MAX: f32 = 30.0;

/// What a lane is.
#[derive(Clone, Copy, PartialEq, Debug)]
pub enum LaneKind {
    /// A level (a fader, a send): from `min` (-oo: RELATIVE leaves it there)
    /// to `max`; it has moved when it changed by more than `moved`.
    Level { min: f32, max: f32, moved: f32 },
    /// A value that steps (an ON as 0 or 1, a pan, an EQ value).
    Step,
}

/// A lane of every strip: its kind and its overwrite group.
#[derive(Clone, Copy, PartialEq, Debug)]
pub struct Lane {
    pub kind: LaneKind,
    pub group: usize,
    /// With TOUCH SENSE, the lane punches in when it is moved in a take (and
    /// stays in to the take's end), not when its strip is held.
    pub by_moving: bool,
}

impl Lane {
    pub const fn level(min: f32, max: f32, moved: f32, group: usize) -> Self {
        Lane { kind: LaneKind::Level { min, max, moved }, group, by_moving: false }
    }

    pub const fn step(group: usize) -> Self {
        Lane { kind: LaneKind::Step, group, by_moving: false }
    }

    /// The lane, punched in by moving it (`by_moving`).
    pub const fn moved_in(self) -> Self {
        Lane { by_moving: true, ..self }
    }

    pub fn is_level(&self) -> bool {
        matches!(self.kind, LaneKind::Level { .. })
    }

    /// Whether a value moved from `was` to `now`.
    fn moved(&self, was: f32, now: f32) -> bool {
        match self.kind {
            LaneKind::Level { moved, .. } => (now - was).abs() > moved,
            LaneKind::Step => (now - was).abs() > 1e-6,
        }
    }

    /// `value` moved by `offset`; a level at its -oo stays.
    pub fn shifted(&self, value: f32, offset: f32) -> f32 {
        match self.kind {
            LaneKind::Level { min, max, .. } if value > min => (value + offset).clamp(min, max),
            _ => value,
        }
    }
}

/// TOUCH SENSE: which strips a take punches in.
#[derive(Clone, Copy, PartialEq, Eq, Debug, Default)]
pub enum TouchSense {
    /// Every strip.
    #[default]
    Off,
    /// A held strip, punched out when let go.
    Touch,
    /// A strip held once, for the rest of the pass.
    Latch,
}

/// EDIT OUT: what a level does at its punch out.
#[derive(Clone, Copy, PartialEq, Eq, Debug, Default)]
pub enum EditOut {
    #[default]
    Off,
    Takeover,
    Return,
}

#[derive(Clone, Copy, PartialEq, Debug, Default)]
enum Tail {
    #[default]
    None,
    /// Gliding from `from` back to the existing data, since `at`.
    Return { from: f32, at: f64 },
    /// Recording until the existing data, now below the level (`above`) or over it, meets it.
    Takeover { above: bool },
}

/// A strip's lane as the pass goes.
#[derive(Clone, Copy, Debug)]
struct Cell {
    /// The value as last seen or played.
    value: f32,
    /// The existing data's value now.
    base: f32,
    /// RELATIVE: the level's move from the existing data.
    offset: f32,
    tail: Tail,
    /// Recording now; and (a lane punched in by moving) moved in this take.
    punched: bool,
    latched: bool,
}

impl Cell {
    fn new(value: f32) -> Self {
        Self { value, base: value, offset: 0.0, tail: Tail::None, punched: false, latched: false }
    }
}

#[derive(Clone, Copy, Debug, Default)]
struct StripState {
    /// Any of its lanes recording.
    punched: bool,
    latched: bool,
    held: bool,
    /// Never punched in (the DM2000's Edit Safe).
    safe: bool,
    /// Punched in whole while a take records, whatever TOUCH SENSE (the DM2000's
    /// strip [AUTO] keys): every lane its group allows.
    armed: bool,
    /// Its data doesn't play (the DM2000's [AUTO] turned off in playback).
    off: bool,
}

/// One automix: its mix, its undo buffer and its pass.
#[derive(Clone, Debug)]
pub struct Automix {
    lanes: Vec<Lane>,
    /// Playback writes only while enabled (what plays is still followed).
    pub enable: bool,
    overwrite: Vec<bool>,
    pub relative: bool,
    pub touch: TouchSense,
    pub edit_out: EditOut,
    /// With `finish`'s END and RET, a level glides back over RETURN's time
    /// before it stays (the DM2000's TO END with RETURN), not at once (the 02R's).
    pub end_glides: bool,
    /// With TOUCH SENSE off, only the armed strips punch in (`set_armed`: the
    /// DM2000's [AUTO] keys), not every one.
    pub arm_only: bool,
    return_time: f32,
    return_max: f32,
    rec: bool,
    running: bool,
    mix: Mix,
    undo: Mix,
    now: f64,
    /// The first move and cue still to play.
    next: usize,
    next_cue: usize,
    cells: Vec<Cell>,
    strips: Vec<StripState>,
    /// A run started at `from`: the next tick takes the values as they are and
    /// sets what the existing data had by then.
    snapshot: bool,
    from: f64,
}

impl Automix {
    /// An automix of `strips` strips with `lanes` each, in `groups` overwrite groups (all on).
    pub fn new(strips: usize, lanes: Vec<Lane>, groups: usize) -> Self {
        Self {
            lanes,
            enable: true,
            overwrite: vec![true; groups],
            relative: false,
            touch: TouchSense::Off,
            edit_out: EditOut::Off,
            end_glides: false,
            arm_only: false,
            // Sidecar's choice: the manuals give the range, not the initial value.
            return_time: 1.0,
            return_max: RETURN_TIME_MAX,
            rec: false,
            running: false,
            mix: Mix::default(),
            undo: Mix::default(),
            now: 0.0,
            next: 0,
            next_cue: 0,
            cells: Vec::new(),
            strips: vec![StripState::default(); strips],
            snapshot: false,
            from: 0.0,
        }
    }

    pub fn lanes(&self) -> &[Lane] {
        &self.lanes
    }

    pub fn strips(&self) -> usize {
        self.strips.len()
    }

    /// Whether a pass records group `group`.
    pub fn overwrite(&self, group: usize) -> bool {
        self.overwrite.get(group).copied().unwrap_or(false)
    }

    pub fn set_overwrite(&mut self, group: usize, on: bool) {
        if let Some(g) = self.overwrite.get_mut(group) {
            *g = on;
        }
    }

    pub fn return_time(&self) -> f32 {
        self.return_time
    }

    /// RETURN's time, in 0.1 second steps up to its maximum.
    pub fn set_return_time(&mut self, seconds: f32) {
        if seconds.is_finite() {
            self.return_time = ((seconds.clamp(0.0, self.return_max) * 10.0).round() / 10.0).clamp(0.0, self.return_max);
        }
    }

    /// RETURN's longest time (the DM2000's 30 s, the 02R's 3 s).
    pub fn set_return_max(&mut self, seconds: f32) {
        self.return_max = seconds.max(0.0);
        self.set_return_time(self.return_time);
    }

    /// A take is recording.
    pub fn is_rec(&self) -> bool {
        self.rec
    }

    pub fn is_running(&self) -> bool {
        self.running
    }

    pub fn mix(&self) -> &Mix {
        &self.mix
    }

    /// What UNDO brings back.
    pub fn undo_mix(&self) -> &Mix {
        &self.undo
    }

    /// The clock's position: the pass's time.
    pub fn time(&self) -> f64 {
        self.now
    }

    /// Strip `strip` held or let go (TOUCH SENSE).
    pub fn hold(&mut self, strip: usize, held: bool) {
        if let Some(s) = self.strips.get_mut(strip) {
            s.held = held;
        }
    }

    pub fn is_held(&self, strip: usize) -> bool {
        self.strips.get(strip).is_some_and(|s| s.held)
    }

    /// Strip `strip` made safe or not: a safe strip never punches in, and its
    /// data plays (from the next tick).
    pub fn set_safe(&mut self, strip: usize, safe: bool) {
        if let Some(s) = self.strips.get_mut(strip) {
            s.safe = safe;
        }
    }

    pub fn is_safe(&self, strip: usize) -> bool {
        self.strips.get(strip).is_some_and(|s| s.safe)
    }

    /// Strip `strip` armed or not: while a take records an armed strip (not a
    /// safe one) is punched in whole, whatever TOUCH SENSE (from the next tick).
    pub fn set_armed(&mut self, strip: usize, armed: bool) {
        if let Some(s) = self.strips.get_mut(strip) {
            s.armed = armed;
        }
    }

    pub fn is_armed(&self, strip: usize) -> bool {
        self.strips.get(strip).is_some_and(|s| s.armed)
    }

    /// Strip `strip` punched out whole (the DM2000's [AUTO] in a take): not armed,
    /// its latches and its hold let go, so only a new touch or move punches it in again.
    pub fn punch_out(&mut self, strip: usize) {
        let lanes = self.lanes.len();
        if let Some(s) = self.strips.get_mut(strip) {
            s.armed = false;
            s.latched = false;
            s.held = false;
        }
        for c in self.cells.iter_mut().skip(strip * lanes).take(lanes) {
            c.latched = false;
        }
    }

    /// Strip `strip`'s playback on or off: off, its data doesn't play (it is still followed).
    pub fn set_playback(&mut self, strip: usize, on: bool) {
        if let Some(s) = self.strips.get_mut(strip) {
            s.off = !on;
        }
    }

    pub fn is_playback(&self, strip: usize) -> bool {
        self.strips.get(strip).is_some_and(|s| !s.off)
    }

    /// Whether lane `lane` of strip `strip` is in TAKEOVER's tail: punched out,
    /// still recording until the existing data meets it.
    pub fn in_takeover(&self, strip: usize, lane: usize) -> bool {
        self.cells.get(strip * self.lanes.len() + lane).is_some_and(|c| matches!(c.tail, Tail::Takeover { .. }))
    }

    /// Whether strip `strip` records now (any of its lanes).
    pub fn is_punched(&self, strip: usize) -> bool {
        self.strips.get(strip).is_some_and(|s| s.punched)
    }

    /// Whether lane `lane` of strip `strip` records now.
    pub fn is_lane_punched(&self, strip: usize, lane: usize) -> bool {
        self.cells.get(strip * self.lanes.len() + lane).is_some_and(|c| c.punched)
    }

    /// While running, the existing data's value of `strip`'s lane now (a
    /// punched-in level's take is measured against it).
    pub fn existing(&self, strip: usize, lane: usize) -> Option<f32> {
        if !self.running || self.snapshot {
            return None;
        }
        self.cells.get(strip * self.lanes.len() + lane).map(|c| c.base)
    }

    /// A run from `position`: what plays after it plays in order; the next tick
    /// takes the values as they are and sets what the existing data had by then.
    pub fn start(&mut self, position: f64) {
        self.running = true;
        self.from = position;
        self.locate(position);
        self.snapshot = true;
    }

    /// The clock went to `position` (a scene's recall restarting it): what is
    /// due from there plays.
    pub fn locate(&mut self, position: f64) {
        self.now = position;
        self.next = self.mix.moves.partition_point(|m| m.t < position);
        self.next_cue = self.mix.cues.partition_point(|c| c.t < position);
    }

    /// The run stopped: the take, if any, ends where it is.
    pub fn stop(&mut self) {
        self.running = false;
        self.rec = false;
        for s in &mut self.strips {
            s.punched = false;
            s.latched = false;
        }
        for c in &mut self.cells {
            c.tail = Tail::None;
            c.punched = false;
            c.latched = false;
        }
    }

    /// A take starts: UNDO brings back what it replaces.
    pub fn begin_take(&mut self) {
        self.rec = true;
        self.undo = self.mix.clone();
        for s in &mut self.strips {
            s.latched = false;
        }
        for c in &mut self.cells {
            c.latched = false;
        }
    }

    /// The take ends while the run goes on: its strips punch out.
    pub fn end_take(&mut self) {
        self.rec = false;
    }

    /// The take thrown away (its mix kept for UNDO), and the run stopped.
    pub fn abort(&mut self) {
        if self.rec {
            std::mem::swap(&mut self.mix, &mut self.undo);
        }
        self.stop();
        self.relocate();
    }

    /// Before a stop that ends a take: each lane still recording rewrites what
    /// follows (`end`: the 02R's END, the DM2000's UPDATE TO END), or its level
    /// glides back to the existing data (`ret`: RET, RETURN, with RETURN's
    /// time); with both, the level goes back (at once, or with `end_glides`
    /// over RETURN's time) and stays to the end; with both and RELATIVE,
    /// nothing is rewritten (with `end_glides` the level glides back to the
    /// existing data, which plays on). What the lanes go back to now, as
    /// (strip, lane, value).
    pub fn finish(&mut self, end: bool, ret: bool) -> Vec<(usize, usize, f32)> {
        let mut back = Vec::new();
        if !self.rec || !self.running || self.snapshot {
            return back;
        }
        let t = self.now;
        let lanes = self.lanes.len();
        for s in 0..self.strips.len() {
            if !self.strips[s].punched {
                continue;
            }
            for (l, lane) in self.lanes.clone().iter().enumerate() {
                let Some(c) = self.cells.get(s * lanes + l).copied() else { continue };
                if !c.punched || !self.overwrite(lane.group) {
                    continue;
                }
                let later = |m: &Move| m.strip == s && m.lane == l && m.t > t + 1e-9;
                let mut end = end;
                if lane.is_level() && self.relative {
                    if end && !ret {
                        // RELATIVE to the end: what follows shifted by the move.
                        for m in self.mix.moves.iter_mut().filter(|m| later(m)) {
                            m.value = lane.shifted(m.value, c.offset);
                        }
                        continue;
                    }
                    if end && !self.end_glides {
                        continue;
                    }
                    // RETURN in RELATIVE: back to the existing data, which then plays.
                    end = false;
                }
                if end {
                    self.mix.moves.retain(|m| !later(m));
                }
                if ret && lane.is_level() && lane.moved(c.value, c.base) {
                    // Back to the existing data: at once to the end with END (unless it
                    // glides), else over RETURN's time.
                    let steps = if end && !self.end_glides { 0 } else { (self.return_time * 10.0).round() as usize };
                    let till = t + self.return_time as f64;
                    if !end {
                        self.mix.moves.retain(|m| !(later(m) && m.t <= till + 1e-9));
                    }
                    for k in 1..=steps.max(1) {
                        let f = k as f32 / steps.max(1) as f32;
                        let at = if steps == 0 { t } else { t + (till - t) * f as f64 };
                        self.mix.moves.push(Move { t: at, strip: s, lane: l, value: c.value + (c.base - c.value) * f });
                    }
                    back.push((s, l, c.base));
                }
            }
        }
        self.mix.sort();
        self.relocate();
        back
    }

    /// UNDO: the mix before the last take or edit back; the one undone in the buffer.
    pub fn undo(&mut self) {
        std::mem::swap(&mut self.mix, &mut self.undo);
        self.relocate();
    }

    /// CLEAR: the mix emptied (not into the undo buffer).
    pub fn clear(&mut self) {
        self.mix = Mix::default();
        self.next = 0;
        self.next_cue = 0;
    }

    /// A new mix (a recall, NEW); the one it replaces to the undo buffer.
    pub fn replace(&mut self, mix: Mix) {
        self.undo = std::mem::replace(&mut self.mix, mix);
        self.mix.sort();
        self.relocate();
    }

    /// An edit of the mix (the event editors'); what it was to the undo buffer.
    pub fn edit(&mut self, f: impl FnOnce(&mut Mix)) {
        self.undo = self.mix.clone();
        f(&mut self.mix);
        self.mix.sort();
        self.relocate();
    }

    /// A change of the mix that UNDO doesn't take back (an event moved on a list).
    pub fn change(&mut self, f: impl FnOnce(&mut Mix)) {
        f(&mut self.mix);
        self.mix.sort();
        self.relocate();
    }

    /// The mix and its undo buffer as a show had them.
    pub fn set_mixes(&mut self, mix: Mix, undo: Mix) {
        self.mix = mix;
        self.undo = undo;
        self.mix.sort();
        self.undo.sort();
        self.relocate();
    }

    fn relocate(&mut self) {
        let now = self.now;
        self.next = self.mix.moves.partition_point(|m| m.t <= now);
        self.next_cue = self.mix.cues.partition_point(|c| c.t <= now);
    }

    /// A recall made while a take records: kept at the clock's time. False
    /// while no take records.
    pub fn record_cue(&mut self, kind: u8, number: u16, strip: Option<usize>) -> bool {
        if !self.rec || !self.running {
            return false;
        }
        let at = self.mix.cues.partition_point(|c| c.t <= self.now);
        self.mix.cues.insert(at, Cue { t: self.now, kind, number, strip });
        if at < self.next_cue {
            self.next_cue += 1;
        } else {
            self.next_cue = at + 1;
        }
        true
    }

    /// The next cue due by `position`, for the host to do (while enabled; once each).
    pub fn next_cue(&mut self, position: f64) -> Option<Cue> {
        if !self.running {
            return None;
        }
        while let Some(&c) = self.mix.cues.get(self.next_cue).filter(|c| c.t <= position) {
            self.next_cue += 1;
            if self.enable {
                return Some(c);
            }
        }
        None
    }

    /// The cues before `position`, in order (what a run from there would have recalled).
    pub fn cues_before(&self, position: f64) -> &[Cue] {
        &self.mix.cues[..self.mix.cues.partition_point(|c| c.t < position)]
    }

    /// The values were moved from outside the take (a recall): what they are
    /// now is noted, not recorded.
    pub fn resync(&mut self, values: &[f32]) {
        for (c, &v) in self.cells.iter_mut().zip(values) {
            c.value = v;
        }
    }

    /// Runs the clock to `position`: plays what is due into `values` (strip by
    /// strip, each strip's lanes in order) and records what the punched-in
    /// strips do. True when it set any.
    pub fn tick(&mut self, position: f64, values: &mut [f32]) -> bool {
        if !self.running {
            return false;
        }
        self.now = position;
        let lanes = self.lanes.len().max(1);
        let n = (values.len() / lanes).min(self.strips.len());
        let mut wrote = false;
        if self.snapshot || self.cells.len() != n * lanes {
            self.cells = values[..n * lanes].iter().map(|&v| Cell::new(v)).collect();
            if self.snapshot {
                wrote |= self.chase(n, values);
            }
            self.snapshot = false;
        }
        self.punch(n, values);
        let mut taken = Vec::new();
        let moved = self.touched(n, values, &mut taken);
        wrote |= self.play(n, values);
        // A punched-in level's move, where it ends up (RELATIVE: with the existing data's).
        for i in (0..n * lanes).filter(|&i| moved[i]) {
            taken.push(Move { t: self.now, strip: i / lanes, lane: i % lanes, value: values[i] });
        }
        wrote |= self.tails(n, values, &mut taken);
        // Recorded before what is still to play.
        for m in taken {
            self.mix.moves.insert(self.next, m);
            self.next += 1;
        }
        wrote
    }

    /// A run from after the start: each lane set to what the existing data had by then.
    fn chase(&mut self, n: usize, values: &mut [f32]) -> bool {
        let lanes = self.lanes.len();
        let mut wrote = false;
        for m in &self.mix.moves[..self.mix.moves.partition_point(|m| m.t < self.from)] {
            if m.strip >= n || m.lane >= lanes {
                continue;
            }
            let i = m.strip * lanes + m.lane;
            self.cells[i].base = m.value;
            if self.enable && !self.strips[m.strip].off {
                self.cells[i].value = m.value;
                values[i] = m.value;
                wrote = true;
            }
        }
        wrote
    }

    /// Who is punched in now (a lane punched in by moving: whether `values`
    /// moved it); a punch out starts each recording level's Edit Out tail.
    fn punch(&mut self, n: usize, values: &[f32]) {
        let lanes = self.lanes.len();
        for s in 0..n {
            let st = &mut self.strips[s];
            let rec = self.rec && !st.safe;
            let armed = rec && st.armed;
            let held = rec
                && match self.touch {
                    TouchSense::Off => !self.arm_only,
                    TouchSense::Touch => st.held,
                    TouchSense::Latch => {
                        st.latched |= st.held;
                        st.latched
                    }
                };
            let mut any = false;
            for (l, lane) in self.lanes.iter().enumerate() {
                let i = s * lanes + l;
                let over = self.overwrite.get(lane.group).copied().unwrap_or(false);
                let c = &mut self.cells[i];
                let punched = armed
                    || if lane.by_moving && self.touch != TouchSense::Off {
                        // Moved in the take: recording from now to its end.
                        c.latched |= rec && over && lane.moved(c.value, values[i]);
                        rec && c.latched
                    } else {
                        held
                    };
                let was = c.punched;
                c.punched = punched;
                any |= punched;
                if punched && !was {
                    c.offset = 0.0;
                    c.tail = Tail::None;
                } else if !punched && was && lane.is_level() && over {
                    c.tail = match self.edit_out {
                        EditOut::Off => Tail::None,
                        EditOut::Return => Tail::Return { from: c.value, at: self.now },
                        EditOut::Takeover if !lane.moved(c.base, c.value) => Tail::None,
                        EditOut::Takeover => Tail::Takeover { above: c.value > c.base },
                    };
                }
            }
            st.punched = any;
        }
    }

    /// The existing moves now due: played, or replaced where a strip is punched in or a level in its tail.
    fn play(&mut self, n: usize, values: &mut [f32]) -> bool {
        let lanes = self.lanes.len();
        let mut wrote = false;
        while let Some(&m) = self.mix.moves.get(self.next).filter(|m| m.t <= self.now) {
            if m.strip >= n || m.lane >= lanes {
                self.next += 1;
                continue;
            }
            let lane = self.lanes[m.lane];
            let i = m.strip * lanes + m.lane;
            let recording = self.cells[i].punched && self.overwrite(lane.group);
            let c = &mut self.cells[i];
            if !lane.is_level() {
                if recording {
                    self.mix.moves.remove(self.next);
                    continue;
                }
                self.next += 1;
                c.base = m.value;
                if self.enable && !self.strips[m.strip].off {
                    c.value = m.value;
                    values[i] = m.value;
                    wrote = true;
                }
                continue;
            }
            let existing = m.value;
            if recording {
                c.base = existing;
                if self.relative {
                    // RELATIVE: the existing move, shifted by the level's.
                    let v = lane.shifted(existing, c.offset);
                    self.mix.moves[self.next].value = v;
                    self.next += 1;
                    c.value = v;
                    values[i] = v;
                    wrote = true;
                } else {
                    self.mix.moves.remove(self.next);
                }
                continue;
            }
            match c.tail {
                Tail::Return { .. } => {
                    c.base = existing;
                    self.mix.moves.remove(self.next);
                    continue;
                }
                Tail::Takeover { above } if (c.value > existing) == above && lane.moved(existing, c.value) => {
                    c.base = existing;
                    self.mix.moves.remove(self.next);
                    continue;
                }
                // TAKEOVER: the existing data met the level; it plays again.
                Tail::Takeover { .. } => c.tail = Tail::None,
                Tail::None => {}
            }
            c.base = existing;
            self.next += 1;
            if self.enable && !self.strips[m.strip].off {
                c.value = existing;
                values[i] = existing;
                wrote = true;
            }
        }
        wrote
    }

    /// What the punched-in lanes did since the last tick: the step lanes'
    /// changes are taken, and which levels moved is answered (RELATIVE: the
    /// move is the new offset).
    fn touched(&mut self, n: usize, values: &[f32], taken: &mut Vec<Move>) -> Vec<bool> {
        let lanes = self.lanes.len();
        let mut moved = vec![false; n * lanes];
        for s in 0..n {
            if !self.strips[s].punched {
                continue;
            }
            for (l, lane) in self.lanes.iter().enumerate() {
                let i = s * lanes + l;
                let recording = self.overwrite.get(lane.group).copied().unwrap_or(false);
                let c = &mut self.cells[i];
                if !c.punched {
                    continue;
                }
                if lane.is_level() {
                    if lane.moved(c.value, values[i]) || !recording {
                        moved[i] = recording;
                        if recording && self.relative {
                            c.offset = values[i] - c.base;
                        }
                        c.value = values[i];
                    }
                    continue;
                }
                if recording && lane.moved(c.value, values[i]) {
                    taken.push(Move { t: self.now, strip: s, lane: l, value: values[i] });
                }
                c.value = values[i];
            }
        }
        moved
    }

    /// The levels punched out and still in their Edit Out's tail, and the lanes not recorded.
    fn tails(&mut self, n: usize, values: &mut [f32], taken: &mut Vec<Move>) -> bool {
        let lanes = self.lanes.len();
        let mut wrote = false;
        for s in 0..n {
            for (l, lane) in self.lanes.iter().enumerate() {
                let i = s * lanes + l;
                let c = &mut self.cells[i];
                if c.punched {
                    continue;
                }
                if !lane.is_level() {
                    c.value = values[i];
                    continue;
                }
                let moved = lane.moved(c.value, values[i]);
                match c.tail {
                    Tail::Return { from, at } => {
                        let k = if self.return_time <= 0.0 {
                            1.0
                        } else {
                            ((self.now - at) / self.return_time as f64).clamp(0.0, 1.0) as f32
                        };
                        let v = if k >= 1.0 { c.base } else { from + (c.base - from) * k };
                        if lane.moved(c.value, v) || (k >= 1.0 && v != c.value) {
                            taken.push(Move { t: self.now, strip: s, lane: l, value: v });
                            c.value = v;
                            values[i] = v;
                            wrote = true;
                        }
                        if k >= 1.0 {
                            c.tail = Tail::None;
                        }
                    }
                    Tail::Takeover { above } => {
                        // Moved now, the level still records; meeting the existing data ends it.
                        if moved {
                            taken.push(Move { t: self.now, strip: s, lane: l, value: values[i] });
                            c.value = values[i];
                        }
                        if (c.value > c.base) != above || !lane.moved(c.base, c.value) {
                            c.tail = Tail::None;
                        }
                    }
                    Tail::None => {
                        // Not recorded: what the level does is only noted.
                        c.value = values[i];
                    }
                }
            }
        }
        wrote
    }
}

#[cfg(test)]
mod tests;
