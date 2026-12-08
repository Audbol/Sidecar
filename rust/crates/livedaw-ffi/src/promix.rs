//! The ProMix 01 for the host (`livedaw-promix`, ABI 44): its own state, its
//! program libraries and its MIDI protocol, over the engine. The app's
//! `ProMix` holds one for its MixerEngine; `ProMixMidi` drives its MIDI, the
//! ProMix surface its panel.
//!
//! An `LdProMix` borrows the engine it was made with: the host destroys it
//! before the engine. Every call does nothing (or answers none) while the
//! engine isn't a ProMix 01.

use super::guard;
use super::session::{str_arg, LdShow, LdString};
use livedaw_engine::{ConsoleConfig, Counts, Engine, Profile};
use livedaw_promix::console::{mix_strip, Console, CueView, Origin, PmStrip, CUE_STRIPS};
use livedaw_promix::library::Library;
use livedaw_promix::midi::{Event, Midi, Setup, Switches};
use livedaw_promix::{params, State};
use livedaw_session::xml::{Element, Node};
use livedaw_session::{console as session_console, section, NoPlugins, Scene};

pub struct LdProMix {
    engine: *const Engine,
    /// The console's own state: the engine's console text (`Engine::console_text`,
    /// which shows and scenes keep) as read at `version`.
    state: State,
    version: u64,
    library: Library,
    midi: Midi,
    /// CUE as the panel has it (`ld_promix_set_cue_view`): the selected strip
    /// and the function shown; None while no panel drives it (the engine's
    /// solos are left alone).
    cue: Option<(PmStrip, CueView)>,
}

impl LdProMix {
    /// The console (None if the engine isn't a ProMix 01) and the MIDI state;
    /// the state read again if a show or a scene set it since.
    fn with<R>(&mut self, f: impl FnOnce(&mut Console, &mut Midi) -> R) -> Option<R> {
        // SAFETY: the host keeps the engine alive while `self` is.
        let engine = unsafe { self.engine.as_ref()? };
        if engine.profile() != Profile::ProMix01 {
            return None;
        }
        let reread = engine.console_text_version() != self.version || self.version == 0;
        if reread {
            let (text, version) = engine.console_text();
            if text.is_empty() {
                // A fresh console: its state from the start, so scenes keep it.
                self.state = State::default();
                self.version = engine.set_console_text(&self.state.to_text());
            } else {
                // BAL ADJ isn't in the text: the panel's, kept.
                let bal_adj = self.state.bal_adj;
                self.state = State::from_text(&text);
                self.state.bal_adj = bal_adj;
                self.version = version;
            }
        }
        let mut c = Console::new(engine, &mut self.state, &self.library);
        if let (true, Some((sel, view))) = (reread, self.cue) {
            c.apply_cue(sel, view); // a scene or a show brought another CUE
        }
        Some(f(&mut c, &mut self.midi))
    }

    /// As `with`, then CUE again (a change may move it) and the state written
    /// back to the engine.
    fn with_mut<R>(&mut self, f: impl FnOnce(&mut Console, &mut Midi) -> R) -> Option<R> {
        let cue = self.cue;
        let r = self.with(|c, m| {
            let r = f(c, m);
            if let Some((sel, view)) = cue {
                c.apply_cue(sel, view);
            }
            r
        })?;
        // SAFETY: as `with`.
        if let Some(engine) = unsafe { self.engine.as_ref() } {
            self.version = engine.set_console_text(&self.state.to_text());
        }
        Some(r)
    }
}

/// A ProMix 01 over engine `e` (null if `e` is).
///
/// # Safety
/// `e` is an engine that outlives the result, or null.
#[no_mangle]
pub unsafe extern "C" fn ld_promix_create(e: *const Engine) -> *mut LdProMix {
    if e.is_null() {
        return std::ptr::null_mut();
    }
    guard(std::ptr::null_mut(), || {
        Box::into_raw(Box::new(LdProMix {
            engine: e,
            state: State::default(),
            version: 0,
            library: Library::default(),
            midi: Midi::default(),
            cue: None,
        }))
    })
}

/// # Safety
/// `p` is from `ld_promix_create` (or null), not used after.
#[no_mangle]
pub unsafe extern "C" fn ld_promix_destroy(p: *mut LdProMix) {
    if !p.is_null() {
        drop(Box::from_raw(p));
    }
}

/// Handles one received MIDI message (`len` bytes: a channel message, or a
/// whole SysEx from F0 to F7).
///
/// # Safety
/// `p` is from `ld_promix_create` (or null); `bytes` holds `len` bytes.
#[no_mangle]
pub unsafe extern "C" fn ld_promix_midi_in(p: *mut LdProMix, bytes: *const u8, len: usize) {
    let Some(p) = p.as_mut() else { return };
    if bytes.is_null() || len == 0 {
        return;
    }
    let msg = std::slice::from_raw_parts(bytes, len).to_vec();
    guard((), || {
        p.with_mut(|c, m| m.receive(c, &msg));
        store_received_programs(p);
    });
}

/// User programs received in dumps (Add-24 to Add-26) into the library: the
/// console's memory, which the host keeps (`ld_promix_library_text`; the
/// memory version moves so it saves it).
fn store_received_programs(p: &mut LdProMix) {
    use livedaw_promix::midi::{dyn_program_of_bytes, eq_program_of_bytes, fx_program_of_bytes};
    while let Some((kind, n, data)) = p.midi.take_program() {
        let n = n as usize;
        let stored = match kind {
            b'E' => fx_program_of_bytes(&data).is_some_and(|x| p.library.store_fx(30 + n, x)),
            b'O' => dyn_program_of_bytes(&data).is_some_and(|x| p.library.store_dyn(10 + n, x)),
            b'Q' => eq_program_of_bytes(&data).is_some_and(|x| p.library.store_eq(30 + n, x)),
            _ => false,
        };
        if stored {
            p.midi.memory_changed();
        }
    }
}

/// Queues the console's changes since the last call as control changes (the
/// first call takes the console's values and sends nothing).
///
/// # Safety
/// `p` is from `ld_promix_create` (or null).
#[no_mangle]
pub unsafe extern "C" fn ld_promix_midi_poll(p: *mut LdProMix) {
    if let Some(p) = p.as_mut() {
        guard((), || {
            p.with(|c, m| m.poll(c));
        });
    }
}

/// Forgets what was sent: the next poll sends every value.
///
/// # Safety
/// `p` is from `ld_promix_create` (or null).
#[no_mangle]
pub unsafe extern "C" fn ld_promix_midi_resend(p: *mut LdProMix) {
    if let Some(p) = p.as_mut() {
        p.midi.resend_all();
    }
}

/// ABI 48: MEMORY CONTROL CHANGE OUT (p.87): the Edit Buffer's control changes
/// for the data types in `mask` (bit 0 ON/OFF, 1 LEVEL, 2 EQ, 3 COMP, 4 PAN,
/// 5 SEND, 6 EFFECT, 7 OTHERS), queued to send.
///
/// # Safety
/// `p` is from `ld_promix_create` (or null).
#[no_mangle]
pub unsafe extern "C" fn ld_promix_memory_cc_out(p: *mut LdProMix, mask: u32) {
    if let Some(p) = p.as_mut() {
        guard((), || {
            p.with(|c, m| m.send_categories(c, mask));
        });
    }
}

