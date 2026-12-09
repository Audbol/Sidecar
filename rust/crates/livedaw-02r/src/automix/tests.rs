use super::*;
use crate::state::State;
use livedaw_engine::{ConsoleConfig, Counts, Engine, Profile};

/// An 02R with its automix, driven as the app does: a tick after each step.
struct Rig {
    e: Engine,
    st: State,
    lib: Library,
    am: Automix,
}

const MIC1: usize = 0;
const MIC2: usize = 1;

impl Rig {
    fn new() -> Self {
        let e = Engine::new(0);
        e.configure(&ConsoleConfig { profile: Profile::Yamaha02R, counts: Counts::Y02R });
        let mut r = Rig { e, st: State::default(), lib: Library::default(), am: Automix::default() };
        r.am.enable = true;
        r
    }

    fn with<R>(&mut self, f: impl FnOnce(&mut Automix, &mut Console, &mut Library) -> R) -> R {
        let mut c = Console::new(&self.e, &mut self.st);
        f(&mut self.am, &mut c, &mut self.lib)
    }

    fn press(&mut self, k: Key, t: f64) {
        self.with(|a, c, _| a.press(k, c, t));
    }

    /// A tick; the scenes it asks for answered as recalled.
    fn tick(&mut self, t: f64) -> Vec<u8> {
        let mut scenes = Vec::new();
        while let Some(s) = self.with(|a, c, l| a.tick(c, l, t)) {
            scenes.push(s);
            assert!(scenes.len() < 10);
        }
        scenes
    }

    fn get(&mut self, ch: usize, l: usize) -> f32 {
        self.with(|_, c, _| read(c, strip_of(ch).unwrap(), l).unwrap())
    }

    fn set(&mut self, ch: usize, l: usize, v: f32) {
        self.with(|_, c, _| write(c, strip_of(ch).unwrap(), l, v));
    }

    /// Channel `ch`'s moves of lane `l`, as (seconds, value).
    fn moves(&self, ch: usize, l: usize) -> Vec<(f64, f32)> {
        self.am
            .takes
            .mix()
            .moves
            .iter()
            .filter(|m| m.strip == ch && m.lane == l)
            .map(|m| ((m.t * 100.0).round() / 100.0, m.value))
            .collect()
    }

    /// A first take on the internal timecode: MIC 1 armed, `steps` as
    /// (seconds, lane, value), stopped at 10 s.
    fn take(&mut self, steps: &[(f64, usize, f32)]) {
        self.press(Key::Rec, 0.0);
        self.press(Key::Play, 0.0);
        assert!(self.am.takes.is_running() && self.am.takes.is_rec());
        assert!(self.am.sel(MIC1));
        self.tick(0.0);
        for &(t, l, v) in steps {
            self.set(MIC1, l, v);
            self.tick(t);
        }
        self.tick(10.0);
        self.press(Key::Stop, 10.0);
        assert!(!self.am.takes.is_running() && !self.am.is_armed(MIC1));
    }

    /// A pass from 0 on the internal timecode, started at `t0`.
    fn play(&mut self, t0: f64) {
        self.press(Key::Play, t0);
        assert!(self.am.takes.is_running());
    }
}

#[test]
fn the_lanes_read_and_write_the_console() {
    let mut r = Rig::new();
    let line = Y2Strip::Line(0).member().unwrap();
    for (ch, l, v) in [
        (MIC1, lane::FADER, 77.0),
        (MIC1, lane::ON, 0.0),
        (MIC1, lane::PAN, 5.0),
        (line, lane::PAN_R, 30.0),
        (MIC1, lane::EQ + 4, 50.0),
        (MIC1, lane::EQ_ON, 0.0),
        (MIC1, lane::AUX + 2, 64.0),
        (MEMBERS, lane::FADER, 100.0),
    ] {
        r.set(ch, l, v);
        assert_eq!(r.get(ch, l), v, "channel {ch} lane {l}");
    }
    r.with(|_, c, _| {
        assert_eq!(read(c, Y2Strip::Mic(0), lane::PAN_R), None, "a mono channel has one pan");
        assert_eq!(read(c, Y2Strip::Eff(0), lane::AUX + 6), None, "EFF1 doesn't send to AUX 7");
        assert_eq!(read(c, Y2Strip::Stereo, lane::AUX), None);
    });
    assert_eq!(param_of_lane(lane::AUX + 3), param::AUX << 3);
    assert_eq!(param_of_lane(lane::HPF), param::EQ);
}

