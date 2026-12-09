//! The DM2000 for the host (`livedaw-dm2000`): its MIDI protocol over the
//! engine. The app's `Dm2000Midi` holds one. An `LdDm2000` borrows the engine
//! it was made with: the host destroys it before the engine. Every call does
//! nothing (or answers none) while the engine isn't a DM2000. Its Automix is an
//! `LdDm2000Automix` of its own.

use super::guard;
use crate::session::LdString;
use livedaw_dm2000::automix::edit::{Column, Filter, Item, Job, JobKind};
use livedaw_dm2000::automix::{Automix, Key, CHANNELS, MEMORIES};
use livedaw_dm2000::{Event, Midi, Setup, SETUP_BYTES};
use livedaw_engine::{Engine, Profile};

pub struct LdDm2000 {
    engine: *const Engine,
    midi: Midi,
}

/// # Safety
/// `e` is a live engine that outlives the handle (or null: returns null).
#[no_mangle]
pub unsafe extern "C" fn ld_dm2000_create(e: *const Engine) -> *mut LdDm2000 {
    if e.is_null() {
        return std::ptr::null_mut();
    }
    guard(std::ptr::null_mut(), || Box::into_raw(Box::new(LdDm2000 { engine: e, midi: Midi::default() })))
}

/// # Safety
/// `p` is from `ld_dm2000_create` (or null), and isn't used after.
#[no_mangle]
pub unsafe extern "C" fn ld_dm2000_destroy(p: *mut LdDm2000) {
    if !p.is_null() {
        drop(Box::from_raw(p));
    }
}

/// Handles one received MIDI message of `len` bytes.
///
/// # Safety
/// `p` is from `ld_dm2000_create` (or null); `bytes` holds `len` bytes.
#[no_mangle]
pub unsafe extern "C" fn ld_dm2000_midi_in(p: *mut LdDm2000, bytes: *const u8, len: usize) {
    let Some(p) = p.as_mut() else { return };
    let Some(engine) = p.engine.as_ref() else { return };
    if bytes.is_null() || len == 0 {
        return;
    }
    let msg = std::slice::from_raw_parts(bytes, len);
    guard((), || p.midi.receive(engine, msg));
}

/// Queues the console's changes since the last call and the running meter data
/// (the first call sends nothing). The app calls it every 50 ms.
///
/// # Safety
/// `p` is from `ld_dm2000_create` (or null).
#[no_mangle]
pub unsafe extern "C" fn ld_dm2000_midi_poll(p: *mut LdDm2000) {
    let Some(p) = p.as_mut() else { return };
    let Some(engine) = p.engine.as_ref() else { return };
    guard((), || p.midi.poll(engine));
}

/// Sends every value again at the next poll.
///
/// # Safety
/// `p` is from `ld_dm2000_create` (or null).
#[no_mangle]
pub unsafe extern "C" fn ld_dm2000_midi_resend(p: *mut LdDm2000) {
    if let Some(p) = p.as_mut() {
        p.midi.resend_all();
    }
}

/// Scene `scene` (0-99) was recalled on the console: its program change goes out.
///
/// # Safety
/// `p` is from `ld_dm2000_create` (or null).
#[no_mangle]
pub unsafe extern "C" fn ld_dm2000_scene_recalled(p: *mut LdDm2000, scene: i32) {
    if let (Some(p), Ok(scene)) = (p.as_mut(), u16::try_from(scene)) {
        p.midi.scene_recalled(scene);
    }
}

/// An MMC command goes out (`F0 7F id 06 command F7`).
///
/// # Safety
/// `p` is from `ld_dm2000_create` (or null).
#[no_mangle]
pub unsafe extern "C" fn ld_dm2000_mmc(p: *mut LdDm2000, command: u8) {
    if let Some(p) = p.as_mut() {
        p.midi.mmc(command);
    }
}

/// The next outgoing message into `out`: its length, 0 for none, or minus the
/// size it needs if `max` is too small (a meter message can be a kilobyte).
///
/// # Safety
/// `p` is from `ld_dm2000_create` (or null); `out` holds `max` bytes.
#[no_mangle]
pub unsafe extern "C" fn ld_dm2000_midi_out(p: *mut LdDm2000, out: *mut u8, max: usize) -> i32 {
    let Some(p) = p.as_mut() else { return 0 };
    if out.is_null() {
        return 0;
    }
    let Some(msg) = p.midi.take_out() else { return 0 };
    if msg.len() > max {
        let n = msg.len() as i32;
        p.midi.put_back(msg);
        return -n;
    }
    std::ptr::copy_nonoverlapping(msg.as_ptr(), out, msg.len());
    msg.len() as i32
}

/// The next thing the MIDI asks of the app: `*kind` 0 recall scene `*value`
/// (0-99), 1 store scene `*value` (1-99), 2 a Key Remote key (`*value`: its
/// address H, M and L as bytes 2, 1 and 0, bit 24 pressed), 3 a bulk request
/// for the app's data and 4 a bulk dump of it in whole (`*value`: the dump
/// type's letter * 65536 + its number: `m` a scene 1-99, 256 the edit buffer;
/// answer 3 with `ld_dm2000_send_dump`, take 4's data with `ld_dm2000_take_dump`).
/// False for none.
///
/// # Safety
/// `p` is from `ld_dm2000_create` (or null); `kind` and `value` are valid.
#[no_mangle]
pub unsafe extern "C" fn ld_dm2000_event(p: *mut LdDm2000, kind: *mut i32, value: *mut i32) -> bool {
    let (Some(p), Some(kind), Some(value)) = (p.as_mut(), kind.as_mut(), value.as_mut()) else { return false };
    match p.midi.take_event() {
        Some(Event::RecallScene(n)) => {
            *kind = 0;
            *value = n as i32;
            true
        }
        Some(Event::StoreScene(n)) => {
            *kind = 1;
            *value = n as i32;
            true
        }
        Some(Event::Key { h, m, l, press }) => {
            *kind = 2;
            *value = (h as i32) << 16 | (m as i32) << 8 | l as i32 | (press as i32) << 24;
            true
        }
        Some(Event::DumpRequest { kind: k, number }) => {
            *kind = 3;
            *value = (k as i32) << 16 | number as i32;
            true
        }
        Some(Event::Dump { kind: k, number }) => {
            *kind = 4;
            *value = (k as i32) << 16 | number as i32;
            true
        }
        None => false,
    }
}

/// The data of the last bulk dump event (kind 4) into `out` (`max` bytes): its
/// length, 0 for none, or minus its length if `out` is too small (it stays).
///
/// # Safety
/// `p` is from `ld_dm2000_create` (or null); `out` holds `max` bytes.
#[no_mangle]
pub unsafe extern "C" fn ld_dm2000_take_dump(p: *mut LdDm2000, out: *mut u8, max: usize) -> i32 {
    let Some(p) = p.as_mut() else { return 0 };
    let Some(len) = p.midi.dump.as_ref().map(Vec::len) else { return 0 };
    if out.is_null() || len > max {
        return -(len.min(i32::MAX as usize) as i32);
    }
    let d = p.midi.take_dump().unwrap_or_default();
    std::ptr::copy_nonoverlapping(d.as_ptr(), out, d.len());
    d.len() as i32
}

