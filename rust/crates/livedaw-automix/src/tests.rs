use super::*;

/// Two strips with a level (0-127 steps, -oo at 0), an ON and a pan each: the
/// level and the ON in group 0 and 1, the pan in 2.
fn rig() -> (Automix, Vec<f32>) {
    let lanes = vec![Lane::level(0.0, 127.0, 0.5, 0), Lane::step(1), Lane::step(2)];
    (Automix::new(2, lanes, 3), vec![100.0, 1.0, 16.0, 100.0, 1.0, 16.0])
}

/// Strip 0's moves of lane `lane`, as (seconds, value).
fn lane(am: &Automix, lane: usize) -> Vec<(f64, f32)> {
    am.mix().moves.iter().filter(|m| m.strip == 0 && m.lane == lane).map(|m| ((m.t * 100.0).round() / 100.0, m.value)).collect()
}

/// A take of strip 0 held: `steps` as (seconds, lane, value), then stopped at 10 s.
fn take(am: &mut Automix, v: &mut [f32], steps: &[(f64, usize, f32)]) {
    am.touch = TouchSense::Touch;
    am.hold(0, true);
    am.start(0.0);
    am.begin_take();
    am.tick(0.0, v);
    for &(t, l, x) in steps {
        v[l] = x;
        am.tick(t, v);
    }
    am.tick(10.0, v);
    am.stop();
    am.hold(0, false);
}

#[test]
fn step_lanes_record_and_replace_while_punched_in() {
    let (mut am, mut v) = rig();
    take(&mut am, &mut v, &[(1.0, 2, 10.0), (2.0, 1, 0.0), (3.0, 2, 20.0)]);
    assert_eq!(lane(&am, 2), vec![(1.0, 10.0), (3.0, 20.0)]);
    assert_eq!(lane(&am, 1), vec![(2.0, 0.0)]);
    // Played back.
    let mut v = vec![100.0, 1.0, 16.0, 100.0, 1.0, 16.0];
    am.start(0.0);
    am.tick(0.0, &mut v);
    am.tick(2.5, &mut v);
    assert_eq!((v[1], v[2]), (0.0, 10.0));
    am.stop();
    // A second pass with only the pan's group on: the ON take stays, the pans are replaced.
    am.set_overwrite(1, false);
    am.hold(0, true);
    am.start(0.0);
    am.begin_take();
    am.tick(0.0, &mut v);
    v[2] = 5.0;
    am.tick(1.5, &mut v);
    am.tick(10.0, &mut v);
    am.stop();
    assert_eq!(lane(&am, 2), vec![(1.5, 5.0)]);
    assert_eq!(lane(&am, 1), vec![(2.0, 0.0)]);
    am.undo();
    assert_eq!(lane(&am, 2), vec![(1.0, 10.0), (3.0, 20.0)]);
}

#[test]
fn a_run_from_the_middle_sets_what_the_data_had_by_then() {
    let (mut am, mut v) = rig();
    take(&mut am, &mut v, &[(1.0, 0, 50.0), (2.0, 2, 3.0), (5.0, 0, 80.0)]);
    let mut v = vec![100.0, 1.0, 16.0, 100.0, 1.0, 16.0];
    am.start(3.0);
    assert!(am.tick(3.0, &mut v));
    assert_eq!((v[0], v[2]), (50.0, 3.0), "chased");
    assert_eq!(am.existing(0, 0), Some(50.0));
    am.tick(5.0, &mut v);
    assert_eq!(v[0], 80.0);
}

#[test]
fn end_rewrites_to_the_end_and_ret_glides_back() {
    let steps = [(1.0, 0, 50.0), (2.0, 0, 60.0), (3.0, 0, 70.0), (4.0, 0, 80.0)];
    // END: what follows the stop is the level where it stopped.
    let (mut am, mut v) = rig();
    take(&mut am, &mut v, &steps);
    am.start(0.0);
    am.begin_take();
    am.tick(1.2, &mut v);
    am.hold(0, true);
    am.tick(1.5, &mut v);
    v[0] = 20.0;
    am.tick(1.6, &mut v);
    assert!(am.finish(true, false).is_empty());
    am.stop();
    assert_eq!(lane(&am, 0), vec![(1.0, 50.0), (1.6, 20.0)]);
    // RELATIVE and END: what follows shifted by the move.
    let (mut am, mut v) = rig();
    take(&mut am, &mut v, &steps);
    am.relative = true;
    am.start(0.0);
    am.begin_take();
    am.tick(1.2, &mut v);
    am.hold(0, true);
    am.tick(1.5, &mut v);
    v[0] = 40.0;
    am.tick(1.6, &mut v);
    am.finish(true, false);
    am.stop();
    assert_eq!(lane(&am, 0), vec![(1.0, 50.0), (1.6, 40.0), (2.0, 50.0), (3.0, 60.0), (4.0, 70.0)]);
    // RET: back to the existing data over its time, which then plays on.
    let (mut am, mut v) = rig();
    take(&mut am, &mut v, &steps);
    am.set_return_time(0.5);
    am.start(0.0);
    am.begin_take();
    am.tick(1.2, &mut v);
    am.hold(0, true);
    am.tick(1.5, &mut v);
    v[0] = 30.0;
    am.tick(1.6, &mut v);
    assert_eq!(am.finish(false, true), vec![(0, 0, 50.0)]);
    am.stop();
    let moves = lane(&am, 0);
    assert!(moves.contains(&(1.6, 30.0)) && moves.contains(&(2.1, 50.0)), "{moves:?}");
    assert!(moves.ends_with(&[(3.0, 70.0), (4.0, 80.0)]) && !moves.contains(&(2.0, 60.0)));
}