#[test]
fn an_armed_channel_records_and_its_take_plays_back() {
    let mut r = Rig::new();
    r.press(Key::OverFader, 0.0);
    r.set(MIC1, lane::FADER, 100.0);
    r.set(MIC2, lane::FADER, 100.0);
    r.press(Key::Rec, 0.0);
    assert_eq!(r.am.lit(Key::Rec), Lit::Flashing, "REC ready");
    r.play(0.0);
    assert_eq!(r.am.lit(Key::Rec), Lit::On);
    assert!(r.am.sel(MIC1));
    r.tick(0.0);
    r.set(MIC1, lane::FADER, 60.0);
    r.set(MIC2, lane::FADER, 20.0); // not armed: not recorded
    r.tick(1.0);
    r.tick(5.0);
    r.press(Key::Stop, 5.0);
    assert_eq!(r.moves(MIC1, lane::FADER), vec![(1.0, 60.0)]);
    assert!(r.moves(MIC2, lane::FADER).is_empty());
    assert_eq!(r.am.lit(Key::Rec), Lit::Off);
    // Played back from the start.
    r.set(MIC1, lane::FADER, 100.0);
    r.play(100.0);
    r.tick(100.5);
    assert_eq!(r.get(MIC1, lane::FADER), 100.0);
    r.tick(101.2);
    assert_eq!(r.get(MIC1, lane::FADER), 60.0, "the take plays");
    r.press(Key::Stop, 102.0);
    // Without ENABLE nothing plays (p.145).
    r.press(Key::Enable, 103.0);
    r.set(MIC1, lane::FADER, 100.0);
    r.press(Key::Play, 103.0);
    assert!(!r.am.takes.is_running());
    r.tick(105.0);
    assert_eq!(r.get(MIC1, lane::FADER), 100.0);
}

#[test]
fn the_overwrite_boxes_choose_what_is_recorded() {
    let mut r = Rig::new();
    // Only CH ON: a fader move isn't recorded, an ON is.
    r.press(Key::OverOn, 0.0);
    r.take(&[(1.0, lane::FADER, 40.0), (2.0, lane::ON, 0.0), (3.0, lane::PAN, 2.0)]);
    assert!(r.moves(MIC1, lane::FADER).is_empty() && r.moves(MIC1, lane::PAN).is_empty());
    assert_eq!(r.moves(MIC1, lane::ON), vec![(2.0, 0.0)]);
    // PAN and EQ, then.
    r.press(Key::OverOn, 20.0);
    r.press(Key::OverPan, 20.0);
    r.press(Key::OverEq, 20.0);
    r.set(MIC1, lane::ON, 1.0);
    r.take(&[(1.0, lane::PAN, 9.0), (2.0, lane::EQ + 1, 70.0)]);
    assert_eq!(r.moves(MIC1, lane::PAN), vec![(1.0, 9.0)]);
    assert_eq!(r.moves(MIC1, lane::EQ + 1), vec![(2.0, 70.0)]);
    assert_eq!(r.moves(MIC1, lane::ON), vec![(2.0, 0.0)], "CH ON's take stays");
}