/// MEMORY CONTROL CHANGE OUT (p.87) of the Edit Buffer (`bytes` null) or of a
/// scene memory's bytes (`len` of them, `livedaw_promix::midi::scene_bytes`'
/// layout, as `ld_promix_show_scene_bytes` gives them): the control changes of
/// the data types in `mask`, queued to send. 0 sent; 1 CONTROL Tx is off; 2 a
/// parameter to send has no control change ("Parameter not assigned.");
/// 3 nothing to send (not a ProMix 01, or too few bytes). Nothing is sent but on 0.
///
/// # Safety
/// `p` is from `ld_promix_create` (or null); `bytes` holds `len` bytes or is null.
#[no_mangle]
pub unsafe extern "C" fn ld_promix_cc_out(p: *mut LdProMix, bytes: *const u8, len: usize, mask: u32) -> i32 {
    use livedaw_promix::midi::CcOut;
    let Some(p) = p.as_mut() else { return 3 };
    let scene = (!bytes.is_null()).then(|| std::slice::from_raw_parts(bytes, len).to_vec());
    let code = |r: CcOut| match r {
        CcOut::Sent => 0,
        CcOut::TxOff => 1,
        CcOut::NotAssigned => 2,
    };
    guard(3, || {
        p.with(|c, m| match &scene {
            None => code(m.cc_out(c, mask, true)),
            Some(data) if data.len() >= 403 => {
                // A scratch console holding the scene: the scene's values, not the Edit Buffer's.
                let e = Engine::new(0);
                e.configure(&PROMIX_CONFIG);
                let mut state = State::default();
                let mut scratch = Console::new(&e, &mut state, c.library);
                livedaw_promix::midi::load_scene_bytes(&mut scratch, data);
                code(m.cc_out(&scratch, mask, false))
            }
            Some(_) => 3,
        })
        .unwrap_or(3)
    })
}

/// The type of what's on `target` (effect slot 0-1 for `kind` 0, processor 0-2
/// for 1) as a NAME page shows it in brackets (pp.36, 77): the name of the
/// preset its type comes from (`Console::program_type`); null for none (the EQ).
///
/// # Safety
/// `p` is from `ld_promix_create` (or null).
#[no_mangle]
pub unsafe extern "C" fn ld_promix_program_type(p: *mut LdProMix, kind: i32, target: i32) -> *mut LdString {
    let (Some(p), Ok(kind), Ok(target)) = (p.as_mut(), usize::try_from(kind), usize::try_from(target)) else {
        return std::ptr::null_mut();
    };
    guard(None, || p.with(|c, _| c.program_type(kind, target)).flatten()).map_or(std::ptr::null_mut(), LdString::new)
}

/// LOCAL ON/OFF (p.86): whether Local is OFF (ON at power on, as a new
/// `LdProMix` has it), and setting it.
///
/// # Safety
/// `p` is from `ld_promix_create` (or null).
#[no_mangle]
pub unsafe extern "C" fn ld_promix_local_off(p: *const LdProMix) -> bool {
    p.as_ref().is_some_and(|p| p.midi.local_off)
}

/// # Safety
/// `p` is from `ld_promix_create` (or null).
#[no_mangle]
pub unsafe extern "C" fn ld_promix_set_local_off(p: *mut LdProMix, off: bool) {
    if let Some(p) = p.as_mut() {
        p.midi.local_off = off;
    }
}

/// LOCAL OFF's fader `fader` (0-15): its last value (0-127; -1 none), and
/// setting it without sending it (the host's kept values).
///
/// # Safety
/// `p` is from `ld_promix_create` (or null).
#[no_mangle]
pub unsafe extern "C" fn ld_promix_local_level(p: *const LdProMix, fader: i32) -> i32 {
    let (Some(p), Ok(f)) = (p.as_ref(), usize::try_from(fader)) else { return -1 };
    p.midi.local_levels.get(f).map_or(-1, |&v| i32::from(v))
}

/// # Safety
/// `p` is from `ld_promix_create` (or null).
#[no_mangle]
pub unsafe extern "C" fn ld_promix_set_local_level(p: *mut LdProMix, fader: i32, value: i32) {
    if let (Some(p), Ok(f)) = (p.as_mut(), usize::try_from(fader)) {
        if let Some(l) = p.midi.local_levels.get_mut(f) {
            *l = value.clamp(0, 127) as u8;
        }
    }
}

/// MEMORY CONTROL CHANGE OUT's settings (p.87, kept in the Setup Memory, p.99):
/// its memory (0 the Edit Buffer, 1-50 a scene) in bits 8-15 and its data
/// types (bits 0-7: ON/OFF, LEVEL, EQ, COMP, PAN, SEND, EFFECT, OTHERS).
///
/// # Safety
/// `p` is from `ld_promix_create` (or null).
#[no_mangle]
pub unsafe extern "C" fn ld_promix_cc_out_settings(p: *const LdProMix) -> i32 {
    p.as_ref().map_or(0, |p| i32::from(p.midi.cc_out_memory) << 8 | i32::from(p.midi.cc_out_mask))
}

/// # Safety
/// `p` is from `ld_promix_create` (or null).
#[no_mangle]
pub unsafe extern "C" fn ld_promix_set_cc_out_settings(p: *mut LdProMix, memory: i32, mask: i32) {
    if let Some(p) = p.as_mut() {
        p.midi.cc_out_memory = memory.clamp(0, 50) as u8;
        p.midi.cc_out_mask = (mask & 0xff) as u8;
    }
}

/// The Backup Memory (Add-21; Sidecar's contents, `livedaw_promix::midi::Backup`):
/// its 72 bytes copied into `out` (at most `max`); the count (0: none).
///
/// # Safety
/// `p` is from `ld_promix_create` (or null); `out` holds `max` bytes.
#[no_mangle]
pub unsafe extern "C" fn ld_promix_backup(p: *const LdProMix, out: *mut u8, max: usize) -> i32 {
    let Some(p) = p.as_ref() else { return 0 };
    if out.is_null() {
        return 0;
    }
    let bytes = p.midi.backup.to_bytes();
    let n = bytes.len().min(max);
    std::ptr::copy_nonoverlapping(bytes.as_ptr(), out, n);
    n as i32
}

/// Sets the Backup Memory from `len` bytes (its layout; too short: nothing),
/// as the host keeps it (not noted in `ld_promix_memory_version`).
///
/// # Safety
/// `p` is from `ld_promix_create` (or null); `data` holds `len` bytes.
#[no_mangle]
pub unsafe extern "C" fn ld_promix_set_backup(p: *mut LdProMix, data: *const u8, len: usize) {
    let Some(p) = p.as_mut() else { return };
    if data.is_null() {
        return;
    }
    if let Some(b) = livedaw_promix::midi::Backup::of_bytes(std::slice::from_raw_parts(data, len)) {
        p.midi.backup = b;
    }
}

/// A count bumped whenever received MIDI (a dump of the setup or a table), a
/// RESET or an initialization changed what the host keeps (the setup, the
/// tables, the panel's settings): it saves them again when it moves.
///
/// # Safety
/// `p` is from `ld_promix_create` (or null).
#[no_mangle]
pub unsafe extern "C" fn ld_promix_memory_version(p: *const LdProMix) -> u64 {
    p.as_ref().map_or(0, |p| p.midi.memory_version)
}