#[test]
fn cues_are_recorded_while_a_take_runs_and_played_once() {
    let (mut am, mut v) = rig();
    assert!(!am.record_cue(0, 3, None), "no take");
    am.start(0.0);
    am.begin_take();
    am.tick(1.0, &mut v);
    assert!(am.record_cue(0, 3, None));
    am.tick(2.0, &mut v);
    assert!(am.record_cue(1, 12, Some(1)));
    assert_eq!(am.next_cue(2.0), None, "not played back while it is recorded");
    am.stop();
    am.start(0.0);
    assert_eq!(am.next_cue(1.5).map(|c| c.number), Some(3));
    assert_eq!(am.next_cue(1.5), None);
    assert_eq!(am.next_cue(5.0).map(|c| (c.kind, c.strip)), Some((1, Some(1))));
    assert_eq!(am.cues_before(1.5).len(), 1);
    // Not enabled: nothing to do.
    am.enable = false;
    am.start(0.0);
    assert_eq!(am.next_cue(5.0), None);
}

#[test]
fn abort_throws_the_take_away_for_undo() {
    let (mut am, mut v) = rig();
    take(&mut am, &mut v, &[(1.0, 0, 50.0)]);
    am.hold(0, true);
    am.start(0.0);
    am.begin_take();
    am.tick(0.0, &mut v);
    v[0] = 10.0;
    am.tick(0.5, &mut v);
    am.abort();
    assert!(!am.is_running() && !am.is_rec());
    assert_eq!(lane(&am, 0), vec![(1.0, 50.0)]);
    am.undo();
    assert_eq!(lane(&am, 0), vec![(0.5, 10.0), (1.0, 50.0)], "the aborted take in the undo buffer");
}

fn all(_: usize, l: usize) -> bool {
    l == 0
}

fn no_cue(_: &Cue) -> bool {
    false
}

#[test]
fn erase_copy_move_and_merge() {
    let mut mix = Mix::default();
    for (t, s, v) in [(1.0, 0, 10.0), (2.0, 0, 20.0), (3.0, 1, 30.0), (4.0, 0, 40.0)] {
        mix.moves.push(Move { t, strip: s, lane: 0, value: v });
    }
    mix.cues.push(Cue { t: 2.0, kind: 0, number: 5, strip: None });
    let which = Which { moves: &all, cues: &|c: &Cue| c.kind == 0 };
    let mut m = mix.clone();
    m.erase(1.5, 3.0, &which);
    assert_eq!(m.moves.iter().map(|m| m.t).collect::<Vec<_>>(), vec![1.0, 4.0]);
    assert!(m.cues.is_empty());
    // COPY strip 0's 1-2 s to 10 s on strip 1.
    let only0 = |s: usize, l: usize| s == 0 && l == 0;
    let which0 = Which { moves: &only0, cues: &no_cue };
    let mut m = mix.clone();
    m.copy(None, 1.0, 2.0, &which0, 10.0, Some((0, 1)), false, true);
    assert!(m.moves.iter().any(|x| x.t == 10.0 && x.strip == 1 && x.value == 10.0));
    assert!(m.moves.iter().any(|x| x.t == 11.0 && x.strip == 1 && x.value == 20.0));
    assert_eq!(m.moves.len(), 6);
    // MOVE strip 0's 1-2 s to 3.5 s: gone from where they were; 4 s, in the destination, overwritten.
    let mut m = mix.clone();
    m.copy(None, 1.0, 2.0, &which0, 3.5, None, true, true);
    let at: Vec<(f64, usize)> = m.moves.iter().map(|x| (x.t, x.strip)).collect();
    assert_eq!(at, vec![(3.0, 1), (3.5, 0), (4.5, 0)]);
    // MERGE from another mix: nothing at the destination deleted.
    let mut m = mix.clone();
    m.copy(Some(&mix), 1.0, 1.0, &which0, 4.0, None, false, false);
    assert_eq!(m.moves.iter().filter(|x| x.t == 4.0).count(), 2);
}