#[test]
fn new_starts_with_the_scene_and_recalls_are_recorded() {
    let mut r = Rig::new();
    r.with(|a, _, _| a.scene_recalled(7));
    r.press(Key::New, 0.0);
    assert_eq!(r.am.title, "New Mix");
    assert_eq!(r.am.takes.mix().cues, vec![Cue { t: 0.0, kind: cue::SCENE, number: 7, strip: None }]);
    // A pass recalls it at the start; a scene and an EQ program recalled in a take are kept.
    r.press(Key::Rec, 0.0);
    r.play(0.0);
    assert_eq!(r.tick(0.0), vec![7]);
    r.tick(1.0);
    r.with(|a, _, _| a.scene_recalled(3));
    r.tick(2.0);
    r.with(|a, _, _| a.library_recalled(cue::EQ_LIB, 5, 1));
    r.tick(3.0);
    r.press(Key::Stop, 3.0);
    let cues: Vec<(u8, u16)> = r.am.takes.mix().cues.iter().map(|q| (q.kind, q.number)).collect();
    assert_eq!(cues, vec![(cue::SCENE, 7), (cue::SCENE, 3), (cue::EQ_LIB, 5)]);
    // Played back: the scenes for the host, the EQ program onto MIC 2.
    let flat = r.get(MIC2, lane::EQ + 1);
    r.play(10.0);
    assert_eq!(r.tick(10.0), vec![7]);
    assert_eq!(r.tick(11.5), vec![3]);
    r.tick(12.5);
    let eq: Vec<f32> = (0..12).map(|k| r.get(MIC2, lane::EQ + k)).collect();
    r.with(|_, c, l| c.recall_eq(l, Y2Strip::Mic(1), 5));
    let program: Vec<f32> = (0..12).map(|k| r.get(MIC2, lane::EQ + k)).collect();
    assert_eq!(eq, program, "the EQ program played back");
    let _ = flat;
    r.press(Key::Stop, 13.0);
    // A pass from later recalls what came before it: the last scene.
    r.am.int_start = 1.5;
    r.play(20.0);
    assert_eq!(r.tick(20.0), vec![3]);
}

#[test]
fn end_rewrites_to_the_end_and_ret_glides_back() {
    let steps = [(1.0, lane::FADER, 50.0), (2.0, lane::FADER, 60.0), (3.0, lane::FADER, 70.0)];
    let mut r = Rig::new();
    r.press(Key::OverFader, 0.0);
    r.take(&steps);
    // A punch-in from 1.5 s, stopped with END: what follows is where it stopped.
    r.press(Key::End, 0.0);
    r.press(Key::Rec, 0.0);
    r.play(100.0);
    r.tick(101.5);
    r.am.sel(MIC1);
    r.tick(101.6);
    r.set(MIC1, lane::FADER, 20.0);
    r.tick(101.7);
    r.press(Key::Stop, 101.8);
    assert_eq!(r.moves(MIC1, lane::FADER), vec![(1.0, 50.0), (1.7, 20.0)]);
    // RET: a channel dropped out with [SEL] glides back to the data over the time.
    r.press(Key::Undo, 200.0);
    r.press(Key::End, 200.0);
    r.press(Key::Ret, 200.0);
    r.with(|a, _, _| a.takes.set_return_time(1.0));
    r.press(Key::Rec, 200.0);
    r.play(200.0);
    r.tick(201.2);
    r.am.sel(MIC1);
    r.tick(201.3);
    r.set(MIC1, lane::FADER, 100.0);
    r.tick(201.4);
    r.am.sel(MIC1);
    r.tick(201.45); // dropped out
    r.tick(201.95);
    let half = r.get(MIC1, lane::FADER);
    assert!(half > 60.0 && half < 90.0, "half way back: {half}");
    r.tick(202.5);
    assert_eq!(r.get(MIC1, lane::FADER), 60.0, "back on the data");
    r.press(Key::Stop, 203.0);
    // The take's RET time keeps to 3.0 s (p.151).
    r.with(|a, _, _| a.takes.set_return_time(9.0));
    assert_eq!(r.am.takes.return_time(), 3.0);
}

#[test]
fn abort_throws_the_take_away_and_undo_brings_it_back() {
    let mut r = Rig::new();
    r.press(Key::OverFader, 0.0);
    r.take(&[(1.0, lane::FADER, 50.0)]);
    r.press(Key::Rec, 0.0);
    r.play(100.0);
    r.am.sel(MIC1);
    r.tick(100.1);
    r.set(MIC1, lane::FADER, 10.0);
    r.tick(100.5);
    r.press(Key::Abort, 100.6);
    assert_eq!(r.moves(MIC1, lane::FADER), vec![(1.0, 50.0)]);
    assert!(!r.am.takes.is_running() && !r.am.is_armed(MIC1));
    r.press(Key::Undo, 101.0);
    assert!(r.moves(MIC1, lane::FADER).contains(&(0.5, 10.0)));
}

