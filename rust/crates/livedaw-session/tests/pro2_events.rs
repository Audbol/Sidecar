//! A PRO2's events, crossfades, the scene lock and the safe scene (`livedaw_session::pro2_events`,
//! `pro2_scenes::recall_safe`; Owner's Manual pp.85, 165-168, 185-198).

use livedaw_engine::config::{ConsoleConfig, Counts};
use livedaw_engine::params::StripKind;
use livedaw_engine::pro2::{safe, OFF_DB};
use livedaw_engine::profile::Profile;
use livedaw_engine::Engine;
use livedaw_session::console::NoPlugins;
use livedaw_session::pro2_events::{self as ev, action, kind, param, when, Crossfade, Member, MidiSpec};
use livedaw_session::pro2_scenes::{self, store};
use livedaw_session::{Show, StripRef};
use std::sync::atomic::Ordering::Relaxed;
use std::time::{Duration, Instant};

fn pro2() -> Engine {
    let engine = Engine::new(0);
    engine.configure(&ConsoleConfig { profile: Profile::MidasPro2, counts: Counts::PRO2 });
    engine
}

fn ch_ref(n: i32) -> StripRef {
    StripRef::new(StripKind::Channel, n)
}

fn store_at(show: &mut Show, engine: &Engine, number: i32, name: &str) -> i32 {
    let row = pro2_scenes::rows(show).iter().position(|r| r.number == number).expect("a row");
    pro2_scenes::store(show, engine, &mut NoPlugins, row, store::TO_EMPTY, name, "", false).expect("stored")
}

fn ms(n: u64) -> Duration {
    Duration::from_millis(n)
}

/// Scenes 1.00 (channels 1 and 2 at -10 dB) and 2.00 (channel 1 at 0 dB, channel 2 at -30 dB),
/// and a crossfade group holding channel 1 only.
fn two_scenes(engine: &Engine, show: &mut Show) -> (i32, i32, i32) {
    let (ch1, ch2) = (engine.strip_at(StripKind::Channel, 0).unwrap(), engine.strip_at(StripKind::Channel, 1).unwrap());
    ch1.params.fader_db.store(-10.0);
    ch2.params.fader_db.store(-10.0);
    let a = store_at(show, engine, 100, "A");
    ch1.params.fader_db.store(0.0);
    ch2.params.fader_db.store(-30.0);
    let b = store_at(show, engine, 200, "B");
    let g = show.pro2.events.add_group("Lead");
    assert!(show.pro2.events.set_member(engine, g, Member::Strip(ch_ref(1)), true));
    (a, b, g as i32)
}

fn add_crossfade(show: &mut Show, scene: i32, x: Crossfade, offset_ms: i32) -> usize {
    let i = ev::add(show, scene, kind::XFADE).unwrap();
    let mut e = ev::event(show, scene, i).unwrap().clone();
    e.xfade = x;
    e.offset_ms = offset_ms;
    assert!(ev::set(show, scene, i, e));
    i
}

#[test]
fn a_crossfade_takes_its_groups_faders_to_the_scene_over_the_up_or_down_time() {
    let engine = pro2();
    let mut show = Show::new();
    let (a, b, g) = two_scenes(&engine, &mut show);
    let (ch1, ch2) = (engine.strip_at(StripKind::Channel, 0).unwrap(), engine.strip_at(StripKind::Channel, 1).unwrap());
    add_crossfade(&mut show, b, Crossfade { group: g, up_ms: 1000, down_ms: 2000, ..Crossfade::default() }, 0);
    add_crossfade(&mut show, a, Crossfade { group: g, up_ms: 1000, down_ms: 2000, ..Crossfade::default() }, 0);

    show.recall_scene(&engine, &mut NoPlugins, a);
    show.tick_at(&engine, Instant::now() + ms(2100));
    assert_eq!(ch1.params.fader_db.load(), -10.0, "A's own crossfade, down");
    show.recall_scene(&engine, &mut NoPlugins, b);
    let t0 = Instant::now();
    assert_eq!(ch1.params.fader_db.load(), -10.0, "the crossfade starts where the fader was");
    assert_eq!(ch2.params.fader_db.load(), -30.0, "channel 2 isn't in the group: it goes at once");
    assert_eq!(show.pro2.events.xfade_state(), 1);
    assert!(show.tick_at(&engine, t0 + ms(500)));
    let half = ch1.params.fader_db.load();
    assert!(half > -10.0 && half < 0.0, "half way up: {half}");
    let p = show.pro2.events.progress(t0 + ms(500)).unwrap();
    assert!(p.up && (p.elapsed - 0.5).abs() < 0.1);
    show.tick_at(&engine, t0 + ms(1050));
    assert_eq!(ch1.params.fader_db.load(), 0.0, "up in the up time");
    assert_eq!(show.pro2.events.xfade_state(), 0);

    // Back to A: down, over the down time.
    show.recall_scene(&engine, &mut NoPlugins, a);
    let t1 = Instant::now();
    show.tick_at(&engine, t1 + ms(1050));
    assert!(ch1.params.fader_db.load() > -10.0, "still going down");
    show.tick_at(&engine, t1 + ms(2050));
    assert_eq!(ch1.params.fader_db.load(), -10.0);
    assert!(!show.pro2.events.is_busy());
}