/// The app's data as bulk dump `kind` (a dump type's letter: `m` a scene),
/// `number` (1-99, 256 the edit buffer): `len` bytes queued in Sidecar's
/// layout, on the Rx channel when it answers a request (`reply`), else the Tx
/// channel. How many packets (0: too big to dump).
///
/// # Safety
/// `p` is from `ld_dm2000_create` (or null); `data` holds `len` bytes.
#[no_mangle]
pub unsafe extern "C" fn ld_dm2000_send_dump(
    p: *mut LdDm2000,
    kind: u8,
    number: i32,
    data: *const u8,
    len: usize,
    reply: bool,
) -> i32 {
    let (Some(p), Ok(number)) = (p.as_mut(), u16::try_from(number)) else { return 0 };
    if data.is_null() && len > 0 {
        return 0;
    }
    let raw = if len == 0 { &[][..] } else { std::slice::from_raw_parts(data, len) };
    guard(0, || p.midi.send_dump(kind, number, raw, reply) as i32)
}

/// The BULK page's TRANSMIT of what the MIDI holds itself: `S` the setup, `P` the
/// program change table, `a` the current Automix (number 256), on the Tx channel.
/// How many packets (0: not one of these).
///
/// # Safety
/// `p` is from `ld_dm2000_create` (or null).
#[no_mangle]
pub unsafe extern "C" fn ld_dm2000_bulk_transmit(p: *mut LdDm2000, kind: u8, number: i32) -> i32 {
    let (Some(p), Ok(number)) = (p.as_mut(), u16::try_from(number)) else { return 0 };
    let Some(e) = p.engine.as_ref() else { return 0 };
    if e.profile() != Profile::Dm2000 {
        return 0;
    }
    guard(0, || p.midi.bulk_transmit(e, kind, number) as i32)
}

/// The BULK page's REQUEST: a bulk dump request of `kind`, `number` on the Tx channel.
///
/// # Safety
/// `p` is from `ld_dm2000_create` (or null).
#[no_mangle]
pub unsafe extern "C" fn ld_dm2000_bulk_request(p: *mut LdDm2000, kind: u8, number: i32) {
    if let (Some(p), Ok(number)) = (p.as_mut(), u16::try_from(number)) {
        p.midi.bulk_request(kind, number);
    }
}

/// Counts the changes MIDI made to MIDI SETUP and the program change table
/// (parameter changes, bulk dumps): the host keeps them when it changes.
///
/// # Safety
/// `p` is from `ld_dm2000_create` (or null).
#[no_mangle]
pub unsafe extern "C" fn ld_dm2000_memory_version(p: *const LdDm2000) -> u64 {
    p.as_ref().map_or(0, |p| p.midi.memory_version)
}

/// MIDI SETUP as `SETUP_BYTES` (`Setup::to_bytes`): Rx and Tx channels 0-15; Tx
/// of the six kinds (program change, control change, parameter change, bulk, MTC,
/// others), then Rx, OMNI and ECHO the same; NRPN; FADER LOW.
///
/// # Safety
/// `p` is from `ld_dm2000_create` (or null); `out` holds `SETUP_BYTES` bytes.
#[no_mangle]
pub unsafe extern "C" fn ld_dm2000_get_setup(p: *const LdDm2000, out: *mut u8) {
    let (Some(p), false) = (p.as_ref(), out.is_null()) else { return };
    std::ptr::copy_nonoverlapping(p.midi.setup.to_bytes().as_ptr(), out, SETUP_BYTES);
}

/// # Safety
/// `p` is from `ld_dm2000_create` (or null); `bytes` holds `SETUP_BYTES` bytes.
#[no_mangle]
pub unsafe extern "C" fn ld_dm2000_set_setup(p: *mut LdDm2000, bytes: *const u8) {
    let (Some(p), false) = (p.as_mut(), bytes.is_null()) else { return };
    let b = std::slice::from_raw_parts(bytes, SETUP_BYTES);
    let mut a = [0u8; SETUP_BYTES];
    a.copy_from_slice(b);
    p.midi.setup = Setup::from_bytes(&a);
}

/// The program change table (`out`: 128 scene numbers, 100 no assign).
///
/// # Safety
/// `p` is from `ld_dm2000_create` (or null); `out` holds 128 bytes.
#[no_mangle]
pub unsafe extern "C" fn ld_dm2000_get_pc_table(p: *const LdDm2000, out: *mut u8) {
    let (Some(p), false) = (p.as_ref(), out.is_null()) else { return };
    std::ptr::copy_nonoverlapping(p.midi.pc_table.as_ptr(), out, 128);
}

/// # Safety
/// `p` is from `ld_dm2000_create` (or null); `bytes` holds 128 bytes.
#[no_mangle]
pub unsafe extern "C" fn ld_dm2000_set_pc_table(p: *mut LdDm2000, bytes: *const u8) {
    let (Some(p), false) = (p.as_mut(), bytes.is_null()) else { return };
    p.midi.pc_table.copy_from_slice(std::slice::from_raw_parts(bytes, 128));
}

/// The initial Control Change table (Owner's Manual pp.353-368): what Control Change
/// `cc` (0-119) of table `table` (0-15, a MIDI channel) is assigned to, as
/// `kind * 256 + target` of `livedaw_dm2000::tables::CcAssign` (kind 1 FADER H, 2 FADER L,
/// 3 ON, 4 PAN, 5 EQ ATT H, 6 EQ ATT L, 7 EQ ON; target 0-95 INPUT, 96-103 BUS, 104-115
/// AUX, 116-119 MATRIX, 120 STEREO). 0: no assignment, or out of range.
#[no_mangle]
pub extern "C" fn ld_dm2000_cc_initial(table: i32, cc: i32) -> i32 {
    let (Ok(t), Ok(n)) = (usize::try_from(table), usize::try_from(cc)) else { return 0 };
    livedaw_dm2000::tables::CC_INITIAL.get(t).and_then(|row| row.get(n)).map_or(0, |a| a.kind as i32 * 256 + a.target as i32)
}

/// The DM2000's Automix (`livedaw_dm2000::automix`): the takes of the Input
/// Channels' faders, ONs, pans, AUX sends and EQ, for the app's AUTOMIX pages
/// and keys. Attached to an engine (`ld_dm2000_automix_attach`) it runs on its
/// Input Channels (`ld_dm2000_automix_run`) and the show keeps it
/// (`Engine::console_data`, `<ConsoleData>`): a show loaded is read again at the
/// next call, and what changes it is written back. Unattached, the host passes
/// the faders and ONs to each tick (`ld_dm2000_automix_tick`).
pub struct LdDm2000Automix {
    am: Automix,
    engine: *const Engine,
    /// The engine's console data's version as last read or written.
    version: u64,
}

