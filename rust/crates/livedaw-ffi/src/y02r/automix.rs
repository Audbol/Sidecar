//! The 02R's AUTOMIX for the host (`livedaw_02r::automix`, V2 MAN pp.137-156): its
//! takes, transport, clocks, memories and editors, held by the `LdY02R`. The show
//! keeps it (`Engine::console_data`, `<ConsoleData>`): a show loaded (or a new one)
//! is read again at the next call, and what changes it is written back. The time
//! is the process's steady clock (MTC and MIDI Clock are read on it too). New
//! functions only: no ABI bump.

use super::*;

/// The steady clock every AUTOMIX call reads: seconds since the first.
pub(super) fn clock() -> f64 {
    static START: std::sync::OnceLock<std::time::Instant> = std::sync::OnceLock::new();
    START.get_or_init(std::time::Instant::now).elapsed().as_secs_f64()
}

impl LdY02R {
    /// The show's copy read again if a show load or a reset changed it.
    pub(super) fn automix_in(&mut self) {
        // SAFETY: the host keeps the engine alive while `self` is.
        let Some(engine) = (unsafe { self.engine.as_ref() }) else { return };
        if engine.console_data_version() != self.automix_version {
            let (text, version) = engine.console_data();
            self.automix.load(&text);
            self.automix_version = version;
        }
    }

    /// The show's copy written again if the automix changed.
    pub(super) fn automix_out(&mut self) {
        if !std::mem::take(&mut self.automix.dirty) {
            return;
        }
        // SAFETY: as `automix_in`.
        if let Some(engine) = unsafe { self.engine.as_ref() } {
            if engine.profile() == Profile::Yamaha02R {
                self.automix_version = engine.set_console_data(&self.automix.to_text());
            }
        }
    }

    /// `f` on the automix, the console and the libraries (None while the console isn't an 02R).
    fn with_automix<R>(&mut self, f: impl FnOnce(&mut Automix, &mut Console, &mut Library) -> R) -> Option<R> {
        self.automix_in();
        let mut automix = std::mem::take(&mut self.automix);
        let r = self.with_mut(|c, lib, _| f(&mut automix, c, lib));
        self.automix = automix;
        self.automix_out();
        r
    }

    /// What the MIDI asked of the automix (another console's link commands,
    /// the memories' bulk dumps), done.
    pub(super) fn run_midi_automix(&mut self) {
        if !self.midi.has_automix() {
            return;
        }
        self.automix_in();
        let mut automix = std::mem::take(&mut self.automix);
        self.with_mut(|c, _, m| m.run_automix(&mut automix, c, clock()));
        self.automix = automix;
        self.automix_out();
    }

    /// The events the last Event Edit list asked for: their indexes into the mix.
    fn listed(&self) -> Vec<usize> {
        let (cues, kind, only) = self.listing;
        self.automix.listed(cues, kind, only)
    }
}

/// AUTOMIX key `key` (`automix::Key`'s number) pressed: the transport icons, the
/// check boxes, UNDO, NEW, MOTOR.
///
/// # Safety
/// `p` is from `ld_y02r_create` (or null).
#[no_mangle]
pub unsafe extern "C" fn ld_y02r_automix_press(p: *mut LdY02R, key: i32) {
    let (Some(p), Some(key)) = (p.as_mut(), am::Key::from_i32(key)) else { return };
    guard((), || {
        p.with_automix(|a, c, _| a.press(key, c, clock()));
    });
    // Linked consoles do the same (V2 MAN p.270): the transport, NEW, UNDO.
    use am::Key as K;
    let link = match key {
        K::AutoRec | K::Rec | K::Play | K::Stop | K::Abort => Some(Link::Transport(key)),
        K::Undo => Some(Link::AutomixUndo),
        K::New => Some(Link::AutomixNew),
        _ => None,
    };
    if let Some(l) = link {
        p.midi.link(&l);
    }
}

/// How key `key` shows: 0 off, 1 on, 2 flashing (REC ready).
///
/// # Safety
/// `p` is from `ld_y02r_create` (or null).
#[no_mangle]
pub unsafe extern "C" fn ld_y02r_automix_lit(p: *mut LdY02R, key: i32) -> i32 {
    let (Some(p), Some(key)) = (p.as_mut(), am::Key::from_i32(key)) else { return 0 };
    p.automix_in();
    p.automix.lit(key) as i32
}

