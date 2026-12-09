//! C ABI for a PRO2's events, crossfades, crossfade groups and safe scene
//! (`livedaw_session::pro2_events`, `pro2_scenes::recall_safe`), its Show Editor
//! (`pro2_editor`) and its user library (`pro2_presets`). Message thread only. Mirrored in `include/livedaw_engine.h`.
//!
//! A scene argument is a scene's index; -1 is the cue list's GLOBAL CROSSFADE AND EVENTS scene.

use super::guard;
use crate::session::{str_arg, LdShow, LdString, LdStripRef};
use livedaw_engine::Engine;
use livedaw_session::pro2_editor::{self as editor, Source};
use livedaw_session::pro2_events::{self as ev, Crossfade, Gpio, Member, MidiSpec, Pro2Event};
use livedaw_session::pro2_presets::{Label, Library, StoreError};
use std::time::Instant;

unsafe fn show<'a>(s: *mut LdShow) -> Option<&'a mut LdShow> {
    s.as_mut()
}

unsafe fn eng<'a>(e: *const Engine) -> Option<&'a Engine> {
    e.as_ref()
}

/// A MIDI message of an event (`MidiSpec`): IO box (0 any) and channel (0 any) for one coming in.
#[repr(C)]
#[derive(Clone, Copy, Default, Debug, PartialEq)]
pub struct LdPro2Midi {
    pub io: i32,
    pub channel: i32,
    pub msg: i32,
    pub data1: i32,
    pub data2: i32,
    pub enable1: i32,
    pub enable2: i32,
}

impl From<MidiSpec> for LdPro2Midi {
    fn from(m: MidiSpec) -> Self {
        Self {
            io: m.io,
            channel: m.channel,
            msg: m.msg,
            data1: m.data[0],
            data2: m.data[1],
            enable1: m.enable[0] as i32,
            enable2: m.enable[1] as i32,
        }
    }
}

impl LdPro2Midi {
    fn to_spec(self) -> MidiSpec {
        MidiSpec {
            io: self.io,
            channel: self.channel,
            msg: self.msg,
            data: [self.data1, self.data2],
            enable: [self.enable1 != 0, self.enable2 != 0],
        }
    }
}

/// An event's settings but its name and notes (`Pro2Event`).
#[repr(C)]
#[derive(Clone, Copy, Default, Debug, PartialEq)]
pub struct LdPro2Event {
    pub disabled: i32,
    pub incoming: i32,
    pub when: i32,
    pub offset_ms: i32,
    pub action: i32,
    pub trigger: LdPro2Midi,
    pub midi: LdPro2Midi,
    pub gpio_io: i32,
    pub gpio_closure: i32,
    pub gpio_high: i32,
    pub jump: i32,
    pub xf_group: i32,
    pub xf_param: i32,
    pub xf_down_ms: i32,
    pub xf_up_ms: i32,
    pub xf_down_travel: i32,
    pub xf_down_time: i32,
    pub xf_up_travel: i32,
    pub xf_up_time: i32,
}

impl From<&Pro2Event> for LdPro2Event {
    fn from(e: &Pro2Event) -> Self {
        Self {
            disabled: e.disabled as i32,
            incoming: e.incoming as i32,
            when: e.when,
            offset_ms: e.offset_ms,
            action: e.action,
            trigger: e.trigger.into(),
            midi: e.midi.into(),
            gpio_io: e.gpio.io,
            gpio_closure: e.gpio.closure,
            gpio_high: e.gpio.high as i32,
            jump: e.jump,
            xf_group: e.xfade.group,
            xf_param: e.xfade.param,
            xf_down_ms: e.xfade.down_ms,
            xf_up_ms: e.xfade.up_ms,
            xf_down_travel: e.xfade.down[0],
            xf_down_time: e.xfade.down[1],
            xf_up_travel: e.xfade.up[0],
            xf_up_time: e.xfade.up[1],
        }
    }
}

impl LdPro2Event {
    /// Onto `e`, keeping its name and notes.
    fn apply(&self, e: &mut Pro2Event) {
        e.disabled = self.disabled != 0;
        e.incoming = self.incoming != 0;
        e.when = self.when;
        e.offset_ms = self.offset_ms;
        e.action = self.action;
        e.trigger = self.trigger.to_spec();
        e.midi = self.midi.to_spec();
        e.gpio = Gpio { io: self.gpio_io, closure: self.gpio_closure, high: self.gpio_high != 0 };
        e.jump = self.jump;
        e.xfade = Crossfade {
            group: self.xf_group,
            param: self.xf_param,
            down_ms: self.xf_down_ms,
            up_ms: self.xf_up_ms,
            down: [self.xf_down_travel, self.xf_down_time],
            up: [self.xf_up_travel, self.xf_up_time],
        };
    }
}