#[test]
fn memories_store_recall_and_clear() {
    let mut r = Rig::new();
    r.press(Key::OverFader, 0.0);
    r.take(&[(1.0, lane::FADER, 50.0)]);
    r.am.title = "Verse".into();
    assert!(r.am.store(2));
    assert_eq!(r.am.memories[2].as_ref().unwrap().title, "Verse");
    r.press(Key::New, 0.0);
    assert!(r.moves(MIC1, lane::FADER).is_empty());
    assert!(r.am.recall(2));
    assert_eq!((r.am.title.as_str(), r.moves(MIC1, lane::FADER)), ("Verse", vec![(1.0, 50.0)]));
    r.press(Key::Undo, 0.0);
    assert_eq!(r.am.title, "New Mix", "the recall undone");
    assert!(!r.am.recall(5), "empty");
    assert!(r.am.used() > 0 && r.am.free() < CAPACITY);
    assert!(r.am.clear(2) && !r.am.clear(2));
    r.am.store(0);
    r.am.store(1);
    r.am.clear_all();
    assert!(r.am.memories.iter().all(Option::is_none));
    // A mix bigger than the memory left isn't stored ("Memory Full").
    let big = Mix { moves: (0..70_000).map(|k| Move { t: k as f64, strip: 0, lane: 0, value: 1.0 }).collect(), cues: Vec::new() };
    r.am.takes.set_mixes(big, Mix::default());
    assert!(!r.am.store(0));
}

#[test]
fn the_show_keeps_it_as_text() {
    let mut r = Rig::new();
    r.press(Key::OverFader, 0.0);
    r.press(Key::OverEq, 0.0);
    r.press(Key::End, 0.0);
    r.press(Key::Relative, 0.0);
    r.take(&[(1.0, lane::FADER, 50.0)]);
    r.with(|a, _, _| a.scene_recalled(12));
    r.am.title = "My 100% mix".into();
    r.am.store(4);
    r.am.title = " Two  spaces".into();
    r.am.frames = Frames::F25;
    r.am.reference = Reference::Mtc;
    r.am.offset = -1.5;
    r.am.int_start = 60.0;
    r.am.captures[3] = 12.25;
    r.am.beats = 3;
    r.am.takes.edit(|m| m.cues.push(Cue { t: 4.0, kind: cue::CH_LIB, number: 9, strip: Some(20) }));
    let text = r.am.to_text();
    let b = Automix::from_text(&text);
    assert_eq!(b.to_text(), text);
    assert_eq!(b.takes.mix(), r.am.takes.mix());
    assert_eq!(b.memories[4], r.am.memories[4]);
    assert_eq!((b.title.as_str(), b.memories[4].as_ref().unwrap().title.as_str()), (" Two  spaces", "My 100% mix"));
    assert!(b.enable && b.end && b.takes.relative && b.takes.overwrite(group::EQ) && !b.takes.overwrite(group::PAN));
    assert_eq!(
        (b.frames, b.reference, b.offset, b.int_start, b.captures[3], b.beats, b.last_scene),
        (Frames::F25, Reference::Mtc, -1.5, 60.0, 12.25, 3, 12)
    );
    // An empty text: the defaults (a new show).
    let d = Automix::from_text("");
    assert!(!d.enable && d.takes.mix().is_empty() && d.reference == Reference::Int);
}

