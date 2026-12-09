//! The 02R for the host (`livedaw-02r`, ABI 46): its own state, its libraries
//! and its MIDI protocol, over the engine. The app's `Yamaha02R` holds one for
//! its MixerEngine; `Y02RMidi` drives its MIDI, the 02R surface its panel.
//!
//! The panel's values are its edit buffer's bytes (`livedaw_02r::params`,
//! Sidecar's addresses): `ld_y02r_get` / `ld_y02r_set` read and move any of
//! them as the console's controls do.
//!
//! An `LdY02R` borrows the engine it was made with: the host destroys it before
//! the engine. Every call does nothing (or answers none) while the engine
//! isn't an 02R.

use super::guard;
use super::promix::scene_engine;
use super::session::{str_arg, LdShow, LdString};
use livedaw_02r::automix::{self as am, Automix};
use livedaw_02r::library::{Kind, Library, CHANNEL_PROGRAMS, PROGRAMS};
use livedaw_02r::midi::link::{Link, UNDO_SCENE};
use livedaw_02r::midi::{Event, Midi, Setup};
use livedaw_02r::state::{FADERS, MEMBERS};
use livedaw_02r::{params, Console, State, Y2Strip};
use livedaw_engine::{ConsoleConfig, Counts, Engine, Profile};
use livedaw_session::FaderRecall;

/// AUTOMIX's calls (`ld_y02r_automix_*`).
mod automix;
use automix::clock;

pub struct LdY02R {
    engine: *const Engine,
    /// The console's own state: the engine's console text (`Engine::console_text`,
    /// which shows and scenes keep) as read at `version`.
    state: State,
    version: u64,
    library: Library,
    midi: Midi,
    /// Fader recall safe (ENABLE, each fader) and the fade times while a
    /// scene recalls (`ld_y02r_before_recall`), put back after it.
    kept: Option<(bool, [bool; FADERS], [u8; FADERS])>,
    /// AUTOMIX (`livedaw_02r::automix`), the show's copy of it (`Engine::console_data`)
    /// as read at `automix_version`, and the event list an Event Edit page asked for.
    automix: Automix,
    automix_version: u64,
    listing: (bool, u32, Option<usize>),
}

impl LdY02R {
    /// The console (None if the engine isn't an 02R), the library and the
    /// MIDI state; the state read again if a show or a scene set it since.
    fn with<R>(&mut self, f: impl FnOnce(&mut Console, &mut Library, &mut Midi) -> R) -> Option<R> {
        // SAFETY: the host keeps the engine alive while `self` is.
        let engine = unsafe { self.engine.as_ref()? };
        if engine.profile() != Profile::Yamaha02R {
            return None;
        }
        if engine.console_text_version() != self.version || self.version == 0 {
            let (text, version) = engine.console_text();
            if text.is_empty() {
                // A fresh console: its state from the start, so scenes keep it.
                self.state = State::default();
                self.version = engine.set_console_text(&self.state.to_text());
            } else {
                self.state = State::from_text(&text);
                self.version = version;
            }
        }
        let r = {
            let mut c = Console::new(engine, &mut self.state);
            f(&mut c, &mut self.library, &mut self.midi)
        };
        self.remotes_from_state();
        Some(r)
    }

    /// MIDI 5/5's remotes as the state has them (a recalled scene or a show
    /// may have changed them; V2 MAN p.201).
    fn remotes_from_state(&mut self) {
        use livedaw_02r::midi::remote::Config;
        for (m, s) in self.midi.remotes.iter_mut().zip(&self.state.remotes) {
            m.configure(s.on, Config::of_index(usize::from(s.config)), s.channel, s.device, s.gm_cc);
        }
    }

    /// As `with`, then the state written back to the engine.
    fn with_mut<R>(&mut self, f: impl FnOnce(&mut Console, &mut Library, &mut Midi) -> R) -> Option<R> {
        let r = self.with(f)?;
        // SAFETY: as `with`.
        if let Some(engine) = unsafe { self.engine.as_ref() } {
            self.version = engine.set_console_text(&self.state.to_text());
        }
        Some(r)
    }
}

/// An 02R over engine `e` (null if `e` is).
///
/// # Safety
/// `e` is an engine that outlives the result, or null.
#[no_mangle]
pub unsafe extern "C" fn ld_y02r_create(e: *const Engine) -> *mut LdY02R {
    if e.is_null() {
        return std::ptr::null_mut();
    }
    guard(std::ptr::null_mut(), || {
        Box::into_raw(Box::new(LdY02R {
            engine: e,
            state: State::default(),
            version: 0,
            library: Library::default(),
            midi: Midi::default(),
            kept: None,
            automix: Automix::default(),
            automix_version: 0,
            listing: (true, 0, None),
        }))
    })
}

/// # Safety
/// `p` is from `ld_y02r_create` (or null), not used after.
#[no_mangle]
pub unsafe extern "C" fn ld_y02r_destroy(p: *mut LdY02R) {
    if !p.is_null() {
        drop(Box::from_raw(p));
    }
}

/// Handles one received MIDI message (`len` bytes: a channel message, or a
/// whole SysEx from F0 to F7).
///
/// # Safety
/// `p` is from `ld_y02r_create` (or null); `bytes` holds `len` bytes.
#[no_mangle]
pub unsafe extern "C" fn ld_y02r_midi_in(p: *mut LdY02R, bytes: *const u8, len: usize) {
    let Some(p) = p.as_mut() else { return };
    if bytes.is_null() || len == 0 {
        return;
    }
    let msg = std::slice::from_raw_parts(bytes, len).to_vec();
    // MTC and MIDI Clock are AUTOMIX's timecode (V2 MAN pp.141-142).
    if p.automix.midi_in(&msg, clock()) {
        return;
    }
    guard((), || {
        p.with_mut(|c, lib, m| m.receive(c, lib, &msg));
        p.run_midi_automix();
    });
}

/// Queues the console's changes since the last call as parameter changes (the
/// first call takes the console's values and sends nothing).
///
/// # Safety
/// `p` is from `ld_y02r_create` (or null).
#[no_mangle]
pub unsafe extern "C" fn ld_y02r_midi_poll(p: *mut LdY02R) {
    if let Some(p) = p.as_mut() {
        guard((), || {
            p.with(|c, _, m| m.poll(c));
        });
    }
}