/// Initialization (p.92): the user programs, both MIDI tables and the Edit
/// Buffer (scene 00) as a new ProMix 01's; Local ON. The MIDI setup and
/// MEMORY CONTROL CHANGE OUT's settings stay. The scene memories are the
/// host's (the show's scenes).
///
/// # Safety
/// `p` is from `ld_promix_create` (or null).
#[no_mangle]
pub unsafe extern "C" fn ld_promix_initialize(p: *mut LdProMix) {
    if let Some(p) = p.as_mut() {
        guard((), || {
            p.library = Library::default();
            p.midi.initialize();
            p.with_mut(|c, _| livedaw_promix::midi::load_scene_bytes(c, livedaw_promix::midi::initial_bytes()));
        });
    }
}

/// ABI 48: LOCAL OFF (p.86): fader `fader` (0-15) moved to `value` (0-127)
/// goes out as its control change; it moves nothing here.
///
/// # Safety
/// `p` is from `ld_promix_create` (or null).
#[no_mangle]
pub unsafe extern "C" fn ld_promix_local_fader(p: *mut LdProMix, fader: i32, value: i32) {
    if let (Some(p), Ok(f)) = (p.as_mut(), u16::try_from(fader)) {
        p.midi.local_fader(f, value.clamp(0, 127) as u8);
    }
}

/// ABI 48: LOCAL OFF: channel `ch`'s [SEL] (0-15) sends program change `ch`.
///
/// # Safety
/// `p` is from `ld_promix_create` (or null).
#[no_mangle]
pub unsafe extern "C" fn ld_promix_local_select(p: *mut LdProMix, ch: i32) {
    if let (Some(p), Ok(ch)) = (p.as_mut(), u8::try_from(ch)) {
        p.midi.local_select(ch);
    }
}

/// ABI 48: BAL ADJ (p.56): the fader groups let go while on.
///
/// # Safety
/// `p` is from `ld_promix_create` (or null).
#[no_mangle]
pub unsafe extern "C" fn ld_promix_bal_adj(p: *const LdProMix) -> bool {
    p.as_ref().is_some_and(|p| p.state.bal_adj)
}

/// # Safety
/// `p` is from `ld_promix_create` (or null).
#[no_mangle]
pub unsafe extern "C" fn ld_promix_set_bal_adj(p: *mut LdProMix, on: bool) {
    if let Some(p) = p.as_mut() {
        p.state.bal_adj = on;
    }
}

/// CUE from the panel (pp.50-51, 56): `strip` the selected strip (0-21 in the
/// CC table's order: CH1-16, ST IN, RTN1-2, SEND3-4, ST OUT; -1: no panel
/// drives CUE, the engine's solos are left as they are) and `view` the LCD
/// function shown (0 another, 1 CUE, 2 GROUP). The engine's solos follow the
/// CUE mode from then on, as `Console::apply_cue` sets them.
///
/// # Safety
/// `p` is from `ld_promix_create` (or null).
#[no_mangle]
pub unsafe extern "C" fn ld_promix_set_cue_view(p: *mut LdProMix, strip: i32, view: i32) {
    let Some(p) = p.as_mut() else { return };
    guard((), || {
        p.cue = usize::try_from(strip).ok().filter(|&s| s < CUE_STRIPS).map(|s| {
            let view = match view {
                1 => CueView::Cue,
                2 => CueView::Group,
                _ => CueView::Other,
            };
            (mix_strip(s), view)
        });
        if let Some((sel, view)) = p.cue {
            p.with(|c, _| c.apply_cue(sel, view));
        }
    });
}

/// BULK DUMP/REQUEST from the panel (p.85): `request` false a dump, true a
/// request, of data type `kind` (0 ALL, 1 SCENE, 2 EDIT BUFFER, 3 SETUP
/// MEMORY, 4 CONTROL, 5 PROGRAM), SCENE's memories `from` to `to` (1-50).
/// Queued to send (a scene's answer through `ld_promix_event`, as a received
/// request's); false, nothing sent, while BULK Tx is off.
///
/// # Safety
/// `p` is from `ld_promix_create` (or null).
#[no_mangle]
pub unsafe extern "C" fn ld_promix_bulk(p: *mut LdProMix, request: bool, kind: i32, from: i32, to: i32) -> bool {
    let Some(p) = p.as_mut() else { return false };
    let (Ok(kind), from, to) = (usize::try_from(kind), from.clamp(1, 50) as u8, to.clamp(1, 50) as u8) else { return false };
    guard(false, || p.with(|c, m| m.panel_bulk(c, request, kind, from, to)).unwrap_or(false))
}

/// RESET of PROGRAM CHANGE ASSIGN (`which` 0) or CONTROL CHANGE ASSIGN (1)
/// (pp.82, 84): the table as a new ProMix 01 has it.
///
/// # Safety
/// `p` is from `ld_promix_create` (or null).
#[no_mangle]
pub unsafe extern "C" fn ld_promix_reset_table(p: *mut LdProMix, which: i32) {
    if let (Some(p), Ok(which)) = (p.as_mut(), usize::try_from(which)) {
        p.midi.reset_table(which);
    }
}

/// Scene `scene` (0-50; 0 scene 00) was recalled: its program change goes out.
///
/// # Safety
/// `p` is from `ld_promix_create` (or null).
#[no_mangle]
pub unsafe extern "C" fn ld_promix_scene_recalled(p: *mut LdProMix, scene: i32) {
    if let (Some(p), Ok(scene)) = (p.as_mut(), u8::try_from(scene)) {
        p.midi.scene_recalled(scene);
    }
}