/// The crossfade the Automation screen's graph shows.
#[repr(C)]
#[derive(Clone, Copy, Default, Debug)]
pub struct LdPro2Progress {
    /// How far through its time, 0-1.
    pub elapsed: f32,
    /// % of travel and of time, as fractions.
    pub travel: f32,
    pub time: f32,
    /// Its time, ms.
    pub ms: f32,
    /// 1: up (the fade up time), 0: down.
    pub up: i32,
}

/// How many events scene `scene` has (-1: no such scene).
#[no_mangle]
pub unsafe extern "C" fn ld_show_pro2_event_count(s: *mut LdShow, scene: i32) -> i32 {
    show(s).and_then(|s| ev::events(&s.show, scene)).map_or(-1, |l| l.len() as i32)
}

#[no_mangle]
pub unsafe extern "C" fn ld_show_pro2_event(s: *mut LdShow, scene: i32, i: i32, out: *mut LdPro2Event) -> bool {
    let (Some(s), Ok(i)) = (show(s), usize::try_from(i)) else { return false };
    match (ev::event(&s.show, scene, i), out.as_mut()) {
        (Some(e), Some(out)) => {
            *out = e.into();
            true
        }
        _ => false,
    }
}

/// The Edit Event window's settings (live), but the name and notes.
#[no_mangle]
pub unsafe extern "C" fn ld_show_pro2_set_event(s: *mut LdShow, scene: i32, i: i32, e: *const LdPro2Event) -> bool {
    let (Some(s), Ok(i), Some(x)) = (show(s), usize::try_from(i), e.as_ref()) else { return false };
    let Some(mut event) = ev::event(&s.show, scene, i).cloned() else { return false };
    x.apply(&mut event);
    guard(false, || ev::set(&mut s.show, scene, i, event))
}

/// An event's name (which 0) or notes (which 1).
#[no_mangle]
pub unsafe extern "C" fn ld_show_pro2_event_text(s: *mut LdShow, scene: i32, i: i32, which: i32) -> *mut LdString {
    let text = match (show(s), usize::try_from(i)) {
        (Some(s), Ok(i)) => ev::event(&s.show, scene, i).map(|e| if which == 1 { e.notes.clone() } else { e.name.clone() }),
        _ => None,
    };
    LdString::new(text.unwrap_or_default())
}

#[no_mangle]
pub unsafe extern "C" fn ld_show_pro2_set_event_text(
    s: *mut LdShow,
    scene: i32,
    i: i32,
    which: i32,
    utf8: *const u8,
    len: usize,
) -> bool {
    let (Some(s), Ok(i)) = (show(s), usize::try_from(i)) else { return false };
    let Some(mut event) = ev::event(&s.show, scene, i).cloned() else { return false };
    let text = str_arg(utf8, len).into_owned();
    if which == 1 {
        event.notes = text;
    } else {
        event.name = text;
    }
    ev::set(&mut s.show, scene, i, event)
}

/// ADD MIDI / GPIO / INTERNAL / CROSSFADE (kind 0-3): the new event's place, or -1.
#[no_mangle]
pub unsafe extern "C" fn ld_show_pro2_add_event(s: *mut LdShow, scene: i32, kind: i32) -> i32 {
    show(s).and_then(|s| ev::add(&mut s.show, scene, kind)).map_or(-1, |i| i as i32)
}

/// On an event: op 0 delete, 1 copy, 2 paste at the end of the scene's (returns its place), 3 TEST
/// EVENT (outgoing MIDI or GPIO only). -1: it couldn't.
#[no_mangle]
pub unsafe extern "C" fn ld_show_pro2_event_op(s: *mut LdShow, scene: i32, op: i32, i: i32) -> i32 {
    let Some(s) = show(s) else { return -1 };
    let i = usize::try_from(i).unwrap_or(usize::MAX);
    let ok = |b: bool| if b { 0 } else { -1 };
    guard(-1, || match op {
        0 => ok(ev::remove(&mut s.show, scene, i)),
        1 => ok(ev::copy(&mut s.show, scene, i)),
        2 => ev::paste(&mut s.show, scene).map_or(-1, |i| i as i32),
        3 => ok(ev::test_event(&mut s.show, scene, i)),
        _ => -1,
    })
}

