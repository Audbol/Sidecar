use super::*;

/// An Automix and two Input Channels, driven as the app does: a tick after every press.
struct Rig {
    am: Automix,
    faders: Vec<f32>,
    ons: Vec<bool>,
}

impl Rig {
    fn new() -> Self {
        Self { am: Automix::default(), faders: vec![0.0; 2], ons: vec![true; 2] }
    }

    fn press(&mut self, key: Key, t: f64) {
        self.am.press(key, t);
        self.tick(t);
    }

    fn tick(&mut self, t: f64) {
        self.am.tick(t, &mut self.faders, &mut self.ons);
    }

    /// Channel 1's fader moved to `db` at `t`.
    fn fader(&mut self, db: f32, t: f64) {
        self.faders[0] = db;
        self.tick(t);
    }

    /// Channel 1's fader moves, as (seconds, dB).
    fn moves(&self) -> Vec<(f64, f32)> {
        self.am.moves().iter().filter(|m| m.strip == 0 && !m.on).map(|m| ((m.t * 100.0).round() / 100.0, m.value)).collect()
    }

    /// A first take of channel 1: `steps` as (seconds, dB), then stopped.
    fn take(&mut self, steps: &[(f64, f32)]) {
        self.press(Key::Rec, 0.0);
        for &(t, db) in steps {
            self.fader(db, t);
        }
        self.press(Key::Run, 100.0);
        assert!(!self.am.is(Key::Rec) && !self.am.is(Key::Run));
    }

    /// A pass from 1000 s on: its clock reads `t` - 1000.
    fn run(&mut self) {
        self.faders = vec![0.0; 2];
        self.press(Key::Run, 1000.0);
    }

    fn at(&mut self, t: f64) {
        self.tick(1000.0 + t);
    }
}

#[test]
fn the_keys_keep_the_hosts_numbers() {
    for (i, k) in Key::ALL.iter().enumerate() {
        assert_eq!(*k as i32, i as i32);
        assert_eq!(Key::from_i32(i as i32), Some(*k));
    }
    assert_eq!(Key::from_i32(Key::ALL.len() as i32), None);
    assert_eq!(Key::from_i32(-1), None);
}

#[test]
fn a_take_plays_back_and_undo_swaps_it_with_the_one_before() {
    let mut r = Rig::new();
    r.take(&[(1.0, -12.0)]);
    assert_eq!(r.moves(), vec![(1.0, -12.0)]);
    r.run();
    r.at(0.5);
    assert_eq!(r.faders[0], 0.0);
    r.at(1.0);
    assert_eq!(r.faders[0], -12.0, "the take plays back");
    r.press(Key::Run, 1002.0);
    // A second take replaces it; UNDO brings the first back, and again the second.
    r.faders[0] = 0.0;
    r.press(Key::Rec, 2000.0);
    r.fader(-3.0, 2001.0);
    r.press(Key::Run, 2002.0);
    assert_eq!(r.moves(), vec![(1.0, -3.0)]);
    r.press(Key::Undo, 3000.0);
    assert_eq!(r.moves(), vec![(1.0, -12.0)]);
    r.press(Key::Undo, 3000.0);
    assert_eq!(r.moves(), vec![(1.0, -3.0)]);
    r.press(Key::Clear, 3000.0);
    assert!(r.am.moves().is_empty());
}

#[test]
fn on_keys_record_and_play_with_overwrite_on() {
    let mut r = Rig::new();
    r.press(Key::Rec, 0.0);
    r.ons[1] = false;
    r.tick(1.0);
    r.press(Key::Run, 2.0);
    r.ons[1] = true;
    r.press(Key::Run, 10.0);
    r.tick(11.0);
    assert!(!r.ons[1], "the ON take plays");
    r.press(Key::Run, 12.0);
    // OVERWRITE ON off: an ON pressed in a pass isn't recorded.
    r.press(Key::On, 20.0);
    r.press(Key::Clear, 20.0);
    r.press(Key::Rec, 20.0);
    r.ons[0] = false;
    r.tick(21.0);
    assert!(r.am.moves().is_empty());
}