#[test]
fn a_time_offset_holds_the_crossfade_and_a_fader_moved_by_hand_leaves_it() {
    let engine = pro2();
    let mut show = Show::new();
    let (a, b, g) = two_scenes(&engine, &mut show);
    let ch1 = engine.strip_at(StripKind::Channel, 0).unwrap();
    let i = add_crossfade(&mut show, b, Crossfade { group: g, up_ms: 1000, ..Crossfade::default() }, 1000);
    show.recall_scene(&engine, &mut NoPlugins, a);
    show.recall_scene(&engine, &mut NoPlugins, b);
    let t0 = Instant::now();
    let waiting = show.pro2.events.waiting(t0);
    assert_eq!(waiting.len(), 1);
    assert_eq!((waiting[0].0, waiting[0].1), (Some(200), i));
    show.tick_at(&engine, t0 + ms(500));
    assert_eq!(ch1.params.fader_db.load(), -10.0, "the offset hasn't passed");
    show.tick_at(&engine, t0 + ms(1000));
    assert_eq!(show.pro2.events.xfade_state(), 1, "it starts after the offset");
    show.tick_at(&engine, t0 + ms(1500));
    let moving = ch1.params.fader_db.load();
    assert!(moving > -10.0 && moving < 0.0);
    ch1.params.fader_db.store(-40.0); // the engineer takes the fader
    show.tick_at(&engine, t0 + ms(1700));
    assert_eq!(ch1.params.fader_db.load(), -40.0);
    assert_eq!(show.pro2.events.xfade_state(), 0, "it left the crossfade");
}

#[test]
fn cancel_pauses_now_goes_on_ok_ends_and_cancel_again_stops() {
    let engine = pro2();
    let mut show = Show::new();
    let (a, b, g) = two_scenes(&engine, &mut show);
    let ch1 = engine.strip_at(StripKind::Channel, 0).unwrap();
    add_crossfade(&mut show, b, Crossfade { group: g, up_ms: 1000, ..Crossfade::default() }, 0);
    add_crossfade(&mut show, a, Crossfade { group: g, down_ms: 1000, ..Crossfade::default() }, 0);
    show.recall_scene(&engine, &mut NoPlugins, a);
    show.tick_at(&engine, Instant::now() + ms(1100));
    show.recall_scene(&engine, &mut NoPlugins, b);
    let t0 = Instant::now();
    show.tick_at(&engine, t0 + ms(300));
    assert!(show.pro2.events.press_cancel(t0 + ms(300)));
    assert_eq!(show.pro2.events.xfade_state(), 2, "paused");
    let held = ch1.params.fader_db.load();
    show.tick_at(&engine, t0 + ms(800));
    assert_eq!(ch1.params.fader_db.load(), held, "it holds while paused");
    assert!(show.pro2.events.press_now(t0 + ms(800)));
    show.tick_at(&engine, t0 + ms(1200));
    assert!(ch1.params.fader_db.load() < 0.0, "the pause added its time");
    assert!(show.pro2.events.press_ok(&engine));
    assert_eq!(ch1.params.fader_db.load(), 0.0, "OK: at its end");
    assert!(!show.pro2.events.press_ok(&engine), "nothing under way");

    show.recall_scene(&engine, &mut NoPlugins, a);
    let t1 = Instant::now();
    show.tick_at(&engine, t1 + ms(400));
    show.pro2.events.press_cancel(t1 + ms(400));
    let stopped = ch1.params.fader_db.load();
    assert!(show.pro2.events.press_cancel(t1 + ms(500)), "again while paused: cancelled");
    assert_eq!(show.pro2.events.xfade_state(), 0);
    show.tick_at(&engine, t1 + ms(2000));
    assert_eq!(ch1.params.fader_db.load(), stopped, "it stays where it stopped");
}