impl LdDm2000Automix {
    /// The show's copy read again if a show load or a reset changed it.
    fn sync_in(&mut self) {
        // SAFETY: the host keeps the engine alive while it is attached.
        let Some(e) = (unsafe { self.engine.as_ref() }) else { return };
        if e.profile() == Profile::Dm2000 && e.console_data_version() != self.version {
            let (text, version) = e.console_data();
            self.am.load(&text);
            self.version = version;
        }
    }

    /// The show's copy written again if the Automix changed.
    fn sync_out(&mut self) {
        if !std::mem::take(&mut self.am.dirty) {
            return;
        }
        // SAFETY: as `sync_in`.
        if let Some(e) = unsafe { self.engine.as_ref() } {
            if e.profile() == Profile::Dm2000 {
                self.version = e.set_console_data(&self.am.to_text());
            }
        }
    }
}

/// The handle as the getters see it: read again from the show first.
///
/// # Safety
/// `p` is from `ld_dm2000_automix_create` (or null); the handle is the host's
/// alone, so a getter may bring its copy up to date.
unsafe fn synced<'a>(p: *const LdDm2000Automix) -> Option<&'a LdDm2000Automix> {
    let p = (p as *mut LdDm2000Automix).as_mut()?;
    p.sync_in();
    Some(p)
}

#[no_mangle]
pub extern "C" fn ld_dm2000_automix_create() -> *mut LdDm2000Automix {
    guard(std::ptr::null_mut(), || {
        Box::into_raw(Box::new(LdDm2000Automix { am: Automix::default(), engine: std::ptr::null(), version: 0 }))
    })
}

/// Runs the Automix on engine `e`'s Input Channels from now on, kept in its
/// console data (the show's): what it holds is read now if `e` is a DM2000.
///
/// # Safety
/// `p` is from `ld_dm2000_automix_create` (or null); `e` outlives the handle (or is null: detached).
#[no_mangle]
pub unsafe extern "C" fn ld_dm2000_automix_attach(p: *mut LdDm2000Automix, e: *const Engine) {
    if let Some(p) = p.as_mut() {
        p.engine = e;
        p.version = 0;
        guard((), || p.sync_in());
    }
}

/// Runs the clock to `now` on the attached engine: plays what is due into the
/// Input Channels' lanes and records what the punched-in ones do. True when
/// it set any.
///
/// # Safety
/// `p` is from `ld_dm2000_automix_create` (or null).
#[no_mangle]
pub unsafe extern "C" fn ld_dm2000_automix_run(p: *mut LdDm2000Automix, now: f64) -> bool {
    let Some(p) = p.as_mut() else { return false };
    let Some(e) = p.engine.as_ref() else { return false };
    guard(false, || {
        p.sync_in();
        let wrote = p.am.run(now, e);
        p.sync_out();
        wrote
    })
}

/// Edit Safe: whether Input Channel `channel` (0-95) is safe.
///
/// # Safety
/// `p` is from `ld_dm2000_automix_create` (or null).
#[no_mangle]
pub unsafe extern "C" fn ld_dm2000_automix_safe(p: *const LdDm2000Automix, channel: i32) -> bool {
    match (synced(p), usize::try_from(channel)) {
        (Some(p), Ok(ch)) => p.am.is_safe(ch),
        _ => false,
    }
}

/// Makes Input Channel `channel` (0-95; -1 every one) safe or not. False while a
/// take records (the safes can't change then).
///
/// # Safety
/// `p` is from `ld_dm2000_automix_create` (or null).
#[no_mangle]
pub unsafe extern "C" fn ld_dm2000_automix_set_safe(p: *mut LdDm2000Automix, channel: i32, safe: bool) -> bool {
    let Some(p) = p.as_mut() else { return false };
    guard(false, || {
        p.sync_in();
        let done = match usize::try_from(channel) {
            Ok(ch) => p.am.set_safe(ch, safe),
            Err(_) => channel == -1 && p.am.set_all_safe(safe),
        };
        p.sync_out();
        done
    })
}

/// While running, the existing data's fader level (dB) of Input Channel
/// `channel`; NaN when there is none. And whether its fader records now.
///
/// # Safety
/// `p` is from `ld_dm2000_automix_create` (or null).
#[no_mangle]
pub unsafe extern "C" fn ld_dm2000_automix_existing(p: *const LdDm2000Automix, channel: i32) -> f32 {
    match (p.as_ref(), usize::try_from(channel)) {
        (Some(p), Ok(ch)) => p.am.existing(ch).unwrap_or(f32::NAN),
        _ => f32::NAN,
    }
}

/// # Safety
/// `p` is from `ld_dm2000_automix_create` (or null).
#[no_mangle]
pub unsafe extern "C" fn ld_dm2000_automix_recording(p: *const LdDm2000Automix, channel: i32) -> bool {
    match (p.as_ref(), usize::try_from(channel)) {
        (Some(p), Ok(ch)) => p.am.is_recording(ch),
        _ => false,
    }
}

/// # Safety
/// `p` is from `ld_dm2000_automix_create` (or null), and isn't used after.
#[no_mangle]
pub unsafe extern "C" fn ld_dm2000_automix_destroy(p: *mut LdDm2000Automix) {
    if !p.is_null() {
        drop(Box::from_raw(p));
    }
}

/// Key `key` (`automix::Key`'s number) pressed at `now` (seconds, a steady clock).
///
/// # Safety
/// `p` is from `ld_dm2000_automix_create` (or null).
#[no_mangle]
pub unsafe extern "C" fn ld_dm2000_automix_press(p: *mut LdDm2000Automix, key: i32, now: f64) {
    if let (Some(p), Some(key)) = (p.as_mut(), Key::from_i32(key)) {
        guard((), || {
            p.sync_in();
            p.am.press(key, now);
            p.sync_out();
        });
    }
}

/// Whether key `key` is lit.
///
/// # Safety
/// `p` is from `ld_dm2000_automix_create` (or null).
#[no_mangle]
pub unsafe extern "C" fn ld_dm2000_automix_is(p: *const LdDm2000Automix, key: i32) -> bool {
    match (synced(p), Key::from_i32(key)) {
        (Some(p), Some(key)) => p.am.is(key),
        _ => false,
    }
}

/// Input Channel `channel`'s (0-95) fader knob held or let go.
///
/// # Safety
/// `p` is from `ld_dm2000_automix_create` (or null).
#[no_mangle]
pub unsafe extern "C" fn ld_dm2000_automix_hold(p: *mut LdDm2000Automix, channel: i32, held: bool) {
    if let (Some(p), Ok(channel)) = (p.as_mut(), usize::try_from(channel)) {
        p.am.hold(channel, held);
    }
}