#[no_mangle]
pub unsafe extern "C" fn ld_show_pro2_has_copied_event(s: *mut LdShow) -> bool {
    show(s).is_some_and(|s| s.show.pro2.events.copied.is_some())
}

/// A scene's lock: set 0 / 1, or -1 to ask; whether it is locked.
#[no_mangle]
pub unsafe extern "C" fn ld_show_pro2_lock(s: *mut LdShow, scene: i32, set: i32) -> bool {
    let Some(s) = show(s) else { return false };
    if set >= 0 {
        ev::set_lock(&mut s.show, scene, set != 0);
    }
    s.show.scene(scene).is_some_and(|x| x.pro2_events.lock)
}

// ---- crossfade groups ------------------------------------------------------------------------

#[no_mangle]
pub unsafe extern "C" fn ld_show_pro2_xfade_groups(s: *mut LdShow) -> i32 {
    show(s).map_or(0, |s| s.show.pro2.events.groups.len() as i32)
}

#[no_mangle]
pub unsafe extern "C" fn ld_show_pro2_xfade_group_name(s: *mut LdShow, g: i32) -> *mut LdString {
    let name = show(s).and_then(|s| s.show.pro2.events.groups.get(usize::try_from(g).ok()?).map(|x| x.name.clone()));
    LdString::new(name.unwrap_or_default())
}

/// The Crossfade Groups screen's New (op 0: returns the new group), Rename (1) and Delete (2: not
/// the example group). -1: it couldn't.
#[no_mangle]
pub unsafe extern "C" fn ld_show_pro2_xfade_group_op(s: *mut LdShow, op: i32, g: i32, utf8: *const u8, len: usize) -> i32 {
    let Some(s) = show(s) else { return -1 };
    let name = str_arg(utf8, len).into_owned();
    let g = usize::try_from(g).unwrap_or(usize::MAX);
    let ok = |b: bool| if b { 0 } else { -1 };
    guard(-1, || match op {
        0 => s.show.pro2.events.add_group(&name) as i32,
        1 => ok(s.show.pro2.events.rename_group(g, &name)),
        2 => ok(ev::remove_group(&mut s.show, g)),
        _ => -1,
    })
}

fn member(strip: LdStripRef, vca: i32) -> Member {
    if vca >= 0 {
        Member::Vca(vca as usize)
    } else {
        Member::Strip(strip.to_ref())
    }
}

/// Whether a strip (vca -1) or VCA `vca` (0-based) is in group `g`.
#[no_mangle]
pub unsafe extern "C" fn ld_show_pro2_xfade_member(
    s: *mut LdShow,
    e: *const Engine,
    g: i32,
    strip: LdStripRef,
    vca: i32,
) -> bool {
    let (Some(s), Some(e)) = (show(s), eng(e)) else { return false };
    let m = member(strip, vca);
    let Some(grp) = usize::try_from(g).ok().and_then(|g| s.show.pro2.events.groups.get(g)) else { return false };
    guard(false, || grp.members(e).contains(&m))
}

/// ADD (on) or REMOVE of a strip (vca -1) or a VCA; false: no change.
#[no_mangle]
pub unsafe extern "C" fn ld_show_pro2_set_xfade_member(
    s: *mut LdShow,
    e: *const Engine,
    g: i32,
    strip: LdStripRef,
    vca: i32,
    on: bool,
) -> bool {
    let (Some(s), Some(e), Ok(g)) = (show(s), eng(e), usize::try_from(g)) else { return false };
    guard(false, || s.show.pro2.events.set_member(e, g, member(strip, vca), on))
}

/// ALL (on) or NONE: every source in group `g`, or none.
#[no_mangle]
pub unsafe extern "C" fn ld_show_pro2_set_xfade_all(s: *mut LdShow, e: *const Engine, g: i32, on: bool) -> bool {
    let (Some(s), Some(e), Ok(g)) = (show(s), eng(e), usize::try_from(g)) else { return false };
    let Some(grp) = s.show.pro2.events.groups.get_mut(g) else { return false };
    grp.members = Some(if on { ev::sources(e) } else { Vec::new() });
    true
}

// ---- what runs -------------------------------------------------------------------------------