#[test]
fn auto_rec_is_rec_that_stays_on() {
    let mut r = Rig::new();
    r.press(Key::AutoRec, 0.0);
    assert!(r.am.is(Key::AutoRec) && r.am.is(Key::Rec) && r.am.is(Key::Run));
    r.press(Key::Run, 1.0);
    assert!(r.am.is(Key::AutoRec) && !r.am.is(Key::Rec));
    r.press(Key::Run, 2.0);
    assert!(r.am.is(Key::Rec), "the next run records");
    r.press(Key::Run, 3.0);
    r.press(Key::AutoRec, 4.0);
    assert!(!r.am.is(Key::AutoRec) && !r.am.is(Key::Rec));
}

#[test]
fn touch_sense_records_only_the_held_fader() {
    let mut r = Rig::new();
    r.press(Key::Rec, 0.0);
    r.faders = vec![-12.0, -12.0];
    r.tick(0.5);
    r.press(Key::Run, 1.0);
    r.press(Key::TouchSense, 1.0);
    assert!(r.am.is(Key::Touch) && r.am.is(Key::TouchSense));
    r.faders = vec![0.0, 0.0];
    r.press(Key::Rec, 10.0);
    r.am.hold(1, true);
    r.faders[1] = -20.0;
    r.tick(10.6);
    assert_eq!(r.faders, vec![-12.0, -20.0], "not held: its take plays; held: what it does now");
    r.am.hold(1, false);
    r.press(Key::Run, 11.0);
    r.faders = vec![0.0, 0.0];
    r.press(Key::Run, 20.0);
    r.tick(21.0);
    assert_eq!(r.faders, vec![-12.0, -20.0], "the new take of the held fader, the old one of the other");
}

#[test]
fn latch_keeps_a_touched_fader_punched_in_to_the_end_of_the_pass() {
    let mut r = Rig::new();
    r.take(&[(1.0, -10.0), (2.0, -20.0), (3.0, -30.0)]);
    r.press(Key::Latch, 0.0);
    assert!(r.am.is(Key::Latch) && !r.am.is(Key::Touch));
    // [TOUCH SENSE] remembers LATCH.
    r.press(Key::TouchSense, 0.0);
    assert!(!r.am.is(Key::TouchSense));
    r.press(Key::TouchSense, 0.0);
    assert!(r.am.is(Key::Latch));
    r.run();
    r.press(Key::Rec, 1000.0);
    r.am.hold(0, true);
    r.at(0.5);
    r.fader(-5.0, 1000.6);
    r.am.hold(0, false);
    r.at(0.8);
    for t in [1.0, 2.0, 3.0] {
        r.at(t);
        assert_eq!(r.faders[0], -5.0, "let go, still punched in");
    }
    r.press(Key::Run, 1004.0);
    assert_eq!(r.moves(), vec![(0.6, -5.0)]);
}

#[test]
fn absolute_replaces_the_existing_data_and_edit_out_off_waits_for_its_next_move() {
    let mut r = Rig::new();
    r.take(&[(1.0, -10.0), (2.0, -20.0), (3.0, -30.0)]);
    r.press(Key::Touch, 0.0);
    r.run();
    r.press(Key::Rec, 1000.0);
    r.am.hold(0, true);
    r.at(0.5);
    r.fader(-5.0, 1000.6);
    r.at(1.0);
    assert_eq!(r.faders[0], -5.0);
    r.am.hold(0, false);
    r.at(1.5);
    r.at(1.8);
    assert_eq!(r.faders[0], -5.0, "OFF: it stays until the existing data's next move");
    r.at(2.0);
    assert_eq!(r.faders[0], -20.0);
    r.press(Key::Run, 1004.0);
    assert_eq!(r.moves(), vec![(0.6, -5.0), (2.0, -20.0), (3.0, -30.0)]);
}