/// Runs the clock to `now`: `faders` (dB) and `ons` (0 off) are the first `n`
/// Input Channels'; what playback sets is written back. True when it set any.
///
/// # Safety
/// `p` is from `ld_dm2000_automix_create` (or null); `faders` and `ons` hold `n` values.
#[no_mangle]
pub unsafe extern "C" fn ld_dm2000_automix_tick(
    p: *mut LdDm2000Automix,
    now: f64,
    faders: *mut f32,
    ons: *mut u8,
    n: usize,
) -> bool {
    let Some(p) = p.as_mut() else { return false };
    if faders.is_null() || ons.is_null() || n == 0 {
        return false;
    }
    let faders = std::slice::from_raw_parts_mut(faders, n);
    let ons = std::slice::from_raw_parts_mut(ons, n);
    guard(false, || {
        let mut on: Vec<bool> = ons.iter().map(|&o| o != 0).collect();
        p.sync_in();
        let wrote = p.am.tick(now, faders, &mut on);
        p.sync_out();
        for (o, v) in ons.iter_mut().zip(on) {
            *o = v as u8;
        }
        wrote
    })
}

/// A scene was recalled at `now` (the one last recalled again): with SCENE CLOCK
/// the clock starts again. `ld_dm2000_automix_recalled` says which.
///
/// # Safety
/// `p` is from `ld_dm2000_automix_create` (or null).
#[no_mangle]
pub unsafe extern "C" fn ld_dm2000_automix_scene_recalled(p: *mut LdDm2000Automix, now: f64) {
    if let Some(p) = p.as_mut() {
        guard((), || {
            p.sync_in();
            let scene = p.am.last_scene();
            p.am.scene_recalled(scene, now, false);
            p.sync_out();
        });
    }
}

/// How many moves the Automix holds.
///
/// # Safety
/// `p` is from `ld_dm2000_automix_create` (or null).
#[no_mangle]
pub unsafe extern "C" fn ld_dm2000_automix_events(p: *const LdDm2000Automix) -> i32 {
    synced(p).map_or(0, |p| p.am.events().min(i32::MAX as usize) as i32)
}

/// The pass's position: the timecode (less OFFSET) it last ran at.
///
/// # Safety
/// `p` is from `ld_dm2000_automix_create` (or null).
#[no_mangle]
pub unsafe extern "C" fn ld_dm2000_automix_time(p: *const LdDm2000Automix) -> f64 {
    p.as_ref().map_or(0.0, |p| p.am.time())
}

/// RETURN's TIME, 0.0 to 30.0 seconds.
///
/// # Safety
/// `p` is from `ld_dm2000_automix_create` (or null).
#[no_mangle]
pub unsafe extern "C" fn ld_dm2000_automix_return_time(p: *const LdDm2000Automix) -> f32 {
    synced(p).map_or(0.0, |p| p.am.return_time())
}

/// # Safety
/// `p` is from `ld_dm2000_automix_create` (or null).
#[no_mangle]
pub unsafe extern "C" fn ld_dm2000_automix_set_return_time(p: *mut LdDm2000Automix, seconds: f32) {
    if let Some(p) = p.as_mut() {
        p.sync_in();
        p.am.set_return_time(seconds);
        p.sync_out();
    }
}

/// The mutable handle, read again from the show first; written back after `f`.
///
/// # Safety
/// `p` is from `ld_dm2000_automix_create` (or null).
unsafe fn with<R>(p: *mut LdDm2000Automix, none: R, f: impl FnOnce(&mut LdDm2000Automix) -> R) -> R {
    let Some(p) = p.as_mut() else { return none };
    guard(none, || {
        p.sync_in();
        let r = f(p);
        p.sync_out();
        r
    })
}

/// How key `key` shows: 0 off, 1 lit, 2 flashing (REC in Record-Ready, [RETURN] for TAKEOVER).
///
/// # Safety
/// `p` is from `ld_dm2000_automix_create` (or null).
#[no_mangle]
pub unsafe extern "C" fn ld_dm2000_automix_lit(p: *const LdDm2000Automix, key: i32) -> i32 {
    match (synced(p), Key::from_i32(key)) {
        (Some(p), Some(key)) => p.am.lit(key) as i32,
        _ => 0,
    }
}

/// Input Channel `channel`'s (0-95) strip [AUTO] pressed (p.199).
///
/// # Safety
/// `p` is from `ld_dm2000_automix_create` (or null).
#[no_mangle]
pub unsafe extern "C" fn ld_dm2000_automix_press_auto(p: *mut LdDm2000Automix, channel: i32) {
    if let Ok(ch) = usize::try_from(channel) {
        with(p, (), |p| p.am.press_auto(ch));
    }
}

/// Input Channel `channel`'s [AUTO] lamp: 0 off, 1 green, 2 orange, 3 red, 4 red flashing.
///
/// # Safety
/// `p` is from `ld_dm2000_automix_create` (or null).
#[no_mangle]
pub unsafe extern "C" fn ld_dm2000_automix_auto_lamp(p: *const LdDm2000Automix, channel: i32) -> i32 {
    match (synced(p), usize::try_from(channel)) {
        (Some(p), Ok(ch)) => p.am.auto_lamp(ch) as i32,
        _ => 0,
    }
}

/// MTC or MIDI Clock the console's MIDI input received at `now`: true if it was one.
///
/// # Safety
/// `p` is from `ld_dm2000_automix_create` (or null); `data` holds `len` bytes.
#[no_mangle]
pub unsafe extern "C" fn ld_dm2000_automix_midi_in(p: *mut LdDm2000Automix, data: *const u8, len: usize, now: f64) -> bool {
    let Some(p) = p.as_mut() else { return false };
    if data.is_null() || len == 0 {
        return false;
    }
    let bytes = std::slice::from_raw_parts(data, len);
    guard(false, || p.am.midi_in(bytes, now))
}

/// The recorder's play position (TIME REFERENCE RECORDER) at `now`: NaN while it is stopped.
///
/// # Safety
/// `p` is from `ld_dm2000_automix_create` (or null).
#[no_mangle]
pub unsafe extern "C" fn ld_dm2000_automix_recorder_at(p: *mut LdDm2000Automix, position: f64, now: f64) {
    if let Some(p) = p.as_mut() {
        p.am.recorder_at(position.is_finite().then_some(position), now);
    }
}

/// A recall at `now`: `kind` 0 a scene (`number` 0-99), 1 a channel library, 2 gate, 3 comp, 4 EQ
/// (on Input Channel `strip`), 5 an effects library (on processor `strip`); `by_playback` a cue's.
///
/// # Safety
/// `p` is from `ld_dm2000_automix_create` (or null).
#[no_mangle]
pub unsafe extern "C" fn ld_dm2000_automix_recalled(
    p: *mut LdDm2000Automix,
    kind: i32,
    number: i32,
    strip: i32,
    now: f64,
    by_playback: bool,
) {
    let (Ok(kind), Ok(number)) = (u8::try_from(kind), u16::try_from(number)) else { return };
    let strip = usize::try_from(strip).ok();
    with(p, (), |p| {
        if kind == livedaw_dm2000::automix::cue::SCENE {
            p.am.scene_recalled(number, now, by_playback);
        } else {
            p.am.library_recalled(kind, number, strip, by_playback);
        }
    });
}