/// Whether events wait, crossfades run or recalls are due: the show's timer keeps ticking.
#[no_mangle]
pub unsafe extern "C" fn ld_show_pro2_busy(s: *mut LdShow) -> bool {
    show(s).is_some_and(|s| s.show.pro2.events.is_busy())
}

/// The next LAST (2), NEXT (3), NOW (4) or Jump (5, with the scene's index in `scene`) an event
/// asks for; false: none.
#[no_mangle]
pub unsafe extern "C" fn ld_show_pro2_next_recall(s: *mut LdShow, action: *mut i32, scene: *mut i32) -> bool {
    let Some(s) = show(s) else { return false };
    let Some((a, i)) = s.show.pro2.events.next_recall() else { return false };
    if let Some(x) = action.as_mut() {
        *x = a;
    }
    if let Some(x) = scene.as_mut() {
        *x = i;
    }
    true
}

/// A MIDI message received (no SysEx): the incoming events it triggers; how many.
#[no_mangle]
pub unsafe extern "C" fn ld_show_pro2_midi_in(s: *mut LdShow, e: *const Engine, bytes: *const u8, len: usize) -> i32 {
    let (Some(s), Some(e)) = (show(s), eng(e)) else { return 0 };
    if bytes.is_null() || len == 0 {
        return 0;
    }
    let bytes = std::slice::from_raw_parts(bytes, len);
    guard(0, || ev::midi_in(&mut s.show, e, bytes, Instant::now()) as i32)
}

/// During a crossfade: key 0 CANCEL (pauses; again: ends it), 1 NOW (goes on), 2 OK (to its end).
/// False: the key does nothing to a crossfade now.
#[no_mangle]
pub unsafe extern "C" fn ld_show_pro2_xfade_key(s: *mut LdShow, e: *const Engine, key: i32) -> bool {
    let (Some(s), Some(e)) = (show(s), eng(e)) else { return false };
    let x = &mut s.show.pro2.events;
    guard(false, || match key {
        0 => x.press_cancel(Instant::now()),
        1 => x.press_now(Instant::now()),
        2 => x.press_ok(e),
        _ => false,
    })
}

/// 0 no crossfade under way, 1 running, 2 paused.
#[no_mangle]
pub unsafe extern "C" fn ld_show_pro2_xfade_state(s: *mut LdShow) -> i32 {
    show(s).map_or(0, |s| s.show.pro2.events.xfade_state())
}

#[no_mangle]
pub unsafe extern "C" fn ld_show_pro2_xfade_progress(s: *mut LdShow, out: *mut LdPro2Progress) -> bool {
    let (Some(s), Some(out)) = (show(s), out.as_mut()) else { return false };
    match s.show.pro2.events.progress(Instant::now()) {
        Some(p) => {
            *out = LdPro2Progress { elapsed: p.elapsed, travel: p.travel, time: p.time, ms: p.ms, up: p.up as i32 };
            true
        }
        None => false,
    }
}

/// The events waiting for their time offset, up to `capacity`: each one's scene number (-1:
/// GLOBAL), place, ms to go and its offset. How many wait.
#[no_mangle]
pub unsafe extern "C" fn ld_show_pro2_waiting(
    s: *mut LdShow,
    numbers: *mut i32,
    events: *mut i32,
    left_ms: *mut i32,
    total_ms: *mut i32,
    capacity: i32,
) -> i32 {
    let Some(s) = show(s) else { return 0 };
    let list = s.show.pro2.events.waiting(Instant::now());
    for (i, (n, k, left, total)) in list.iter().take(capacity.max(0) as usize).enumerate() {
        let put = |p: *mut i32, v: i32| {
            if !p.is_null() {
                *p.add(i) = v;
            }
        };
        put(numbers, n.unwrap_or(-1));
        put(events, *k as i32);
        put(left_ms, (*left).min(i32::MAX as u32) as i32);
        put(total_ms, (*total).min(i32::MAX as u32) as i32);
    }
    list.len() as i32
}

/// The last Notes event that came: its name and notes; false: none (or cleared).
#[no_mangle]
pub unsafe extern "C" fn ld_show_pro2_notes(s: *mut LdShow, name: *mut *mut LdString, notes: *mut *mut LdString) -> bool {
    let Some((n, t)) = show(s).and_then(|s| s.show.pro2.events.notes.clone()) else { return false };
    if let Some(p) = name.as_mut() {
        *p = LdString::new(n);
    }
    if let Some(p) = notes.as_mut() {
        *p = LdString::new(t);
    }
    true
}