/// Scene `scene` (0-96) was recalled: its program change goes out.
///
/// # Safety
/// `p` is from `ld_y02r_create` (or null).
#[no_mangle]
pub unsafe extern "C" fn ld_y02r_scene_recalled(p: *mut LdY02R, scene: i32) {
    if let (Some(p), Ok(scene)) = (p.as_mut(), u8::try_from(scene)) {
        p.midi.scene_recalled(scene);
    }
}

/// The next message to send into `out` (`max` bytes): its length, 0 for none,
/// or minus its length if `out` is too small (it stays queued).
///
/// # Safety
/// `p` is from `ld_y02r_create` (or null); `out` holds `max` bytes.
#[no_mangle]
pub unsafe extern "C" fn ld_y02r_midi_out(p: *mut LdY02R, out: *mut u8, max: usize) -> i32 {
    let Some(p) = p.as_mut() else { return 0 };
    let Some(msg) = p.midi.take_out() else { return 0 };
    if out.is_null() || msg.len() > max {
        let len = msg.len() as i32;
        let mut rest = vec![msg];
        while let Some(m) = p.midi.take_out() {
            rest.push(m);
        }
        for m in rest {
            p.midi.push_out(m);
        }
        return -len;
    }
    std::ptr::copy_nonoverlapping(msg.as_ptr(), out, msg.len());
    msg.len() as i32
}

/// ABI 46: what the MIDI asks the app to do (`ld_y02r_event`).
#[repr(C)]
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct LdY02REvent {
    /// 0 recall scene `value` (1-96), 1 store into scene `value` (a link
    /// message's title in `title`, else empty), 2 a request for scene `value`'s
    /// dump, 3 a dump of scene `value` (its bytes in the buffer, `size` of them;
    /// its title in `title`), 4 key remote `value` (`data` 1 on), 5 encoder
    /// `value` by `data` steps, 6 recall the scene UNDO (a link message).
    pub kind: i32,
    pub value: i32,
    pub data: i32,
    pub size: i32,
    pub title: [u8; 17],
}

/// The next event into `out`, a scene dump's bytes into `bytes` (up to
/// `max`); false for none.
///
/// # Safety
/// `p` is from `ld_y02r_create` (or null); `out` is writable; `bytes` holds `max` bytes or is null.
#[no_mangle]
pub unsafe extern "C" fn ld_y02r_event(p: *mut LdY02R, out: *mut LdY02REvent, bytes: *mut u8, max: usize) -> bool {
    let (Some(p), Some(out)) = (p.as_mut(), out.as_mut()) else { return false };
    let Some(e) = p.midi.take_event() else { return false };
    let ev = |kind: i32, value: i32, data: i32| LdY02REvent { kind, value, data, ..Default::default() };
    *out = match e {
        Event::RecallScene(s) => ev(0, s as i32, 0),
        Event::RecallUndo => ev(6, 0, 0),
        Event::StoreScene(s, title) => {
            let mut e = ev(1, s as i32, 0);
            for (d, b) in e.title.iter_mut().zip(title.bytes().take(16)) {
                *d = b;
            }
            e
        }
        Event::SceneDumpRequest(s) => ev(2, s as i32, 0),
        Event::SceneDump(s, title, data) => {
            let n = data.len().min(max);
            if !bytes.is_null() {
                std::ptr::copy_nonoverlapping(data.as_ptr(), bytes, n);
            }
            let mut e = LdY02REvent { kind: 3, value: s as i32, data: 0, size: n as i32, title: [0; 17] };
            for (d, b) in e.title.iter_mut().zip(title.bytes().take(16)) {
                *d = b;
            }
            e
        }
        Event::Key(k, on) => ev(4, k as i32, on as i32),
        Event::Encoder(n, d) => ev(5, n as i32, d as i32),
    };
    true
}

/// The edit buffer as scene bytes (2016, `livedaw_02r::params`) into `out`;
/// how many were written (0 if the engine isn't an 02R).
///
/// # Safety
/// `p` is from `ld_y02r_create` (or null); `out` holds `max` bytes.
#[no_mangle]
pub unsafe extern "C" fn ld_y02r_scene_bytes(p: *mut LdY02R, out: *mut u8, max: usize) -> i32 {
    let Some(p) = p.as_mut() else { return 0 };
    let bytes = guard(None, || p.with(|c, _, _| params::bytes(c))).unwrap_or_default();
    let n = bytes.len().min(max);
    if !out.is_null() {
        std::ptr::copy_nonoverlapping(bytes.as_ptr(), out, n);
    }
    n as i32
}

/// Sets the console from scene bytes.
///
/// # Safety
/// `p` is from `ld_y02r_create` (or null); `data` holds `len` bytes.
#[no_mangle]
pub unsafe extern "C" fn ld_y02r_load_scene_bytes(p: *mut LdY02R, data: *const u8, len: usize) {
    let Some(p) = p.as_mut() else { return };
    if data.is_null() {
        return;
    }
    let data = std::slice::from_raw_parts(data, len).to_vec();
    guard((), || {
        p.with_mut(|c, _, _| params::load(c, &data));
    });
}

/// Scene memory `scene` (1-96, the show's scene `scene - 1`) as scene bytes
/// (2016) into `out`, without recalling it: a scene's bulk dump, or what the
/// scene UNDO keeps of a scene stored over or cleared. How many were written
/// (0: no such scene, it holds no mix, or the engine isn't an 02R).
///
/// # Safety
/// `p` is from `ld_y02r_create`, `s` a show (or null); `out` holds `max` bytes.
#[no_mangle]
pub unsafe extern "C" fn ld_y02r_show_scene_bytes(p: *mut LdY02R, s: *mut LdShow, scene: i32, out: *mut u8, max: usize) -> i32 {
    let (Some(p), Some(s)) = (p.as_mut(), s.as_mut()) else { return 0 };
    let Some(live) = p.engine.as_ref().filter(|e| e.profile() == Profile::Yamaha02R) else { return 0 };
    if !(1..=96).contains(&scene) {
        return 0;
    }
    let config = ConsoleConfig { profile: Profile::Yamaha02R, counts: Counts::Y02R };
    let bytes = guard(Vec::new(), || {
        let Some(e) = scene_engine(live, &s.show, scene - 1, &config) else { return Vec::new() };
        let text = e.console_text().0;
        let mut state = if text.is_empty() { State::default() } else { State::from_text(&text) };
        params::bytes(&Console::new(&e, &mut state))
    });
    let n = bytes.len().min(max);
    if !out.is_null() {
        std::ptr::copy_nonoverlapping(bytes.as_ptr(), out, n);
    }
    n as i32
}