/// The next recall playback asks for (true), as `ld_dm2000_automix_recalled`'s kind, number and strip (-1 none).
///
/// # Safety
/// `p` is from `ld_dm2000_automix_create` (or null); the outs are null or writable.
#[no_mangle]
pub unsafe extern "C" fn ld_dm2000_automix_take_cue(
    p: *mut LdDm2000Automix,
    kind: *mut i32,
    number: *mut i32,
    strip: *mut i32,
) -> bool {
    let Some(c) = p.as_mut().and_then(|p| p.am.take_cue()) else { return false };
    for (out, v) in [(kind, c.kind as i32), (number, c.number as i32), (strip, c.strip.map_or(-1, |s| s as i32))] {
        if let Some(o) = out.as_mut() {
            *o = v;
        }
    }
    true
}

/// The TIME CODE counter at `now` ("hh:mm:ss.ff", MIDI Clock's "bar:beat:clock"). Free with ld_string_free.
///
/// # Safety
/// `p` is from `ld_dm2000_automix_create` (or null).
#[no_mangle]
pub unsafe extern "C" fn ld_dm2000_automix_counter(p: *const LdDm2000Automix, now: f64) -> *mut LdString {
    LdString::new(synced(p).map_or(String::new(), |p| p.am.counter_text(now)))
}

/// A position in the Automix (IN, OUT, a capture...) as the counters show it.
///
/// # Safety
/// `p` is from `ld_dm2000_automix_create` (or null).
#[no_mangle]
pub unsafe extern "C" fn ld_dm2000_automix_time_text(p: *const LdDm2000Automix, seconds: f64) -> *mut LdString {
    LdString::new(synced(p).map_or(String::new(), |p| p.am.position_text(seconds)))
}

/// The timecode settings and preferences (see the header) by number.
///
/// # Safety
/// `p` is from `ld_dm2000_automix_create` (or null).
#[no_mangle]
pub unsafe extern "C" fn ld_dm2000_automix_setting(p: *const LdDm2000Automix, which: i32) -> f64 {
    synced(p).map_or(0.0, |p| p.am.setting(which))
}

/// # Safety
/// `p` is from `ld_dm2000_automix_create` (or null).
#[no_mangle]
pub unsafe extern "C" fn ld_dm2000_automix_set_setting(p: *mut LdDm2000Automix, which: i32, value: f64) {
    with(p, (), |p| p.am.set_setting(which, value));
}

/// The Time Signature map's entry `index` (true if there is one).
///
/// # Safety
/// `p` is from `ld_dm2000_automix_create` (or null); the outs are null or writable.
#[no_mangle]
pub unsafe extern "C" fn ld_dm2000_automix_signature(
    p: *const LdDm2000Automix,
    index: i32,
    bar: *mut i32,
    beats: *mut i32,
    note: *mut i32,
) -> bool {
    let Some(p) = synced(p) else { return false };
    let Some(s) = usize::try_from(index).ok().and_then(|i| p.am.tc.signatures().get(i)) else { return false };
    for (out, v) in [(bar, s.bar as i32), (beats, s.beats as i32), (note, s.note as i32)] {
        if let Some(o) = out.as_mut() {
            *o = v;
        }
    }
    true
}

/// Entry `index` set (or added after the last; the first stays at bar 1), or with `beats` 0 removed.
///
/// # Safety
/// `p` is from `ld_dm2000_automix_create` (or null).
#[no_mangle]
pub unsafe extern "C" fn ld_dm2000_automix_set_signature(
    p: *mut LdDm2000Automix,
    index: i32,
    bar: i32,
    beats: i32,
    note: i32,
) -> bool {
    let Ok(i) = usize::try_from(index) else { return false };
    with(p, false, |p| {
        let done = if beats == 0 {
            p.am.tc.remove_signature(i)
        } else {
            let s = livedaw_dm2000::timecode::Signature {
                bar: bar.clamp(1, 9999) as u32,
                beats: beats.clamp(1, 16) as u8,
                note: note.clamp(1, 16) as u8,
            };
            p.am.tc.set_signature(i, s)
        };
        p.am.dirty |= done;
        done
    })
}

/// A title: `memory` 0-15's, or -1 the current Automix's. Free with ld_string_free.
///
/// # Safety
/// `p` is from `ld_dm2000_automix_create` (or null).
#[no_mangle]
pub unsafe extern "C" fn ld_dm2000_automix_title(p: *const LdDm2000Automix, memory: i32) -> *mut LdString {
    let title = synced(p).map_or(String::new(), |p| match usize::try_from(memory) {
        Ok(i) => p.am.memory(i).map_or(String::new(), |m| m.title.clone()),
        Err(_) => p.am.title().to_owned(),
    });
    LdString::new(title)
}

/// The memories (p.173): `op` 0 STORE the current Automix into `memory` as `title` (empty: its
/// own), 1 RECALL, 2 CLEAR, 3 PROTECT on, 4 PROTECT off, 5 its title set, 6 the current one's title
/// set. False when refused (protected, no room, a pass running, nothing there).
///
/// # Safety
/// `p` is from `ld_dm2000_automix_create` (or null); `utf8` holds `len` bytes (or is null).
#[no_mangle]
pub unsafe extern "C" fn ld_dm2000_automix_memory(
    p: *mut LdDm2000Automix,
    op: i32,
    memory: i32,
    utf8: *const u8,
    len: usize,
) -> bool {
    let title =
        if utf8.is_null() { String::new() } else { String::from_utf8_lossy(std::slice::from_raw_parts(utf8, len)).into_owned() };
    let i = usize::try_from(memory).unwrap_or(usize::MAX);
    with(p, false, |p| match op {
        0 => p.am.store(i, &title),
        1 => p.am.recall(i),
        2 => p.am.clear_memory(i),
        3 | 4 if i < MEMORIES => {
            p.am.set_protect(i, op == 3);
            true
        }
        5 => p.am.set_memory_title(i, &title),
        6 => {
            p.am.set_title(&title);
            true
        }
        _ => false,
    })
}

/// Memory `memory`'s state: bit 0 it holds an Automix, bit 1 PROTECT.
///
/// # Safety
/// `p` is from `ld_dm2000_automix_create` (or null).
#[no_mangle]
pub unsafe extern "C" fn ld_dm2000_automix_memory_state(p: *const LdDm2000Automix, memory: i32) -> i32 {
    let (Some(p), Ok(i)) = (synced(p), usize::try_from(memory)) else { return 0 };
    p.am.is_stored(i) as i32 | (p.am.memory(i).is_some_and(|m| m.protect) as i32) << 1
}

/// Sizes in bytes: `which` 0-15 a memory's, -1 the current Automix's, -2 the undo buffer's, -3 FREE, -4 the whole.
///
/// # Safety
/// `p` is from `ld_dm2000_automix_create` (or null).
#[no_mangle]
pub unsafe extern "C" fn ld_dm2000_automix_bytes(p: *const LdDm2000Automix, which: i32) -> i64 {
    let Some(p) = synced(p) else { return 0 };
    let n = match which {
        -1 => p.am.current_bytes(),
        -2 => p.am.undo_bytes(),
        -3 => p.am.free_bytes(),
        -4 => livedaw_dm2000::automix::CAPACITY,
        i => usize::try_from(i).map_or(0, |i| p.am.memory_bytes(i)),
    };
    n as i64
}