/// Runs AUTOMIX to now: its clock, its recalls, its lanes. A scene memory (0-96)
/// for the host to recall now (then call again), or -1 when nothing is left.
///
/// # Safety
/// `p` is from `ld_y02r_create` (or null).
#[no_mangle]
pub unsafe extern "C" fn ld_y02r_automix_tick(p: *mut LdY02R) -> i32 {
    let Some(p) = p.as_mut() else { return -1 };
    p.automix_in();
    let now = clock();
    if p.automix.idle(now) {
        return -1; // the console isn't touched while nothing runs
    }
    let scene = guard(None, || p.with_automix(|a, c, lib| a.tick(c, lib, now))).flatten().map_or(-1, i32::from);
    // The remote moves it reached go out (p.165).
    for q in std::mem::take(&mut p.automix.remote_due) {
        let Some(r) = q.strip.filter(|&r| r < p.midi.remotes.len()) else { continue };
        let locate = super::mmc_locate(&p.automix);
        for msg in p.midi.remotes[r].replay(q.number >> 7, (q.number & 0x7f) as u8, locate) {
            p.midi.push_out(msg);
        }
    }
    scene
}

/// Scene memory `scene` (0-96) was recalled on the console (a take keeps it),
/// or (`stored`) stored: NEW starts with it.
///
/// # Safety
/// `p` is from `ld_y02r_create` (or null).
#[no_mangle]
pub unsafe extern "C" fn ld_y02r_automix_scene(p: *mut LdY02R, scene: i32, stored: bool) {
    let (Some(p), Ok(scene)) = (p.as_mut(), u8::try_from(scene)) else { return };
    p.automix_in();
    if stored {
        p.automix.scene_stored(scene);
    } else {
        p.automix.scene_recalled(scene);
    }
    p.automix.dirty = true;
    p.automix_out();
}

/// [SEL] of automix channel `ch` (0-37 the channels and EFF1-2, 38 STEREO): while
/// REC is ready it arms the channel or drops it out (true), else nothing.
///
/// # Safety
/// `p` is from `ld_y02r_create` (or null).
#[no_mangle]
pub unsafe extern "C" fn ld_y02r_automix_sel(p: *mut LdY02R, ch: i32) -> bool {
    let (Some(p), Ok(ch)) = (p.as_mut(), usize::try_from(ch)) else { return false };
    p.automix_in();
    p.automix.sel(ch)
}

/// Whether channel `ch` is armed (its [SEL] flashes).
///
/// # Safety
/// `p` is from `ld_y02r_create` (or null).
#[no_mangle]
pub unsafe extern "C" fn ld_y02r_automix_armed(p: *const LdY02R, ch: i32) -> bool {
    let (Some(p), Ok(ch)) = (p.as_ref(), usize::try_from(ch)) else { return false };
    p.automix.is_armed(ch)
}

/// Channel `ch`'s fader moved (TOUCH SENSE EDIT, V2 MAN p.201): a take with FADER on arms it.
///
/// # Safety
/// `p` is from `ld_y02r_create` (or null).
#[no_mangle]
pub unsafe extern "C" fn ld_y02r_automix_touched(p: *mut LdY02R, ch: i32) {
    if let (Some(p), Ok(ch)) = (p.as_mut(), usize::try_from(ch)) {
        p.automix.touched(ch);
    }
}