#[test]
fn trim_moves_the_levels_with_its_fades() {
    let mut mix = Mix::default();
    mix.moves.push(Move { t: 0.0, strip: 0, lane: 0, value: 100.0 });
    mix.moves.push(Move { t: 5.0, strip: 0, lane: 0, value: 90.0 });
    let which = Which { moves: &all, cues: &no_cue };
    let mut m = mix.clone();
    m.trim(2.0, 8.0, &which, 0.0, 0.0, &|_, v, k| v - 10.0 * k);
    assert_eq!(m.value_at(0, 0, 1.0), Some(100.0));
    assert_eq!(m.value_at(0, 0, 2.0), Some(90.0));
    assert_eq!(m.value_at(0, 0, 6.0), Some(80.0));
    assert_eq!(m.value_at(0, 0, 8.0), Some(90.0), "its own level again at the Out Time");
    // With a second's fade in: half way at half a second.
    let mut m = mix.clone();
    m.trim(2.0, 8.0, &which, 1.0, 1.0, &|_, v, k| v - 10.0 * k);
    assert_eq!(m.value_at(0, 0, 2.0), Some(100.0));
    assert!((m.value_at(0, 0, 2.5).unwrap() - 95.0).abs() < 0.01);
    assert_eq!(m.value_at(0, 0, 4.0), Some(90.0));
    assert!((m.value_at(0, 0, 7.5).unwrap() - 85.0).abs() < 0.01);
}

/// Two strips with a level held to punch in (group 0) and a pan punched in by moving it (group 1).
fn moved_rig() -> (Automix, Vec<f32>) {
    let lanes = vec![Lane::level(0.0, 127.0, 0.5, 0), Lane::step(1).moved_in()];
    (Automix::new(2, lanes, 2), vec![100.0, 16.0, 100.0, 16.0])
}

#[test]
fn a_lane_punched_in_by_moving_records_from_its_move_to_the_end_of_the_take() {
    let (mut am, mut v) = moved_rig();
    assert!(am.lanes()[1].by_moving && !am.lanes()[0].by_moving);
    // A first take of both pans (no TOUCH SENSE: every lane of every strip).
    am.start(0.0);
    am.begin_take();
    am.tick(0.0, &mut v);
    v[1] = 10.0;
    v[3] = 10.0;
    am.tick(1.0, &mut v);
    v[1] = 20.0;
    v[3] = 20.0;
    am.tick(3.0, &mut v);
    am.stop();
    // TOUCH: strip 0 held moves its level; its pan isn't punched in, strip 1's pan is when moved.
    am.touch = TouchSense::Touch;
    v = vec![100.0, 16.0, 100.0, 16.0];
    am.start(0.0);
    am.begin_take();
    am.tick(0.0, &mut v);
    am.hold(0, true);
    v[0] = 80.0;
    am.tick(0.5, &mut v);
    assert!(am.is_lane_punched(0, 0) && !am.is_lane_punched(0, 1) && !am.is_punched(1));
    am.tick(1.0, &mut v);
    assert_eq!(v[1], 10.0, "the held strip's pan plays");
    v[3] = 5.0;
    am.tick(2.0, &mut v);
    assert!(am.is_lane_punched(1, 1) && am.is_punched(1));
    am.hold(0, false);
    am.tick(3.0, &mut v);
    assert!(!am.is_punched(0) && am.is_lane_punched(1, 1), "a moved lane stays in to the take's end");
    assert_eq!((v[1], v[3]), (20.0, 5.0));
    am.stop();
    let pans =
        |s: usize| am.mix().moves.iter().filter(|m| m.strip == s && m.lane == 1).map(|m| (m.t, m.value)).collect::<Vec<_>>();
    assert_eq!(pans(0), vec![(1.0, 10.0), (3.0, 20.0)]);
    assert_eq!(pans(1), vec![(1.0, 10.0), (2.0, 5.0)]);
}

#[test]
fn a_safe_strip_never_punches_in() {
    let (mut am, mut v) = moved_rig();
    am.set_safe(1, true);
    assert!(am.is_safe(1) && !am.is_safe(0) && !am.is_safe(9));
    am.start(0.0);
    am.begin_take();
    am.tick(0.0, &mut v);
    v[0] = 50.0;
    v[2] = 50.0;
    v[3] = 1.0;
    am.tick(1.0, &mut v);
    assert!(am.is_punched(0) && !am.is_punched(1));
    am.stop();
    assert!(am.mix().moves.iter().all(|m| m.strip == 0));
}