/// INSERT (pp.203-205): `op` 0 into Insert mode between `from` and `to` (the page asked; false while
/// a pass runs), 1 out of it without inserting. INSERT pressed again puts the values in.
///
/// # Safety
/// `p` is from `ld_dm2000_automix_create` (or null).
#[no_mangle]
pub unsafe extern "C" fn ld_dm2000_automix_insert(p: *mut LdDm2000Automix, op: i32, from: f64, to: f64) -> bool {
    with(p, false, |p| match op {
        0 if from.is_finite() && to.is_finite() => p.am.begin_insert(from, to),
        1 => {
            p.am.end_insert();
            true
        }
        _ => false,
    })
}

/// Insert mode's IN and OUT, while in it.
///
/// # Safety
/// `p` is from `ld_dm2000_automix_create` (or null); the outs are null or writable.
#[no_mangle]
pub unsafe extern "C" fn ld_dm2000_automix_insert_range(p: *const LdDm2000Automix, from: *mut f64, to: *mut f64) -> bool {
    let Some((a, b)) = synced(p).and_then(|p| p.am.insert_range()) else { return false };
    if let Some(o) = from.as_mut() {
        *o = a;
    }
    if let Some(o) = to.as_mut() {
        *o = b;
    }
    true
}

/// Mix Update Confirmation (p.277): whether a stop asks to keep the take, and the answer.
///
/// # Safety
/// `p` is from `ld_dm2000_automix_create` (or null).
#[no_mangle]
pub unsafe extern "C" fn ld_dm2000_automix_asking(p: *const LdDm2000Automix) -> bool {
    synced(p).is_some_and(|p| p.am.is_asking())
}

/// # Safety
/// `p` is from `ld_dm2000_automix_create` (or null).
#[no_mangle]
pub unsafe extern "C" fn ld_dm2000_automix_answer(p: *mut LdDm2000Automix, keep: bool) {
    with(p, (), |p| p.am.answer_update(keep));
}

/// The Event Job page's job (pp.209-212): `kind` 0 ERASE, 1 COPY, 2 MOVE/MERGE, 3 TRIM; `channels`
/// the 96 Input Channels picked (non-zero), `params` the PARAMETERS window's 41 buttons; `times`
/// IN, OUT, the destination's TIME, TRIM IN and TRIM OUT (seconds); `source` -1 CURRENT or a memory
/// 0-15; `dest_channel` the first destination channel; `trim_db` TRIM's LEVEL. False while a pass runs.
///
/// # Safety
/// `p` is from `ld_dm2000_automix_create` (or null); `channels` holds 96 bytes, `params` 41, `times` 5.
#[no_mangle]
#[allow(clippy::too_many_arguments)]
pub unsafe extern "C" fn ld_dm2000_automix_run_job(
    p: *mut LdDm2000Automix,
    kind: i32,
    channels: *const u8,
    params: *const u8,
    times: *const f64,
    source: i32,
    dest_channel: i32,
    trim_db: f32,
) -> bool {
    use livedaw_dm2000::automix::edit::param;
    let Some(kind) = JobKind::from_i32(kind) else { return false };
    if channels.is_null() || params.is_null() || times.is_null() {
        return false;
    }
    let chs = std::slice::from_raw_parts(channels, CHANNELS);
    let ps = std::slice::from_raw_parts(params, param::COUNT);
    let t = std::slice::from_raw_parts(times, 5);
    if t.iter().any(|x| !x.is_finite()) {
        return false;
    }
    let job = Job {
        kind,
        channels: chs.iter().map(|&c| c != 0).collect(),
        from: t[0],
        to: t[1],
        source: usize::try_from(source).ok(),
        dest_time: t[2].max(0.0),
        dest_channel: usize::try_from(dest_channel).unwrap_or(0).min(CHANNELS - 1),
        params: ps.iter().map(|&c| c != 0).collect(),
        trim_in: t[3],
        trim_out: t[4],
        trim_db: if trim_db.is_finite() { trim_db } else { 0.0 },
    };
    with(p, false, |p| p.am.run_job(&job))
}

/// The Event Edit list of `filter` (0 SCENE/LIB, 1 FADER, 2 ON, 3 PAN, 4 EQ-ON, 5 EQ-FREQ, 6 EQ-Q,
/// 7 EQ-GAIN, 8 AUX, 9 AUX ON), of Input Channel `channel` only (-1 every one).
fn event_items(am: &Automix, filter: i32, channel: i32) -> Option<Vec<Item>> {
    Some(am.event_list(Filter::from_i32(filter)?, usize::try_from(channel).ok()))
}

/// # Safety
/// `p` is from `ld_dm2000_automix_create` (or null).
#[no_mangle]
pub unsafe extern "C" fn ld_dm2000_automix_event_count(p: *const LdDm2000Automix, filter: i32, channel: i32) -> i32 {
    synced(p).and_then(|p| event_items(&p.am, filter, channel)).map_or(0, |l| l.len().min(i32::MAX as usize) as i32)
}

/// Row `row`'s column `column` (0 TIME CODE, 1 CH, 2 AUX/BAND/the recall, 3 the value). Free with ld_string_free.
///
/// # Safety
/// `p` is from `ld_dm2000_automix_create` (or null).
#[no_mangle]
pub unsafe extern "C" fn ld_dm2000_automix_event_text(
    p: *const LdDm2000Automix,
    filter: i32,
    channel: i32,
    row: i32,
    column: i32,
) -> *mut LdString {
    let text = synced(p).and_then(|p| {
        let list = event_items(&p.am, filter, channel)?;
        let r = p.am.event_row(*list.get(usize::try_from(row).ok()?)?)?;
        Some(match column {
            0 => r.time,
            1 => r.channel,
            2 => r.what,
            _ => r.value,
        })
    });
    LdString::new(text.unwrap_or_default())
}

/// Row `row`'s `column` stepped `steps` times (TIME by frames): its row after (-1 none).
///
/// # Safety
/// `p` is from `ld_dm2000_automix_create` (or null).
#[no_mangle]
pub unsafe extern "C" fn ld_dm2000_automix_event_nudge(
    p: *mut LdDm2000Automix,
    filter: i32,
    channel: i32,
    row: i32,
    column: i32,
    steps: i32,
) -> i32 {
    let Some(column) = Column::from_i32(column) else { return -1 };
    with(p, None, |p| {
        let list = event_items(&p.am, filter, channel)?;
        let it = *list.get(usize::try_from(row).ok()?)?;
        let it = p.am.event_nudge(it, column, steps)?;
        row_of(&p.am, filter, channel, it)
    })
    .unwrap_or(-1)
}