#[test]
fn mtc_runs_the_pass_and_its_silence_stops_it() {
    let mut r = Rig::new();
    r.am.reference = Reference::Mtc;
    r.press(Key::OverFader, 0.0);
    // 01:00:00.00 at 25 frames, a quarter frame every 10 ms.
    let qf = |r: &mut Rig, frame: i64, t: f64| {
        let (h, m, s, f) = (1u8, 0u8, (frame / 25) as u8, (frame % 25) as u8);
        let pieces = [f & 0xf, f >> 4, s & 0xf, s >> 4, m & 0xf, m >> 4, h & 0xf, (h >> 4) | (1 << 1)];
        for (k, p) in pieces.iter().enumerate() {
            r.am.midi_in(&[0xf1, (k as u8) << 4 | p], t + k as f64 * 0.01);
        }
    };
    assert_eq!(r.am.timecode(0.0), None);
    r.am.midi_in(&[0xf1, 0x00], 0.0);
    assert_eq!(r.am.timecode(0.005), None, "not before a whole time is read");
    qf(&mut r, 0, 0.0);
    let tc = r.am.timecode(0.07).unwrap();
    assert!((tc - (3600.0 + 2.0 / 25.0)).abs() < 0.05, "{tc}");
    r.tick(0.07);
    assert!(r.am.takes.is_running(), "timecode came in: the pass runs");
    assert_eq!(r.am.counter_text(0.07), "01:00:00.02");
    qf(&mut r, 8, 0.32);
    r.tick(0.4);
    assert!(r.am.takes.is_running());
    r.tick(1.0);
    assert!(!r.am.takes.is_running(), "timecode stopped: so does the pass");
    // A full frame locates; MIDI Clock counts clocks.
    assert!(r.am.midi_in(&[0xf0, 0x7f, 0x7f, 0x01, 0x01, 0x20 | 2, 3, 4, 5, 0xf7], 2.0));
    assert!((r.am.mtc.pos - (2.0 * 3600.0 + 184.0 + 5.0 / 25.0)).abs() < 1e-6);
    r.am.reference = Reference::Midi;
    r.am.midi_in(&[0xfa], 3.0);
    for k in 1..=24 {
        r.am.midi_in(&[0xf8], 3.0 + 0.02 * k as f64);
    }
    assert!((r.am.timecode(3.48).unwrap() - 0.5).abs() < 0.01, "a beat: half a second of the automix's time");
    assert_eq!(r.am.time_text(0.5), "001 02 00");
    r.am.midi_in(&[0xf2, 16, 0], 4.0);
    assert_eq!(r.am.clock.clocks, 96);
    r.am.midi_in(&[0xfc], 4.0);
    assert_eq!(r.am.timecode(4.1), None);
}

#[test]
fn drop_frame_counts_as_its_labels() {
    let df = Frames::F30D;
    let minute = df.label(1800.0 / df.rate());
    assert_eq!(df.text(minute), "00:01:00.02", "frames 0 and 1 dropped at the minute");
    let ten = df.label(17982.0 / df.rate());
    assert_eq!(df.text(ten), "00:10:00.00", "but not at the tenth");
    for label in [0, 1802, 1830, 107_892, 108_000] {
        let s = df.seconds(label);
        assert_eq!(df.label(s + 1e-9), label);
    }
    assert_eq!(Frames::F25.text(Frames::F25.label(3661.5)), "01:01:01.12");
}