#[test]
fn relative_shifts_the_existing_data_by_the_faders_move() {
    let mut r = Rig::new();
    r.take(&[(1.0, -10.0), (2.0, -20.0), (3.0, -30.0), (4.0, -144.0)]);
    r.press(Key::Relative, 0.0);
    assert!(r.am.is(Key::Relative) && !r.am.is(Key::Absolute));
    r.press(Key::Touch, 0.0);
    r.run();
    r.at(1.0);
    assert_eq!(r.faders[0], -10.0);
    r.press(Key::Rec, 1001.5);
    r.am.hold(0, true);
    r.at(1.6);
    // Up 6 dB from the existing data: what follows comes 6 dB up too.
    r.fader(-4.0, 1001.7);
    r.at(2.0);
    assert_eq!(r.faders[0], -14.0);
    r.at(3.0);
    assert_eq!(r.faders[0], -24.0);
    r.at(4.0);
    assert_eq!(r.faders[0], -144.0, "-oo stays");
    r.am.hold(0, false);
    r.press(Key::Run, 1005.0);
    assert_eq!(r.moves(), vec![(1.0, -10.0), (1.7, -4.0), (2.0, -14.0), (3.0, -24.0), (4.0, -144.0)]);
    // ABSOLUTE again.
    r.press(Key::Absolute, 2000.0);
    assert!(!r.am.is(Key::Relative));
}

#[test]
fn return_glides_back_to_the_existing_data_over_its_time() {
    let mut r = Rig::new();
    r.take(&[(0.5, -10.0)]);
    r.am.set_return_time(1.0);
    r.press(Key::Return, 0.0);
    r.press(Key::Touch, 0.0);
    assert!(r.am.is(Key::Return) && r.am.edit_out() == EditOut::Return);
    r.run();
    r.at(0.6);
    r.press(Key::Rec, 1000.7);
    r.am.hold(0, true);
    r.at(1.0);
    r.fader(0.0, 1001.1);
    r.am.hold(0, false);
    r.at(2.0);
    assert_eq!(r.faders[0], 0.0);
    r.at(2.5);
    assert!((r.faders[0] + 5.0).abs() < 0.01, "half way back: {}", r.faders[0]);
    r.at(3.0);
    assert_eq!(r.faders[0], -10.0);
    r.press(Key::Run, 1004.0);
    // The glide is part of the take.
    assert!(r.moves().contains(&(2.5, -5.0)) && r.moves().ends_with(&[(3.0, -10.0)]));
    r.press(Key::Return, 2000.0);
    assert_eq!(r.am.edit_out(), EditOut::Off);
}

#[test]
fn takeover_records_until_the_existing_data_meets_the_fader() {
    let mut r = Rig::new();
    r.take(&[(1.0, -30.0), (2.0, -20.0), (3.0, -10.0), (4.0, 0.0)]);
    r.press(Key::Takeover, 0.0);
    r.press(Key::Touch, 0.0);
    r.run();
    r.at(1.0);
    r.press(Key::Rec, 1001.1);
    r.am.hold(0, true);
    r.at(1.2);
    r.fader(-15.0, 1001.3);
    r.am.hold(0, false);
    r.at(1.5);
    r.at(2.0);
    assert_eq!(r.faders[0], -15.0, "the existing data is still below it");
    r.at(3.0);
    assert_eq!(r.faders[0], -10.0, "crossed: the existing data plays again");
    r.at(4.0);
    assert_eq!(r.faders[0], 0.0);
    r.press(Key::Run, 1005.0);
    assert_eq!(r.moves(), vec![(1.0, -30.0), (1.3, -15.0), (3.0, -10.0), (4.0, 0.0)]);
    r.press(Key::Return, 2000.0);
    assert!(r.am.is(Key::Return) && !r.am.is(Key::Takeover), "one Edit Out mode at a time");
}

