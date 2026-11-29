//! The DM2000 for the host (`livedaw-dm2000`): its MIDI protocol over the
//! engine. The app's `Dm2000Midi` holds one. An `LdDm2000` borrows the engine
//! it was made with: the host destroys it before the engine. Every call does
//! nothing (or answers none) while the engine isn't a DM2000. Its Automix is an
//! `LdDm2000Automix` of its own.

use super::guard;
use livedaw_dm2000::automix::{Automix, Key};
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

/// A scene was recalled at `now`: with SCENE CLOCK the clock starts again.
///
/// # Safety
/// `p` is from `ld_dm2000_automix_create` (or null).
#[no_mangle]
pub unsafe extern "C" fn ld_dm2000_automix_scene_recalled(p: *mut LdDm2000Automix, now: f64) {
    if let Some(p) = p.as_mut() {
        p.am.scene_recalled(now);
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

/// The clock, in seconds since the run started.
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
            ld_dm2000_automix_press(p, Key::Rec as i32, 0.0);
            assert!(!tick(p, 0.0, &mut faders, &mut ons));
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