#[test]
fn the_event_editors_work_on_the_current_mix() {
    let mut r = Rig::new();
    r.press(Key::OverFader, 0.0);
    r.take(&[(1.0, lane::FADER, 50.0), (2.0, lane::FADER, 60.0), (3.0, lane::FADER, 70.0)]);
    // ERASE MIC 1's FADER from 1.5 to 2.5.
    let range = Range { channels: 1, params: param::FADER, from: 1.5, to: 2.5, ..Range::default() };
    r.am.erase(&range);
    assert_eq!(r.moves(MIC1, lane::FADER), vec![(1.0, 50.0), (3.0, 70.0)]);
    r.am.undo();
    assert_eq!(r.moves(MIC1, lane::FADER).len(), 3);
    // COPY to MIC 2 at 10 s.
    let copy = Range { dest: 10.0, dest_channel: Some(MIC2), from: 1.0, to: 3.0, ..range };
    assert!(r.am.copy(&copy, false));
    assert_eq!(r.moves(MIC2, lane::FADER), vec![(10.0, 50.0), (11.0, 60.0), (12.0, 70.0)]);
    // From an empty memory: nothing.
    assert!(!r.am.copy(&Range { source: Some(3), ..copy }, false));
    // TRIM MIC 1 down 6 dB from 2 to 3 s, no fades.
    r.am.trim(&Range { from: 2.0, to: 3.0, ..range }, -6.0, 0.0, 0.0);
    let law = Y2Strip::Mic(0).law();
    let trimmed = r.am.takes.mix().value_at(MIC1, lane::FADER, 2.5).unwrap();
    assert_eq!(trimmed, db_step(law, step_db(law, 60) - 6.0) as f32);
    assert_eq!(r.am.takes.mix().value_at(MIC1, lane::FADER, 3.0), Some(70.0));
    // 6/7's FADER list, MIC 1's alone; a move's time changed re-sorts it.
    let list = r.am.listed(false, param::FADER, Some(MIC1));
    assert!(list.len() >= 3);
    let first = list[0];
    let at = r.am.set_event(false, first, |m, _| m.t = 2.75);
    assert_eq!(r.am.takes.mix().moves[at].t, 2.75);
    r.am.delete(false, at);
    let n = r.am.takes.mix().moves.len();
    r.am.duplicate(false, 0);
    assert_eq!(r.am.takes.mix().moves.len(), n + 1);
    let i = r.with(|a, c, _| a.insert_move(c, 5.0, MIC2, lane::ON));
    assert_eq!(r.am.takes.mix().moves[i].lane, lane::ON);
    // 5/7: a scene recall inserted, its number changed.
    let q = r.am.insert_cue(4.0);
    let q = r.am.set_event(true, q, |_, c| c.number = 42);
    assert_eq!(r.am.takes.mix().cues[q].number, 42);
    assert_eq!(r.am.listed(true, 0, None).len(), r.am.takes.mix().cues.len());
    assert!(r.am.listed(true, 0, Some(MIC1)).is_empty(), "a scene has no channel");
}

#[test]
fn the_automix_preferences() {
    // REC Recall Safe Faders off (the factory's): a Recall Safe channel stays out of a take.
    let mut r = Rig::new();
    r.press(Key::OverFader, 0.0);
    r.st.recall_safe_on = true;
    r.st.recall_safe[MIC1] = true;
    r.take(&[(1.0, lane::FADER, 50.0)]);
    assert!(r.moves(MIC1, lane::FADER).is_empty());
    r.am.prefs.rec_safe_faders = true;
    r.take(&[(1.0, lane::FADER, 40.0)]);
    assert_eq!(r.moves(MIC1, lane::FADER), vec![(1.0, 40.0)], "on: it records");

    // Surround X, Y Edit off: the surround pans aren't recorded, its box stays.
    let mut r = Rig::new();
    r.press(Key::OverSurround, 0.0);
    r.am.prefs.surround_xy = false;
    r.take(&[(1.0, lane::SUR_X, 10.0)]);
    assert!(r.moves(MIC1, lane::SUR_X).is_empty());
    assert!(r.am.takes.overwrite(group::SURROUND));
    r.am.prefs.surround_xy = true;
    r.take(&[(1.0, lane::SUR_X, 20.0)]);
    assert_eq!(r.moves(MIC1, lane::SUR_X), vec![(1.0, 20.0)]);
    // Off, ERASE leaves them.
    r.am.prefs.surround_xy = false;
    r.am.erase(&Range { channels: 1, params: param::SURR, from: 0.0, to: 5.0, ..Range::default() });
    assert_eq!(r.moves(MIC1, lane::SUR_X).len(), 1);

    // Automix Store Undo: UNDO puts the memory the last STORE wrote back.
    let mut r = Rig::new();
    r.press(Key::OverFader, 0.0);
    r.take(&[(1.0, lane::FADER, 50.0)]);
    assert!(r.am.store(0));
    let first = r.am.memories[0].clone();
    r.take(&[(2.0, lane::FADER, 60.0)]);
    let taken = r.am.takes.mix().clone();
    assert!(r.am.store(0));
    assert_ne!(r.am.memories[0], first);
    r.press(Key::Undo, 20.0);
    assert_eq!(r.am.memories[0], first);
    assert_eq!(r.am.takes.mix(), &taken, "the mix itself untouched");
    assert!(r.am.store(1));
    r.am.prefs.store_undo = false;
    assert!(r.am.store(2));
    r.press(Key::Undo, 21.0);
    assert!(r.am.memories[2].is_some(), "off: STORE stays");

    // Copy Initial Faders: COPY puts the fader where it was at the In Time, RET's time before Copy To.
    let mut r = Rig::new();
    r.press(Key::OverFader, 0.0);
    r.take(&[(1.0, lane::FADER, 50.0), (2.0, lane::FADER, 60.0), (3.0, lane::FADER, 70.0)]);
    r.am.prefs.copy_initial_faders = true;
    r.am.takes.set_return_time(0.5);
    let copy =
        Range { channels: 1, params: param::FADER, from: 2.5, to: 3.5, dest: 10.0, dest_channel: Some(MIC2), ..Range::default() };
    assert!(r.am.copy(&copy, false));
    assert_eq!(r.moves(MIC2, lane::FADER), vec![(9.5, 60.0), (10.5, 70.0)]);

    // Show Compact Size: AUTOMIX 1/7's figures as the compact dump's.
    let mix = r.am.takes.mix().clone();
    let plain = r.am.shown_size(&mix);
    assert_eq!(plain, mix_bytes(&mix));
    r.am.prefs.compact_size = true;
    let compact = r.am.shown_size(&mix);
    assert_eq!(compact, crate::midi::mixdump::mix_to_bytes(&mix, true).len());
    assert!(compact < plain);
    // A show loaded keeps them.
    let text = r.am.to_text();
    r.am.load(&text);
    assert!(r.am.prefs.compact_size && r.am.prefs.copy_initial_faders);
}