#[test]
fn rec_turned_off_while_running_punches_out() {
    let mut r = Rig::new();
    r.take(&[(0.5, -10.0)]);
    r.am.set_return_time(0.0);
    r.press(Key::Return, 0.0);
    r.run();
    r.at(0.6);
    r.press(Key::Rec, 1000.7);
    r.fader(0.0, 1000.8);
    r.press(Key::Rec, 1001.0);
    assert_eq!(r.faders[0], -10.0, "RETURN at once");
    assert!(r.am.is(Key::Run) && !r.am.is(Key::Rec));
}

#[test]
fn scene_clock_starts_the_clock_again_at_a_recall() {
    let mut r = Rig::new();
    r.take(&[(1.0, -10.0)]);
    r.press(Key::Clock, 0.0);
    r.run();
    r.at(5.0);
    assert!((r.am.time() - 5.0).abs() < 1e-9);
    r.faders[0] = 0.0;
    r.am.scene_recalled(1005.0);
    r.at(5.5);
    assert_eq!(r.faders[0], 0.0);
    r.at(6.0);
    assert_eq!(r.faders[0], -10.0, "played again from the recall");
}

#[test]
fn return_time_keeps_to_its_range_and_steps() {
    let mut am = Automix::default();
    am.set_return_time(2.34);
    assert_eq!(am.return_time(), 2.3);
    am.set_return_time(99.0);
    assert_eq!(am.return_time(), RETURN_TIME_MAX);
    am.set_return_time(-1.0);
    assert_eq!(am.return_time(), 0.0);
    am.set_return_time(f32::NAN);
    assert_eq!(am.return_time(), 0.0);
}

#[test]
fn a_stop_sets_a_returned_fader_back_through_tick() {
    // RETURN at a stop (p.195, TO END off): the fader still recording goes back to the existing data.
    let mut r = Rig::new();
    r.take(&[(1.0, -10.0), (2.0, -20.0)]);
    r.press(Key::Return, 0.0);
    r.am.set_return_time(1.0);
    r.run();
    r.press(Key::Rec, 1000.5);
    r.fader(-5.0, 1001.5);
    r.at(2.5);
    assert_eq!(r.faders[0], -5.0, "punched in: the existing -20 is replaced");
    r.press(Key::Run, 1002.5);
    assert_eq!(r.faders[0], -20.0, "set back at the stop");
    let moves = r.moves();
    assert!(moves.contains(&(3.0, -12.5)) && moves.ends_with(&[(3.5, -20.0)]), "{moves:?}");
}

#[test]
fn abort_throws_the_take_away() {
    let mut r = Rig::new();
    r.take(&[(1.0, -10.0)]);
    r.run();
    r.press(Key::Rec, 1000.5);
    r.fader(-30.0, 1001.5);
    assert_eq!(r.moves(), vec![(1.5, -30.0)], "the take replaced the old one");
    r.press(Key::Undo, 1002.0);
    assert!(!r.am.is(Key::Run) && !r.am.is(Key::Rec));
    assert_eq!(r.moves(), vec![(1.0, -10.0)], "ABORT: the Automix as it was");
}

/// A DM2000 engine and an Automix run on it, as the app's surface does.
mod on_the_engine {
    use super::*;
    use livedaw_engine::{ConsoleConfig, Counts};

    fn dm() -> Engine {
        let e = Engine::new(0);
        e.configure(&ConsoleConfig { profile: Profile::Dm2000, counts: Counts::DM2000 });
        e
    }

    fn ch(e: &Engine, i: usize) -> Arc<Strip> {
        e.strips(StripKind::Channel)[i].clone()
    }

    fn aux_slot(e: &Engine, k: usize) -> usize {
        e.strips(StripKind::Bus)[BUSES + k].id() as usize
    }

    fn aux_level(e: &Engine, s: &Strip, k: usize) -> f32 {
        s.sends.find(aux_slot(e, k)).map_or(FADER_MIN, |x| x.level_db.load())
    }

    fn aux_on(e: &Engine, s: &Strip, k: usize) -> bool {
        s.sends.find(aux_slot(e, k)).is_none_or(|x| x.enabled.load(Relaxed))
    }