#[test]
fn a_mute_crossfade_mutes_at_the_end_of_the_down_time_and_unmutes_at_the_start() {
    let engine = pro2();
    let mut show = Show::new();
    let ch1 = engine.strip_at(StripKind::Channel, 0).unwrap();
    ch1.params.mute.store(false, Relaxed);
    let a = store_at(&mut show, &engine, 100, "open");
    ch1.params.mute.store(true, Relaxed);
    let b = store_at(&mut show, &engine, 200, "muted");
    let g = show.pro2.events.add_group("one") as i32;
    show.pro2.events.set_member(&engine, g as usize, Member::Strip(ch_ref(1)), true);
    let x = Crossfade { group: g, param: param::MUTE, down_ms: 2000, up_ms: 2000, ..Crossfade::default() };
    add_crossfade(&mut show, a, x, 0);
    add_crossfade(&mut show, b, x, 0);
    show.recall_scene(&engine, &mut NoPlugins, a);
    assert!(!ch1.params.mute.load(Relaxed), "up: off as it starts");
    show.recall_scene(&engine, &mut NoPlugins, b);
    let t0 = Instant::now();
    assert!(!ch1.params.mute.load(Relaxed));
    show.tick_at(&engine, t0 + ms(1500));
    assert!(!ch1.params.mute.load(Relaxed), "down: still open");
    show.tick_at(&engine, t0 + ms(2050));
    assert!(ch1.params.mute.load(Relaxed), "on at the end");
}

#[test]
fn a_scenes_crossfade_overrides_a_global_one_and_vcas_crossfade_too() {
    let engine = pro2();
    let mut show = Show::new();
    let (ch1, ch2) = (engine.strip_at(StripKind::Channel, 0).unwrap(), engine.strip_at(StripKind::Channel, 1).unwrap());
    let vca = &engine.controls.dcas[0];
    ch1.params.fader_db.store(-20.0);
    ch2.params.fader_db.store(-20.0);
    vca.fader_db.store(-20.0);
    let a = store_at(&mut show, &engine, 100, "A");
    ch1.params.fader_db.store(0.0);
    ch2.params.fader_db.store(0.0);
    vca.fader_db.store(0.0);
    let b = store_at(&mut show, &engine, 200, "B");
    let g = show.pro2.events.add_group("lead") as i32;
    show.pro2.events.set_member(&engine, g as usize, Member::Strip(ch_ref(1)), true);
    // GLOBAL: the example group (everything), up in 4 s; scene B: channel 1, up in 1 s.
    add_crossfade(&mut show, -1, Crossfade { group: 0, up_ms: 4000, ..Crossfade::default() }, 0);
    add_crossfade(&mut show, b, Crossfade { group: g, up_ms: 1000, ..Crossfade::default() }, 0);
    show.recall_scene(&engine, &mut NoPlugins, a);
    let t = Instant::now();
    show.tick_at(&engine, t + ms(4100));
    show.recall_scene(&engine, &mut NoPlugins, b);
    let t0 = Instant::now();
    assert_eq!((ch1.params.fader_db.load(), ch2.params.fader_db.load(), vca.fader_db.load()), (-20.0, -20.0, -20.0));
    show.tick_at(&engine, t0 + ms(1050));
    assert_eq!(ch1.params.fader_db.load(), 0.0, "the scene's own: 1 s");
    assert!(ch2.params.fader_db.load() < 0.0, "the global one: 4 s");
    assert!(vca.fader_db.load() < 0.0, "a VCA's level crossfades too");
    show.tick_at(&engine, t0 + ms(4050));
    assert_eq!((ch2.params.fader_db.load(), vca.fader_db.load()), (0.0, 0.0));
}