/// MIDI 3/5's BULK DUMP or BULK REQUEST (`livedaw_02r::midi::Midi::bulk`):
/// type `kind` (a dump's letter, 'M' 'Q' 'Y' 'E' 'S' 'P' 'C'), program or
/// memory `number` (-1: every one, DUMP ALL / REQUEST ALL). How many dumps or
/// requests were queued (a scene's dump comes back as an `ld_y02r_event`).
///
/// # Safety
/// `p` is from `ld_y02r_create` (or null).
#[no_mangle]
pub unsafe extern "C" fn ld_y02r_bulk(p: *mut LdY02R, kind: i32, number: i32, request: bool) -> i32 {
    let Some(p) = p.as_mut() else { return 0 };
    let (Ok(kind), number) = (u8::try_from(kind), u8::try_from(number).ok()) else { return 0 };
    guard(0, || {
        let n = p.with(|c, lib, midi| midi.bulk(c, lib, kind, number, request) as i32).unwrap_or(0);
        // The automix memories' dumps (`A`).
        p.run_midi_automix();
        n
    })
}

/// The preferences the MIDI follows (`livedaw_02r::midi::flag`: 1 Tx 02R Link
/// Message, 2 Rx 02R Link Message, 4 Compact Automix Bulk, 8 Compact Scene Bulk,
/// 16 Transmit Key Remote).
///
/// # Safety
/// `p` is from `ld_y02r_create` (or null).
#[no_mangle]
pub unsafe extern "C" fn ld_y02r_set_midi_flags(p: *mut LdY02R, flags: u32) {
    if let Some(p) = p.as_mut() {
        p.midi.flags = flags;
    }
}

/// Scene memory `scene` (0-96; 97 the scene UNDO) was recalled on the
/// console's panel, or (`stored`, 1-96) stored titled `title`: the 02R link
/// message while Tx 02R Link Message is on (V2 MAN p.270). Not for a recall
/// the MIDI asked for (another console's own).
///
/// # Safety
/// `p` is from `ld_y02r_create` (or null); `title` holds `len` bytes of UTF-8.
#[no_mangle]
pub unsafe extern "C" fn ld_y02r_link_scene(p: *mut LdY02R, scene: i32, stored: bool, title: *const u8, len: usize) {
    let Some(p) = p.as_mut() else { return };
    let title = str_arg(title, len).into_owned();
    let l = match scene {
        1..=96 if stored => Link::SceneStore(scene as u8, title),
        0..=96 if !stored => Link::SceneRecall(scene as u8),
        97 if !stored => Link::SceneRecall(UNDO_SCENE),
        _ => return,
    };
    p.midi.link(&l);
}

/// Queues a bulk dump of scene `scene` (1-96) titled `title`, holding `data`
/// (scene bytes): the answer to an `ld_y02r_event` request.
///
/// # Safety
/// `p` is from `ld_y02r_create` (or null); `title` holds `title_len` bytes; `data` holds `len` bytes.
#[no_mangle]
pub unsafe extern "C" fn ld_y02r_send_scene_dump(
    p: *mut LdY02R,
    scene: i32,
    title: *const u8,
    title_len: usize,
    data: *const u8,
    len: usize,
) {
    let Some(p) = p.as_mut() else { return };
    if data.is_null() || !(1..=96).contains(&scene) {
        return;
    }
    let title = str_arg(title, title_len);
    let data = std::slice::from_raw_parts(data, len);
    p.midi.scene_dump(scene as u8, &title, data);
}

/// ABI 46: MIDI SETUP (`livedaw_02r::midi::Setup`): the channel 0-15; program
/// change RX, TX, OMNI, ECHO; parameter change RX, TX; control change RX (0 / 1).
#[repr(C)]
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct LdY02RSetup {
    pub channel: i32,
    pub switches: [u8; 7],
}

impl From<&Setup> for LdY02RSetup {
    fn from(s: &Setup) -> Self {
        LdY02RSetup {
            channel: s.channel as i32,
            switches: [s.pc_rx, s.pc_tx, s.pc_omni, s.pc_echo, s.param_rx, s.param_tx, s.cc_rx].map(u8::from),
        }
    }
}

impl From<&LdY02RSetup> for Setup {
    fn from(s: &LdY02RSetup) -> Self {
        let b = |i: usize| s.switches[i] != 0;
        Setup {
            channel: s.channel.clamp(0, 15) as u8,
            pc_rx: b(0),
            pc_tx: b(1),
            pc_omni: b(2),
            pc_echo: b(3),
            param_rx: b(4),
            param_tx: b(5),
            cc_rx: b(6),
        }
    }
}

/// # Safety
/// `p` is from `ld_y02r_create` (or null); `out` is writable or null.
#[no_mangle]
pub unsafe extern "C" fn ld_y02r_get_setup(p: *const LdY02R, out: *mut LdY02RSetup) {
    if let (Some(p), Some(out)) = (p.as_ref(), out.as_mut()) {
        *out = (&p.midi.setup).into();
    }
}

/// # Safety
/// `p` is from `ld_y02r_create` (or null); `setup` is readable or null.
#[no_mangle]
pub unsafe extern "C" fn ld_y02r_set_setup(p: *mut LdY02R, setup: *const LdY02RSetup) {
    if let (Some(p), Some(s)) = (p.as_mut(), setup.as_ref()) {
        p.midi.setup = s.into();
    }
}

/// The edit buffer's byte at address `a` (0-2015; -1: none, or not an 02R).
///
/// # Safety
/// `p` is from `ld_y02r_create` (or null).
#[no_mangle]
pub unsafe extern "C" fn ld_y02r_get(p: *mut LdY02R, a: i32) -> i32 {
    let (Some(p), Ok(a)) = (p.as_mut(), usize::try_from(a)) else { return -1 };
    if a >= params::SIZE {
        return -1;
    }
    guard(None, || p.with(|c, _, _| params::get(c, a))).map_or(-1, i32::from)
}