    fn set_aux(e: &Engine, s: &Strip, k: usize, db: f32, on: bool) {
        let x = s.sends.get_or_create(aux_slot(e, k)).unwrap();
        x.level_db.store(db);
        x.enabled.store(on, Relaxed);
    }

    /// Channel 1's pan, AUX 1's level, AUX 2's ON, the LOW G and EQ ON.
    fn set(e: &Engine, pan: f32, db: f32, aux2_on: bool, low_g: f32, eq_on: bool) {
        let c = ch(e, 0);
        c.params.pan.store(pan);
        set_aux(e, &c, 0, db, true);
        set_aux(e, &c, 1, FADER_MIN, aux2_on);
        c.params.eq().values[3].store(low_g);
        c.params.eq().on.store(eq_on, Relaxed);
    }

    fn get(e: &Engine) -> (f32, f32, bool, f32, bool) {
        let c = ch(e, 0);
        (
            c.params.pan.load(),
            aux_level(e, &c, 0),
            aux_on(e, &c, 1),
            c.params.eq().values[3].load(),
            c.params.eq().on.load(Relaxed),
        )
    }

    fn lanes_of(am: &Automix, strip: usize) -> Vec<usize> {
        let mut l: Vec<usize> = am.moves().iter().filter(|m| m.strip == strip).map(|m| m.lane).collect();
        l.sort_unstable();
        l.dedup();
        l
    }

    fn lane_moves(am: &Automix, strip: usize, l: usize) -> Vec<(f64, f32)> {
        am.moves().iter().filter(|m| m.strip == strip && m.lane == l).map(|m| (m.t, m.value)).collect()
    }

    #[test]
    fn pan_aux_aux_on_and_eq_record_and_play_back() {
        let e = dm();
        let mut am = Automix::default();
        set(&e, 0.0, FADER_MIN, true, 0.0, true);
        for k in [Key::Pan, Key::Aux, Key::AuxOn, Key::Eq, Key::Fader, Key::On] {
            assert!(am.is(k), "OVERWRITE {k:?} starts on");
        }
        am.press(Key::Rec, 0.0);
        am.run(0.0, &e);
        set(&e, -50.0, -10.0, false, 6.0, false);
        am.run(1.0, &e);
        am.press(Key::Run, 2.0);
        assert_eq!(lanes_of(&am, 0), vec![lane::PAN, lane::AUX, lane::AUX_ON + 1, lane::EQ + 2, lane::EQ_ON]);
        assert!(am.dirty);
        // Played back on a run.
        set(&e, 0.0, FADER_MIN, true, 0.0, true);
        am.press(Key::Run, 10.0);
        am.run(10.0, &e);
        assert_eq!(get(&e), (0.0, FADER_MIN, true, 0.0, true), "not yet");
        assert!(am.run(11.5, &e));
        assert_eq!(get(&e), (-50.0, -10.0, false, 6.0, false));
        am.press(Key::Run, 12.0);
    }

    #[test]
    fn a_group_with_overwrite_off_isnt_recorded() {
        let e = dm();
        let mut am = Automix::default();
        set(&e, 0.0, FADER_MIN, true, 0.0, true);
        am.press(Key::Pan, 0.0);
        am.press(Key::Eq, 0.0);
        assert!(!am.is(Key::Pan) && !am.is(Key::Eq) && am.is(Key::Aux));
        am.press(Key::Rec, 0.0);
        am.run(0.0, &e);
        set(&e, -50.0, -10.0, true, 6.0, true);
        am.run(1.0, &e);
        am.press(Key::Run, 2.0);
        assert_eq!(lanes_of(&am, 0), vec![lane::AUX]);
    }