#[no_mangle]
pub unsafe extern "C" fn ld_show_pro2_clear_notes(s: *mut LdShow) {
    if let Some(s) = show(s) {
        s.show.pro2.events.notes = None;
    }
}

/// A GPIO closure as the events left it: 1 high, 0 low, -1 never set.
#[no_mangle]
pub unsafe extern "C" fn ld_show_pro2_gpio(s: *mut LdShow, io: i32, closure: i32) -> i32 {
    show(s).and_then(|s| s.show.pro2.events.gpio.get(&(io, closure)).copied()).map_or(-1, |h| h as i32)
}

/// The safe scene (scene 0) recalled.
#[no_mangle]
pub unsafe extern "C" fn ld_show_pro2_recall_safe(s: *mut LdShow, e: *const Engine) -> bool {
    let (Some(s), Some(e)) = (show(s), eng(e)) else { return false };
    guard(false, || {
        livedaw_session::pro2_scenes::recall_safe(&mut s.show, e, &mut s.bridge);
        true
    })
}

/// Whether the safe scene was the last recalled.
#[no_mangle]
pub unsafe extern "C" fn ld_show_pro2_safe_scene(s: *mut LdShow) -> bool {
    show(s).is_some_and(|s| s.show.pro2.safe_scene)
}

/// An event's outgoing MIDI message as hex text ("C2 05").
#[no_mangle]
pub unsafe extern "C" fn ld_pro2_midi_text(m: *const LdPro2Midi) -> *mut LdString {
    LdString::new(m.as_ref().map(|m| m.to_spec().text()).unwrap_or_default())
}

/// A Show Editor source (`pro2_editor::Source`): kind 0 a strip, 1 an output's GEQ, 2 an effects
/// unit, 3 a VCA; `strip` for 0 and 1, `index` (0-based) for 2 and 3.
#[repr(C)]
#[derive(Clone, Copy, Default)]
pub struct LdPro2Source {
    pub kind: i32,
    pub strip: LdStripRef,
    pub index: i32,
}

impl LdPro2Source {
    fn to_source(self) -> Option<Source> {
        let index = usize::try_from(self.index).ok();
        match self.kind {
            0 => Some(Source::Strip(self.strip.to_ref())),
            1 => Some(Source::Geq(self.strip.to_ref())),
            2 => index.map(Source::Fx),
            3 => index.map(Source::Vca),
            _ => None,
        }
    }
}

/// PASTE TO SCENES: `parts` (kPro2Edit*) of the sources, as they are now, into the scenes (indices).
/// How many scenes took something.
#[no_mangle]
pub unsafe extern "C" fn ld_show_pro2_editor_paste(
    s: *mut LdShow,
    e: *const Engine,
    sources: *const LdPro2Source,
    count: i32,
    parts: i32,
    scenes: *const i32,
    scene_count: i32,
) -> i32 {
    let (Some(s), Some(e)) = (show(s), eng(e)) else { return 0 };
    let sources: Vec<Source> = match (sources.is_null(), usize::try_from(count)) {
        (false, Ok(n)) => std::slice::from_raw_parts(sources, n).iter().filter_map(|x| x.to_source()).collect(),
        _ => Vec::new(),
    };
    let scenes: &[i32] = match (scenes.is_null(), usize::try_from(scene_count)) {
        (false, Ok(n)) => std::slice::from_raw_parts(scenes, n),
        _ => &[],
    };
    guard(0, || editor::paste(&mut s.show, e, &mut s.bridge, &sources, parts, scenes) as i32)
}

/// The Show Editor's sections (kPro2Edit*) a strip of this kind (StripKind) has.
#[no_mangle]
pub extern "C" fn ld_pro2_editor_parts(kind: i32) -> i32 {
    livedaw_engine::StripKind::from_i32(kind).map_or(0, editor::parts_of)
}

// ---- the user library (presets) -------------------------------------------------------------

unsafe fn lib<'a>(l: *mut Library) -> Option<&'a mut Library> {
    l.as_mut()
}

unsafe fn write_error(out: *mut *mut LdString, s: String) {
    if let Some(out) = out.as_mut() {
        *out = LdString::new(s);
    }
}