/// Sets the edit buffer's byte at address `a` as the console's control does;
/// `panel` true: as its panel (a fader group, a mute group, a gang follow).
///
/// # Safety
/// `p` is from `ld_y02r_create` (or null).
#[no_mangle]
pub unsafe extern "C" fn ld_y02r_set(p: *mut LdY02R, a: i32, value: i32, panel: bool) {
    let (Some(p), Ok(a)) = (p.as_mut(), usize::try_from(a)) else { return };
    if a >= params::SIZE {
        return;
    }
    let v = value.clamp(0, 255) as u8;
    guard((), || {
        p.with_mut(|c, _, _| {
            let item = a % params::PER_STRIP;
            match params::strip(a / params::PER_STRIP).filter(|_| panel && a < params::SENDS) {
                Some(s) if item == 0 => c.set_level(s, v as u16, livedaw_02r::Origin::Panel),
                Some(s) if item == 1 => c.set_on(s, v != 0, livedaw_02r::Origin::Panel),
                Some(s) if item == 2 && s.stereo_index().is_none() => c.set_pan(s, v as u16, livedaw_02r::Origin::Panel),
                _ => params::set(c, a, v),
            }
        });
    });
}

/// What address `a` is ("TAPE 1 EQ LOW G").
///
/// # Safety
/// The result is freed with `ld_string_free`.
#[no_mangle]
pub unsafe extern "C" fn ld_y02r_address_name(a: i32) -> *mut LdString {
    LdString::new(usize::try_from(a).map(params::name).unwrap_or_default())
}

/// The EQ, dynamics and effects libraries by number (0, 1, 2).
fn library_kind(kind: i32) -> Option<Kind> {
    [Kind::Eq, Kind::Dynamics, Kind::Effects].get(usize::try_from(kind).ok()?).copied()
}

/// Program `n` (0-127; 128 its UNDO) of library `kind` (0 EQ, 1 dynamics, 2
/// effects; ABI 49: 3 the channel library, 0-63 and 64 its UNDO): its title
/// ("" for an empty one; the UNDO's "U:" and its title while it holds one).
///
/// # Safety
/// `p` is from `ld_y02r_create` (or null); the result is freed with `ld_string_free`.
#[no_mangle]
pub unsafe extern "C" fn ld_y02r_program_name(p: *const LdY02R, kind: i32, n: i32) -> *mut LdString {
    let name = p.as_ref().and_then(|p| {
        let n = usize::try_from(n).ok()?;
        if kind == 3 {
            if n == CHANNEL_PROGRAMS {
                return p.library.channel_undo.as_ref().map(|u| format!("U:{}", u.name));
            }
            return Some(p.library.channel.get(n)?.as_ref()?.name.clone());
        }
        let kind = library_kind(kind)?;
        if n == PROGRAMS {
            return p.library.undo[kind.index()].as_ref().map(|u| format!("U:{}", u.name));
        }
        Some(p.library.get(kind, n)?.name.clone())
    });
    LdString::new(name.unwrap_or_default())
}

/// Program `n` (0-127; 128 the UNDO) of library `kind` (0 EQ, 1 dynamics, 2
/// effects) as its model's token and values ("TOKEN v1 v2 ..."; "" for none),
/// for a library page's picture of it.
///
/// # Safety
/// `p` is from `ld_y02r_create` (or null); the result is freed with `ld_string_free`.
#[no_mangle]
pub unsafe extern "C" fn ld_y02r_program_values(p: *const LdY02R, kind: i32, n: i32) -> *mut LdString {
    let text = p.as_ref().and_then(|p| {
        let (kind, n) = (library_kind(kind)?, usize::try_from(n).ok()?);
        let prog = if n == PROGRAMS { p.library.undo[kind.index()].as_ref() } else { p.library.get(kind, n) }?;
        let values: Vec<String> = prog.values.iter().map(|v| format!("{v}")).collect();
        Some(format!("{} {}", prog.token, values.join(" ")).trim_end().to_string())
    });
    LdString::new(text.unwrap_or_default())
}

/// Recalls program `n` of library `kind` (0 EQ, 1 dynamics, 2 effects; 128
/// their UNDO) onto strip `strip` (the edit buffer's numbering,
/// `livedaw_02r::params::strip`) or, for the effects, Effect `strip` (0-1);
/// what was there goes to the UNDO. False if nothing was recalled.
///
/// # Safety
/// `p` is from `ld_y02r_create` (or null).
#[no_mangle]
pub unsafe extern "C" fn ld_y02r_recall(p: *mut LdY02R, kind: i32, n: i32, strip: i32) -> bool {
    let (Some(p), Ok(n), Ok(strip)) = (p.as_mut(), usize::try_from(n), usize::try_from(strip)) else { return false };
    let done = guard(None, || {
        p.with_mut(|c, lib, _| match (kind, library_kind(kind)) {
            (_, Some(k)) => c.recall_keeping_undo(lib, k, strip, n),
            (3, _) => params::strip(strip).is_some_and(|s| c.recall_channel(lib, s, n)),
            _ => false,
        })
    })
    .unwrap_or(false);
    let programs = if kind == 3 { CHANNEL_PROGRAMS } else { PROGRAMS };
    if done {
        // Its type 24 message (MAN p.211), the UNDO's too.
        p.midi.library_tx(kind as u8, n, strip, false);
    }
    if done && n < programs {
        // A take keeps it (V2 MAN p.139).
        let cue = [am::cue::EQ_LIB, am::cue::DY_LIB, am::cue::EF_LIB, am::cue::CH_LIB][kind.clamp(0, 3) as usize];
        p.automix_in();
        p.automix.library_recalled(cue, n as u16, strip);
        p.automix_out();
    }
    done
}

/// Clears user program `n` of library `kind` (0 EQ, 1 dynamics, 2 effects, 3
/// the channel library) into its UNDO (V2 MAN pp.49, 56); false for a preset
/// or an empty program.
///
/// # Safety
/// `p` is from `ld_y02r_create` (or null).
#[no_mangle]
pub unsafe extern "C" fn ld_y02r_clear_program(p: *mut LdY02R, kind: i32, n: i32) -> bool {
    let (Some(p), Ok(n)) = (p.as_mut(), usize::try_from(n)) else { return false };
    match (kind, library_kind(kind)) {
        (_, Some(k)) => p.library.clear(k, n),
        (3, _) => p.library.clear_channel(n),
        _ => false,
    }
}