    #[test]
    fn touch_sense_punches_a_pan_in_by_moving_it_and_a_held_fader_leaves_it() {
        let e = dm();
        let mut am = Automix::default();
        let (c0, c1) = (ch(&e, 0), ch(&e, 1));
        // A first take of both pans.
        am.press(Key::Rec, 0.0);
        am.run(0.0, &e);
        c0.params.pan.store(-40.0);
        c1.params.pan.store(-40.0);
        am.run(1.0, &e);
        c0.params.pan.store(-60.0);
        c1.params.pan.store(-60.0);
        am.run(3.0, &e);
        am.press(Key::Run, 4.0);
        // TOUCH: channel 1's fader held and moved, channel 2's pan moved at 2 s.
        am.press(Key::Touch, 10.0);
        c0.params.pan.store(0.0);
        c1.params.pan.store(0.0);
        am.press(Key::Rec, 10.0);
        am.run(10.0, &e);
        am.hold(0, true);
        c0.params.fader_db.store(-6.0);
        am.run(11.0, &e);
        assert_eq!(c0.params.pan.load(), -40.0, "the held fader's pan plays its take");
        assert!(am.is_recording(0) && !am.is_recording(1));
        c1.params.pan.store(20.0);
        am.run(12.0, &e);
        am.hold(0, false);
        am.run(13.0, &e);
        assert_eq!(c1.params.pan.load(), 20.0, "moved: punched in, the old -60 at 3 s replaced");
        assert_eq!(c0.params.pan.load(), -60.0);
        am.press(Key::Run, 14.0);
        assert_eq!(lane_moves(&am, 0, lane::PAN), vec![(1.0, -40.0), (3.0, -60.0)]);
        assert_eq!(lane_moves(&am, 1, lane::PAN), vec![(1.0, -40.0), (2.0, 20.0)]);
        assert_eq!(lane_moves(&am, 0, lane::FADER), vec![(1.0, -6.0)]);
    }

    #[test]
    fn a_safe_channel_plays_its_data_and_records_nothing() {
        let e = dm();
        let mut am = Automix::default();
        let (c0, c1) = (ch(&e, 0), ch(&e, 1));
        am.press(Key::Rec, 0.0);
        am.run(0.0, &e);
        c1.params.fader_db.store(-10.0);
        am.run(1.0, &e);
        am.press(Key::Run, 2.0);
        assert!(am.set_safe(1, true) && am.is_safe(1) && !am.is_safe(0));
        // A take of both: the safe one's fader plays its data and isn't recorded.
        c0.params.fader_db.store(0.0);
        c1.params.fader_db.store(0.0);
        am.press(Key::Rec, 10.0);
        assert!(!am.set_safe(1, false) && !am.set_all_safe(false), "not while recording");
        am.run(10.0, &e);
        c0.params.fader_db.store(-20.0);
        c1.params.fader_db.store(-20.0);
        am.run(10.5, &e);
        assert_eq!(c1.params.fader_db.load(), -20.0, "its controls still work");
        am.run(11.0, &e);
        assert_eq!(c1.params.fader_db.load(), -10.0, "its data plays");
        am.press(Key::Run, 12.0);
        assert_eq!(lane_moves(&am, 1, lane::FADER), vec![(1.0, -10.0)]);
        assert_eq!(lane_moves(&am, 0, lane::FADER), vec![(0.5, -20.0)]);
        assert!(am.set_all_safe(true) && am.is_safe(95));
        assert!(am.set_all_safe(false) && !am.is_safe(1));
    }

    #[test]
    fn nothing_runs_on_an_engine_that_isnt_a_dm2000() {
        let e = Engine::new(0);
        let mut am = Automix::default();
        am.press(Key::Rec, 0.0);
        assert!(!am.run(0.0, &e) && !am.run(1.0, &e));
        assert_eq!(am.events(), 0);
    }
}