/// A new, empty preset library. Free with ld_pro2_library_free.
#[no_mangle]
pub unsafe extern "C" fn ld_pro2_library_new(
    name: *const u8,
    name_len: usize,
    author: *const u8,
    author_len: usize,
) -> *mut Library {
    Box::into_raw(Box::new(Library::new(&str_arg(name, name_len), &str_arg(author, author_len))))
}

#[no_mangle]
pub unsafe extern "C" fn ld_pro2_library_free(l: *mut Library) {
    if !l.is_null() {
        drop(Box::from_raw(l));
    }
}

/// A library file (null with `error`).
#[no_mangle]
pub unsafe extern "C" fn ld_pro2_library_load(path: *const u8, len: usize, error: *mut *mut LdString) -> *mut Library {
    let path = str_arg(path, len).into_owned();
    match guard(Err("Load failed".to_owned()), || Library::load(std::path::Path::new(&path))) {
        Ok(l) => Box::into_raw(Box::new(l)),
        Err(m) => {
            write_error(error, m);
            std::ptr::null_mut()
        }
    }
}

/// SAVE or Save As: to the file (false with `error`).
#[no_mangle]
pub unsafe extern "C" fn ld_pro2_library_save(l: *mut Library, path: *const u8, len: usize, error: *mut *mut LdString) -> bool {
    let Some(l) = lib(l) else { return false };
    let path = str_arg(path, len).into_owned();
    match guard(Err("Save failed".to_owned()), || l.save(std::path::Path::new(&path))) {
        Ok(()) => true,
        Err(m) => {
            write_error(error, m);
            false
        }
    }
}

/// Import: every preset of `other` into `l`; how many.
#[no_mangle]
pub unsafe extern "C" fn ld_pro2_library_import(l: *mut Library, other: *const Library) -> i32 {
    match (lib(l), other.as_ref()) {
        (Some(l), Some(o)) => l.import(o) as i32,
        _ => 0,
    }
}

/// The library's name (0) or author (1).
#[no_mangle]
pub unsafe extern "C" fn ld_pro2_library_text(l: *mut Library, which: i32) -> *mut LdString {
    LdString::new(lib(l).map(|l| if which == 0 { l.name.clone() } else { l.author.clone() }).unwrap_or_default())
}

/// Changed since it was saved.
#[no_mangle]
pub unsafe extern "C" fn ld_pro2_library_dirty(l: *mut Library) -> bool {
    lib(l).is_some_and(|l| l.dirty)
}

#[no_mangle]
pub unsafe extern "C" fn ld_pro2_library_count(l: *mut Library) -> i32 {
    lib(l).map_or(0, |l| l.presets.len() as i32)
}

/// A preset's kind (kPro2Preset*), channel type and areas (a channel preset's). False: none.
#[no_mangle]
pub unsafe extern "C" fn ld_pro2_preset_kind(l: *mut Library, i: i32, strip: *mut i32, areas: *mut i32) -> i32 {
    let Some(p) = lib(l).and_then(|l| l.presets.get(usize::try_from(i).ok()?)) else { return -1 };
    if let Some(s) = strip.as_mut() {
        *s = p.strip;
    }
    if let Some(a) = areas.as_mut() {
        *a = p.areas;
    }
    p.kind
}

/// A preset's type (0), name (1), notes (2), author (3) or time (4).
#[no_mangle]
pub unsafe extern "C" fn ld_pro2_preset_text(l: *mut Library, i: i32, which: i32) -> *mut LdString {
    let text = lib(l).and_then(|l| l.presets.get(usize::try_from(i).ok()?)).map(|p| match which {
        0 => p.type_text(),
        1 => p.name.clone(),
        2 => p.notes.clone(),
        3 => p.author.clone(),
        _ => p.time.clone(),
    });
    LdString::new(text.unwrap_or_default())
}

#[no_mangle]
pub unsafe extern "C" fn ld_pro2_library_delete(l: *mut Library, i: i32) -> bool {
    match (lib(l), usize::try_from(i)) {
        (Some(l), Ok(i)) => l.delete(i),
        _ => false,
    }
}