/// Stores what's on strip `strip` (or Effect `strip`) as program `n` of
/// library `kind` (0 EQ, 1 dynamics, 2 effects), titled `name`; false for a
/// read-only preset.
///
/// # Safety
/// `p` is from `ld_y02r_create` (or null); `name` holds `len` bytes of UTF-8.
#[no_mangle]
pub unsafe extern "C" fn ld_y02r_store(p: *mut LdY02R, kind: i32, n: i32, strip: i32, name: *const u8, len: usize) -> bool {
    let (Some(p), Ok(n), Ok(strip)) = (p.as_mut(), usize::try_from(n), usize::try_from(strip)) else { return false };
    let name = str_arg(name, len);
    let done = guard(None, || {
        p.with_mut(|c, lib, _| match kind {
            0 => params::strip(strip).is_some_and(|s| c.store_eq(lib, s, n, &name)),
            1 => params::strip(strip).is_some_and(|s| c.store_dyn(lib, s, n, &name)),
            2 => c.store_fx(lib, strip, n, &name),
            3 => params::strip(strip).is_some_and(|s| c.store_channel(lib, s, n, &name)),
            _ => false,
        })
    })
    .unwrap_or(false);
    if done {
        p.midi.library_tx(kind as u8, n, strip, true);
    }
    done
}

/// ABI 49: clears channel program `n` (0-63) into its UNDO (V2 MAN p.49);
/// false if it held none.
///
/// # Safety
/// `p` is from `ld_y02r_create` (or null).
#[no_mangle]
pub unsafe extern "C" fn ld_y02r_clear_channel(p: *mut LdY02R, n: i32) -> bool {
    let (Some(p), Ok(n)) = (p.as_mut(), usize::try_from(n)) else { return false };
    p.library.clear_channel(n)
}

/// The user programs as text (`Library::user_text`), for the host to keep, and back.
///
/// # Safety
/// `p` is from `ld_y02r_create` (or null).
#[no_mangle]
pub unsafe extern "C" fn ld_y02r_library_text(p: *const LdY02R) -> *mut LdString {
    p.as_ref().map_or(std::ptr::null_mut(), |p| LdString::new(p.library.user_text()))
}

/// # Safety
/// `p` is from `ld_y02r_create` (or null); `text` holds `len` bytes of UTF-8.
#[no_mangle]
pub unsafe extern "C" fn ld_y02r_set_library_text(p: *mut LdY02R, text: *const u8, len: usize) {
    if let Some(p) = p.as_mut() {
        let text = str_arg(text, len);
        p.library.apply_text(&text);
    }
}

/// Program Change Assign (MAN p.144): the scene program `pc` (0-127) recalls (-1 none).
///
/// # Safety
/// `p` is from `ld_y02r_create` (or null).
#[no_mangle]
pub unsafe extern "C" fn ld_y02r_pc_scene(p: *const LdY02R, pc: i32) -> i32 {
    let (Some(p), Ok(pc)) = (p.as_ref(), usize::try_from(pc)) else { return -1 };
    p.midi.pc_table.scenes.get(pc).copied().flatten().map_or(-1, i32::from)
}

/// Sets it (`scene` -1: none; else 0-96).
///
/// # Safety
/// `p` is from `ld_y02r_create` (or null).
#[no_mangle]
pub unsafe extern "C" fn ld_y02r_set_pc_scene(p: *mut LdY02R, pc: i32, scene: i32) {
    let (Some(p), Ok(pc)) = (p.as_mut(), usize::try_from(pc)) else { return };
    if let Some(s) = p.midi.pc_table.scenes.get_mut(pc) {
        *s = u8::try_from(scene).ok().filter(|&x| x <= 96);
    }
}

/// Control Change Assign (V2 p.164): what controller `cc` (0-127) moves, as
/// `CcTarget::to_bytes` (`b0 | b1 << 8`; 0 none).
///
/// # Safety
/// `p` is from `ld_y02r_create` (or null).
#[no_mangle]
pub unsafe extern "C" fn ld_y02r_cc_target(p: *const LdY02R, cc: i32) -> i32 {
    let (Some(p), Ok(cc)) = (p.as_ref(), usize::try_from(cc)) else { return 0 };
    let t = p.midi.cc_map.map.get(cc).copied().flatten();
    let b = livedaw_02r::midi::CcTarget::to_bytes(t);
    i32::from(b[0]) | i32::from(b[1]) << 8
}

/// MIDI 4/5's INITIALIZE (V2 p.164): the whole map as preset `which` has it
/// (0 Programmable Mixer 01, 1 02R, 2 03D).
///
/// # Safety
/// `p` is from `ld_y02r_create` (or null).
#[no_mangle]
pub unsafe extern "C" fn ld_y02r_cc_preset(p: *mut LdY02R, which: i32) {
    use livedaw_02r::midi::{CcMap, CcPreset};
    let Some(p) = p.as_mut() else { return };
    let preset = match which {
        0 => CcPreset::ProMix01,
        2 => CcPreset::Y03D,
        _ => CcPreset::Y02R,
    };
    p.midi.cc_map = CcMap::preset(preset);
}

/// MIDI 5/5's REMOTE `r` (0-3): on or off, its configuration (`remote::Config`'s
/// order: 0 BUS/AUX MASTER, 1 MMC, 2 Programmable Mixer 01, 3 02R, 4 03D, 5 GM,
/// 6 XG, 7 ProR3, 8 REV500, 9 DAW), MIDI channel (0-15), MMC device number and
/// the GM page's controller.
///
/// # Safety
/// `p` is from `ld_y02r_create` (or null).
#[no_mangle]
pub unsafe extern "C" fn ld_y02r_remote_set(
    p: *mut LdY02R,
    r: i32,
    on: bool,
    config: i32,
    channel: i32,
    device: i32,
    gm_cc: i32,
) {
    use livedaw_02r::midi::remote::Config;
    use livedaw_02r::state::RemoteSet;
    let (Some(p), Ok(r)) = (p.as_mut(), usize::try_from(r)) else { return };
    if r >= p.midi.remotes.len() {
        return;
    }
    let set = RemoteSet {
        on,
        config: config.clamp(0, 9) as u8,
        channel: channel.clamp(0, 15) as u8,
        device: device.clamp(0, 127) as u8,
        gm_cc: gm_cc.clamp(0, 127) as u8,
    };
    // The state, so scenes and the show keep it (V2 MAN p.201); the remote follows it.
    if guard(None, || p.with_mut(|c, _, _| c.state.remotes[r] = set)).is_none() {
        p.midi.remotes[r].configure(on, Config::of_index(usize::from(set.config)), set.channel, set.device, set.gm_cc);
    }
}