/// UPDATE TO END (pp.194-195): a take stopped at 2.5 s after the fader went to -5 dB at 1.5 s,
/// over a take of -10, -20, -30 and -40 dB at 1-4 s.
fn to_end(relative: bool, ret: bool) -> (Rig, Vec<(f64, f32)>) {
    let mut r = Rig::new();
    r.take(&[(1.0, -10.0), (2.0, -20.0), (3.0, -30.0), (4.0, -40.0)]);
    r.press(Key::UpdateToEnd, 0.0);
    assert!(r.am.is(Key::UpdateToEnd));
    if relative {
        r.press(Key::Relative, 0.0);
    }
    if ret {
        r.press(Key::Return, 0.0);
        r.am.set_return_time(1.0);
    }
    r.run();
    r.at(1.2);
    r.press(Key::Rec, 1001.2);
    r.fader(-5.0, 1001.5);
    r.at(2.5);
    r.press(Key::Run, 1002.5);
    let moves = r.moves();
    (r, moves)
}

#[test]
fn update_to_end_keeps_the_fader_where_it_stopped() {
    let (_, moves) = to_end(false, false);
    assert_eq!(moves, vec![(1.0, -10.0), (1.5, -5.0)], "what followed is erased");
    // Off: what follows stays.
    let mut r = Rig::new();
    r.take(&[(1.0, -10.0), (2.0, -20.0), (3.0, -30.0)]);
    r.run();
    r.at(1.2);
    r.press(Key::Rec, 1001.2);
    r.fader(-5.0, 1001.5);
    r.at(2.5);
    r.press(Key::Run, 1002.5);
    assert_eq!(r.moves(), vec![(1.0, -10.0), (1.5, -5.0), (3.0, -30.0)]);
}

#[test]
fn update_to_end_with_return_glides_back_then_stays() {
    let (r, moves) = to_end(false, true);
    assert_eq!(r.faders[0], -20.0, "back to the existing data at the stop");
    assert!(moves.contains(&(3.0, -12.5)), "{moves:?}");
    assert_eq!(moves.last(), Some(&(3.5, -20.0)), "nothing after the glide: {moves:?}");
}

#[test]
fn update_to_end_in_relative_keeps_the_move_to_the_end() {
    let (_, moves) = to_end(true, false);
    // Moved 5 dB up from -10: what follows 5 dB up too.
    assert_eq!(moves, vec![(1.0, -10.0), (1.5, -5.0), (2.0, -15.0), (3.0, -25.0), (4.0, -35.0)]);
    // With RETURN: back to the existing data, which then plays on.
    let (_, moves) = to_end(true, true);
    assert!(moves.contains(&(3.5, -20.0)) && moves.ends_with(&[(4.0, -40.0)]), "{moves:?}");
}

#[test]
fn the_show_keeps_the_settings_the_safes_and_the_mix() {
    let mut r = Rig::new();
    r.take(&[(1.0, -10.0)]);
    for k in [Key::Pan, Key::UpdateToEnd, Key::Relative, Key::Takeover, Key::Latch, Key::Clock] {
        r.press(k, 0.0);
    }
    r.am.set_return_time(4.5);
    assert!(r.am.set_safe(7, true));
    let text = r.am.to_text();
    assert!(text.starts_with("dm2000automix 1\n"), "{text}");
    let b = Automix::from_text(&text);
    for k in Key::ALL {
        assert_eq!(b.is(k), r.am.is(k), "{k:?}");
    }
    assert_eq!(b.return_time(), 4.5);
    assert!(b.is_safe(7) && !b.is_safe(6));
    assert_eq!(b.moves(), r.am.moves());
    assert_eq!(b.to_text(), text);
    // [TOUCH SENSE] still turns on what was chosen last.
    let mut b = b;
    b.press(Key::TouchSense, 0.0);
    b.press(Key::TouchSense, 0.0);
    assert!(b.is(Key::Latch));
    // Foreign or broken text: the defaults.
    for t in ["", "automix 1\nm 1 0 0 -10", "dm2000automix 1\nm x 0 0\nm 1 200 0 0\nm 1 0 99 0\nm NaN 0 0 1"] {
        let a = Automix::from_text(t);
        assert_eq!((a.events(), a.is(Key::Pan), a.is(Key::UpdateToEnd)), (0, true, false), "{t}");
    }
}