/// AUTOMIX's numbers (`what`; `i` a capture's or a memory's number):
/// 0 Time Reference (0 SMPTE, 1 MTC, 2 INT, 3 MIDI), 1 Frames (0 30, 1 30D, 2 25,
/// 3 24), 2 Offset (s), 3 INT Start Time (s), 4 RET's time (s), 5 beats a bar,
/// 6 the beat's note, 7 capture `i` (s), 8 the memory used (k), 9 free (k), 10
/// free (%), 11 the current mix (k), 12 its UNDO (k), 13 memory `i` (k; -1
/// empty), 14 the pass's time (s), 15 running, 16 recording, 17 the current
/// mix's events, 18 REC ready, AUTO REC or a take (SEL arms), 19 ENABLE, 20 MOTOR.
///
/// # Safety
/// `p` is from `ld_y02r_create` (or null).
#[no_mangle]
pub unsafe extern "C" fn ld_y02r_automix_get(p: *mut LdY02R, what: i32, i: i32) -> f64 {
    let Some(p) = p.as_mut() else { return 0.0 };
    p.automix_in();
    let a = &p.automix;
    let i = usize::try_from(i).unwrap_or(usize::MAX);
    let k = |b: usize| am::kilobytes(b) as f64;
    let flag = |b: bool| if b { 1.0 } else { 0.0 };
    // As the page shows them (Show Compact Size).
    let free = am::CAPACITY.saturating_sub(a.shown_used());
    match what {
        0 => a.reference as i32 as f64,
        1 => a.frames as i32 as f64,
        2 => a.offset,
        3 => a.int_start,
        4 => f64::from(a.takes.return_time()),
        5 => f64::from(a.beats),
        6 => f64::from(a.note),
        7 => a.captures.get(i).copied().unwrap_or(0.0),
        8 => k(a.shown_used()),
        9 => (free / 1024) as f64,
        10 => (free * 100 / am::CAPACITY) as f64,
        11 => k(a.shown_size(a.takes.mix())),
        12 => k(a.shown_size(a.takes.undo_mix())),
        13 => a.memories.get(i).and_then(Option::as_ref).map_or(-1.0, |m| k(a.shown_size(&m.mix))),
        14 => a.position(clock()),
        15 => flag(a.takes.is_running()),
        16 => flag(a.takes.is_rec()),
        17 => a.takes.mix().len() as f64,
        18 => flag(a.arming()),
        19 => flag(a.enable),
        20 => flag(a.motor),
        _ => 0.0,
    }
}

/// The automix preferences (SETUP 4/4, `automix::Prefs`), the app's: bit 0 REC
/// Recall Safe Faders, 1 Surround X, Y Edit, 2 Automix Store Undo, 3 Copy
/// Initial Faders, 4 Show Compact Size.
///
/// # Safety
/// `p` is from `ld_y02r_create` (or null).
#[no_mangle]
pub unsafe extern "C" fn ld_y02r_automix_set_prefs(p: *mut LdY02R, bits: u32) {
    if let Some(p) = p.as_mut() {
        let b = |k: u32| bits >> k & 1 != 0;
        p.automix.prefs = am::Prefs {
            rec_safe_faders: b(0),
            surround_xy: b(1),
            store_undo: b(2),
            copy_initial_faders: b(3),
            compact_size: b(4),
        };
    }
}

/// Sets one of AUTOMIX's numbers 0-7 (`ld_y02r_automix_get`).
///
/// # Safety
/// `p` is from `ld_y02r_create` (or null).
#[no_mangle]
pub unsafe extern "C" fn ld_y02r_automix_set(p: *mut LdY02R, what: i32, i: i32, value: f64) {
    let Some(p) = p.as_mut() else { return };
    if !value.is_finite() {
        return;
    }
    p.automix_in();
    let a = &mut p.automix;
    let n = value.round().max(0.0) as usize;
    match what {
        0 => a.reference = [am::Reference::Smpte, am::Reference::Mtc, am::Reference::Int, am::Reference::Midi][n.min(3)],
        1 => a.frames = am::Frames::ALL[n.min(3)],
        2 => a.offset = value.clamp(-86_400.0, 86_400.0),
        3 => a.int_start = value.clamp(0.0, 86_400.0),
        4 => a.takes.set_return_time(value as f32),
        5 => a.beats = n.clamp(1, 16) as u8,
        6 => a.note = [2u8, 4, 8, 16].into_iter().find(|&x| x as usize == n).unwrap_or(a.note),
        7 => {
            let Some(c) = usize::try_from(i).ok().and_then(|i| a.captures.get_mut(i)) else { return };
            *c = value.max(0.0);
        }
        _ => return,
    }
    a.dirty = true;
    p.automix_out();
}

