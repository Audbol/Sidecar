//! The 01V for the host (`livedaw-01v`): its MIDI protocol over the engine.
//! The app's `Yamaha01V` holds one for its MixerEngine; `Y01VMidi` drives its
//! MIDI, the 01V surface its MIDI pages.
//!
//! An `LdY01V` borrows the engine it was made with: the host destroys it before
//! the engine. Every call does nothing (or answers none) while the engine
//! isn't a 01V.

use super::guard;
use super::promix::{scene_engine, store_into_scene};
use super::session::{str_arg, LdShow, LdString};
use livedaw_01v::copy::{self, Category};
use livedaw_01v::library::{self, Kind, Program};
use livedaw_01v::midi::{Arrangement, CcMap, CcTarget, Event, Midi, PcTable};
use livedaw_01v::params;
use livedaw_01v::remote;
use livedaw_engine::{ConsoleConfig, Counts, Engine, Profile};

const CONFIG: ConsoleConfig = ConsoleConfig { profile: Profile::Yamaha01V, counts: Counts::Y01V };

pub struct LdY01V {
    engine: *const Engine,
    midi: Midi,
}

impl LdY01V {
    /// The console (None if the engine isn't a 01V) and the MIDI state.
    fn with<R>(&mut self, f: impl FnOnce(&Engine, &mut Midi) -> R) -> Option<R> {
        // SAFETY: the host keeps the engine alive while `self` is.
        let engine = unsafe { self.engine.as_ref()? };
        (engine.profile() == Profile::Yamaha01V).then(|| f(engine, &mut self.midi))
    }
}

/// A 01V over engine `e` (null if `e` is).
///
/// # Safety
/// `e` is an engine that outlives the result, or null.
#[no_mangle]
pub unsafe extern "C" fn ld_y01v_create(e: *const Engine) -> *mut LdY01V {
    if e.is_null() {
        return std::ptr::null_mut();
    }
    guard(std::ptr::null_mut(), || Box::into_raw(Box::new(LdY01V { engine: e, midi: Midi::default() })))
}

/// # Safety
/// `p` is from `ld_y01v_create` (or null), not used after.
#[no_mangle]
pub unsafe extern "C" fn ld_y01v_destroy(p: *mut LdY01V) {
    if !p.is_null() {
        drop(Box::from_raw(p));
    }
}

/// Handles one received MIDI message (`len` bytes: a channel message, or a
/// whole SysEx from F0 to F7).
///
/// # Safety
/// `p` is from `ld_y01v_create` (or null); `bytes` holds `len` bytes.
#[no_mangle]
pub unsafe extern "C" fn ld_y01v_midi_in(p: *mut LdY01V, bytes: *const u8, len: usize) {
    let Some(p) = p.as_mut() else { return };
    if bytes.is_null() || len == 0 {
        return;
    }
    let msg = std::slice::from_raw_parts(bytes, len).to_vec();
    guard((), || {
        p.with(|e, m| m.receive(e, &msg));
    });
}

/// Queues the console's changes since the last call.
///
/// # Safety
/// `p` is from `ld_y01v_create` (or null).
#[no_mangle]
pub unsafe extern "C" fn ld_y01v_midi_poll(p: *mut LdY01V) {
    if let Some(p) = p.as_mut() {
        guard((), || {
            p.with(|e, m| m.poll(e));
        });
    }
}

/// A recall the MIDI asked for is done: its values aren't sent back.
///
/// # Safety
/// `p` is from `ld_y01v_create` (or null).
#[no_mangle]
pub unsafe extern "C" fn ld_y01v_take_values(p: *mut LdY01V) {
    if let Some(p) = p.as_mut() {
        guard((), || {
            p.with(|e, m| m.remember(e));
        });
    }
}

/// Scene `scene` (0-99) was recalled: its program change goes out.
///
/// # Safety
/// `p` is from `ld_y01v_create` (or null).
#[no_mangle]
pub unsafe extern "C" fn ld_y01v_scene_recalled(p: *mut LdY01V, scene: i32) {
    if let (Some(p), Ok(scene)) = (p.as_mut(), u8::try_from(scene)) {
        guard((), || {
            p.with(|e, m| m.scene_recalled(e, scene));
        });
    }
}