/// The next message to send into `out` (`max` bytes): its length, 0 for none,
/// or minus its length if `out` is too small (it stays queued).
///
/// # Safety
/// `p` is from `ld_promix_create` (or null); `out` holds `max` bytes.
#[no_mangle]
pub unsafe extern "C" fn ld_promix_midi_out(p: *mut LdProMix, out: *mut u8, max: usize) -> i32 {
    let Some(p) = p.as_mut() else { return 0 };
    let Some(msg) = p.midi.take_out() else { return 0 };
    if out.is_null() || msg.len() > max {
        let len = msg.len() as i32;
        // Put it back at the front: the caller asks again with room for it.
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

/// ABI 44: what the MIDI asks the app to do (`ld_promix_event`).
#[repr(C)]
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct LdProMixEvent {
    /// 0 recall scene `value` (0-50), 1 a request for scene `value`'s dump,
    /// 2 a dump of scene `value` (its bytes in the buffer, `size` of them),
    /// 3 Key Remote button `value` with data `data`, 4 a Memory Control Change
    /// Out request for scene `value` (answered with `ld_promix_cc_out`).
    pub kind: i32,
    pub value: i32,
    pub data: i32,
    pub size: i32,
}

/// The next event into `out`, a scene dump's bytes into `bytes` (up to
/// `max`); false for none.
///
/// # Safety
/// `p` is from `ld_promix_create` (or null); `out` is writable; `bytes` holds `max` bytes or is null.
#[no_mangle]
pub unsafe extern "C" fn ld_promix_event(p: *mut LdProMix, out: *mut LdProMixEvent, bytes: *mut u8, max: usize) -> bool {
    let (Some(p), Some(out)) = (p.as_mut(), out.as_mut()) else { return false };
    let Some(e) = p.midi.take_event() else { return false };
    *out = match e {
        Event::RecallScene(s) => LdProMixEvent { kind: 0, value: s as i32, ..Default::default() },
        Event::SceneDumpRequest(s) => LdProMixEvent { kind: 1, value: s as i32, ..Default::default() },
        Event::SceneDump(s, data) => {
            let n = data.len().min(max);
            if !bytes.is_null() {
                std::ptr::copy_nonoverlapping(data.as_ptr(), bytes, n);
            }
            LdProMixEvent { kind: 2, value: s as i32, data: 0, size: n as i32 }
        }
        Event::Key(k, d) => LdProMixEvent { kind: 3, value: k as i32, data: d as i32, size: 0 },
        Event::CcOutRequest(s) => LdProMixEvent { kind: 4, value: s as i32, ..Default::default() },
    };
    true
}

/// The Edit Buffer as scene bytes (408, `livedaw_promix::midi::scene_bytes`)
/// into `out`; how many were written (0 if the engine isn't a ProMix 01).
///
/// # Safety
/// `p` is from `ld_promix_create` (or null); `out` holds `max` bytes.
#[no_mangle]
pub unsafe extern "C" fn ld_promix_scene_bytes(p: *mut LdProMix, out: *mut u8, max: usize) -> i32 {
    let Some(p) = p.as_mut() else { return 0 };
    let bytes = guard(None, || p.with(|c, _| livedaw_promix::midi::scene_bytes(c))).unwrap_or_default();
    let n = bytes.len().min(max);
    if !out.is_null() {
        std::ptr::copy_nonoverlapping(bytes.as_ptr(), out, n);
    }
    n as i32
}

/// Sets the console from scene bytes.
///
/// # Safety
/// `p` is from `ld_promix_create` (or null); `data` holds `len` bytes.
#[no_mangle]
pub unsafe extern "C" fn ld_promix_load_scene_bytes(p: *mut LdProMix, data: *const u8, len: usize) {
    let Some(p) = p.as_mut() else { return };
    if data.is_null() {
        return;
    }
    let data = std::slice::from_raw_parts(data, len).to_vec();
    guard((), || {
        p.with_mut(|c, _| livedaw_promix::midi::load_scene_bytes(c, &data));
    });
}

/// Queues a bulk dump of scene `scene` (1-50) holding `data` (scene bytes):
/// the answer to an `ld_promix_event` request.
///
/// # Safety
/// `p` is from `ld_promix_create` (or null); `data` holds `len` bytes.
#[no_mangle]
pub unsafe extern "C" fn ld_promix_send_scene_dump(p: *mut LdProMix, scene: i32, data: *const u8, len: usize) {
    let Some(p) = p.as_mut() else { return };
    if data.is_null() || !(1..=50).contains(&scene) {
        return;
    }
    let data = std::slice::from_raw_parts(data, len);
    let msg = livedaw_promix::midi::dump(p.midi.setup.tx_channel, b'M', scene as u8, data);
    p.midi.push_out(msg);
}

/// A scratch ProMix 01 (no audio) holding the live console's mix, then the
/// show's scene `index` over it: a scene memory read or written without
/// recalling it. None if the scene holds no mix (an item, or none stored).
pub(crate) fn scene_engine(live: &Engine, show: &livedaw_session::Show, index: i32, config: &ConsoleConfig) -> Option<Engine> {
    let state = show.scene(index).filter(|s| s.item.is_none())?.state.as_ref()?;
    let e = Engine::new(0);
    e.configure(config);
    let live_state = session_console::capture(live, section::ALL, None, &mut NoPlugins);
    session_console::apply(&e, &live_state, section::ALL, None, false, None, &mut NoPlugins);
    session_console::apply(&e, state, section::ALL, None, false, None, &mut NoPlugins);
    Some(e)
}

/// Keeps `old`'s plugins in `new` (a capture without plugin hosting): each
/// EXT slot's description and state.
fn keep_plugins(new: &mut Element, old: &Element) {
    let (Some(old_fx), Some(Node::Element(new_fx))) =
        (old.child("Fx"), new.children.iter_mut().find(|n| matches!(n, Node::Element(e) if e.name == "Fx")))
    else {
        return;
    };
    for slot in new_fx.children.iter_mut() {
        let Node::Element(slot) = slot else { continue };
        let i = slot.str_or("i", "").to_string();
        if let Some(o) =
            old_fx.children_named("Slot").find(|o| o.str_or("i", "") == i && o.str_or("mdl", "") == slot.str_or("mdl", ""))
        {
            for c in o.elements() {
                slot.add(c.clone());
            }
        }
    }
}

const PROMIX_CONFIG: ConsoleConfig = ConsoleConfig { profile: Profile::ProMix01, counts: Counts::PROMIX01 };

/// ABI 50: scene memory `scene` (1-50, the show's scene `scene - 1`) as scene
/// bytes (408) into `out`, without recalling it; how many were written (0: no
/// such scene, or it holds no mix).
///
/// # Safety
/// `p` is from `ld_promix_create`, `s` a show (or null); `out` holds `max` bytes.
#[no_mangle]
pub unsafe extern "C" fn ld_promix_show_scene_bytes(
    p: *mut LdProMix,
    s: *mut LdShow,
    scene: i32,
    out: *mut u8,
    max: usize,
) -> i32 {
    let (Some(p), Some(s)) = (p.as_mut(), s.as_mut()) else { return 0 };
    let Some(live) = p.engine.as_ref().filter(|e| e.profile() == Profile::ProMix01) else { return 0 };
    if !(1..=50).contains(&scene) {
        return 0;
    }
    let bytes = guard(Vec::new(), || {
        let Some(e) = scene_engine(live, &s.show, scene - 1, &PROMIX_CONFIG) else { return Vec::new() };
        let mut state = State::from_text(&e.console_text().0);
        livedaw_promix::midi::scene_bytes(&Console::new(&e, &mut state, &p.library))
    });
    let n = bytes.len().min(max);
    if !out.is_null() {
        std::ptr::copy_nonoverlapping(bytes.as_ptr(), out, n);
    }
    n as i32
}

/// ABI 50: stores scene bytes into scene memory `scene` (1-50, the show's scene
/// `scene - 1`) without recalling it: the scene's mix with the bytes over it
/// (its plugins kept). Missing scenes up to it are added ("SCENE nn", the
/// ones before it empty). False if the scene is an item or not a ProMix's.
///
/// # Safety
/// `p` is from `ld_promix_create`, `s` a show (or null); `data` holds `len` bytes.
#[no_mangle]
pub unsafe extern "C" fn ld_promix_store_scene_bytes(
    p: *mut LdProMix,
    s: *mut LdShow,
    scene: i32,
    data: *const u8,
    len: usize,
) -> bool {
    let (Some(p), Some(s)) = (p.as_mut(), s.as_mut()) else { return false };
    let Some(live) = p.engine.as_ref().filter(|e| e.profile() == Profile::ProMix01) else { return false };
    if data.is_null() || !(1..=50).contains(&scene) {
        return false;
    }
    let data = std::slice::from_raw_parts(data, len).to_vec();
    let library = &p.library;
    guard(false, || {
        store_into_scene(live, &mut s.show, scene - 1, &PROMIX_CONFIG, |e| {
            let mut state = State::from_text(&e.console_text().0);
            livedaw_promix::midi::load_scene_bytes(&mut Console::new(e, &mut state, library), &data);
            e.set_console_text(&state.to_text());
        })
    })
}

/// Stores a scene's mix without recalling it: `load` changes an engine
/// holding the scene, and what it then holds becomes the scene (its plugins
/// kept). Missing scenes up to it are added ("SCENE nn", the ones before it
/// empty). False if the scene is an item. A ProMix 01's and a 01V's bulk dumps.
pub(crate) fn store_into_scene(
    live: &Engine,
    show: &mut livedaw_session::Show,
    index: i32,
    config: &ConsoleConfig,
    load: impl FnOnce(&Engine),
) -> bool {
    let name = |n: i32| format!("SCENE {n:02}");
    while show.scenes().len() as i32 <= index {
        let n = show.scenes().len() as i32 + 1;
        show.insert_scene(Scene { name: name(n), ..Scene::default() }, n - 1);
    }
    let target = show.scene_mut(index).expect("added above");
    if target.item.is_some() {
        return false;
    }
    // A scene without a mix starts from the live console's.
    let old = target.state.get_or_insert_with(|| session_console::capture(live, section::ALL, None, &mut NoPlugins)).clone();
    let Some(e) = scene_engine(live, show, index, config) else { return false };
    load(&e);
    let sections = old.int_or("sections", section::ALL as i32) as u32;
    let mut new = session_console::capture(&e, sections, None, &mut NoPlugins);
    keep_plugins(&mut new, &old);
    if let Some(t) = show.scene_mut(index) {
        t.state = Some(new);
    }
    true
}

/// ABI 44: MIDI SETUP (`livedaw_promix::midi::Setup`): channels 0-15; per
/// kind (program, control, bulk) TX, RX, OMNI, ECHO as 0 / 1.
#[repr(C)]
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct LdProMixSetup {
    pub tx_channel: i32,
    pub rx_channel: i32,
    pub switches: [[u8; 4]; 3],
    pub register_mode: u8,
    pub interval: u8,
}

impl From<&Setup> for LdProMixSetup {
    fn from(s: &Setup) -> Self {
        let sw = |x: Switches| [x.tx, x.rx, x.omni, x.echo].map(u8::from);
        LdProMixSetup {
            tx_channel: s.tx_channel as i32,
            rx_channel: s.rx_channel as i32,
            switches: [sw(s.program), sw(s.control), sw(s.bulk)],
            register_mode: s.register_mode as u8,
            interval: s.interval,
        }
    }
}

impl From<&LdProMixSetup> for Setup {
    fn from(s: &LdProMixSetup) -> Self {
        let sw = |x: [u8; 4]| Switches { tx: x[0] != 0, rx: x[1] != 0, omni: x[2] != 0, echo: x[3] != 0 };
        Setup {
            tx_channel: s.tx_channel.clamp(0, 15) as u8,
            rx_channel: s.rx_channel.clamp(0, 15) as u8,
            program: sw(s.switches[0]),
            control: sw(s.switches[1]),
            bulk: sw(s.switches[2]),
            register_mode: s.register_mode != 0,
            interval: s.interval.min(10),
        }
    }
}

/// # Safety
/// `p` is from `ld_promix_create` (or null); `out` is writable or null.
#[no_mangle]
pub unsafe extern "C" fn ld_promix_get_setup(p: *const LdProMix, out: *mut LdProMixSetup) {
    if let (Some(p), Some(out)) = (p.as_ref(), out.as_mut()) {
        *out = (&p.midi.setup).into();
    }
}

/// # Safety
/// `p` is from `ld_promix_create` (or null); `setup` is readable or null.
#[no_mangle]
pub unsafe extern "C" fn ld_promix_set_setup(p: *mut LdProMix, setup: *const LdProMixSetup) {
    if let (Some(p), Some(s)) = (p.as_mut(), setup.as_ref()) {
        p.midi.setup = s.into();
    }
}

/// Parameter `n`'s internal value (-1: none, or not a ProMix 01).
///
/// # Safety
/// `p` is from `ld_promix_create` (or null).
#[no_mangle]
pub unsafe extern "C" fn ld_promix_param(p: *mut LdProMix, n: i32) -> i32 {
    let (Some(p), Ok(n)) = (p.as_mut(), u16::try_from(n)) else { return -1 };
    guard(None, || p.with(|c, _| params::get(c, n))).flatten().map_or(-1, i32::from)
}

/// How many values parameter `n` has (0: none).
///
/// # Safety
/// `p` is from `ld_promix_create` (or null).
#[no_mangle]
pub unsafe extern "C" fn ld_promix_param_steps(p: *mut LdProMix, n: i32) -> i32 {
    let (Some(p), Ok(n)) = (p.as_mut(), u16::try_from(n)) else { return 0 };
    guard(None, || p.with(|c, _| params::steps(c, n))).map_or(0, i32::from)
}

/// Sets parameter `n` as the panel does (a group follows a fader).
///
/// # Safety
/// `p` is from `ld_promix_create` (or null).
#[no_mangle]
pub unsafe extern "C" fn ld_promix_set_param(p: *mut LdProMix, n: i32, value: i32) {
    let (Some(p), Ok(n), Ok(v)) = (p.as_mut(), u16::try_from(n), u16::try_from(value.max(0))) else { return };
    guard((), || {
        p.with_mut(|c, _| params::set(c, n, v, Origin::Panel));
    });
}

/// Parameter `n`'s value as the ProMix's LCD shows it (empty for none).
///
/// # Safety
/// `p` is from `ld_promix_create` (or null).
#[no_mangle]
pub unsafe extern "C" fn ld_promix_param_text(p: *mut LdProMix, n: i32) -> *mut LdString {
    let (Some(p), Ok(n)) = (p.as_mut(), u16::try_from(n)) else { return std::ptr::null_mut() };
    let text = guard(None, || p.with(|c, _| params::text(c, n))).unwrap_or_default();
    LdString::new(text)
}

/// Parameter `n`'s value `value` as the ProMix's LCD would show it (a choice
/// waiting for ENTER).
///
/// # Safety
/// `p` is from `ld_promix_create` (or null).
#[no_mangle]
pub unsafe extern "C" fn ld_promix_value_text(p: *mut LdProMix, n: i32, value: i32) -> *mut LdString {
    let (Some(p), Ok(n), Ok(v)) = (p.as_mut(), u16::try_from(n), u16::try_from(value.max(0))) else {
        return std::ptr::null_mut();
    };
    let text = guard(None, || p.with(|c, _| params::text_of(c, n, v))).unwrap_or_default();
    LdString::new(text)
}

/// Parameter `n`'s short label on the ProMix's LCD ("CH3", "LOW F", "THRESHOLD").
///
/// # Safety
/// `p` is from `ld_promix_create` (or null).
#[no_mangle]
pub unsafe extern "C" fn ld_promix_param_label(p: *mut LdProMix, n: i32) -> *mut LdString {
    let (Some(p), Ok(n)) = (p.as_mut(), u16::try_from(n)) else { return std::ptr::null_mut() };
    let text = guard(None, || p.with(|c, _| params::label(c, n))).unwrap_or_default();
    LdString::new(text)
}

/// The name of program `n` (0-based) of library `kind` (0 effects, 1-40; 1
/// dynamics, 1-20; 2 EQ, 1-50), null past its end.
///
/// # Safety
/// `p` is from `ld_promix_create` (or null).
#[no_mangle]
pub unsafe extern "C" fn ld_promix_program_name(p: *const LdProMix, kind: i32, n: i32) -> *mut LdString {
    let (Some(p), Ok(n)) = (p.as_ref(), usize::try_from(n)) else { return std::ptr::null_mut() };
    let name = match kind {
        0 => p.library.fx_program(n).map(|x| x.name),
        1 => p.library.program(n).map(|x| x.name),
        _ => p.library.eq_program(n).map(|x| x.name),
    };
    name.map_or(std::ptr::null_mut(), LdString::new)
}

/// Recalls EQ program `n` (0-49) onto EQ strip `strip` (0-15 CH1-16, 16 ST IN,
/// 17-18 RTN1-2, 19 ST OUT) and its pair partner.
///
/// # Safety
/// `p` is from `ld_promix_create` (or null).
#[no_mangle]
pub unsafe extern "C" fn ld_promix_recall_eq(p: *mut LdProMix, strip: i32, n: i32) {
    let (Some(p), Ok(strip), Ok(n)) = (p.as_mut(), usize::try_from(strip), usize::try_from(n)) else { return };
    guard((), || {
        p.with_mut(|c, _| {
            if let Some(s) = livedaw_promix::console::PmStrip::eq_strip(strip) {
                c.recall_eq_program(s, n);
            }
        });
    });
}

/// Stores what's on `target` as user program `n` (0-based) of library `kind`
/// (0 effects 31-40 from effect `target`; 1 dynamics 11-20 from processor
/// `target`; 2 EQ 31-50 from EQ strip `target`), named `name`. Whether it was
/// stored (a preset can't be overwritten).
///
/// # Safety
/// `p` is from `ld_promix_create` (or null); `name` holds `len` bytes of UTF-8.
#[no_mangle]
pub unsafe extern "C" fn ld_promix_store_program(
    p: *mut LdProMix,
    kind: i32,
    n: i32,
    target: i32,
    name: *const u8,
    len: usize,
) -> bool {
    let (Some(p), Ok(n), Ok(target)) = (p.as_mut(), usize::try_from(n), usize::try_from(target)) else { return false };
    let name = str_arg(name, len);
    guard(false, || {
        enum Prog {
            Fx(livedaw_promix::library::FxProgram),
            Dyn(livedaw_promix::library::DynProgram),
            Eq(livedaw_promix::library::EqProgram),
        }
        let prog = p
            .with(|c, _| match kind {
                0 => c.fx_program_of(target, &name).map(Prog::Fx),
                1 => c.dyn_program_of(target, &name).map(Prog::Dyn),
                _ => livedaw_promix::console::PmStrip::eq_strip(target).map(|s| Prog::Eq(c.eq_program_of(s, &name))),
            })
            .flatten();
        match prog {
            Some(Prog::Fx(x)) => p.library.store_fx(n, x),
            Some(Prog::Dyn(x)) => p.library.store_dyn(n, x),
            Some(Prog::Eq(x)) => p.library.store_eq(n, x),
            None => false,
        }
    })
}

/// The user programs as text (`Library::user_text`), for the host to keep.
///
/// # Safety
/// `p` is from `ld_promix_create` (or null).
#[no_mangle]
pub unsafe extern "C" fn ld_promix_library_text(p: *const LdProMix) -> *mut LdString {
    p.as_ref().map_or(std::ptr::null_mut(), |p| LdString::new(p.library.user_text()))
}

/// Sets the user programs from `ld_promix_library_text`'s text.
///
/// # Safety
/// `p` is from `ld_promix_create` (or null); `text` holds `len` bytes of UTF-8.
#[no_mangle]
pub unsafe extern "C" fn ld_promix_set_library_text(p: *mut LdProMix, text: *const u8, len: usize) {
    if let Some(p) = p.as_mut() {
        let text = str_arg(text, len);
        p.library.apply_text(&text);
    }
}

/// PROGRAM CHANGE ASSIGN (p.82): the scene program `pc` (0-127) recalls (-1 none).
///
/// # Safety
/// `p` is from `ld_promix_create` (or null).
#[no_mangle]
pub unsafe extern "C" fn ld_promix_pc_scene(p: *const LdProMix, pc: i32) -> i32 {
    let (Some(p), Ok(pc)) = (p.as_ref(), usize::try_from(pc)) else { return -1 };
    p.midi.pc_table.scenes.get(pc).copied().flatten().map_or(-1, i32::from)
}

/// Sets it (`scene` -1: none; else 0-50).
///
/// # Safety
/// `p` is from `ld_promix_create` (or null).
#[no_mangle]
pub unsafe extern "C" fn ld_promix_set_pc_scene(p: *mut LdProMix, pc: i32, scene: i32) {
    let (Some(p), Ok(pc)) = (p.as_mut(), usize::try_from(pc)) else { return };
    if let Some(s) = p.midi.pc_table.scenes.get_mut(pc) {
        *s = u8::try_from(scene).ok().filter(|&x| x <= 50);
    }
}

/// CONTROL CHANGE ASSIGN (p.83): parameter `n`'s controller as `bank << 8 | cc`
/// (-1 none).
///
/// # Safety
/// `p` is from `ld_promix_create` (or null).
#[no_mangle]
pub unsafe extern "C" fn ld_promix_cc_of(p: *const LdProMix, n: i32) -> i32 {
    let (Some(p), Ok(n)) = (p.as_ref(), u16::try_from(n)) else { return -1 };
    p.midi.cc_map.of(n).map_or(-1, |(bank, cc)| i32::from(bank) << 8 | i32::from(cc))
}

/// Sets it (`code` -1: none; bank 0-15, cc 0-95).
///
/// # Safety
/// `p` is from `ld_promix_create` (or null).
#[no_mangle]
pub unsafe extern "C" fn ld_promix_set_cc(p: *mut LdProMix, n: i32, code: i32) {
    let (Some(p), Ok(n)) = (p.as_mut(), usize::try_from(n)) else { return };
    if let Some(m) = p.midi.cc_map.map.get_mut(n) {
        let (bank, cc) = (code >> 8, code & 0xff);
        *m = (code >= 0 && bank < 16 && cc < 96).then_some((bank as u8, cc as u8));
    }
}

/// Parameter `n`'s name (the Control Change table's words).
#[no_mangle]
pub extern "C" fn ld_promix_param_name(n: i32) -> *mut LdString {
    u16::try_from(n).map_or(std::ptr::null_mut(), |n| LdString::new(params::name(n)))
}

/// The console's own state as text (`State::to_text`, for the show).
///
/// # Safety
/// `p` is from `ld_promix_create` (or null).
#[no_mangle]
pub unsafe extern "C" fn ld_promix_state_text(p: *mut LdProMix) -> *mut LdString {
    let Some(p) = p.as_mut() else { return std::ptr::null_mut() };
    p.with(|_, _| ());
    LdString::new(p.state.to_text())
}

/// Sets the console's own state from text (missing values: the defaults).
///
/// # Safety
/// `p` is from `ld_promix_create` (or null); `text` holds `len` bytes of UTF-8.
#[no_mangle]
pub unsafe extern "C" fn ld_promix_set_state_text(p: *mut LdProMix, text: *const u8, len: usize) {
    if let Some(p) = p.as_mut() {
        let state = State::from_text(&str_arg(text, len));
        p.with_mut(|c, _| *c.state = state);
    }
}

/// Recalls scene 00, the console's initial data (p.62): every mix setting as
/// a new ProMix 01 has it (its names and patches stay).
///
/// # Safety
/// `p` is from `ld_promix_create` (or null).
#[no_mangle]
pub unsafe extern "C" fn ld_promix_recall_initial(p: *mut LdProMix) {
    if let Some(p) = p.as_mut() {
        guard((), || {
            p.with_mut(|c, _| livedaw_promix::midi::load_scene_bytes(c, livedaw_promix::midi::initial_bytes()));
        });
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use livedaw_engine::{ConsoleConfig, Counts};

    #[test]
    fn the_handle_speaks_midi_for_a_promix01_only() {
        let e = Engine::new(0);
        let p = unsafe { ld_promix_create(&e) };
        unsafe {
            // A WING: nothing.
            ld_promix_midi_in(p, [0xb0, 3, 115].as_ptr(), 3);
            assert_eq!(ld_promix_param(p, 3), -1);
            e.configure(&ConsoleConfig { profile: Profile::ProMix01, counts: Counts::PROMIX01 });
            ld_promix_midi_poll(p);
            ld_promix_midi_in(p, [0xb0, 3, 115].as_ptr(), 3);
            assert_eq!(ld_promix_param(p, 3), 115);
            ld_promix_set_param(p, 22, 0);
            ld_promix_midi_poll(p);
            let mut buf = [0u8; 4];
            assert_eq!(ld_promix_midi_out(p, buf.as_mut_ptr(), 4), 3);
            assert_eq!(buf[..3], [0xb0, 22, 0]);
            assert_eq!(ld_promix_midi_out(p, buf.as_mut_ptr(), 4), 0);
            // A program change: an event.
            ld_promix_midi_in(p, [0xc0, 9].as_ptr(), 2);
            let mut ev = LdProMixEvent::default();
            assert!(ld_promix_event(p, &mut ev, std::ptr::null_mut(), 0));
            assert_eq!((ev.kind, ev.value), (0, 10));
            // A dump too big for the buffer stays queued.
            let req = livedaw_promix::midi::request(0, b'M', 127);
            ld_promix_midi_in(p, req.as_ptr(), req.len());
            assert_eq!(ld_promix_midi_out(p, buf.as_mut_ptr(), 4), -834);
            let mut big = vec![0u8; 834];
            assert_eq!(ld_promix_midi_out(p, big.as_mut_ptr(), big.len()), 834);
            let mut setup = LdProMixSetup::default();
            ld_promix_get_setup(p, &mut setup);
            assert_eq!((setup.tx_channel, setup.switches[1]), (0, [1, 1, 0, 0]));
            setup.register_mode = 1;
            ld_promix_set_setup(p, &setup);
            // Its own state lives in the engine's console text (shows and scenes keep it).
            ld_promix_set_param(p, 503, 3); // pair CH1/2
            assert!(e.console_text().0.contains("pairs=1 "));
            e.set_console_text("pairs=0 1 0 0 0 0 0 0\n");
            assert_eq!((ld_promix_param(p, 396), ld_promix_param(p, 397)), (0, 1), "a recalled scene's pairs");
            // Scene 00: the initial data.
            ld_promix_set_param(p, 3, 20);
            ld_promix_recall_initial(p);
            assert_eq!((ld_promix_param(p, 3), ld_promix_param(p, 397)), (0, 0));
            ld_promix_destroy(p);
        }
    }

    #[test]
    fn cue_follows_the_panel_once_it_drives_it() {
        use livedaw_engine::StripKind;
        let e = Engine::new(0);
        e.configure(&ConsoleConfig { profile: Profile::ProMix01, counts: Counts::PROMIX01 });
        let solo = |i: usize| e.strip_at(StripKind::Channel, i).unwrap().params.solo.load(std::sync::atomic::Ordering::Relaxed);
        let p = unsafe { ld_promix_create(&e) };
        unsafe {
            // No panel: the solos are the engine's (the Universal Mixer's keys).
            e.strip_at(StripKind::Channel, 7).unwrap().params.solo.store(true, std::sync::atomic::Ordering::Relaxed);
            ld_promix_set_param(p, 0, 90);
            assert!(solo(7));
            // LAST CUE: the selected channel.
            ld_promix_set_cue_view(p, 2, 0);
            assert!(solo(2) && !solo(7));
            // MIX in the CUE function: SEL's channels (CUE ON, 157-178).
            ld_promix_set_param(p, 483, 0);
            ld_promix_set_param(p, 157 + 5, 1);
            ld_promix_set_cue_view(p, 2, 1);
            assert!(solo(5) && !solo(2));
            // A scene brings another CUE mode: applied when it is read.
            let text = e.console_text().0.replace("cue_mode=0", "cue_mode=1");
            e.set_console_text(&text);
            assert_eq!(ld_promix_param(p, 483), 1);
            assert!(solo(2) && !solo(5));
            // The panel gone: left as they are.
            ld_promix_set_cue_view(p, -1, 0);
            ld_promix_set_param(p, 483, 3);
            assert!(solo(2));
            // The panel's bulk dump; RESET of a table.
            assert!(ld_promix_bulk(p, false, 2, 1, 1));
            let mut big = vec![0u8; 1024];
            assert!(ld_promix_midi_out(p, big.as_mut_ptr(), big.len()) > 800, "the Edit Buffer");
            ld_promix_set_pc_scene(p, 0, 9);
            ld_promix_reset_table(p, 0);
            assert_eq!(ld_promix_pc_scene(p, 0), 1);
            ld_promix_destroy(p);
        }
    }

    #[test]
    fn memory_cc_out_names_local_and_initialization() {
        let e = Engine::new(0);
        e.configure(&ConsoleConfig { profile: Profile::ProMix01, counts: Counts::PROMIX01 });
        let p = unsafe { ld_promix_create(&e) };
        let mut buf = vec![0u8; 1024];
        let drain = |p: *mut LdProMix, buf: &mut Vec<u8>| {
            let mut out = Vec::new();
            unsafe {
                loop {
                    let n = ld_promix_midi_out(p, buf.as_mut_ptr(), buf.len());
                    if n <= 0 {
                        break;
                    }
                    out.push(buf[..n as usize].to_vec());
                }
            }
            out
        };
        unsafe {
            ld_promix_midi_poll(p);
            // A scene's bytes (CH1 at 90) out as control changes, the Edit Buffer (CH1 at 20) as it is.
            ld_promix_set_param(p, 0, 90);
            let mut scene = vec![0u8; 408];
            ld_promix_scene_bytes(p, scene.as_mut_ptr(), 408);
            ld_promix_set_param(p, 0, 20);
            ld_promix_midi_poll(p);
            drain(p, &mut buf);
            assert_eq!(ld_promix_cc_out(p, scene.as_ptr(), scene.len(), 1 << 1), 0);
            let sent = drain(p, &mut buf);
            assert!(sent.contains(&vec![0xb0, 0, 90]), "{sent:?}");
            assert_eq!(ld_promix_param(p, 0), 20, "not recalled");
            assert_eq!(ld_promix_cc_out(p, std::ptr::null(), 0, 1 << 1), 0);
            assert!(drain(p, &mut buf).contains(&vec![0xb0, 0, 20]), "the Edit Buffer's");
            assert_eq!(ld_promix_cc_out(p, scene.as_ptr(), 10, 1), 3, "too few bytes");
            ld_promix_set_cc(p, 0, -1);
            assert_eq!(ld_promix_cc_out(p, std::ptr::null(), 0, 1 << 1), 2, "Parameter not assigned.");
            assert!(drain(p, &mut buf).is_empty());
            // A request for scene 5's: an event for the app.
            let req = livedaw_promix::midi::request(0, b'Y', 5);
            ld_promix_midi_in(p, req.as_ptr(), req.len());
            let mut ev = LdProMixEvent::default();
            assert!(ld_promix_event(p, &mut ev, std::ptr::null_mut(), 0));
            assert_eq!((ev.kind, ev.value), (4, 5));
            // The type on a NAME page.
            let name = |s: *mut LdString| {
                let text = (*s).0.clone();
                crate::session::ld_string_free(s);
                text
            };
            assert_eq!(name(ld_promix_program_type(p, 0, 0)), "REVERB HALL 1");
            assert_eq!(name(ld_promix_program_type(p, 1, 2)), "TOTAL COMP");
            assert!(ld_promix_program_type(p, 2, 0).is_null());
            // LOCAL and MEMORY CONTROL CHANGE OUT's settings.
            assert!(!ld_promix_local_off(p));
            ld_promix_set_local_off(p, true);
            ld_promix_set_local_level(p, 3, 200);
            assert_eq!(ld_promix_local_level(p, 3), 127);
            ld_promix_set_cc_out_settings(p, 9, 0x1ff);
            assert_eq!(ld_promix_cc_out_settings(p), 9 << 8 | 0xff);
            // A user program's dump received: into the library, the host told to keep it.
            let version = ld_promix_memory_version(p);
            let prog =
                livedaw_promix::library::FxProgram { name: "FROM AFAR".into(), ..Library::default().fx_program(5).unwrap() };
            let d = livedaw_promix::midi::dump(0, b'E', 4, &livedaw_promix::midi::fx_program_bytes(&prog));
            ld_promix_midi_in(p, d.as_ptr(), d.len());
            assert_eq!(name(ld_promix_program_name(p, 0, 34)), "FROM AFAR");
            assert!(ld_promix_memory_version(p) > version);
            // Initialization: the user programs, the tables, the Edit Buffer.
            let n = b"MINE";
            assert!(ld_promix_store_program(p, 2, 30, 0, n.as_ptr(), n.len()));
            let before = ld_promix_memory_version(p);
            ld_promix_initialize(p);
            assert_eq!(name(ld_promix_program_name(p, 2, 30)), "USER LIBRARY 1");
            assert_eq!((ld_promix_cc_of(p, 0), ld_promix_param(p, 0)), (0, 0));
            assert!(!ld_promix_local_off(p) && ld_promix_memory_version(p) > before);
            assert_eq!(ld_promix_cc_out_settings(p), 9 << 8 | 0xff, "the setup memory stays");
            ld_promix_destroy(p);
        }
    }

    #[test]
    fn the_oscillator_follows_the_console_state() {
        use livedaw_engine::StripKind;
        let e = Engine::new(0);
        e.set_console_hook(Some(crate::console_hook));
        e.configure(&ConsoleConfig { profile: Profile::ProMix01, counts: Counts::PROMIX01 });
        let osc = &e.oscillator;
        unsafe {
            let p = ld_promix_create(&e);
            ld_promix_set_param(p, 478, 100); // level: 0 dB on step 100
            ld_promix_set_param(p, 479, 3); // PINK
            ld_promix_set_param(p, 480, 1); // SEND3
            ld_promix_set_param(p, 482, 1); // ST OUT
            assert!(!osc.on.load(std::sync::atomic::Ordering::Relaxed), "not on yet");
            ld_promix_set_param(p, 477, 1);
            assert!(osc.on.load(std::sync::atomic::Ordering::Relaxed));
            assert!(osc.level_db.load().abs() < 0.5, "{}", osc.level_db.load());
            assert_eq!(osc.mode.load(std::sync::atomic::Ordering::Relaxed), livedaw_dsp::generator::generator_mode::PINK);
            assert_eq!(osc.assigned(StripKind::Bus, 2), [1.0, 1.0]);
            assert_eq!(osc.assigned(StripKind::Bus, 3), [0.0, 0.0]);
            assert_eq!(osc.assigned(StripKind::Main, 0), [1.0, 1.0]);
            // SEND3-4 stereo: SEND3 is its bus's left side.
            let t = b"send34_stereo=1\nosc=1 100 1 1 0 0\n";
            ld_promix_set_state_text(p, t.as_ptr(), t.len());
            let text = e.console_text().0;
            let st = State::from_text(&text);
            assert!(st.send34_stereo, "{text}");
            assert_eq!(osc.assigned(StripKind::Bus, 2), [1.0, 0.0], "SEND3: the left side");
            assert_eq!(osc.mode.load(std::sync::atomic::Ordering::Relaxed), livedaw_dsp::generator::generator_mode::SINE);
            // A scene or show setting the text sets it too; a reset clears it.
            e.reset();
            assert!(!osc.on.load(std::sync::atomic::Ordering::Relaxed));
            assert_eq!(osc.assigned(StripKind::Main, 0), [0.0, 0.0]);
            ld_promix_destroy(p);
        }
    }

    #[test]
    fn scene_memories_are_read_and_written_without_a_recall() {
        use crate::session::{ld_show_add_scene, ld_show_create, ld_show_destroy, ld_show_recall_scene};
        let e = Engine::new(0);
        e.configure(&ConsoleConfig { profile: Profile::ProMix01, counts: Counts::PROMIX01 });
        unsafe {
            let p = ld_promix_create(&e);
            let s = ld_show_create(std::ptr::null());
            // Scene 1: CH4 at 90, CH1/2 paired.
            ld_promix_set_param(p, 3, 90);
            ld_promix_set_param(p, 503, 3);
            assert_eq!(ld_show_add_scene(s, &e, b"A".as_ptr(), 1, -1), 0);
            let mut stored = vec![0u8; 408];
            assert_eq!(ld_promix_scene_bytes(p, stored.as_mut_ptr(), 408), 408);
            // The console moves on; scene 1 reads as it was stored.
            ld_promix_set_param(p, 3, 20);
            ld_promix_set_param(p, 503, 0);
            let mut read = vec![0u8; 408];
            assert_eq!(ld_promix_show_scene_bytes(p, s, 1, read.as_mut_ptr(), 408), 408);
            assert_eq!(read, stored);
            assert_eq!((ld_promix_param(p, 3), ld_promix_param(p, 396)), (20, 0), "not recalled");
            // No scene 3 yet: nothing to read.
            assert_eq!(ld_promix_show_scene_bytes(p, s, 3, read.as_mut_ptr(), 408), 0);
            // A dump into scene 3 adds scenes 2 and 3 and stores it there.
            assert!(ld_promix_store_scene_bytes(p, s, 3, stored.as_ptr(), stored.len()));
            let sh = &(*s).show;
            assert_eq!(sh.scenes().len(), 3);
            assert_eq!((sh.scenes()[1].name.as_str(), sh.scenes()[2].name.as_str()), ("SCENE 02", "SCENE 03"));
            assert!(sh.scenes()[1].state.is_none());
            assert_eq!(ld_promix_param(p, 3), 20, "not recalled");
            assert_eq!(ld_promix_show_scene_bytes(p, s, 3, read.as_mut_ptr(), 408), 408);
            assert_eq!(read, stored);
            // Recalling it brings the dumped mix back.
            ld_show_recall_scene(s, &e, 0, 2, std::ptr::null_mut());
            assert_eq!((ld_promix_param(p, 3), ld_promix_param(p, 396)), (90, 1));
            // A dump into an existing scene changes only that scene.
            ld_promix_set_param(p, 3, 50);
            let mut other = vec![0u8; 408];
            ld_promix_scene_bytes(p, other.as_mut_ptr(), 408);
            assert!(ld_promix_store_scene_bytes(p, s, 1, other.as_ptr(), other.len()));
            ld_promix_show_scene_bytes(p, s, 1, read.as_mut_ptr(), 408);
            assert_eq!(read, other);
            ld_promix_show_scene_bytes(p, s, 3, read.as_mut_ptr(), 408);
            assert_eq!(read, stored);
            ld_show_destroy(s);
            ld_promix_destroy(p);
        }
    }
}