#[test]
fn end_glides_goes_back_over_returns_time_then_stays() {
    let steps = [(1.0, 0, 50.0), (2.0, 0, 60.0), (3.0, 0, 70.0), (4.0, 0, 80.0)];
    let (mut am, mut v) = rig();
    take(&mut am, &mut v, &steps);
    am.end_glides = true;
    am.set_return_time(1.0);
    am.start(0.0);
    am.begin_take();
    am.tick(1.2, &mut v);
    am.hold(0, true);
    am.tick(1.5, &mut v);
    v[0] = 30.0;
    am.tick(1.6, &mut v);
    assert_eq!(am.finish(true, true), vec![(0, 0, 50.0)]);
    am.stop();
    let moves = lane(&am, 0);
    assert!(moves.contains(&(2.1, 40.0)), "half way at half the time: {moves:?}");
    assert_eq!(moves.last(), Some(&(2.6, 50.0)), "then nothing: {moves:?}");
}

#[test]
fn an_armed_strip_punches_in_whole_and_punch_out_lets_it_go() {
    // The DM2000's [AUTO] keys: with arm_only, TOUCH SENSE off records only the armed strips.
    let (mut am, mut v) = rig();
    am.arm_only = true;
    am.set_armed(1, true);
    assert!(am.is_armed(1) && !am.is_armed(0));
    am.start(0.0);
    am.begin_take();
    am.tick(0.0, &mut v);
    v[0] = 50.0;
    v[3] = 60.0;
    v[5] = 4.0;
    am.tick(1.0, &mut v);
    assert!(am.is_punched(1) && !am.is_punched(0));
    // Punched out whole: no longer armed, its moves after it not recorded.
    am.punch_out(1);
    am.tick(2.0, &mut v);
    assert!(!am.is_punched(1) && !am.is_armed(1));
    v[3] = 70.0;
    am.tick(3.0, &mut v);
    am.stop();
    let mut strip1: Vec<(usize, f32)> = am.mix().moves.iter().filter(|m| m.strip == 1).map(|m| (m.lane, m.value)).collect();
    strip1.sort_by_key(|m| m.0);
    assert_eq!(strip1, vec![(0, 60.0), (2, 4.0)], "the level and the pan, before the punch out");
    assert!(am.mix().moves.iter().all(|m| m.strip != 0), "the strip not armed records nothing");
    // A safe strip never punches in, armed or not.
    am.set_safe(0, true);
    am.set_armed(0, true);
    am.start(0.0);
    am.begin_take();
    am.tick(0.0, &mut v);
    v[0] = 10.0;
    am.tick(1.0, &mut v);
    assert!(!am.is_punched(0));
    am.stop();
}

#[test]
fn an_armed_strip_records_its_moved_lanes_under_touch_sense_too() {
    // Lanes punched in by moving: armed, they record from the start of the take anyway.
    let lanes = vec![Lane::level(0.0, 127.0, 0.5, 0), Lane::step(1).moved_in(), Lane::step(2).moved_in()];
    let mut am = Automix::new(2, lanes, 3);
    let mut v = vec![100.0, 1.0, 16.0, 100.0, 1.0, 16.0];
    am.touch = TouchSense::Touch;
    am.arm_only = true;
    am.set_armed(0, true);
    am.start(0.0);
    am.begin_take();
    am.tick(0.0, &mut v);
    assert!(am.is_lane_punched(0, 0) && am.is_lane_punched(0, 1) && am.is_lane_punched(0, 2));
    assert!(!am.is_lane_punched(1, 0), "not armed, not held");
    am.stop();
}

#[test]
fn a_strip_with_its_playback_off_doesnt_play() {
    let (mut am, mut v) = rig();
    take(&mut am, &mut v, &[(1.0, 0, 50.0), (1.0, 2, 30.0)]);
    let mut v = vec![100.0, 1.0, 16.0, 100.0, 1.0, 16.0];
    am.set_playback(0, false);
    assert!(!am.is_playback(0) && am.is_playback(1));
    am.start(0.0);
    am.tick(0.0, &mut v);
    am.tick(2.0, &mut v);
    assert_eq!((v[0], v[2]), (100.0, 16.0), "nothing played");
    am.stop();
    // From after the start, the chase doesn't set it either; on again, it plays.
    am.start(5.0);
    am.tick(5.0, &mut v);
    assert_eq!(v[0], 100.0);
    am.stop();
    am.set_playback(0, true);
    am.start(5.0);
    am.tick(5.0, &mut v);
    assert_eq!((v[0], v[2]), (50.0, 30.0));
}