/// AUTOMIX's words: 0 the counter (the incoming timecode, p.145), 1 the current
/// mix's title, 2 memory `i`'s title ("" empty).
///
/// # Safety
/// `p` is from `ld_y02r_create` (or null); the result is freed with `ld_string_free`.
#[no_mangle]
pub unsafe extern "C" fn ld_y02r_automix_text(p: *mut LdY02R, what: i32, i: i32) -> *mut LdString {
    let Some(p) = p.as_mut() else { return LdString::new(String::new()) };
    p.automix_in();
    let a = &p.automix;
    LdString::new(match what {
        0 => a.counter_text(clock()),
        1 => a.title.clone(),
        2 => usize::try_from(i)
            .ok()
            .and_then(|i| a.memories.get(i))
            .and_then(Option::as_ref)
            .map_or_else(String::new, |m| m.title.clone()),
        _ => String::new(),
    })
}

/// Sets the current mix's title (TITLE EDIT, sixteen characters).
///
/// # Safety
/// `p` is from `ld_y02r_create` (or null); `text` holds `len` bytes of UTF-8.
#[no_mangle]
pub unsafe extern "C" fn ld_y02r_automix_set_title(p: *mut LdY02R, text: *const u8, len: usize) {
    let Some(p) = p.as_mut() else { return };
    let text = str_arg(text, len);
    p.automix_in();
    p.automix.title = text.chars().take(16).collect::<String>().trim_end().to_string();
    p.automix.dirty = true;
    p.automix_out();
}

/// A time (s) as the pages show it ("hh:mm:ss.ff", or bars, beats and clocks).
///
/// # Safety
/// `p` is from `ld_y02r_create` (or null); the result is freed with `ld_string_free`.
#[no_mangle]
pub unsafe extern "C" fn ld_y02r_automix_time_text(p: *mut LdY02R, seconds: f64) -> *mut LdString {
    let Some(p) = p.as_mut() else { return LdString::new(String::new()) };
    p.automix_in();
    LdString::new(p.automix.time_text(seconds))
}

/// A time (s) as its label in frames at the Frames rate (((h * 60 + m) * 60 + s) * fps + f).
///
/// # Safety
/// `p` is from `ld_y02r_create` (or null).
#[no_mangle]
pub unsafe extern "C" fn ld_y02r_automix_label(p: *const LdY02R, seconds: f64) -> i64 {
    p.as_ref().map_or(0, |p| p.automix.frames.label(seconds))
}

/// A label in frames as a time (s).
///
/// # Safety
/// `p` is from `ld_y02r_create` (or null).
#[no_mangle]
pub unsafe extern "C" fn ld_y02r_automix_seconds(p: *const LdY02R, label: i64) -> f64 {
    p.as_ref().map_or(0.0, |p| p.automix.frames.seconds(label))
}

/// The label's frames a second (30D's 30).
///
/// # Safety
/// `p` is from `ld_y02r_create` (or null).
#[no_mangle]
pub unsafe extern "C" fn ld_y02r_automix_fps(p: *const LdY02R) -> i32 {
    p.as_ref().map_or(30, |p| p.automix.frames.nominal() as i32)
}

/// AUTOMIX 2/7 (V2 MAN pp.149-150): 0 STORE, 1 RECALL, 2 CLEAR memory `n` (0-15),
/// 3 A.CLR. False if it couldn't (STORE: the memory full; RECALL, CLEAR: empty).
///
/// # Safety
/// `p` is from `ld_y02r_create` (or null).
#[no_mangle]
pub unsafe extern "C" fn ld_y02r_automix_memory(p: *mut LdY02R, op: i32, n: i32) -> bool {
    let Some(p) = p.as_mut() else { return false };
    let n = usize::try_from(n).unwrap_or(usize::MAX);
    p.automix_in();
    let done = match op {
        0 => p.automix.store(n),
        1 => p.automix.recall(n),
        2 => p.automix.clear(n),
        3 => {
            p.automix.clear_all();
            true
        }
        _ => false,
    };
    p.automix_out();
    // Linked consoles store and recall too (V2 MAN p.271).
    if done && op == 0 {
        let title = p.automix.memories[n].as_ref().map_or_else(String::new, |m| m.title.clone());
        p.midi.link(&Link::AutomixStore(n as u8, title));
    } else if done && op == 1 {
        p.midi.link(&Link::AutomixRecall(n as u8));
    }
    done
}