#[test]
fn a_locked_scenes_events_and_crossfades_are_held() {
    let engine = pro2();
    let mut show = Show::new();
    let (a, b, g) = two_scenes(&engine, &mut show);
    let ch1 = engine.strip_at(StripKind::Channel, 0).unwrap();
    add_crossfade(&mut show, b, Crossfade { group: g, up_ms: 1000, ..Crossfade::default() }, 0);
    assert!(ev::set_lock(&mut show, b, true));
    show.recall_scene(&engine, &mut NoPlugins, a);
    show.recall_scene(&engine, &mut NoPlugins, b);
    assert_eq!(ch1.params.fader_db.load(), 0.0, "locked: no crossfade, the scene's level at once");
    assert!(!show.pro2.events.is_busy());
    // Locking ends what waits.
    ev::set_lock(&mut show, b, false);
    let i = 0;
    let mut e = ev::event(&show, b, i).unwrap().clone();
    e.offset_ms = 5000;
    ev::set(&mut show, b, i, e);
    show.recall_scene(&engine, &mut NoPlugins, a);
    show.recall_scene(&engine, &mut NoPlugins, b);
    assert_eq!(show.pro2.events.waiting(Instant::now()).len(), 1);
    ev::set_lock(&mut show, b, true);
    assert!(show.pro2.events.waiting(Instant::now()).is_empty());
    assert_eq!(ch1.params.fader_db.load(), -10.0, "where it was held");
    // Saved with the show: the lock, the events, the global ones, the groups.
    ev::add(&mut show, -1, kind::MIDI);
    let xml = show.to_xml(&engine, &mut NoPlugins);
    let mut other = Show::new();
    other.load_from_xml(&engine, &mut NoPlugins, &xml, true).unwrap();
    assert!(other.scene(b).unwrap().pro2_events.lock);
    assert_eq!(other.scene(b).unwrap().pro2_events, show.scene(b).unwrap().pro2_events);
    assert_eq!(other.pro2.events.global, show.pro2.events.global);
    assert_eq!(other.pro2.events.groups, show.pro2.events.groups);
}

#[test]
fn entry_exit_and_recall_trigger_midi_notes_and_the_internal_recalls() {
    let engine = pro2();
    let mut show = Show::new();
    let (a, b, _) = two_scenes(&engine, &mut show);
    let c = store_at(&mut show, &engine, 300, "C");
    show.take_pending_midi();
    // A's exit sends a program change; B's entry shows notes; B's recall (NOW on B) goes NEXT
    // after half a second; C's entry jumps to 1.00.
    let i = ev::add(&mut show, a, kind::MIDI).unwrap();
    let mut e = ev::event(&show, a, i).unwrap().clone();
    e.when = when::EXIT;
    e.midi = MidiSpec { io: 1, channel: 2, msg: livedaw_session::pro2_events::msg::PROGRAM, data: [7, 0], enable: [true, true] };
    ev::set(&mut show, a, i, e);
    let i = ev::add(&mut show, b, kind::INTERNAL).unwrap();
    let mut e = ev::event(&show, b, i).unwrap().clone();
    e.notes = "Cue the band".into();
    ev::set(&mut show, b, i, e);
    let i = ev::add(&mut show, b, kind::INTERNAL).unwrap();
    let mut e = ev::event(&show, b, i).unwrap().clone();
    e.action = action::NEXT;
    e.when = when::RECALL;
    e.offset_ms = 500;
    ev::set(&mut show, b, i, e);
    let i = ev::add(&mut show, c, kind::INTERNAL).unwrap();
    let mut e = ev::event(&show, c, i).unwrap().clone();
    e.action = action::JUMP;
    e.jump = 100;
    ev::set(&mut show, c, i, e);

    show.recall_scene(&engine, &mut NoPlugins, a);
    assert!(show.take_pending_midi().is_empty(), "entering A: its exit event waits");
    show.recall_scene(&engine, &mut NoPlugins, b);
    assert_eq!(show.take_pending_midi(), vec!["C1 07".to_owned()], "leaving A");
    assert_eq!(show.pro2.events.notes.clone().map(|n| n.1), Some("Cue the band".to_owned()));
    assert!(!show.pro2.events.is_busy(), "B's NEXT waits for a recall of B");
    show.recall_scene(&engine, &mut NoPlugins, b);
    let t0 = Instant::now();
    assert!(show.pro2.events.take_recalls().is_empty());
    show.tick_at(&engine, t0 + ms(600));
    assert_eq!(show.pro2.events.take_recalls(), vec![(action::NEXT, -1)]);
    show.recall_scene(&engine, &mut NoPlugins, c);
    assert_eq!(show.pro2.events.take_recalls(), vec![(action::JUMP, a)]);

    // Disable Event: missed out in a rehearsal only.
    let mut e = ev::event(&show, c, 0).unwrap().clone();
    e.disabled = true;
    ev::set(&mut show, c, 0, e);
    show.recall_scene(&engine, &mut NoPlugins, b);
    show.recall_scene(&engine, &mut NoPlugins, c);
    assert_eq!(show.pro2.events.take_recalls().len(), 1);
    show.pro2.rehearsal = true;
    show.recall_scene(&engine, &mut NoPlugins, b);
    show.recall_scene(&engine, &mut NoPlugins, c);
    assert!(show.pro2.events.take_recalls().is_empty());
    // TEST EVENT sends A's message now.
    assert!(ev::test_event(&mut show, a, 0));
    assert_eq!(show.take_pending_midi(), vec!["C1 07".to_owned()]);
    assert!(!ev::test_event(&mut show, b, 0), "not a MIDI or GPIO event");
}