/// STORE PRESET: of kind (kPro2Preset*) from the channel `strip` (its `areas`; a GEQ's output), the
/// effects unit `unit` (0-based), or the scope screen `unit` (0 Recall Scope, 1 Store Scope). `text`
/// holds name, notes, author and time, each `lens` long. The preset's place; -1 nothing to store,
/// -2 one of that type has the name (store again with overwrite).
#[no_mangle]
pub unsafe extern "C" fn ld_pro2_preset_store(
    l: *mut Library,
    s: *mut LdShow,
    e: *const Engine,
    kind: i32,
    strip: LdStripRef,
    areas: i32,
    unit: i32,
    text: *const *const u8,
    lens: *const usize,
    overwrite: bool,
) -> i32 {
    use livedaw_session::pro2_presets::kind as k;
    let (Some(l), Some(s), Some(e)) = (lib(l), show(s), eng(e)) else { return -1 };
    let arg = |n: usize| {
        if text.is_null() || lens.is_null() {
            String::new()
        } else {
            str_arg(*text.add(n), *lens.add(n)).into_owned()
        }
    };
    let (name, notes, author, time) = (arg(0), arg(1), arg(2), arg(3));
    let label = Label { name: &name, notes: &notes, author: &author, time: &time };
    let r = guard(Err(StoreError::Nothing), || match kind {
        k::CHANNEL => l.store_channel(e, &strip.to_ref(), areas, label, overwrite),
        k::GEQ => l.store_geq(e, &strip.to_ref(), label, overwrite),
        k::EFFECT => l.store_effect(e, &mut s.bridge, usize::try_from(unit).unwrap_or(usize::MAX), label, overwrite),
        k::SCOPE => {
            let scope = if unit == 1 { s.show.pro2.store_scope.clone() } else { s.show.pro2.recall_scope.clone() };
            l.store_scope(&scope, label, overwrite)
        }
        _ => Err(StoreError::Nothing),
    });
    match r {
        Ok(i) => i as i32,
        Err(StoreError::Exists) => -2,
        Err(StoreError::Nothing) => -1,
    }
}

/// LOAD PRESET: preset `i` onto the channel `strip`, into effects unit `unit`, or into scope screen
/// `unit` (0 Recall Scope, 1 Store Scope), by its kind. Whether it went.
#[no_mangle]
pub unsafe extern "C" fn ld_pro2_preset_load(
    l: *mut Library,
    s: *mut LdShow,
    e: *const Engine,
    i: i32,
    strip: LdStripRef,
    unit: i32,
) -> bool {
    use livedaw_session::pro2_presets::kind as k;
    let (Some(l), Some(s), Some(e), Ok(i)) = (lib(l), show(s), eng(e), usize::try_from(i)) else { return false };
    let Some(kind) = l.presets.get(i).map(|p| p.kind) else { return false };
    guard(false, || match kind {
        k::CHANNEL => l.load_channel(i, e, &strip.to_ref()),
        k::GEQ => l.load_geq(i, e, &strip.to_ref()),
        k::EFFECT => usize::try_from(unit).is_ok_and(|u| l.load_effect(i, e, &mut s.bridge, u).is_ok()),
        _ => match l.load_scope(i) {
            Some(scope) => {
                if unit == 1 {
                    s.show.pro2.store_scope = scope;
                } else {
                    s.show.pro2.recall_scope = scope;
                }
                true
            }
            None => false,
        },
    })
}

#[cfg(test)]
mod tests {
    use super::*;
    use livedaw_session::pro2_events::kind;

    #[test]
    fn an_event_crosses_the_c_abi_and_back() {
        let mut e = Pro2Event::new(kind::XFADE);
        e.offset_ms = 250;
        e.incoming = true;
        e.trigger = MidiSpec { io: 3, channel: 0, msg: 4, data: [7, 9], enable: [true, true] };
        e.xfade = Crossfade { group: 1, param: 2, down_ms: 300, up_ms: 400, down: [80, 20], up: [10, 90] };
        let c = LdPro2Event::from(&e);
        let mut back = Pro2Event::new(kind::MIDI);
        back.name = e.name.clone();
        c.apply(&mut back);
        assert_eq!(back, e);
    }

    #[test]
    fn the_structs_match_the_header() {
        assert_eq!(std::mem::size_of::<LdPro2Midi>(), 28);
        assert_eq!(std::mem::size_of::<LdPro2Event>(), 124);
        assert_eq!(std::mem::offset_of!(LdPro2Event, trigger), 20);
        assert_eq!(std::mem::offset_of!(LdPro2Event, gpio_io), 76);
        assert_eq!(std::mem::size_of::<LdPro2Progress>(), 20);
        assert_eq!(std::mem::size_of::<LdPro2Source>(), 16);
    }
}