/// Where event `it` is on the list.
fn row_of(am: &Automix, filter: i32, channel: i32, it: Item) -> Option<i32> {
    event_items(am, filter, channel)?.iter().position(|&x| x == it).map(|r| r as i32)
}

/// The Event Edit page's buttons: `op` 0 DUPLICATE row `row`, 1 DELETE it, 2 INSERT an event of the
/// filter's kind at `t` on Input Channel `at_channel` (its value as it is on the attached engine), 3
/// the row nearest `t` (SYNC, LOCATE). The row it leaves the list at (-1 none).
///
/// # Safety
/// `p` is from `ld_dm2000_automix_create` (or null).
#[no_mangle]
#[allow(clippy::too_many_arguments)]
pub unsafe extern "C" fn ld_dm2000_automix_event_op(
    p: *mut LdDm2000Automix,
    filter: i32,
    channel: i32,
    row: i32,
    op: i32,
    t: f64,
    at_channel: i32,
) -> i32 {
    with(p, None, |p| {
        let f = Filter::from_i32(filter)?;
        let list = event_items(&p.am, filter, channel)?;
        let at = |r: i32| usize::try_from(r).ok().and_then(|r| list.get(r).copied());
        match op {
            0 => {
                let it = p.am.event_duplicate(at(row)?)?;
                row_of(&p.am, filter, channel, it)
            }
            1 => {
                p.am.event_delete(at(row)?);
                let n = event_items(&p.am, filter, channel)?.len() as i32;
                Some(row.min(n - 1))
            }
            2 => {
                let ch = usize::try_from(at_channel).ok()?;
                let lane = Automix::insert_lane(f);
                // SAFETY: the host keeps the attached engine alive.
                let value = match (lane, p.engine.as_ref()) {
                    (Some(l), Some(e)) => livedaw_dm2000::automix::read_lane(e, ch, l).unwrap_or(0.0),
                    _ => 0.0,
                };
                let it = p.am.event_insert(f, ch, if t.is_finite() { t } else { 0.0 }, value)?;
                row_of(&p.am, filter, channel, it)
            }
            3 if t.is_finite() => (!list.is_empty()).then(|| p.am.event_near(&list, t) as i32),
            _ => None,
        }
    })
    .unwrap_or(-1)
}