/// REMOTE `r`'s settings into `out` (five: on, configuration, MIDI channel,
/// MMC device number, GM controller) as the state has them: a recalled scene
/// brings its own. False if there is no such remote or the console isn't an 02R.
///
/// # Safety
/// `p` is from `ld_y02r_create` (or null); `out` holds five.
#[no_mangle]
pub unsafe extern "C" fn ld_y02r_remote_get(p: *mut LdY02R, r: i32, out: *mut i32) -> bool {
    let (Some(p), Ok(r)) = (p.as_mut(), usize::try_from(r)) else { return false };
    if out.is_null() || r >= p.midi.remotes.len() {
        return false;
    }
    let Some(s) = guard(None, || p.with(|c, _, _| c.state.remotes[r])) else { return false };
    let v = [i32::from(s.on), i32::from(s.config), i32::from(s.channel), i32::from(s.device), i32::from(s.gm_cc)];
    std::ptr::copy_nonoverlapping(v.as_ptr(), out, v.len());
    true
}

/// A panel control operated while REMOTE `r` has the panel: `kind` 0 a fader,
/// 1 an encoder (to `value`, 0-127), 2 a fader's [ON], 3 an encoder's [ON]
/// (pressed); `i` its number. Its messages go out; false if the remote
/// doesn't take that control.
///
/// # Safety
/// `p` is from `ld_y02r_create` (or null).
#[no_mangle]
pub unsafe extern "C" fn ld_y02r_remote_operate(p: *mut LdY02R, r: i32, kind: i32, i: i32, value: i32) -> bool {
    use livedaw_02r::midi::remote::Control;
    let (Some(p), Ok(r), Ok(i)) = (p.as_mut(), usize::try_from(r), usize::try_from(i)) else { return false };
    let Some(c) = Control::of(kind, i) else { return false };
    let _ = p.with(|_, _, _| ()); // a recalled scene's remotes
    if !p.midi.remotes.get(r).is_some_and(|x| x.on && x.handles(c)) {
        return false;
    }
    p.automix_in();
    for msg in p.midi.remotes[r].operate(c, value, mmc_locate(&p.automix)) {
        p.midi.push_out(msg);
    }
    // A take keeps it (V2 MAN p.147).
    let kept = p.midi.remotes[r].recorded(c);
    p.automix.remote_operated(r, c.code(), kept);
    p.automix_out();
    true
}

/// MMC's locate points (p.168): the automix's capture buffers at its frame
/// rate, as (hours, minutes, seconds, frames, rate code).
pub(crate) fn mmc_locate(a: &livedaw_02r::automix::Automix) -> impl Fn(usize) -> Option<[u8; 5]> {
    use livedaw_02r::automix::Frames;
    let (frames, captures) = (a.frames, a.captures);
    move |k: usize| {
        let t = *captures.get(k)?;
        let (label, fps) = (frames.label(t), frames.nominal());
        let s = label / fps;
        let rate = match frames {
            Frames::F24 => 0,
            Frames::F25 => 1,
            Frames::F30D => 2,
            Frames::F30 => 3,
        };
        Some([((s / 3600) % 24) as u8, ((s / 60) % 60) as u8, (s % 60) as u8, (label % fps) as u8, rate])
    }
}

/// What control `kind`/`i` shows while REMOTE `r` has the panel: a value
/// (0-127), an [ON]'s 1 or 0; -1 if the remote doesn't take it.
///
/// # Safety
/// `p` is from `ld_y02r_create` (or null).
#[no_mangle]
pub unsafe extern "C" fn ld_y02r_remote_value(p: *const LdY02R, r: i32, kind: i32, i: i32) -> i32 {
    use livedaw_02r::midi::remote::Control;
    let (Some(p), Ok(r), Ok(i)) = (p.as_ref(), usize::try_from(r), usize::try_from(i)) else { return -1 };
    match (p.midi.remotes.get(r), Control::of(kind, i)) {
        (Some(x), Some(c)) if x.on => x.value(c),
        _ => -1,
    }
}

/// REMOTE `r`'s RCL (program change `pgm`, 0-127) or, `pgm` -1, its CONNECT.
///
/// # Safety
/// `p` is from `ld_y02r_create` (or null).
#[no_mangle]
pub unsafe extern "C" fn ld_y02r_remote_send(p: *mut LdY02R, r: i32, pgm: i32) {
    let (Some(p), Ok(r)) = (p.as_mut(), usize::try_from(r)) else { return };
    let Some(x) = p.midi.remotes.get(r).filter(|x| x.on) else { return };
    let msgs = if pgm < 0 { x.connect() } else { x.recall(pgm.clamp(0, 127) as u8) };
    for msg in msgs {
        p.midi.push_out(msg);
    }
}

/// Sets it (0: none).
///
/// # Safety
/// `p` is from `ld_y02r_create` (or null).
#[no_mangle]
pub unsafe extern "C" fn ld_y02r_set_cc_target(p: *mut LdY02R, cc: i32, code: i32) {
    let (Some(p), Ok(cc)) = (p.as_mut(), usize::try_from(cc)) else { return };
    if let Some(m) = p.midi.cc_map.map.get_mut(cc) {
        *m = livedaw_02r::midi::CcTarget::of_bytes([(code & 0xff) as u8, ((code >> 8) & 0xff) as u8]);
    }
}

/// The console's own state value `what` number `i` (`livedaw_02r::panel::What`:
/// pairs, groups, gangs, keys, recall safe, fade times, the oscillator...);
/// -1 for none.
///
/// # Safety
/// `p` is from `ld_y02r_create` (or null).
#[no_mangle]
pub unsafe extern "C" fn ld_y02r_state(p: *mut LdY02R, what: i32, i: i32) -> i32 {
    let (Some(p), Some(what), Ok(i)) = (p.as_mut(), livedaw_02r::panel::What::of(what), usize::try_from(i)) else { return -1 };
    guard(None, || p.with(|c, _, _| livedaw_02r::panel::get(c, what, i))).flatten().unwrap_or(-1)
}

/// Sets it as the console's panel does (making a pair copies its odd channel).
///
/// # Safety
/// `p` is from `ld_y02r_create` (or null).
#[no_mangle]
pub unsafe extern "C" fn ld_y02r_set_state(p: *mut LdY02R, what: i32, i: i32, value: i32) {
    let (Some(p), Some(what), Ok(i)) = (p.as_mut(), livedaw_02r::panel::What::of(what), usize::try_from(i)) else { return };
    guard((), || {
        p.with_mut(|c, _, _| livedaw_02r::panel::set(c, what, i, value));
    });
}