/// AUTOMIX 4/7's choice (V2 MAN pp.153-154): the channels (bit `ch`), the
/// Parameters (`automix::param`), Copy To's channel (-1 the same), the Source
/// (-1 the current mix, else a memory 0-15), In and Out Time, Copy To.
#[repr(C)]
#[derive(Clone, Copy, Debug, Default)]
pub struct LdY02RAutomixRange {
    pub channels: u64,
    pub params: u32,
    pub dest_channel: i32,
    pub source: i32,
    pub from: f64,
    pub to: f64,
    pub dest: f64,
}

impl LdY02RAutomixRange {
    fn range(&self) -> am::Range {
        am::Range {
            channels: self.channels,
            params: self.params,
            from: self.from,
            to: self.to,
            dest: self.dest,
            dest_channel: usize::try_from(self.dest_channel).ok(),
            source: usize::try_from(self.source).ok(),
        }
    }
}

/// AUTOMIX 4/7's operations: 0 ERASE, 1 COPY, 2 MOVE (MERGE from a memory), 3 TRIM
/// by `db` with its In and Out fades (s), 4 UNDO. False if it couldn't (an empty
/// Source, or a pass running).
///
/// # Safety
/// `p` is from `ld_y02r_create` (or null); `r` points to a range (or is null for UNDO).
#[no_mangle]
pub unsafe extern "C" fn ld_y02r_automix_edit(
    p: *mut LdY02R,
    op: i32,
    r: *const LdY02RAutomixRange,
    db: f32,
    fade_in: f64,
    fade_out: f64,
) -> bool {
    let Some(p) = p.as_mut() else { return false };
    p.automix_in();
    if p.automix.takes.is_running() {
        return false;
    }
    let r = r.as_ref().map(LdY02RAutomixRange::range).unwrap_or_default();
    let done = guard(false, || match op {
        0 => {
            p.automix.erase(&r);
            true
        }
        1 | 2 => p.automix.copy(&r, op == 2),
        3 => {
            p.automix.trim(&r, db, fade_in.clamp(0.0, 10.0), fade_out.clamp(0.0, 10.0));
            true
        }
        4 => {
            p.automix.undo();
            true
        }
        _ => false,
    });
    p.automix_out();
    done
}

/// Channel `ch`'s fader for AUTOMIX 3/7 (V2 MAN p.151), steps 0-127: now
/// (`now`) and, while a pass runs, the existing data's (`existing`; true then).
///
/// # Safety
/// `p` is from `ld_y02r_create` (or null); `now` and `existing` are writable (or null).
#[no_mangle]
pub unsafe extern "C" fn ld_y02r_automix_fader(p: *mut LdY02R, ch: i32, now: *mut f32, existing: *mut f32) -> bool {
    let (Some(p), Ok(ch)) = (p.as_mut(), usize::try_from(ch)) else { return false };
    let automix = std::mem::take(&mut p.automix);
    let r = p.with(|c, _, _| automix.fader(c, ch));
    p.automix = automix;
    let Some((v, base)) = r else { return false };
    if let Some(now) = now.as_mut() {
        *now = v;
    }
    if let (Some(e), Some(b)) = (existing.as_mut(), base) {
        *e = b;
    }
    base.is_some()
}

/// An event on an Event Edit page (V2 MAN pp.155-156): its time (s); a move's
/// channel, lane and value; a cue's kind (`automix::cue`), number and channel
/// (its strip; -1 none: a scene).
#[repr(C)]
#[derive(Clone, Copy, Debug, Default)]
pub struct LdY02RAutomixEvent {
    pub t: f64,
    pub channel: i32,
    pub lane: i32,
    pub kind: i32,
    pub number: i32,
    pub value: f32,
}