/// CAPTURE (p.214): the timecode now into the Capture memory chosen (setting 11).
///
/// # Safety
/// `p` is from `ld_dm2000_automix_create` (or null).
#[no_mangle]
pub unsafe extern "C" fn ld_dm2000_automix_capture(p: *mut LdDm2000Automix, now: f64) {
    with(p, (), |p| p.am.capture_now(now));
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn the_automix_takes_and_plays_through_the_c_calls() {
        unsafe {
            let p = ld_dm2000_automix_create();
            let mut faders = [0.0f32; 2];
            let mut ons = [1u8; 2];
            let tick = |p, t, f: &mut [f32; 2], o: &mut [u8; 2]| ld_dm2000_automix_tick(p, t, f.as_mut_ptr(), o.as_mut_ptr(), 2);
            // REC: Record-Ready (flashing); [AUTO] arms the two channels; PLAY records.
            ld_dm2000_automix_press(p, Key::Rec as i32, 0.0);
            assert_eq!(ld_dm2000_automix_lit(p, Key::Rec as i32), 2);
            ld_dm2000_automix_press_auto(p, 0);
            ld_dm2000_automix_press_auto(p, 1);
            assert_eq!(ld_dm2000_automix_auto_lamp(p, 0), 2, "orange");
            ld_dm2000_automix_press(p, Key::Play as i32, 0.0);
            assert!(!tick(p, 0.0, &mut faders, &mut ons));
            assert_eq!(ld_dm2000_automix_auto_lamp(p, 1), 3, "red");
            assert!(ld_dm2000_automix_is(p, Key::Rec as i32) && ld_dm2000_automix_is(p, Key::Run as i32));
            faders[1] = -6.0;
            ons[0] = 0;
            tick(p, 1.0, &mut faders, &mut ons);
            assert_eq!(ld_dm2000_automix_events(p), 2);
            ld_dm2000_automix_press(p, Key::Run as i32, 2.0);
            faders = [0.0; 2];
            ons = [1; 2];
            ld_dm2000_automix_press(p, Key::Run as i32, 10.0);
            tick(p, 10.0, &mut faders, &mut ons);
            assert!(tick(p, 11.5, &mut faders, &mut ons));
            assert_eq!((faders, ons), ([0.0, -6.0], [0, 1]));
            assert!((ld_dm2000_automix_time(p) - 1.5).abs() < 1e-9);
            ld_dm2000_automix_set_return_time(p, 4.44);
            assert_eq!(ld_dm2000_automix_return_time(p), 4.4);
            // Unknown keys and null handles do nothing.
            ld_dm2000_automix_press(p, 99, 12.0);
            assert!(!ld_dm2000_automix_is(p, 99));
            ld_dm2000_automix_press(std::ptr::null_mut(), 0, 0.0);
            assert_eq!(ld_dm2000_automix_events(std::ptr::null()), 0);
            ld_dm2000_automix_destroy(p);
        }
    }

    #[test]
    fn an_attached_automix_runs_on_the_engine_and_the_show_keeps_it() {
        use livedaw_engine::{ConsoleConfig, Counts, StripKind};
        let e = Engine::new(0);
        e.configure(&ConsoleConfig { profile: Profile::Dm2000, counts: Counts::DM2000 });
        unsafe {
            let p = ld_dm2000_automix_create();
            ld_dm2000_automix_attach(p, &e);
            let ch = e.strips(StripKind::Channel)[0].clone();
            ld_dm2000_automix_press(p, Key::Rec as i32, 0.0);
            ld_dm2000_automix_press_auto(p, 0);
            ld_dm2000_automix_press(p, Key::Play as i32, 0.0);
            ld_dm2000_automix_run(p, 0.0);
            ch.params.pan.store(30.0);
            ld_dm2000_automix_run(p, 1.0);
            assert!(!ld_dm2000_automix_set_safe(p, 3, true), "not while recording");
            ld_dm2000_automix_press(p, Key::Run as i32, 2.0);
            assert_eq!(ld_dm2000_automix_events(p), 1);
            let (text, _) = e.console_data();
            assert!(text.starts_with("dm2000automix 1") && text.contains("\nm 1 0 2 30\n"), "{text}");
            assert!(ld_dm2000_automix_set_safe(p, 3, true) && ld_dm2000_automix_safe(p, 3));
            assert!(e.console_data().0.contains("safe 0001"), "the safes in the show's copy");
            // A show loaded (or a new one): read again.
            e.set_console_data("");
            assert_eq!(ld_dm2000_automix_events(p), 0);
            assert!(!ld_dm2000_automix_safe(p, 3));
            e.set_console_data(&text);
            assert_eq!(ld_dm2000_automix_events(p), 1);
            // Played back on the engine.
            ch.params.pan.store(0.0);
            ld_dm2000_automix_press(p, Key::Run as i32, 10.0);
            ld_dm2000_automix_run(p, 10.0);
            assert!(ld_dm2000_automix_run(p, 11.5));
            assert_eq!(ch.params.pan.load(), 30.0);
            assert!(ld_dm2000_automix_existing(p, 0).is_finite() && !ld_dm2000_automix_recording(p, 0));
            assert!(ld_dm2000_automix_set_safe(p, -1, true) && ld_dm2000_automix_safe(p, 95));
            assert!(!ld_dm2000_automix_set_safe(p, -2, true));
            ld_dm2000_automix_destroy(p);
        }
    }

    unsafe fn text(s: *mut LdString) -> String {
        let s = Box::from_raw(s);
        s.0.clone()
    }

    #[test]
    fn memories_settings_jobs_and_the_event_list_through_the_c_calls() {
        use livedaw_dm2000::automix::edit::param;
        unsafe {
            let p = ld_dm2000_automix_create();
            let mut faders = [0.0f32; 2];
            let mut ons = [1u8; 2];
            ld_dm2000_automix_press(p, Key::Rec as i32, 0.0);
            ld_dm2000_automix_press_auto(p, 0);
            ld_dm2000_automix_press(p, Key::Play as i32, 0.0);
            ld_dm2000_automix_tick(p, 0.0, faders.as_mut_ptr(), ons.as_mut_ptr(), 2);
            faders[0] = -10.0;
            ld_dm2000_automix_tick(p, 1.0, faders.as_mut_ptr(), ons.as_mut_ptr(), 2);
            ld_dm2000_automix_recalled(p, 0, 4, -1, 1.5, false);
            ld_dm2000_automix_press(p, Key::Stop as i32, 2.0);
            assert_eq!(text(ld_dm2000_automix_counter(p, 3.0)), "00:00:00.00");
            // A memory.
            let title = b"INTRO";
            assert!(ld_dm2000_automix_memory(p, 0, 2, title.as_ptr(), title.len()));
            assert_eq!(text(ld_dm2000_automix_title(p, 2)), "INTRO");
            assert_eq!(ld_dm2000_automix_memory_state(p, 2), 1);
            assert!(ld_dm2000_automix_memory(p, 3, 2, std::ptr::null(), 0));
            assert_eq!(ld_dm2000_automix_memory_state(p, 2), 3);
            assert!(!ld_dm2000_automix_memory(p, 2, 2, std::ptr::null(), 0), "protected");
            assert!(ld_dm2000_automix_bytes(p, 2) > 0 && ld_dm2000_automix_bytes(p, -3) < ld_dm2000_automix_bytes(p, -4));
            // Settings: INT START TIME one hour.
            ld_dm2000_automix_set_setting(p, 2, 3600.0);
            assert_eq!(ld_dm2000_automix_setting(p, 2), 3600.0);
            assert_eq!(text(ld_dm2000_automix_time_text(p, 3601.0)), "01:00:01.00");
            ld_dm2000_automix_set_setting(p, 2, 0.0);
            assert!(ld_dm2000_automix_set_signature(p, 1, 5, 3, 4));
            let (mut bar, mut beats, mut note) = (0, 0, 0);
            assert!(ld_dm2000_automix_signature(p, 1, &mut bar, &mut beats, &mut note) && (bar, beats, note) == (5, 3, 4));
            assert!(
                ld_dm2000_automix_set_signature(p, 1, 0, 0, 0)
                    && !ld_dm2000_automix_signature(p, 1, &mut bar, &mut beats, &mut note)
            );
            // The event list: CH1's fader move and the scene recall.
            assert_eq!(ld_dm2000_automix_event_count(p, 1, -1), 1);
            assert_eq!(text(ld_dm2000_automix_event_text(p, 1, -1, 0, 3)), "-10.0");
            assert_eq!(text(ld_dm2000_automix_event_text(p, 0, -1, 0, 3)), "004");
            assert_eq!(ld_dm2000_automix_event_nudge(p, 1, -1, 0, 0, 30), 0);
            assert_eq!(text(ld_dm2000_automix_event_text(p, 1, -1, 0, 0)), "00:00:02.00");
            assert_eq!(ld_dm2000_automix_event_op(p, 1, -1, 0, 0, 0.0, 0), 1);
            assert_eq!(ld_dm2000_automix_event_count(p, 1, -1), 2);
            assert_eq!(ld_dm2000_automix_event_op(p, 1, -1, 1, 1, 0.0, 0), 0);
            assert_eq!(ld_dm2000_automix_event_op(p, 2, -1, 0, 2, 0.5, 1), 0, "an ON of CH2 inserted");
            assert_eq!(text(ld_dm2000_automix_event_text(p, 2, 1, 0, 1)), "CH02");
            // A job: ERASE CH1 over all.
            let mut chs = [0u8; CHANNELS];
            chs[0] = 1;
            let mut params = [1u8; param::COUNT];
            params[param::SCENE] = 0;
            let times = [0.0, 100.0, 0.0, 0.0, 0.0];
            assert!(ld_dm2000_automix_run_job(p, 0, chs.as_ptr(), params.as_ptr(), times.as_ptr(), -1, 0, 0.0));
            assert_eq!(ld_dm2000_automix_event_count(p, 1, -1), 0);
            // INSERT mode.
            assert!(ld_dm2000_automix_insert(p, 0, 1.0, 2.0));
            let (mut a, mut b) = (0.0, 0.0);
            assert!(ld_dm2000_automix_insert_range(p, &mut a, &mut b) && (a, b) == (1.0, 2.0));
            assert!(ld_dm2000_automix_insert(p, 1, 0.0, 0.0) && !ld_dm2000_automix_insert_range(p, &mut a, &mut b));
            // Recalls asked for by playback.
            ld_dm2000_automix_press(p, Key::Play as i32, 10.0);
            ld_dm2000_automix_tick(p, 11.5, faders.as_mut_ptr(), ons.as_mut_ptr(), 2);
            let (mut k, mut n, mut s) = (9, 9, 9);
            assert!(ld_dm2000_automix_take_cue(p, &mut k, &mut n, &mut s) && (k, n, s) == (0, 4, -1));
            assert!(!ld_dm2000_automix_take_cue(p, &mut k, &mut n, &mut s));
            ld_dm2000_automix_destroy(p);
        }
    }

    #[test]
    fn the_initial_control_change_table_reads_out() {
        // Table 1: Control Change 1 is INPUT 1's FADER H, 33 its FADER L, 0 nothing (p.353).
        assert_eq!(ld_dm2000_cc_initial(0, 1), 256);
        assert_eq!(ld_dm2000_cc_initial(0, 33), 2 * 256);
        assert_eq!(ld_dm2000_cc_initial(0, 25), 256 + 96);
        assert_eq!(ld_dm2000_cc_initial(0, 0), 0);
        assert_eq!(ld_dm2000_cc_initial(16, 1), 0);
        assert_eq!(ld_dm2000_cc_initial(0, 120), 0);
        assert_eq!(ld_dm2000_cc_initial(-1, -1), 0);
    }
}