#[test]
fn remote_moves_are_recorded_and_played_back() {
    use crate::midi::remote::{Config, Control, Remote};
    let mut r = Rig::new();
    let mut gm = Remote::default();
    gm.configure(true, Config::Gm, 0, 127, 10);
    let (fader, on) = (Control::Fader(2), Control::On(2));
    // REMOTE 2's moves in a take, nothing armed or boxed (p.147).
    r.press(Key::Rec, 0.0);
    r.play(0.0);
    r.tick(0.0);
    r.tick(1.0);
    gm.operate(fader, 90, |_| None);
    r.am.remote_operated(1, fader.code(), gm.recorded(fader));
    r.tick(2.0);
    gm.operate(on, 0, |_| None);
    r.am.remote_operated(1, on.code(), gm.recorded(on));
    r.tick(3.0);
    r.press(Key::Stop, 3.0);
    let cues: Vec<(u8, u16, Option<usize>)> = r.am.takes.mix().cues.iter().map(|q| (q.kind, q.number, q.strip)).collect();
    assert_eq!(cues, vec![(cue::REMOTE, 2 << 7 | 90, Some(1)), (cue::REMOTE, 66 << 7, Some(1))]);
    // Event Copy's REMOTE 2, no channel; not on a channel's Event Edit list.
    let q = r.am.takes.mix().cues[0];
    assert_eq!(param_of(&q), param::REMOTE << 1);
    assert_eq!(channel_of_cue(&q), None);
    assert!(r.am.listed(true, 0, Some(MIC1)).is_empty());
    assert_eq!(r.am.listed(true, 0, None).len(), 2);
    // Played back: due for the host, which sends them.
    gm.operate(on, 0, |_| None);
    gm.operate(fader, 10, |_| None);
    r.play(10.0);
    r.tick(10.0);
    r.tick(11.5);
    let due = std::mem::take(&mut r.am.remote_due);
    assert_eq!(due.len(), 1);
    let replay = |gm: &mut Remote, q: Cue| gm.replay(q.number >> 7, (q.number & 0x7f) as u8, |_| None);
    assert_eq!(replay(&mut gm, due[0]), vec![vec![0xb2, 7, 90]]);
    r.tick(12.5);
    let due = std::mem::take(&mut r.am.remote_due);
    assert_eq!(replay(&mut gm, due[0]), vec![vec![0xb2, 7, 0]], "[ON] pressed: the part goes quiet");
    assert!(replay(&mut gm, due[0]).is_empty(), "an [ON] already as kept isn't pressed again");
    // Kept with the show.
    assert_eq!(Automix::from_text(&r.am.to_text()).takes.mix().cues, r.am.takes.mix().cues);
}