/// Recalls scene 0, the console's initial data.
///
/// # Safety
/// `p` is from `ld_y02r_create` (or null).
#[no_mangle]
pub unsafe extern "C" fn ld_y02r_recall_initial(p: *mut LdY02R) {
    if let Some(p) = p.as_mut() {
        guard((), || {
            p.with_mut(|c, _, m| m.recall_initial(c));
        });
    }
}

/// The console's own state as text (`livedaw_02r::State`).
///
/// # Safety
/// `p` is from `ld_y02r_create` (or null); the result is freed with `ld_string_free`.
#[no_mangle]
pub unsafe extern "C" fn ld_y02r_state_text(p: *mut LdY02R) -> *mut LdString {
    let text = p.as_mut().and_then(|p| guard(None, || p.with(|c, _, _| c.state.to_text()))).unwrap_or_default();
    LdString::new(text)
}

/// Sets the console's own state from text.
///
/// # Safety
/// `p` is from `ld_y02r_create` (or null); `text` holds `len` bytes.
#[no_mangle]
pub unsafe extern "C" fn ld_y02r_set_state_text(p: *mut LdY02R, text: *const u8, len: usize) {
    let Some(p) = p.as_mut() else { return };
    let text = str_arg(text, len);
    guard((), || {
        p.with_mut(|c, _, _| *c.state = State::from_text(&text));
    });
}

/// The strip a panel fader (0-20: MIC 1-16, LINE 17/18-23/24, STEREO) moves,
/// in the edit buffer's numbering.
#[no_mangle]
pub extern "C" fn ld_y02r_panel_fader_strip(n: i32) -> i32 {
    u8::try_from(n).ok().and_then(livedaw_02r::midi::panel_fader).map_or(-1, |s: Y2Strip| params::index_of(s) as i32)
}

/// ABI 52: before the show recalls a scene (`ld_show_recall_scene`): the
/// 02R's fader recall safe and fade times (SCENE MEMORY, MAN pp.120-121) as
/// the show's fader recall, so a safe fader keeps its level and a fader with a
/// fade time glides; they are kept for `ld_y02r_after_recall`. Nothing while
/// the console isn't an 02R.
///
/// # Safety
/// `p` is from `ld_y02r_create` and `s` from `ld_show_create` (or null).
#[no_mangle]
pub unsafe extern "C" fn ld_y02r_before_recall(p: *mut LdY02R, s: *mut LdShow) {
    let (Some(p), Some(s)) = (p.as_mut(), s.as_mut()) else { return };
    guard((), || {
        let Some((faders, kept)) = p.with(|c, _, _| {
            let st = &*c.state;
            let faders: Vec<FaderRecall> = (0..FADERS)
                .filter_map(|i| {
                    let strip = if i == MEMBERS { Some(Y2Strip::Stereo) } else { Y2Strip::of_member(i) };
                    let safe = st.recall_safe_on && st.recall_safe[i];
                    let seconds = f64::from(st.fade_times[i]) / 10.0;
                    (safe || seconds > 0.0).then_some(())?;
                    Some(FaderRecall { strip: c.strip(strip?)?, safe, seconds })
                })
                .collect();
            (faders, (st.recall_safe_on, st.recall_safe, st.fade_times))
        }) else {
            p.kept = None;
            return;
        };
        p.kept = Some(kept);
        s.show.set_fader_recall(faders);
    });
}

/// ABI 52: after the show recalled a scene: the fader recall safe and fade
/// times as they were before it (the scene's console state would bring back
/// the ones stored with it). Nothing if `ld_y02r_before_recall` kept none.
///
/// # Safety
/// `p` is from `ld_y02r_create` (or null).
#[no_mangle]
pub unsafe extern "C" fn ld_y02r_after_recall(p: *mut LdY02R) {
    let Some(p) = p.as_mut() else { return };
    let Some((on, safe, times)) = p.kept.take() else { return };
    guard((), || {
        p.with_mut(|c, _, _| {
            if (c.state.recall_safe_on, c.state.recall_safe, c.state.fade_times) != (on, safe, times) {
                c.state.recall_safe_on = on;
                c.state.recall_safe = safe;
                c.state.fade_times = times;
            }
        });
    });
}

#[cfg(test)]
mod tests {
    use super::*;
    use livedaw_engine::{ConsoleConfig, Counts};

    #[test]
    fn the_oscillator_follows_the_console_state() {
        use livedaw_engine::StripKind;
        use std::sync::atomic::Ordering::Relaxed;
        let e = Engine::new(0);
        e.set_console_hook(Some(crate::console_hook));
        e.configure(&ConsoleConfig { profile: Profile::Yamaha02R, counts: Counts::Y02R });
        let osc = &e.oscillator;
        unsafe {
            let p = ld_y02r_create(&e);
            ld_y02r_set_state(p, 15, 0, 12); // -12 dB
            ld_y02r_set_state(p, 16, 0, 0); // 100 Hz
            ld_y02r_set_state(p, 17, 0, 1 << 2 | 1 << 8 | 1 << 9); // BUS 3, STEREO, AUX 1
            assert!(!osc.on.load(Relaxed));
            ld_y02r_set_state(p, 14, 0, 1);
            assert!(osc.on.load(Relaxed));
            assert_eq!((osc.level_db.load(), osc.freq_hz.load()), (-12.0, 100.0));
            assert_eq!(osc.assigned(StripKind::Bus, 2), [1.0, 1.0]);
            assert_eq!(osc.assigned(StripKind::Bus, Y2Strip::Aux(0).engine_ref().1), [1.0, 1.0]);
            assert_eq!(osc.assigned(StripKind::Bus, 0), [0.0, 0.0]);
            assert_eq!(osc.assigned(StripKind::Main, 0), [1.0, 1.0]);
            ld_y02r_set_state(p, 16, 0, 3); // noise
            assert_eq!(osc.mode.load(Relaxed), livedaw_dsp::generator::generator_mode::PINK);
            // A WING: the console's oscillator goes.
            e.configure(&ConsoleConfig::wing());
            assert!(!osc.on.load(Relaxed));
            ld_y02r_destroy(p);
        }
    }