/// The next message to send into `out` (`max` bytes): its length, 0 for none,
/// or minus its length if `out` is too small (it stays queued, at the front).
///
/// # Safety
/// `p` is from `ld_y01v_create` (or null); `out` holds `max` bytes.
#[no_mangle]
pub unsafe extern "C" fn ld_y01v_midi_out(p: *mut LdY01V, out: *mut u8, max: usize) -> i32 {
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

/// One message that arrived on the link port (MIDI page 1's LINK PORT): a linked
/// 01V's (type 0x04).
///
/// # Safety
/// `p` is from `ld_y01v_create` (or null); `bytes` holds `len` bytes.
#[no_mangle]
pub unsafe extern "C" fn ld_y01v_link_in(p: *mut LdY01V, bytes: *const u8, len: usize) {
    let Some(p) = p.as_mut() else { return };
    if bytes.is_null() || len == 0 {
        return;
    }
    let msg = std::slice::from_raw_parts(bytes, len).to_vec();
    guard((), || p.midi.link_receive(&msg));
}

/// The next message for the link port: its length, 0 for none, minus its length if
/// `max` is too small (it stays first).
///
/// # Safety
/// `p` is from `ld_y01v_create` (or null); `out` holds `max` bytes.
#[no_mangle]
pub unsafe extern "C" fn ld_y01v_link_out(p: *mut LdY01V, out: *mut u8, max: usize) -> i32 {
    let Some(p) = p.as_mut() else { return 0 };
    let Some(msg) = p.midi.take_link_out() else { return 0 };
    if out.is_null() || msg.len() > max {
        let len = msg.len() as i32;
        p.midi.unpop_link_out(msg);
        return -len;
    }
    std::ptr::copy_nonoverlapping(msg.as_ptr(), out, msg.len());
    msg.len() as i32
}

/// A linking message (type 0x04) out of the link port: `status` and `len` bytes of data.
/// A scene's store or title edit: `ld_y01v_link_scene`.
///
/// # Safety
/// `p` is from `ld_y01v_create` (or null); `data` holds `len` bytes.
#[no_mangle]
pub unsafe extern "C" fn ld_y01v_link_send(p: *mut LdY01V, status: i32, data: *const u8, len: usize) {
    let Some(p) = p.as_mut() else { return };
    let data = if data.is_null() { &[][..] } else { std::slice::from_raw_parts(data, len) };
    p.midi.link_send(status as u8, data);
}

/// Scene `scene` (1-99) stored (`status` 1) or retitled (2) on the surface, titled `title`:
/// the linked 01V does the same.
///
/// # Safety
/// `p` is from `ld_y01v_create` (or null); `title` holds `len` bytes.
#[no_mangle]
pub unsafe extern "C" fn ld_y01v_link_scene(p: *mut LdY01V, status: i32, scene: i32, title: *const u8, len: usize) {
    let (Some(p), Ok(scene)) = (p.as_mut(), u8::try_from(scene)) else { return };
    let title = str_arg(title, len);
    p.midi.link_scene(status as u8, scene, &title);
}

/// What the MIDI asks the app to do (`ld_y01v_event`).
#[repr(C)]
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct LdY01VEvent {
    /// 0 recall scene `value` (1-99); 1 store into scene `value`; 2 a bulk
    /// request of scene `value`; 3 a dump of scene `value` (`size` bytes in the
    /// buffer, the title in `title`); 4 set scene `value`'s title; 5 scene
    /// `value`'s title requested (127 the edit buffer's); 6 scene 00 is about to
    /// load (take the undo first; `ld_y01v_recall_initial` loads it); 7 effects
    /// program `value` into EFFECT `data` (0-1); 8 key remote: key `value`, bit `data`;
    /// 9 a screen called (type 0x03): channel `value` (0-30), `data` the LCD screen
    /// (0-17) times 8 plus its page (0-4); 10 a linked 01V's screen: fader mode `value`
    /// (0-8), `data` its screen * 8 + page; 11 a linked 01V's solo mode, bits `value`.
    pub kind: i32,
    pub value: i32,
    pub data: i32,
    pub size: i32,
    pub title: [u8; 17],
}

/// The next event into `out`, a scene dump's bytes into `bytes` (up to `max`);
/// false for none.
///
/// # Safety
/// `p` is from `ld_y01v_create` (or null); `out` is writable; `bytes` holds `max` bytes or is null.
#[no_mangle]
pub unsafe extern "C" fn ld_y01v_event(p: *mut LdY01V, out: *mut LdY01VEvent, bytes: *mut u8, max: usize) -> bool {
    let (Some(p), Some(out)) = (p.as_mut(), out.as_mut()) else { return false };
    let Some(e) = p.midi.take_event() else { return false };
    let ev = |kind: i32, value: i32, data: i32| LdY01VEvent { kind, value, data, ..Default::default() };
    let title_of = |title: &str, e: &mut LdY01VEvent| {
        for (d, b) in e.title.iter_mut().zip(title.bytes().take(16)) {
            *d = b;
        }
    };
    *out = match e {
        Event::RecallScene(s) => ev(0, s as i32, 0),
        Event::StoreScene(s) => ev(1, s as i32, 0),
        Event::SceneRequest(s) => ev(2, s as i32, 0),
        Event::SceneDump(s, title, data) => {
            let n = data.len().min(max);
            if !bytes.is_null() {
                std::ptr::copy_nonoverlapping(data.as_ptr(), bytes, n);
            }
            let mut e = LdY01VEvent { kind: 3, value: s as i32, size: n as i32, ..Default::default() };
            title_of(&title, &mut e);
            e
        }
        Event::SetTitle(s, title) => {
            let mut e = ev(4, s as i32, 0);
            title_of(&title, &mut e);
            e
        }
        Event::TitleRequest(s) => ev(5, s as i32, 0),
        Event::RecallInitial => ev(6, 0, 0),
        Event::RecallEffect(n, slot) => ev(7, n as i32, slot as i32),
        Event::Key(k, b) => ev(8, k as i32, b as i32),
        Event::Screen(channel, lcd, page) => ev(9, channel as i32, lcd as i32 * 8 + page as i32),
        Event::LinkScreen(mode, lcd, page) => ev(10, mode as i32, lcd as i32 * 8 + page as i32),
        Event::LinkSolo(bits) => ev(11, bits as i32, 0),
    };
    true
}

/// Loads scene 00, the initial data (recalled on the app's behalf).
///
/// # Safety
/// `p` is from `ld_y01v_create` (or null).
#[no_mangle]
pub unsafe extern "C" fn ld_y01v_recall_initial(p: *mut LdY01V) {
    if let Some(p) = p.as_mut() {
        guard((), || {
            p.with(|e, m| m.recall_initial(e));
        });
    }
}

/// Scene memory `scene` (1-99, the show's scene `scene - 1`) as scene bytes
/// (1014) into `out`, without recalling it; how many were written (0: no such
/// scene, or it holds no mix).
///
/// # Safety
/// `p` is from `ld_y01v_create`, `s` a show (or null); `out` holds `max` bytes.
#[no_mangle]
pub unsafe extern "C" fn ld_y01v_show_scene_bytes(p: *mut LdY01V, s: *mut LdShow, scene: i32, out: *mut u8, max: usize) -> i32 {
    let (Some(p), Some(s)) = (p.as_mut(), s.as_mut()) else { return 0 };
    let Some(live) = p.engine.as_ref().filter(|e| e.profile() == Profile::Yamaha01V) else { return 0 };
    if !(1..=99).contains(&scene) {
        return 0;
    }
    let bytes =
        guard(Vec::new(), || scene_engine(live, &s.show, scene - 1, &CONFIG).map_or_else(Vec::new, |e| params::bytes(&e)));
    let n = bytes.len().min(max);
    if !out.is_null() {
        std::ptr::copy_nonoverlapping(bytes.as_ptr(), out, n);
    }
    n as i32
}

/// Stores scene bytes into scene memory `scene` (1-99) without recalling it
/// (`store_into_scene`: its plugins kept, missing scenes up to it added).
///
/// # Safety
/// `p` is from `ld_y01v_create`, `s` a show (or null); `data` holds `len` bytes.
#[no_mangle]
pub unsafe extern "C" fn ld_y01v_store_scene_bytes(
    p: *mut LdY01V,
    s: *mut LdShow,
    scene: i32,
    data: *const u8,
    len: usize,
) -> bool {
    let (Some(p), Some(s)) = (p.as_mut(), s.as_mut()) else { return false };
    let Some(live) = p.engine.as_ref().filter(|e| e.profile() == Profile::Yamaha01V) else { return false };
    if data.is_null() || !(1..=99).contains(&scene) {
        return false;
    }
    let data = std::slice::from_raw_parts(data, len).to_vec();
    guard(false, || store_into_scene(live, &mut s.show, scene - 1, &CONFIG, |e| params::load(e, &data)))
}

/// Queues a bulk dump of scene `scene` (1-99) titled `title`, holding `data`:
/// the answer to an `ld_y01v_event` request.
///
/// # Safety
/// `p` is from `ld_y01v_create` (or null); `title` holds `title_len` bytes; `data` holds `len` bytes.
#[no_mangle]
pub unsafe extern "C" fn ld_y01v_send_scene_dump(
    p: *mut LdY01V,
    scene: i32,
    title: *const u8,
    title_len: usize,
    data: *const u8,
    len: usize,
) {
    let Some(p) = p.as_mut() else { return };
    if data.is_null() || !(1..=99).contains(&scene) {
        return;
    }
    let title = str_arg(title, title_len);
    p.midi.scene_dump(scene as u8, &title, std::slice::from_raw_parts(data, len));
}

/// Queues scene `number`'s title (the answer to a title request).
///
/// # Safety
/// `p` is from `ld_y01v_create` (or null); `title` holds `len` bytes.
#[no_mangle]
pub unsafe extern "C" fn ld_y01v_send_title(p: *mut LdY01V, number: i32, title: *const u8, len: usize) {
    let (Some(p), Ok(number)) = (p.as_mut(), u8::try_from(number)) else { return };
    let title = str_arg(title, len);
    p.midi.title(number, &title);
}

/// MIDI SETUP's value `i` (`Setup::values`: Tx CH, Rx CH 0-15; program change
/// Tx, Rx, OMNI, ECHO; control change Tx, Rx, OMNI, ECHO; parameter change Tx,
/// Rx, ECHO; BULK; the interval in tens of ms); -1 for none.
///
/// # Safety
/// `p` is from `ld_y01v_create` (or null).
#[no_mangle]
pub unsafe extern "C" fn ld_y01v_setup_value(p: *const LdY01V, i: i32) -> i32 {
    let (Some(p), Ok(i)) = (p.as_ref(), usize::try_from(i)) else { return -1 };
    p.midi.setup.values().get(i).map_or(-1, |&v| v as i32)
}

/// # Safety
/// `p` is from `ld_y01v_create` (or null).
#[no_mangle]
pub unsafe extern "C" fn ld_y01v_set_setup_value(p: *mut LdY01V, i: i32, value: i32) {
    let (Some(p), Ok(i)) = (p.as_mut(), usize::try_from(i)) else { return };
    p.midi.setup.set_value(i, value.clamp(0, 127) as u8);
}

/// PROGRAM CHANGE (MIDI page 2): the scene program `pc` (0-127) recalls (-1 none).
///
/// # Safety
/// `p` is from `ld_y01v_create` (or null).
#[no_mangle]
pub unsafe extern "C" fn ld_y01v_pc_scene(p: *const LdY01V, pc: i32) -> i32 {
    let (Some(p), Ok(pc)) = (p.as_ref(), usize::try_from(pc)) else { return -1 };
    p.midi.pc_table.scenes.get(pc).copied().flatten().map_or(-1, i32::from)
}

/// Sets it (`scene` -1: none; else 0-99).
///
/// # Safety
/// `p` is from `ld_y01v_create` (or null).
#[no_mangle]
pub unsafe extern "C" fn ld_y01v_set_pc_scene(p: *mut LdY01V, pc: i32, scene: i32) {
    let (Some(p), Ok(pc)) = (p.as_mut(), usize::try_from(pc)) else { return };
    if let Some(s) = p.midi.pc_table.scenes.get_mut(pc) {
        *s = u8::try_from(scene).ok().filter(|&x| x <= 99);
    }
}

/// CONTROL CHANGE (MIDI page 3): controller `cc`'s target as `CcTarget::to_bytes`
/// (`b0 | b1 << 8 | b2 << 16`; 0 NO ASSIGN).
///
/// # Safety
/// `p` is from `ld_y01v_create` (or null).
#[no_mangle]
pub unsafe extern "C" fn ld_y01v_cc_target(p: *const LdY01V, cc: i32) -> i32 {
    let (Some(p), Ok(cc)) = (p.as_ref(), usize::try_from(cc)) else { return 0 };
    let b = CcTarget::to_bytes(p.midi.cc_map.map.get(cc).copied().flatten());
    i32::from(b[0]) | i32::from(b[1]) << 8 | i32::from(b[2]) << 16
}

/// Sets it (0: NO ASSIGN).
///
/// # Safety
/// `p` is from `ld_y01v_create` (or null).
#[no_mangle]
pub unsafe extern "C" fn ld_y01v_set_cc_target(p: *mut LdY01V, cc: i32, code: i32) {
    let (Some(p), Ok(cc)) = (p.as_mut(), usize::try_from(cc)) else { return };
    if let Some(m) = p.midi.cc_map.map.get_mut(cc) {
        *m = CcTarget::of_bytes([(code & 0x7f) as u8, ((code >> 8) & 0x7f) as u8, ((code >> 16) & 0x7f) as u8]);
    }
}

/// Column `column` (0-2) of controller `code`'s target, as MIDI page 3 prints it.
///
/// # Safety
/// The result is freed with `ld_string_free`.
#[no_mangle]
pub unsafe extern "C" fn ld_y01v_cc_label(code: i32, column: i32) -> *mut LdString {
    let t = CcTarget::of_bytes([(code & 0x7f) as u8, ((code >> 8) & 0x7f) as u8, ((code >> 16) & 0x7f) as u8]);
    LdString::new(CcTarget::describe(t).into_iter().nth(column.clamp(0, 2) as usize).unwrap_or_default())
}

/// INITIALIZE: the program change table (`table` 0), or the control change
/// table in an arrangement (1 DEFAULT, 2 P.MIX 01, 3 03D).
///
/// # Safety
/// `p` is from `ld_y01v_create` (or null).
#[no_mangle]
pub unsafe extern "C" fn ld_y01v_init_table(p: *mut LdY01V, table: i32) {
    let Some(p) = p.as_mut() else { return };
    match table {
        0 => p.midi.pc_table = PcTable::default(),
        1 => p.midi.cc_map = CcMap::of(Arrangement::Default),
        2 => p.midi.cc_map = CcMap::of(Arrangement::ProMix),
        3 => p.midi.cc_map = CcMap::of(Arrangement::O3d),
        _ => {}
    }
}

/// MIDI page 4: TRANSMIT queues a dump (a scene's through `ld_y01v_event`,
/// the kind a bulk letter: 'M', 'S', 'P', 'C').
///
/// # Safety
/// `p` is from `ld_y01v_create` (or null).
#[no_mangle]
pub unsafe extern "C" fn ld_y01v_transmit(p: *mut LdY01V, kind: i32, number: i32) {
    let (Some(p), Ok(kind), Ok(number)) = (p.as_mut(), u8::try_from(kind), u8::try_from(number)) else { return };
    guard((), || {
        p.with(|e, m| m.transmit(e, kind, number));
    });
}

/// MIDI page 4's REQUEST.
///
/// # Safety
/// `p` is from `ld_y01v_create` (or null).
#[no_mangle]
pub unsafe extern "C" fn ld_y01v_request(p: *mut LdY01V, kind: i32, number: i32) {
    if let (Some(p), Ok(kind), Ok(number)) = (p.as_mut(), u8::try_from(kind), u8::try_from(number)) {
        p.midi.send_request(kind, number);
    }
}

// ---- the libraries (EQ and dynamics presets and user programs, the effects' user programs) ----

fn kind_and_number(kind: i32, number: i32) -> Option<(Kind, u8)> {
    Some((Kind::of(kind)?, u8::try_from(number).ok()?))
}

/// Library `kind`'s (0 EQ, 1 dynamics, 2 effects) program `number` (1-based):
/// its title (empty: nothing there; an effect preset is the surface's, not here).
///
/// # Safety
/// `p` is from `ld_y01v_create` (or null). The result is freed with `ld_string_free`.
#[no_mangle]
pub unsafe extern "C" fn ld_y01v_library_title(p: *const LdY01V, kind: i32, number: i32) -> *mut LdString {
    let program = p.as_ref().zip(kind_and_number(kind, number)).and_then(|(p, (k, n))| p.midi.library.program(k, n));
    LdString::new(program.map(|p| p.title).unwrap_or_default())
}

/// Its model's token (empty: nothing there).
///
/// # Safety
/// As `ld_y01v_library_title`.
#[no_mangle]
pub unsafe extern "C" fn ld_y01v_library_token(p: *const LdY01V, kind: i32, number: i32) -> *mut LdString {
    let program = p.as_ref().zip(kind_and_number(kind, number)).and_then(|(p, (k, n))| p.midi.library.program(k, n));
    LdString::new(program.map(|p| p.token).unwrap_or_default())
}

/// Its values into `out` (up to `max`): how many it has, -1 for nothing there.
///
/// # Safety
/// `p` is from `ld_y01v_create` (or null); `out` holds `max` floats or is null.
#[no_mangle]
pub unsafe extern "C" fn ld_y01v_library_values(p: *const LdY01V, kind: i32, number: i32, out: *mut f32, max: usize) -> i32 {
    let program = p.as_ref().zip(kind_and_number(kind, number)).and_then(|(p, (k, n))| p.midi.library.program(k, n));
    let Some(program) = program else { return -1 };
    if !out.is_null() {
        let n = program.values.len().min(max);
        std::ptr::copy_nonoverlapping(program.values.as_ptr(), out, n);
    }
    program.values.len() as i32
}

/// Whether strip `strip` (`livedaw_01v::params`' numbering: 0-21 the channels, 22-23 the
/// returns, 24-27 BUS 1-4, 28-31 AUX 1-4, 32-33 EFFECT 1-2, 34 STEREO) takes library `kind`.
///
/// # Safety
/// `p` is from `ld_y01v_create` (or null).
#[no_mangle]
pub unsafe extern "C" fn ld_y01v_library_fits(p: *mut LdY01V, kind: i32, strip: i32) -> bool {
    let (Some(p), Some(kind), Ok(s)) = (p.as_mut(), Kind::of(kind), usize::try_from(strip)) else { return false };
    guard(false, || p.with(|e, _| library::fits(e, kind, s)).unwrap_or(false))
}

/// Recalls EQ or dynamics program `number` (1-80) onto strip `strip`; its function call
/// goes out over MIDI (with parameter change Tx). False if it doesn't fit or is empty.
///
/// # Safety
/// `p` is from `ld_y01v_create` (or null).
#[no_mangle]
pub unsafe extern "C" fn ld_y01v_library_recall(p: *mut LdY01V, kind: i32, number: i32, strip: i32) -> bool {
    let (Some(p), Some((kind, n)), Ok(s)) = (p.as_mut(), kind_and_number(kind, number), usize::try_from(strip)) else {
        return false;
    };
    guard(false, || {
        p.with(|e, m| {
            let Some(program) = m.library.program(kind, n) else { return false };
            let done = library::recall(e, kind, s, &program);
            if done {
                m.library_recalled(e, kind, n, s);
            }
            done
        })
        .unwrap_or(false)
    })
}

/// The surface recalled effects program `number` (1-99: 1-42 the presets, the 01V's types)
/// into EFFECT `slot` (0-1): its function call goes out over MIDI (with parameter change
/// Tx, p.283).
///
/// # Safety
/// `p` is from `ld_y01v_create` (or null).
#[no_mangle]
pub unsafe extern "C" fn ld_y01v_effect_recalled(p: *mut LdY01V, number: i32, slot: i32) {
    let (Some(p), Ok(n), Ok(s)) = (p.as_mut(), u8::try_from(number), usize::try_from(slot)) else { return };
    guard((), || {
        p.with(|e, m| m.effect_recalled(e, n, s));
    })
}

/// Stores strip `strip`'s EQ or dynamics into user program `number` (41-80), titled
/// `title` (empty: a default title). False on a preset, or a block it doesn't fit.
///
/// # Safety
/// `p` is from `ld_y01v_create` (or null); `title` holds `len` bytes.
#[no_mangle]
pub unsafe extern "C" fn ld_y01v_library_store(
    p: *mut LdY01V,
    kind: i32,
    number: i32,
    strip: i32,
    title: *const u8,
    len: usize,
) -> bool {
    let (Some(p), Some((kind, n)), Ok(s)) = (p.as_mut(), kind_and_number(kind, number), usize::try_from(strip)) else {
        return false;
    };
    let title = str_arg(title, len).into_owned();
    guard(false, || {
        p.with(|e, m| {
            let stored = library::capture(e, kind, s, &title).is_some_and(|program| m.library.store(kind, n, program));
            if stored {
                m.memory_version += 1;
            }
            stored
        })
        .unwrap_or(false)
    })
}

/// Stores a program as it is (an effect's, which the surface captures): its model's
/// token and `count` values.
///
/// # Safety
/// `p` is from `ld_y01v_create` (or null); `token` holds `token_len` bytes, `values`
/// `count` floats, `title` `title_len` bytes.
#[no_mangle]
#[allow(clippy::too_many_arguments)]
pub unsafe extern "C" fn ld_y01v_library_store_program(
    p: *mut LdY01V,
    kind: i32,
    number: i32,
    token: *const u8,
    token_len: usize,
    values: *const f32,
    count: usize,
    title: *const u8,
    title_len: usize,
) -> bool {
    let (Some(p), Some((kind, n))) = (p.as_mut(), kind_and_number(kind, number)) else { return false };
    let values = if values.is_null() { Vec::new() } else { std::slice::from_raw_parts(values, count).to_vec() };
    let program =
        Program { title: str_arg(title, title_len).into_owned(), token: str_arg(token, token_len).into_owned(), values };
    let stored = p.midi.library.store(kind, n, program);
    if stored {
        p.midi.memory_version += 1;
    }
    stored
}

/// Retitles user program `number`.
///
/// # Safety
/// `p` is from `ld_y01v_create` (or null); `title` holds `len` bytes.
#[no_mangle]
pub unsafe extern "C" fn ld_y01v_library_set_title(p: *mut LdY01V, kind: i32, number: i32, title: *const u8, len: usize) -> bool {
    let (Some(p), Some((kind, n))) = (p.as_mut(), kind_and_number(kind, number)) else { return false };
    let done = p.midi.library.set_title(kind, n, &str_arg(title, len));
    if done {
        p.midi.memory_version += 1;
    }
    done
}

/// The console's memory as the app's settings keep it: `which` 0 the libraries' user
/// programs (lines `kind|number|token|values|title`), 1 REMOTE's banks and locate points.
///
/// # Safety
/// `p` is from `ld_y01v_create` (or null). The result is freed with `ld_string_free`.
#[no_mangle]
pub unsafe extern "C" fn ld_y01v_memory_text(p: *const LdY01V, which: i32) -> *mut LdString {
    let text = p.as_ref().map_or_else(String::new, |p| if which == 0 { p.midi.library.text() } else { p.midi.remote.text() });
    LdString::new(text)
}

/// Takes it back (a missing part: the initial memory).
///
/// # Safety
/// `p` is from `ld_y01v_create` (or null); `text` holds `len` bytes.
#[no_mangle]
pub unsafe extern "C" fn ld_y01v_set_memory_text(p: *mut LdY01V, which: i32, text: *const u8, len: usize) {
    let Some(p) = p.as_mut() else { return };
    let text = str_arg(text, len);
    guard((), || {
        if which == 0 {
            p.midi.library.set_text(&text);
        } else {
            p.midi.remote.set_text(&text);
        }
    });
    p.midi.memory_version += 1;
}

/// Counts changes to the memory (MIDI's or the calls'): the app saves it when it moves.
///
/// # Safety
/// `p` is from `ld_y01v_create` (or null).
#[no_mangle]
pub unsafe extern "C" fn ld_y01v_memory_version(p: *const LdY01V) -> u64 {
    p.as_ref().map_or(0, |p| p.midi.memory_version)
}

// ---- CH COPY ----------------------------------------------------------------------------------

/// VIEW page 3: copies channel `from`'s settings onto `to` (or swaps them), CH 1-12,
/// 13/14, 15/16 as 0-13, `category` 0 ALL, 1 EQ, 2 DELAY, 3 DYNAMICS, 4 FADER.
///
/// # Safety
/// `p` is from `ld_y01v_create` (or null).
#[no_mangle]
pub unsafe extern "C" fn ld_y01v_copy_channel(p: *mut LdY01V, from: i32, to: i32, category: i32, swap: bool) -> bool {
    let (Some(p), Some(what), Ok(a), Ok(b)) = (p.as_mut(), Category::of(category), usize::try_from(from), usize::try_from(to))
    else {
        return false;
    };
    guard(false, || p.with(|e, _| if swap { copy::swap(e, a, b, what) } else { copy::copy(e, a, b, what) }).unwrap_or(false))
}

// ---- REMOTE ------------------------------------------------------------------------------------

/// MMC CONTROL: [ON] key `key` (0-5) sends its transport command.
///
/// # Safety
/// `p` is from `ld_y01v_create` (or null).
#[no_mangle]
pub unsafe extern "C" fn ld_y01v_mmc_transport(p: *mut LdY01V, key: i32) {
    if let (Some(p), Ok(key)) = (p.as_mut(), usize::try_from(key)) {
        p.midi.mmc_transport(key);
    }
}

/// MMC CONTROL: [SEL] key `point` (0-5) sends LOCATE to its point.
///
/// # Safety
/// `p` is from `ld_y01v_create` (or null).
#[no_mangle]
pub unsafe extern "C" fn ld_y01v_mmc_locate(p: *mut LdY01V, point: i32) {
    if let (Some(p), Ok(point)) = (p.as_mut(), usize::try_from(point)) {
        p.midi.mmc_locate(point);
    }
}

/// REMOTE's settings: `which` 0 MMC's DEVICE No. (1-127, 127 ALL), 1 USER DEFINE's
/// bank (0-3), 2 its SOLO/ON MODE (1 LATCH); 3 + point * 4 + field a locate point's
/// hours, minutes, seconds or frames. -1 for none.
///
/// # Safety
/// `p` is from `ld_y01v_create` (or null).
#[no_mangle]
pub unsafe extern "C" fn ld_y01v_remote_setting(p: *const LdY01V, which: i32) -> i32 {
    let Some(p) = p.as_ref() else { return -1 };
    let r = &p.midi.remote;
    match which {
        0 => r.device as i32,
        1 => r.user_bank as i32,
        2 => r.latch as i32,
        k @ 3..=26 => {
            let k = (k - 3) as usize;
            r.locate[k / 4][k % 4] as i32
        }
        _ => -1,
    }
}

/// Sets one (clamped to its range).
///
/// # Safety
/// `p` is from `ld_y01v_create` (or null).
#[no_mangle]
pub unsafe extern "C" fn ld_y01v_set_remote_setting(p: *mut LdY01V, which: i32, value: i32) {
    let Some(p) = p.as_mut() else { return };
    let r = &mut p.midi.remote;
    match which {
        0 => r.device = value.clamp(1, remote::ALL_DEVICES as i32) as u8,
        1 => r.user_bank = value.clamp(0, 3) as u8,
        2 => r.latch = value != 0,
        k @ 3..=26 => {
            let k = (k - 3) as usize;
            let limit = [23, 59, 59, 29][k % 4];
            r.locate[k / 4][k % 4] = value.clamp(0, limit) as u8;
        }
        _ => return,
    }
    p.midi.memory_version += 1;
}

/// USER DEFINE: word `word` (0-15) of control `control`'s (0-14: 1-12, 13/14, 15/16, the
/// master) string `part` (0 [SOLO], 1 [ON], 2 the fader) in bank `bank`: 0-255 a byte,
/// 256 SW, 257 FAD, 258 END; -1 for none.
///
/// # Safety
/// `p` is from `ld_y01v_create` (or null).
#[no_mangle]
pub unsafe extern "C" fn ld_y01v_user_word(p: *const LdY01V, bank: i32, control: i32, part: i32, word: i32) -> i32 {
    let Some(p) = p.as_ref() else { return -1 };
    let at = |i: i32| usize::try_from(i).ok();
    (|| Some(*p.midi.remote.user.get(at(bank)?)?.get(at(control)?)?.get(at(part)?)?.get(at(word)?)? as i32))().unwrap_or(-1)
}

/// Sets one.
///
/// # Safety
/// `p` is from `ld_y01v_create` (or null).
#[no_mangle]
pub unsafe extern "C" fn ld_y01v_set_user_word(p: *mut LdY01V, bank: i32, control: i32, part: i32, word: i32, value: i32) {
    let Some(p) = p.as_mut() else { return };
    fn slot(r: &mut remote::Remote, at: [i32; 4]) -> Option<&mut u16> {
        let [b, c, k, w] = at.map(|i| usize::try_from(i).unwrap_or(usize::MAX));
        r.user.get_mut(b)?.get_mut(c)?.get_mut(k)?.get_mut(w)
    }
    if let Some(w) = slot(&mut p.midi.remote, [bank, control, part, word]) {
        *w = value.clamp(0, remote::word::END as i32) as u16;
        p.midi.memory_version += 1;
    }
}

/// USER DEFINE's INITIALIZE: bank `bank` as it starts.
///
/// # Safety
/// `p` is from `ld_y01v_create` (or null).
#[no_mangle]
pub unsafe extern "C" fn ld_y01v_user_initialize(p: *mut LdY01V, bank: i32) {
    let Some(p) = p.as_mut() else { return };
    if let Some(b) = usize::try_from(bank).ok().and_then(|b| p.midi.remote.user.get_mut(b)) {
        *b = remote::initial_bank();
        p.midi.memory_version += 1;
    }
}

/// USER DEFINE: control `control`'s string `part` goes out (the selected bank's), with
/// its key's state (0 / 1) or its fader's value (0-127).
///
/// # Safety
/// `p` is from `ld_y01v_create` (or null).
#[no_mangle]
pub unsafe extern "C" fn ld_y01v_user_send(p: *mut LdY01V, control: i32, part: i32, value: i32) {
    if let (Some(p), Ok(c), Ok(part)) = (p.as_mut(), usize::try_from(control), usize::try_from(part)) {
        p.midi.user_define(c, part, value.clamp(0, 127) as u8);
    }
}

/// USER DEFINE learns into control `control`'s string `part` (-1: it doesn't).
///
/// # Safety
/// `p` is from `ld_y01v_create` (or null).
#[no_mangle]
pub unsafe extern "C" fn ld_y01v_set_learn(p: *mut LdY01V, control: i32, part: i32) {
    if let Some(p) = p.as_mut() {
        p.midi.learn =
            usize::try_from(control).ok().zip(usize::try_from(part).ok()).filter(|&(c, k)| c < remote::CONTROLS && k < 3);
    }
}

/// INTERNAL PARAMETER bank `bank`'s 90 bytes, as the surface writes them, into `out`.
///
/// # Safety
/// `p` is from `ld_y01v_create` (or null); `out` holds `max` bytes or is null.
#[no_mangle]
pub unsafe extern "C" fn ld_y01v_internal_bytes(p: *const LdY01V, bank: i32, out: *mut u8, max: usize) -> i32 {
    let Some(b) = p.as_ref().and_then(|p| usize::try_from(bank).ok().and_then(|b| p.midi.remote.internal.get(b))) else {
        return 0;
    };
    let n = b.len().min(max);
    if !out.is_null() {
        std::ptr::copy_nonoverlapping(b.as_ptr(), out, n);
    }
    n as i32
}

/// Sets them (the surface's banks changed).
///
/// # Safety
/// `p` is from `ld_y01v_create` (or null); `data` holds `len` bytes.
#[no_mangle]
pub unsafe extern "C" fn ld_y01v_set_internal_bytes(p: *mut LdY01V, bank: i32, data: *const u8, len: usize) {
    let Some(p) = p.as_mut() else { return };
    if data.is_null() {
        return;
    }
    let Some(b) = usize::try_from(bank).ok().and_then(|b| p.midi.remote.internal.get_mut(b)) else { return };
    let data = std::slice::from_raw_parts(data, len);
    let mut next = [0u8; remote::INTERNAL_BYTES];
    for (o, &d) in next.iter_mut().zip(data) {
        *o = d & 0x7f;
    }
    if *b != next {
        *b = next;
        p.midi.memory_version += 1;
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::session::{ld_show_add_scene, ld_show_create, ld_show_destroy};

    #[test]
    fn the_handle_speaks_midi_for_a_01v_only() {
        let e = Engine::new(0);
        let p = unsafe { ld_y01v_create(&e) };
        unsafe {
            let msg = livedaw_01v::midi::param_change(0, params::common(2, 0), 100);
            // A WING: nothing happens, and no scene bytes.
            ld_y01v_midi_in(p, msg.as_ptr(), msg.len());
            e.configure(&CONFIG);
            ld_y01v_midi_poll(p);
            ld_y01v_midi_in(p, msg.as_ptr(), msg.len());
            assert_eq!(params::get(&e, params::common(2, 0)), 100);

            // The setup and the tables.
            assert_eq!(ld_y01v_setup_value(p, 2), 1, "program change Tx on as p.224 shows it");
            ld_y01v_set_setup_value(p, 1, 6);
            assert_eq!(ld_y01v_setup_value(p, 1), 6);
            assert_eq!(ld_y01v_pc_scene(p, 99), 0, "#100 scene 00");
            ld_y01v_set_pc_scene(p, 0, 42);
            assert_eq!(ld_y01v_pc_scene(p, 0), 42);
            ld_y01v_init_table(p, 0);
            assert_eq!(ld_y01v_pc_scene(p, 0), 1);
            let code = ld_y01v_cc_target(p, 3);
            assert_eq!(code, 1 | 2 << 8, "fader CH3");
            let label = ld_y01v_cc_label(code, 2);
            assert_eq!(label.as_ref().unwrap().0.as_str(), "CH3");
            ld_y01v_set_cc_target(p, 3, 0);
            assert_eq!(ld_y01v_cc_target(p, 3), 0);
            ld_y01v_init_table(p, 2);
            assert_eq!(ld_y01v_cc_target(p, 3), 1 | 3 << 8, "P.MIX 01's: fader CH4");

            // Program change, the app's event.
            ld_y01v_set_setup_value(p, 1, 0);
            ld_y01v_midi_in(p, [0xc0, 9].as_ptr(), 2);
            let mut ev = LdY01VEvent::default();
            assert!(ld_y01v_event(p, &mut ev, std::ptr::null_mut(), 0));
            assert_eq!((ev.kind, ev.value), (0, 10));

            // A scene's bytes without recalling it; storing a dump into another.
            let s = ld_show_create(std::ptr::null());
            params::set(&e, params::common(0, 0), 77);
            assert_eq!(ld_show_add_scene(s, &e, b"A".as_ptr(), 1, -1), 0);
            params::set(&e, params::common(0, 0), 11);
            let mut read = vec![0u8; params::SIZE];
            assert_eq!(ld_y01v_show_scene_bytes(p, s, 1, read.as_mut_ptr(), read.len()), params::SIZE as i32);
            assert_eq!(read[params::common(0, 0)], 77);
            assert_eq!(params::get(&e, params::common(0, 0)), 11, "not recalled");
            assert_eq!(ld_y01v_show_scene_bytes(p, s, 2, read.as_mut_ptr(), read.len()), 0, "no such scene");
            read[params::common(1, 0)] = 66;
            assert!(ld_y01v_store_scene_bytes(p, s, 3, read.as_ptr(), read.len()));
            let mut back = vec![0u8; params::SIZE];
            assert_eq!(ld_y01v_show_scene_bytes(p, s, 3, back.as_mut_ptr(), back.len()), params::SIZE as i32);
            assert_eq!((back[params::common(0, 0)], back[params::common(1, 0)]), (77, 66));
            assert_eq!(
                params::get(&e, params::common(1, 0)),
                params::initial_bytes()[params::common(1, 0)],
                "the console is left alone"
            );

            // Scene 00.
            params::set(&e, params::common(0, 1), 0);
            ld_y01v_midi_in(p, [0xc0, 99].as_ptr(), 2);
            assert!(ld_y01v_event(p, &mut ev, std::ptr::null_mut(), 0));
            assert_eq!(ev.kind, 6);
            ld_y01v_recall_initial(p);
            assert_eq!(params::get(&e, params::common(0, 1)), 1);

            // A dump request of the edit buffer: too big for a small buffer, stays.
            let mut buf = [0u8; 16];
            let req = livedaw_01v::midi::request(0, b'M', 127);
            ld_y01v_midi_in(p, req.as_ptr(), req.len());
            assert_eq!(ld_y01v_midi_out(p, buf.as_mut_ptr(), 16), -2056);
            let mut big = vec![0u8; 2056];
            assert_eq!(ld_y01v_midi_out(p, big.as_mut_ptr(), big.len()), 2056);
            assert_eq!(ld_y01v_midi_out(p, buf.as_mut_ptr(), 16), 0);
            ld_y01v_transmit(p, b'S' as i32, 0);
            assert!(ld_y01v_midi_out(p, big.as_mut_ptr(), big.len()) > 0);

            ld_show_destroy(s);
            ld_y01v_destroy(p);
        }
    }

    fn take(s: *mut LdString) -> String {
        let out = unsafe { s.as_ref() }.map(|s| s.0.clone()).unwrap_or_default();
        unsafe { crate::session::ld_string_free(s) };
        out
    }

    #[test]
    fn the_libraries_copy_and_remote_through_the_handle() {
        let e = Engine::new(0);
        e.configure(&CONFIG);
        let p = unsafe { ld_y01v_create(&e) };
        unsafe {
            // EQ preset 2 and its values; nothing at 41 yet.
            assert_eq!(take(ld_y01v_library_title(p, 0, 2)), "Bass Drum 2");
            assert_eq!(take(ld_y01v_library_token(p, 1, 2)), "Y2GAT");
            assert_eq!(ld_y01v_library_values(p, 0, 41, std::ptr::null_mut(), 0), -1);
            let mut v = [0.0f32; 32];
            let n = ld_y01v_library_values(p, 0, 2, v.as_mut_ptr(), v.len());
            assert_eq!(n, 14);
            // Recalled onto CH1, stored into 41 under a title, retitled; the memory moves.
            let before = ld_y01v_memory_version(p);
            assert!(ld_y01v_library_recall(p, 0, 2, 0));
            assert!(!ld_y01v_library_recall(p, 0, 2, params::OPTION_CH as i32), "CH 17-24: two bands");
            assert!(ld_y01v_library_fits(p, 1, params::STEREO as i32));
            assert!(ld_y01v_library_store(p, 0, 41, 0, b"KICK".as_ptr(), 4));
            assert!(!ld_y01v_library_store(p, 0, 3, 0, b"X".as_ptr(), 1), "a preset");
            assert_eq!(take(ld_y01v_library_title(p, 0, 41)), "KICK");
            let mut w = [0.0f32; 32];
            assert_eq!(ld_y01v_library_values(p, 0, 41, w.as_mut_ptr(), w.len()), 14);
            assert_eq!(&w[..14], &v[..14], "the preset's values, from CH1");
            assert!(ld_y01v_library_set_title(p, 0, 41, b"BD".as_ptr(), 2));
            let fx = [1.5f32, 2.5];
            assert!(ld_y01v_library_store_program(p, 2, 60, b"O1HALL".as_ptr(), 6, fx.as_ptr(), 2, b"MY HALL".as_ptr(), 7));
            assert!(ld_y01v_memory_version(p) > before);
            // The memory as text, and back into another handle.
            let lib = take(ld_y01v_memory_text(p, 0));
            assert!(lib.contains("0|41|Y2EQ|") && lib.contains("|BD") && lib.contains("2|60|O1HALL|1.5;2.5|MY HALL"));
            let q = ld_y01v_create(&e);
            ld_y01v_set_memory_text(q, 0, lib.as_ptr(), lib.len());
            assert_eq!(take(ld_y01v_library_title(q, 2, 60)), "MY HALL");

            // CH COPY: CH1's EQ onto CH2.
            assert!(ld_y01v_copy_channel(p, 0, 1, 1, false));
            let a = params::eq_address(1).unwrap();
            assert_eq!(params::get(&e, a + 1), params::get(&e, params::eq_address(0).unwrap() + 1));
            assert!(!ld_y01v_copy_channel(p, 0, 14, 1, false), "CH 1-16 only");

            // REMOTE: MMC's device and a locate point; a USER DEFINE word; the banks of page 1.
            ld_y01v_set_remote_setting(p, 0, 5);
            ld_y01v_set_remote_setting(p, 3 + 4 * 5 + 2, 75);
            assert_eq!((ld_y01v_remote_setting(p, 0), ld_y01v_remote_setting(p, 3 + 4 * 5 + 2)), (5, 59));
            ld_y01v_mmc_locate(p, 5);
            let mut out = [0u8; 64];
            let n = ld_y01v_midi_out(p, out.as_mut_ptr(), out.len());
            assert_eq!(&out[..n as usize], &livedaw_01v::remote::mmc_locate(5, [0, 0, 59, 0])[..]);
            ld_y01v_set_user_word(p, 1, 3, 2, 0, 0xb5);
            assert_eq!(ld_y01v_user_word(p, 1, 3, 2, 0), 0xb5);
            assert_eq!(ld_y01v_user_word(p, 1, 15, 2, 0), -1);
            ld_y01v_user_initialize(p, 1);
            assert_eq!(ld_y01v_user_word(p, 1, 3, 2, 0), 0xb0);
            let bank = [7u8; 90];
            ld_y01v_set_internal_bytes(p, 2, bank.as_ptr(), bank.len());
            let mut back = [0u8; 90];
            assert_eq!(ld_y01v_internal_bytes(p, 2, back.as_mut_ptr(), back.len()), 90);
            assert_eq!(back, bank);
            let remote = take(ld_y01v_memory_text(p, 1));
            ld_y01v_set_memory_text(q, 1, remote.as_ptr(), remote.len());
            assert_eq!(ld_y01v_remote_setting(q, 0), 5);

            ld_y01v_destroy(q);
            ld_y01v_destroy(p);
        }
    }

    #[test]
    fn the_console_text_sets_the_01vs_own_io() {
        let e = Engine::new(0);
        e.set_console_hook(Some(crate::console_hook));
        e.configure(&CONFIG);
        e.set_console_text("y01vgroups1 omni=1,0,0,0 omnims=20,0,0,0 cascade=1 flip=0 monitor=5");
        assert_eq!(e.console_io.output_delay(2), 20.0);
        assert!(e.console_io.cascade_on.load(std::sync::atomic::Ordering::Relaxed));
        assert!(e.console_io.monitor_sources[0].load(std::sync::atomic::Ordering::Relaxed) >= 0, "AUX 1 besides STEREO OUT");
        e.reset();
        assert_eq!(e.console_io.output_delay(2), 0.0, "a reset clears it");
    }
}