/// The events an Event Edit page lists: `cues` 5/7's recalls, else 6/7's moves
/// of `kind` (`automix::param`: CH_ON, PAN or FADER); channel `only` alone if
/// it is 0 or more. How many; `ld_y02r_automix_event` reads them.
///
/// # Safety
/// `p` is from `ld_y02r_create` (or null).
#[no_mangle]
pub unsafe extern "C" fn ld_y02r_automix_list(p: *mut LdY02R, cues: bool, kind: u32, only: i32) -> i32 {
    let Some(p) = p.as_mut() else { return 0 };
    p.automix_in();
    p.listing = (cues, kind, usize::try_from(only).ok());
    p.listed().len().min(i32::MAX as usize) as i32
}

/// The listed event `k` into `out`; false past the end.
///
/// # Safety
/// `p` is from `ld_y02r_create` (or null); `out` is writable.
#[no_mangle]
pub unsafe extern "C" fn ld_y02r_automix_event(p: *mut LdY02R, k: i32, out: *mut LdY02RAutomixEvent) -> bool {
    let (Some(p), Some(out), Ok(k)) = (p.as_mut(), out.as_mut(), usize::try_from(k)) else { return false };
    let Some(&i) = p.listed().get(k) else { return false };
    let mix = p.automix.takes.mix();
    *out = if p.listing.0 {
        let q = mix.cues[i];
        LdY02RAutomixEvent {
            t: q.t,
            channel: q.strip.map_or(-1, |s| s as i32),
            lane: -1,
            kind: i32::from(q.kind),
            number: i32::from(q.number),
            value: 0.0,
        }
    } else {
        let m = mix.moves[i];
        LdY02RAutomixEvent { t: m.t, channel: m.strip as i32, lane: m.lane as i32, kind: -1, number: 0, value: m.value }
    };
    true
}

/// Listed event `k` changed to `e` (its time, channel and value; a cue's kind and
/// number): the list re-sorts; where it is on the list now.
///
/// # Safety
/// `p` is from `ld_y02r_create` (or null); `e` points to an event.
#[no_mangle]
pub unsafe extern "C" fn ld_y02r_automix_set_event(p: *mut LdY02R, k: i32, e: *const LdY02RAutomixEvent) -> i32 {
    let (Some(p), Some(e), Ok(k)) = (p.as_mut(), e.as_ref(), usize::try_from(k)) else { return -1 };
    let Some(&i) = p.listed().get(k) else { return -1 };
    let e = *e;
    let cues = p.listing.0;
    let at = p.automix.set_event(cues, i, |m, q| {
        if cues {
            q.t = e.t.max(0.0);
            q.kind = u8::try_from(e.kind).unwrap_or(0).min(am::cue::KINDS - 1);
            let most = match q.kind {
                am::cue::SCENE => 96,
                am::cue::CH_LIB => 63,
                am::cue::REMOTE => 0x3fff,
                _ => 127,
            };
            q.number = e.number.clamp(0, most) as u16;
            q.strip = (q.kind != am::cue::SCENE).then(|| usize::try_from(e.channel).unwrap_or(0));
            if q.kind == am::cue::REMOTE {
                q.strip = q.strip.map(|r| r.min(3));
            }
        } else {
            m.t = e.t.max(0.0);
            m.strip = usize::try_from(e.channel).unwrap_or(0).min(am::STRIPS - 1);
            m.value = e.value;
        }
    });
    p.automix_out();
    p.listed().iter().position(|&x| x == at).map_or(-1, |x| x as i32)
}

/// Listed event `k`: 0 DUPLICATE, 1 DELETE.
///
/// # Safety
/// `p` is from `ld_y02r_create` (or null).
#[no_mangle]
pub unsafe extern "C" fn ld_y02r_automix_event_op(p: *mut LdY02R, op: i32, k: i32) {
    let (Some(p), Ok(k)) = (p.as_mut(), usize::try_from(k)) else { return };
    let Some(&i) = p.listed().get(k) else { return };
    let cues = p.listing.0;
    if op == 0 {
        p.automix.duplicate(cues, i);
    } else {
        p.automix.delete(cues, i);
    }
    p.automix_out();
}