    #[test]
    fn the_handle_speaks_midi_for_an_02r_only() {
        let e = Engine::new(0);
        let p = unsafe { ld_y02r_create(&e) };
        unsafe {
            let tape1 = (20 * params::PER_STRIP) as i32;
            let change = livedaw_02r::midi::param_change(0, tape1 as usize, 100);
            // A WING: nothing.
            ld_y02r_midi_in(p, change.as_ptr(), change.len());
            assert_eq!(ld_y02r_get(p, tape1), -1);
            e.configure(&ConsoleConfig { profile: Profile::Yamaha02R, counts: Counts::Y02R });
            ld_y02r_midi_poll(p);
            ld_y02r_midi_in(p, change.as_ptr(), change.len());
            assert_eq!(ld_y02r_get(p, tape1), 100);
            // A move on the panel goes out as a parameter change.
            ld_y02r_set(p, 0, 103, true);
            ld_y02r_midi_poll(p);
            let mut buf = [0u8; 16];
            assert_eq!(ld_y02r_midi_out(p, buf.as_mut_ptr(), 16), 10);
            assert_eq!(buf[..10], livedaw_02r::midi::param_change(0, 0, 103)[..]);
            // A program change: an event.
            ld_y02r_midi_in(p, [0xc0, 9].as_ptr(), 2);
            let mut ev = LdY02REvent::default();
            assert!(ld_y02r_event(p, &mut ev, std::ptr::null_mut(), 0));
            assert_eq!((ev.kind, ev.value), (0, 10));
            // An edit buffer request: a dump too big for the buffer stays queued.
            let req = livedaw_02r::midi::request(0, b'M', 127);
            ld_y02r_midi_in(p, req.as_ptr(), req.len());
            assert_eq!(ld_y02r_midi_out(p, buf.as_mut_ptr(), 16), -4082);
            let mut big = vec![0u8; 4082];
            assert_eq!(ld_y02r_midi_out(p, big.as_mut_ptr(), big.len()), 4082);
            // Its own state lives in the engine's console text.
            e.set_console_text("pairs=1\n");
            assert!(ld_y02r_state_text(p).as_ref().map(|s| s.0.contains("pairs=1 0")).unwrap_or(false));
            // Libraries: EQ 9 onto CH 1, its name.
            assert!(ld_y02r_recall(p, 0, 8, 0));
            let name = ld_y02r_program_name(p, 0, 8);
            assert_eq!(name.as_ref().unwrap().0.as_str(), "E.Bass 1");
            assert_eq!(ld_y02r_panel_fader_strip(20), 54, "fader 21: STEREO");
            // Scene 0.
            ld_y02r_recall_initial(p);
            assert_eq!(ld_y02r_get(p, 0), 0);
            ld_y02r_destroy(p);
        }
    }
}

#[cfg(test)]
mod recall_tests {
    use super::*;
    use crate::session::{ld_show_add_scene, ld_show_create, ld_show_destroy, ld_show_recall_scene, ld_show_tick};
    use livedaw_engine::{ConsoleConfig, Counts, StripKind};

    #[test]
    fn fader_recall_safe_and_fade_times_act_on_a_recall_and_outlast_it() {
        let e = Engine::new(0);
        e.configure(&ConsoleConfig { profile: Profile::Yamaha02R, counts: Counts::Y02R });
        unsafe {
            let p = ld_y02r_create(&e);
            let s = ld_show_create(std::ptr::null());
            let fader = |i: usize| e.strips(StripKind::Channel)[i].params.fader_db.load();
            let set = |i: usize, db: f32| e.strips(StripKind::Channel)[i].params.fader_db.store(db);
            for i in 0..3 {
                set(i, 0.0);
            }
            assert_eq!(ld_show_add_scene(s, &e, b"A".as_ptr(), 1, -1), 0);
            for i in 0..3 {
                set(i, -40.0);
            }
            // MIC 1 recall safe (with ENABLE), MIC 2 a 5 s fade time; set after the scene.
            ld_y02r_set_state(p, 12, 0, 1);
            ld_y02r_set_state(p, 11, 0, 1);
            ld_y02r_set_state(p, 13, 1, 50);
            ld_y02r_before_recall(p, s);
            ld_show_recall_scene(s, &e, 0, 0, std::ptr::null_mut());
            ld_y02r_after_recall(p);
            assert_eq!(fader(0), -40.0, "recall safe");
            assert_eq!(fader(1), -40.0, "fading from where it was");
            assert_eq!(fader(2), 0.0, "no fade time: at once");
            assert!(ld_show_tick(s, &e), "MIC 2 still fading");
            // The scene's console state didn't take them away.
            assert_eq!((ld_y02r_state(p, 12, 0), ld_y02r_state(p, 11, 0), ld_y02r_state(p, 13, 1)), (1, 1, 50));

            // ENABLE off: MIC 1 comes back with the scene.
            ld_y02r_set_state(p, 12, 0, 0);
            ld_y02r_before_recall(p, s);
            ld_show_recall_scene(s, &e, 0, 0, std::ptr::null_mut());
            ld_y02r_after_recall(p);
            assert_eq!(fader(0), 0.0);
            ld_show_destroy(s);
            ld_y02r_destroy(p);
        }
    }

    #[test]
    fn scenes_keep_the_remotes() {
        let e = Engine::new(0);
        e.configure(&ConsoleConfig { profile: Profile::Yamaha02R, counts: Counts::Y02R });
        unsafe {
            let p = ld_y02r_create(&e);
            ld_y02r_remote_set(p, 1, true, 5, 3, 127, 91); // REMOTE 2: GM on MIDI channel 4
            let mut out = [0i32; 5];
            assert!(ld_y02r_remote_get(p, 1, out.as_mut_ptr()));
            assert_eq!(out, [1, 5, 3, 127, 91]);
            let text = e.console_text().0;
            assert!(text.contains("remotes=0 0 1 127 10 1 5 3 127 91 "), "{text}");
            assert_eq!(ld_y02r_remote_value(p, 1, 0, 0), 100, "GM's part 1 has the fader");
            // A scene without them: REMOTE 2 off, the panel the 02R's.
            ld_y02r_set_state_text(p, "".as_ptr(), 0);
            assert!(ld_y02r_remote_get(p, 1, out.as_mut_ptr()));
            assert_eq!(out, [0, 0, 1, 127, 10]);
            assert_eq!(ld_y02r_remote_value(p, 1, 0, 0), -1);
            // Recalled again (the engine's text, as a scene recall sets it).
            e.set_console_text(&text);
            assert!(ld_y02r_remote_get(p, 1, out.as_mut_ptr()));
            assert_eq!(out[..2], [1, 5]);
            assert!(ld_y02r_remote_operate(p, 1, 0, 0, 90));
            assert!(!ld_y02r_remote_get(p, 4, out.as_mut_ptr()));
            ld_y02r_destroy(p);
        }
    }
}