#[test]
fn an_incoming_event_hears_midi_while_its_scene_is_current() {
    let engine = pro2();
    let mut show = Show::new();
    let (a, b, g) = two_scenes(&engine, &mut show);
    let ch1 = engine.strip_at(StripKind::Channel, 0).unwrap();
    let i = ev::add(&mut show, b, kind::XFADE).unwrap();
    let mut e = ev::event(&show, b, i).unwrap().clone();
    e.incoming = true;
    e.trigger =
        MidiSpec { io: 0, channel: 0, msg: livedaw_session::pro2_events::msg::NOTE_ON, data: [60, 0], enable: [true, false] };
    e.xfade = Crossfade { group: g, down_ms: 1000, ..Crossfade::default() };
    ev::set(&mut show, b, i, e);
    show.recall_scene(&engine, &mut NoPlugins, b);
    assert!(!show.pro2.events.is_busy(), "an incoming event isn't triggered by the recall");
    ch1.params.fader_db.store(6.0);
    assert_eq!(ev::midi_in(&mut show, &engine, &[0x90, 61, 100], Instant::now()), 0);
    assert_eq!(ev::midi_in(&mut show, &engine, &[0x93, 60, 100], Instant::now()), 1);
    let t0 = Instant::now();
    show.tick_at(&engine, t0 + ms(1050));
    assert_eq!(ch1.params.fader_db.load(), 0.0, "to the current scene's level");
    show.recall_scene(&engine, &mut NoPlugins, a);
    assert_eq!(ev::midi_in(&mut show, &engine, &[0x90, 60, 100], Instant::now()), 0, "B isn't current");
}

#[test]
fn the_safe_scene_mutes_nothing_and_pulls_every_fader_but_the_vcas_and_the_safes() {
    let engine = pro2();
    let mut show = Show::new();
    let (ch1, ch2) = (engine.strip_at(StripKind::Channel, 0).unwrap(), engine.strip_at(StripKind::Channel, 1).unwrap());
    let aux = engine.strip_at(StripKind::Bus, 0).unwrap();
    ch1.params.fader_db.store(-5.0);
    ch1.params.mute.store(true, Relaxed);
    ch1.params.input.trim_db.store(6.0);
    ch2.params.fader_db.store(-5.0);
    ch2.pro2.safes.store(safe::FADER, Relaxed);
    aux.params.fader_db.store(-3.0);
    engine.controls.dcas[0].fader_db.store(-12.0);
    engine.controls.dcas[0].mute.store(true, Relaxed);
    let a = store_at(&mut show, &engine, 100, "A");
    show.recall_scene(&engine, &mut NoPlugins, a);
    pro2_scenes::recall_safe(&mut show, &engine, &mut NoPlugins);
    assert_eq!(show.current_scene(), -1);
    assert!(show.pro2.safe_scene);
    assert_eq!(ch1.params.fader_db.load(), OFF_DB);
    assert!(!ch1.params.mute.load(Relaxed));
    assert_eq!(ch1.params.input.trim_db.load(), 0.0);
    assert_eq!(ch2.params.fader_db.load(), -5.0, "FADER safe");
    assert_eq!(aux.params.fader_db.load(), OFF_DB);
    assert_eq!(engine.controls.dcas[0].fader_db.load(), 0.0, "the VCAs at 0 dB");
    assert!(!engine.controls.dcas[0].mute.load(Relaxed));
    show.recall_scene(&engine, &mut NoPlugins, a);
    assert!(!show.pro2.safe_scene);
    assert_eq!(ch1.params.fader_db.load(), -5.0);
}