/// INSERT at `t` (s): on 5/7 a scene recall; on 6/7 a move of lane `lane` on
/// channel `ch`, the console's value now. Where it is on the list.
///
/// # Safety
/// `p` is from `ld_y02r_create` (or null).
#[no_mangle]
pub unsafe extern "C" fn ld_y02r_automix_insert(p: *mut LdY02R, t: f64, ch: i32, lane: i32) -> i32 {
    let Some(p) = p.as_mut() else { return -1 };
    p.automix_in();
    let at = if p.listing.0 {
        p.automix.insert_cue(t)
    } else {
        let (Ok(ch), Ok(lane)) = (usize::try_from(ch), usize::try_from(lane)) else { return -1 };
        let mut automix = std::mem::take(&mut p.automix);
        let at = p.with(|c, _, _| automix.insert_move(c, t, ch.min(am::STRIPS - 1), lane.min(am::lane::COUNT - 1)));
        p.automix = automix;
        let Some(at) = at else { return -1 };
        at
    };
    p.automix_out();
    p.listed().iter().position(|&x| x == at).map_or(-1, |x| x as i32)
}

/// The automix as the show keeps it (for a look at it, and the tests).
///
/// # Safety
/// `p` is from `ld_y02r_create` (or null); the result is freed with `ld_string_free`.
#[no_mangle]
pub unsafe extern "C" fn ld_y02r_automix_data(p: *mut LdY02R) -> *mut LdString {
    let Some(p) = p.as_mut() else { return LdString::new(String::new()) };
    p.automix_in();
    LdString::new(p.automix.to_text())
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn the_automix_takes_plays_and_goes_with_the_show() {
        let e = Engine::new(0);
        e.configure(&ConsoleConfig { profile: Profile::Yamaha02R, counts: Counts::Y02R });
        unsafe {
            let p = ld_y02r_create(&e);
            let key = |k: am::Key| k as i32;
            ld_y02r_automix_press(p, key(am::Key::Enable));
            ld_y02r_automix_press(p, key(am::Key::OverFader));
            assert!(e.console_data().0.starts_with("automix 1"), "the show's copy written");
            assert_eq!(ld_y02r_automix_lit(p, key(am::Key::OverFader)), 1);
            ld_y02r_automix_press(p, key(am::Key::New));
            ld_y02r_automix_press(p, key(am::Key::Rec));
            assert_eq!(ld_y02r_automix_lit(p, key(am::Key::Rec)), 2, "REC ready flashes");
            ld_y02r_automix_press(p, key(am::Key::Play));
            assert_eq!(ld_y02r_automix_tick(p), 0, "the new mix's scene, for the host");
            assert_eq!(ld_y02r_automix_tick(p), -1);
            assert!(ld_y02r_automix_sel(p, 0) && ld_y02r_automix_armed(p, 0));
            ld_y02r_set(p, 0, 40, true); // MIC 1's fader
            ld_y02r_automix_tick(p);
            ld_y02r_automix_press(p, key(am::Key::Stop));
            assert!(!ld_y02r_automix_armed(p, 0));
            assert_eq!(ld_y02r_automix_list(p, false, am::param::FADER, 0), 1);
            let mut ev = LdY02RAutomixEvent::default();
            assert!(ld_y02r_automix_event(p, 0, &mut ev));
            assert_eq!((ev.channel, ev.value), (0, 40.0));
            assert!(e.console_data().0.contains(" 0 0 40"), "the take in the show's copy");
            // A show loaded: read again.
            e.set_console_data("");
            assert_eq!(ld_y02r_automix_get(p, 17, 0), 0.0);
            assert_eq!(ld_y02r_automix_get(p, 19, 0), 0.0, "ENABLE off as new");
            // A library recall in a take is kept.
            ld_y02r_automix_press(p, key(am::Key::Enable));
            ld_y02r_automix_press(p, key(am::Key::Rec));
            ld_y02r_automix_press(p, key(am::Key::Play));
            ld_y02r_automix_tick(p);
            assert!(ld_y02r_recall(p, 0, 3, 1));
            ld_y02r_automix_press(p, key(am::Key::Stop));
            assert_eq!(ld_y02r_automix_list(p, true, 0, -1), 1);
            assert!(ld_y02r_automix_event(p, 0, &mut ev));
            assert_eq!((ev.kind, ev.number, ev.channel), (i32::from(am::cue::EQ_LIB), 3, 1));
            // Null and out of range: nothing.
            ld_y02r_automix_press(std::ptr::null_mut(), 0);
            ld_y02r_automix_press(p, 99);
            assert_eq!(ld_y02r_automix_tick(std::ptr::null_mut()), -1);
            ld_y02r_destroy(p);
        }
    }

    /// Everything `p` queued to send.
    unsafe fn sent(p: *mut LdY02R) -> Vec<Vec<u8>> {
        let mut out = Vec::new();
        let mut buf = vec![0u8; 8192];
        loop {
            let n = ld_y02r_midi_out(p, buf.as_mut_ptr(), buf.len());
            if n <= 0 {
                return out;
            }
            out.push(buf[..n as usize].to_vec());
        }
    }

    #[test]
    fn linked_consoles_and_automix_dumps() {
        let config = ConsoleConfig { profile: Profile::Yamaha02R, counts: Counts::Y02R };
        let (ea, eb) = (Engine::new(0), Engine::new(0));
        ea.configure(&config);
        eb.configure(&config);
        unsafe {
            let (a, b) = (ld_y02r_create(&ea), ld_y02r_create(&eb));
            let key = |k: am::Key| k as i32;
            ld_y02r_midi_poll(a);
            ld_y02r_midi_poll(b);
            // Tx on the master, Rx on the slave (V2 MAN p.202).
            ld_y02r_set_midi_flags(a, livedaw_02r::midi::flag::LINK_TX);
            ld_y02r_set_midi_flags(b, livedaw_02r::midi::flag::LINK_RX);
            ld_y02r_automix_press(a, key(am::Key::AutoRec));
            ld_y02r_automix_press(a, key(am::Key::Enable)); // not a link command
            let title = "VERSE 2";
            ld_y02r_link_scene(a, 12, true, title.as_ptr(), title.len());
            ld_y02r_link_scene(a, 97, false, std::ptr::null(), 0);
            ld_y02r_automix_set_title(a, "TAKE".as_ptr(), 4);
            assert!(ld_y02r_automix_memory(a, 0, 5));
            let msgs = sent(a);
            assert_eq!(msgs.len(), 4);
            for m in &msgs {
                ld_y02r_midi_in(b, m.as_ptr(), m.len());
            }
            assert_eq!(ld_y02r_automix_lit(b, key(am::Key::AutoRec)), 1, "AUTO-REC followed");
            assert_eq!(ld_y02r_automix_lit(b, key(am::Key::Enable)), 0);
            let text = ld_y02r_automix_text(b, 2, 5);
            assert_eq!(text.as_ref().unwrap().0.as_str(), "TAKE", "memory 6 stored under the master's title");
            let mut ev = LdY02REvent::default();
            assert!(ld_y02r_event(b, &mut ev, std::ptr::null_mut(), 0));
            assert_eq!((ev.kind, ev.value, &ev.title[..7]), (1, 12, title.as_bytes()));
            assert!(ld_y02r_event(b, &mut ev, std::ptr::null_mut(), 0));
            assert_eq!(ev.kind, 6, "the scene UNDO");
            assert!(!ld_y02r_event(b, &mut ev, std::ptr::null_mut(), 0));
            assert!(sent(b).is_empty(), "nothing goes back");
            // The memory's dump from the slave back to the master's memory 9.
            assert_eq!(ld_y02r_bulk(b, i32::from(b'A'), 5, false), 1);
            let dumps = sent(b);
            assert_eq!(dumps.len(), 1);
            let mut d = dumps[0].clone();
            // Renumbered (its checksum again): the master's memory 9.
            d[15] = 9;
            let n = d.len();
            d[n - 2] = 0;
            let sum: u32 = d[6..n - 2].iter().map(|&x| u32::from(x)).sum();
            d[n - 2] = ((!sum).wrapping_add(1) & 0x7f) as u8;
            ld_y02r_midi_in(a, d.as_ptr(), d.len());
            let text = ld_y02r_automix_text(a, 2, 9);
            assert_eq!(text.as_ref().unwrap().0.as_str(), "TAKE");
            ld_y02r_destroy(a);
            ld_y02r_destroy(b);
        }
    }
}
