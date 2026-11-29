//! A PRO2's own settings (`livedaw_engine::pro2`) in a show and in a scene.

use livedaw_engine::config::{ConsoleConfig, Counts};
use livedaw_engine::params::StripKind;
use livedaw_engine::pro2::{direct_mode, flag, mix_mode, safe};
use livedaw_engine::profile::Profile;
use livedaw_engine::routing::DirectSource;
use livedaw_engine::sources::source_index;
use livedaw_engine::Engine;
use livedaw_session::console::{apply, capture, load_console, save_console, section, NoPlugins};
use std::sync::atomic::Ordering::Relaxed;

fn pro2() -> Engine {
    let engine = Engine::new(0);
    engine.configure(&ConsoleConfig { profile: Profile::MidasPro2, counts: Counts::PRO2 });
    engine
}

#[test]
fn a_show_keeps_the_mix_modes_links_mcas_direct_outputs_and_sis() {
    let engine = pro2();
    let aux3 = engine.strip_at(StripKind::Bus, 2).unwrap();
    engine.pro2_set_mix_mode(&aux3, mix_mode::MIX_MINUS);
    aux3.pro2.mca_db[5].store(-7.5);
    engine.pro2_set_linked(&aux3, true); // the even one takes the odd one's mode and MCAs
    let aux9 = engine.strip_at(StripKind::Bus, 8).unwrap();
    engine.pro2_set_linked(&aux9, false);
    let ch = engine.strip_at(StripKind::Channel, 4).unwrap();
    ch.pro2.direct_mode.store(direct_mode::PRE_PROCESSING, Relaxed);
    ch.pro2.direct_db.store(4.0);
    ch.pro2.direct_mute.store(true, Relaxed);
    ch.pro2.sis.store(true, Relaxed);
    ch.pro2.sis_image.store(80.0);
    let mtx = engine.strip_at(StripKind::Matrix, 1).unwrap();
    mtx.pro2.mca_db[0].store(-3.0);

    let console = save_console(&engine, &mut NoPlugins);
    let other = pro2();
    let warnings = load_console(&other, &console, &mut NoPlugins, true);
    assert!(warnings.is_empty(), "{warnings:?}");

    let (aux3, aux4) = (other.strip_at(StripKind::Bus, 2).unwrap(), other.strip_at(StripKind::Bus, 3).unwrap());
    assert_eq!(aux3.pro2.mix_mode.load(Relaxed), mix_mode::MIX_MINUS);
    assert_eq!(aux4.pro2.mix_mode.load(Relaxed), mix_mode::MIX_MINUS, "the pair takes the odd one's mode");
    assert!(aux3.pro2.linked.load(Relaxed) && aux4.pro2.linked.load(Relaxed));
    assert_eq!(aux4.pro2.mca_db[5].load(), -7.5);
    assert!(!other.strip_at(StripKind::Bus, 9).unwrap().pro2.linked.load(Relaxed), "aux 9-10 unlinked");
    let ch = other.strip_at(StripKind::Channel, 4).unwrap();
    assert_eq!(ch.pro2.direct_mode.load(Relaxed), direct_mode::PRE_PROCESSING);
    assert_eq!(ch.pro2.direct_db.load(), 4.0);
    assert!(ch.pro2.direct_mute.load(Relaxed) && ch.pro2.sis.load(Relaxed));
    assert_eq!(ch.pro2.sis_image.load(), 80.0);
    assert_eq!(other.strip_at(StripKind::Matrix, 1).unwrap().pro2.mca_db[0].load(), -3.0);
    // Untouched strips keep a new console's settings: aux 11-16 stereo groups.
    let aux11 = other.strip_at(StripKind::Bus, 10).unwrap();
    assert!(aux11.pro2.linked.load(Relaxed) && aux11.pro2.mix_mode.load(Relaxed) == mix_mode::GROUP);
}

#[test]
fn a_scene_recalls_them_with_the_sends() {
    let engine = pro2();
    let aux1 = engine.strip_at(StripKind::Bus, 0).unwrap();
    let ch = engine.strip_at(StripKind::Channel, 0).unwrap();
    let scene = capture(&engine, section::ALL, None, &mut NoPlugins);
    engine.pro2_set_mix_mode(&aux1, mix_mode::GROUP);
    aux1.pro2.mca_db[1].store(-10.0);
    ch.pro2.sis.store(true, Relaxed);
    // Not the sends: nothing of it changes.
    apply(&engine, &scene, section::ALL & !section::SENDS, None, false, None, &mut NoPlugins);
    assert_eq!(aux1.pro2.mix_mode.load(Relaxed), mix_mode::GROUP);
    apply(&engine, &scene, section::SENDS, None, false, None, &mut NoPlugins);
    assert_eq!(aux1.pro2.mix_mode.load(Relaxed), mix_mode::MIX);
    assert_eq!(aux1.pro2.mca_db[1].load(), 0.0);
    assert!(!ch.pro2.sis.load(Relaxed));
}

/// Channel 1 changed in every part a safe keeps, after `scene` was taken.
fn change_channel_1(engine: &Engine) {
    let ch = engine.strip_at(StripKind::Channel, 0).unwrap();
    let p = &ch.params;
    p.eq().on.store(!p.eq().on.load(Relaxed), Relaxed);
    p.filter().low_cut.store(!p.filter().low_cut.load(Relaxed), Relaxed);
    p.gate().on.store(!p.gate().on.load(Relaxed), Relaxed);
    p.dynamics().on.store(!p.dynamics().on.load(Relaxed), Relaxed);
    p.input.trim_db.store(6.0);
    ch.pro2.direct_db.store(-12.0);
    p.mute.store(true, Relaxed);
    ch.pro2.direct_mute.store(true, Relaxed);
    p.fader_db.store(-20.0);
    p.pan.store(0.5);
    ch.pro2.sis.store(true, Relaxed);
}

#[test]
fn the_channel_safes_keep_their_parts_through_a_recall() {
    let engine = pro2();
    let ch = engine.strip_at(StripKind::Channel, 0).unwrap();
    let p = &ch.params;
    let scene = capture(&engine, section::ALL, None, &mut NoPlugins);
    let (eq, low_cut, gate, comp) =
        (p.eq().on.load(Relaxed), p.filter().low_cut.load(Relaxed), p.gate().on.load(Relaxed), p.dynamics().on.load(Relaxed));
    let fader = p.fader_db.load();

    // EQ and MUTE: the EQ, the filters and the mutes stay; the dynamics and the fader are the scene's.
    change_channel_1(&engine);
    ch.pro2.safes.store(safe::EQ | safe::MUTE, Relaxed);
    apply(&engine, &scene, section::ALL, None, true, None, &mut NoPlugins);
    assert_eq!(p.eq().on.load(Relaxed), !eq);
    assert_eq!(p.filter().low_cut.load(Relaxed), !low_cut);
    assert!(p.mute.load(Relaxed) && ch.pro2.direct_mute.load(Relaxed));
    assert_eq!((p.gate().on.load(Relaxed), p.dynamics().on.load(Relaxed)), (gate, comp));
    assert_eq!(p.fader_db.load(), fader);
    assert_eq!(p.input.trim_db.load(), 0.0);
    assert_eq!(ch.pro2.safes.load(Relaxed), safe::EQ | safe::MUTE, "a recall leaves the safes");

    // DYN, MIC and FADER: the other way round.
    change_channel_1(&engine);
    ch.pro2.safes.store(safe::DYN | safe::MIC | safe::FADER, Relaxed);
    apply(&engine, &scene, section::ALL, None, true, None, &mut NoPlugins);
    assert_eq!((p.gate().on.load(Relaxed), p.dynamics().on.load(Relaxed)), (!gate, !comp));
    assert_eq!((p.input.trim_db.load(), ch.pro2.direct_db.load()), (6.0, -12.0));
    assert_eq!((p.fader_db.load(), p.pan.load()), (-20.0, 0.5));
    assert!(ch.pro2.sis.load(Relaxed));
    assert_eq!(p.eq().on.load(Relaxed), eq);
    assert!(!p.mute.load(Relaxed) && !ch.pro2.direct_mute.load(Relaxed));

    // Not respecting safes (a RESTORE, NO GLOB): all of it is the scene's.
    change_channel_1(&engine);
    apply(&engine, &scene, section::ALL, None, false, None, &mut NoPlugins);
    assert_eq!((p.input.trim_db.load(), p.fader_db.load()), (0.0, fader));
    assert!(!ch.pro2.sis.load(Relaxed));
}

#[test]
fn a_mic_safe_input_keeps_its_source_and_its_direct_outputs_patch() {
    let engine = pro2();
    let ch = engine.strip_at(StripKind::Channel, 0).unwrap();
    let source = source_index(ch.params.input_left.load(Relaxed)).expect("channel 1 hears a source");
    let gain = &engine.sources().get(source).unwrap().gain_db;
    let direct = DirectSource { kind: StripKind::Channel, number: 1, side: 0, post: false }.code();
    let other = DirectSource { kind: StripKind::Channel, number: 2, side: 0, post: false }.code();
    let port = |i: usize| engine.output_patch().ports[i].load(Relaxed);
    engine.output_patch().set(3, direct);
    engine.output_patch().set(5, -1);
    let scene = capture(&engine, section::ALL, None, &mut NoPlugins);
    let scene_4 = port(4);
    gain.store(gain.load() + 10.0);
    engine.output_patch().set(3, -1);
    engine.output_patch().set(4, direct);
    engine.output_patch().set(5, other);
    let changed = gain.load();

    ch.pro2.safes.store(safe::MIC, Relaxed);
    apply(&engine, &scene, section::ALL, None, true, None, &mut NoPlugins);
    assert_eq!(gain.load(), changed, "the gain is the input's own");
    assert_eq!((port(3), port(4)), (-1, direct), "the direct output stays where it was patched");
    assert_eq!(port(5), -1, "another channel's direct output is the scene's");

    ch.pro2.safes.store(0, Relaxed);
    apply(&engine, &scene, section::ALL, None, true, None, &mut NoPlugins);
    assert_ne!(gain.load(), changed);
    assert_eq!((port(3), port(4)), (direct, scene_4));
}

#[test]
fn an_aux_sends_fader_safe_keeps_its_mode_and_trim() {
    let engine = pro2();
    let aux1 = engine.strip_at(StripKind::Bus, 0).unwrap();
    let scene = capture(&engine, section::ALL, None, &mut NoPlugins);
    engine.pro2_set_mix_mode(&aux1, mix_mode::GROUP);
    aux1.params.input.trim_db.store(-4.0);
    aux1.params.fader_db.store(-9.0);
    aux1.params.mute.store(true, Relaxed);
    aux1.pro2.safes.store(safe::FADER, Relaxed);
    apply(&engine, &scene, section::ALL, None, true, None, &mut NoPlugins);
    assert_eq!(aux1.pro2.mix_mode.load(Relaxed), mix_mode::GROUP);
    assert_eq!((aux1.params.input.trim_db.load(), aux1.params.fader_db.load()), (-4.0, -9.0));
    assert!(!aux1.params.mute.load(Relaxed), "the mute is MUTE safe's");
}

#[test]
fn a_show_keeps_the_safes() {
    let engine = pro2();
    let ch = engine.strip_at(StripKind::Channel, 6).unwrap();
    ch.pro2.safes.store(safe::MIC | safe::FADER, Relaxed);
    ch.params.recall_safe.store(true, Relaxed);
    let console = save_console(&engine, &mut NoPlugins);
    let other = pro2();
    assert!(load_console(&other, &console, &mut NoPlugins, true).is_empty());
    let ch = other.strip_at(StripKind::Channel, 6).unwrap();
    assert_eq!(ch.pro2.safes.load(Relaxed), safe::MIC | safe::FADER);
    assert!(ch.params.recall_safe.load(Relaxed));
    assert_eq!(other.strip_at(StripKind::Channel, 5).unwrap().pro2.safes.load(Relaxed), 0);
}

#[test]
fn the_vcas_mute_and_fader_safes_keep_them_through_a_recall_and_a_show() {
    let engine = pro2();
    let (vca1, vca2) = (&engine.controls.dcas[0], &engine.controls.dcas[1]);
    vca1.fader_db.store(-5.0);
    vca2.fader_db.store(-5.0);
    let scene = capture(&engine, section::ALL, None, &mut NoPlugins);
    for v in [vca1, vca2] {
        v.fader_db.store(-30.0);
        v.mute.store(true, Relaxed);
    }
    engine.pro2.vca_safes[0].store(safe::FADER, Relaxed);
    engine.pro2.vca_safes[1].store(safe::MUTE | safe::EQ, Relaxed); // EQ is no VCA safe
    assert_eq!(engine.pro2.vca_safes(1), safe::MUTE);
    apply(&engine, &scene, section::ALL, None, true, None, &mut NoPlugins);
    assert_eq!(vca1.fader_db.load(), -30.0, "FADER keeps the level");
    assert!(!vca1.mute.load(Relaxed), "the mute is the scene's");
    assert!(vca2.mute.load(Relaxed), "MUTE keeps the mute");
    assert_eq!(vca2.fader_db.load(), -5.0);
    // Not respecting safes: the scene's.
    apply(&engine, &scene, section::ALL, None, false, None, &mut NoPlugins);
    assert_eq!(vca1.fader_db.load(), -5.0);
    assert!(!vca2.mute.load(Relaxed));

    // Saved with the show, not with a scene; a new show has none.
    let console = save_console(&engine, &mut NoPlugins);
    let other = pro2();
    assert!(load_console(&other, &console, &mut NoPlugins, true).is_empty());
    assert_eq!((other.pro2.vca_safes(0), other.pro2.vca_safes(1), other.pro2.vca_safes(2)), (safe::FADER, safe::MUTE, 0));
    engine.configure(&ConsoleConfig { profile: Profile::MidasPro2, counts: Counts::PRO2 });
    assert_eq!(engine.pro2.vca_safes(0), 0);
}

#[test]
fn the_30_hz_filter_and_input_zone_are_recalled_and_kept_by_mic_safe() {
    let engine = pro2();
    let ch = engine.strip_at(StripKind::Channel, 2).unwrap();
    let ret = engine.strip_at(StripKind::Aux, 0).unwrap();
    let mtx = engine.strip_at(StripKind::Matrix, 0).unwrap();
    let scene = capture(&engine, section::ALL, None, &mut NoPlugins);
    ch.pro2.flags.store(flag::HP30, Relaxed);
    ret.pro2.flags.store(flag::HP30 | flag::INPUT_ZONE, Relaxed);
    mtx.pro2.flags.store(flag::INPUT_ZONE, Relaxed);

    // A show keeps them.
    let console = save_console(&engine, &mut NoPlugins);
    let other = pro2();
    assert!(load_console(&other, &console, &mut NoPlugins, true).is_empty());
    assert_eq!(other.strip_at(StripKind::Channel, 2).unwrap().pro2.flags.load(Relaxed), flag::HP30);
    assert_eq!(other.strip_at(StripKind::Aux, 0).unwrap().pro2.flags.load(Relaxed), flag::HP30 | flag::INPUT_ZONE);
    assert_eq!(other.strip_at(StripKind::Matrix, 0).unwrap().pro2.flags.load(Relaxed), flag::INPUT_ZONE);

    // MIC safe keeps them; a scene recalls the rest.
    ret.pro2.safes.store(safe::MIC, Relaxed);
    mtx.pro2.safes.store(safe::MIC, Relaxed);
    apply(&engine, &scene, section::ALL, None, true, None, &mut NoPlugins);
    assert_eq!(ch.pro2.flags.load(Relaxed), 0, "the scene's: off");
    assert_eq!(ret.pro2.flags.load(Relaxed), flag::HP30 | flag::INPUT_ZONE);
    assert_eq!(mtx.pro2.flags.load(Relaxed), flag::INPUT_ZONE);
    apply(&engine, &scene, section::ALL, None, false, None, &mut NoPlugins);
    assert_eq!((ret.pro2.flags.load(Relaxed), mtx.pro2.flags.load(Relaxed)), (0, 0));
}

// ---- the Automation screen, the scope screens, copy and paste --------------------------------

use livedaw_session::pro2_copy::{self, area};
use livedaw_session::pro2_scenes::{self, store};
use livedaw_session::pro2_scope::part;
use livedaw_session::{Show, StripRef};

fn ch_ref(n: i32) -> StripRef {
    StripRef::new(StripKind::Channel, n)
}

/// The cue list's row with number `number`.
fn row_of(show: &Show, number: i32) -> usize {
    pro2_scenes::rows(show).iter().position(|r| r.number == number).unwrap_or_else(|| panic!("no row {number}"))
}

fn store_at(show: &mut Show, engine: &Engine, number: i32, option: i32, name: &str) -> i32 {
    let row = row_of(show, number);
    pro2_scenes::store(show, engine, &mut NoPlugins, row, option, name, "", false).expect("stored")
}

#[test]
fn the_recall_scope_saved_with_a_scene_leaves_its_sections_as_they_are() {
    let engine = pro2();
    let mut show = Show::new();
    let (ch1, ch2, ch3) = (
        engine.strip_at(StripKind::Channel, 0).unwrap(),
        engine.strip_at(StripKind::Channel, 1).unwrap(),
        engine.strip_at(StripKind::Channel, 2).unwrap(),
    );
    show.pro2.recall_scope.set_strip(ch_ref(1), part::EQ | part::MUTE);
    show.pro2.recall_scope.set_strip(ch_ref(3), part::ALL);
    show.pro2.recall_scope.set_vca(0, part::FADER);
    show.pro2.recall_scope.set_fx(0b10);
    let a = store_at(&mut show, &engine, 100, store::TO_EMPTY, "Act 1");
    assert_eq!(show.scene(a).unwrap().pro2_scope.strip(&ch_ref(1)), part::EQ | part::MUTE);
    // The screen's selection changing later leaves the stored scene's.
    show.pro2.recall_scope.set_strip(ch_ref(1), 0);

    let eq = ch1.params.eq().on.load(Relaxed);
    ch1.params.eq().on.store(!eq, Relaxed);
    ch1.params.mute.store(true, Relaxed);
    ch1.params.fader_db.store(-20.0);
    ch2.params.fader_db.store(-20.0);
    ch3.params.fader_db.store(-20.0);
    engine.controls.dcas[0].fader_db.store(-15.0);
    engine.controls.dcas[1].fader_db.store(-15.0);
    show.recall_scene(&engine, &mut NoPlugins, a);
    assert_eq!(ch1.params.eq().on.load(Relaxed), !eq, "EQ out of scene");
    assert!(ch1.params.mute.load(Relaxed), "MUTE out of scene");
    assert_ne!(ch1.params.fader_db.load(), -20.0, "the fader is the scene's");
    assert_ne!(ch2.params.fader_db.load(), -20.0);
    assert_eq!(ch3.params.fader_db.load(), -20.0, "all of channel 3 out of scene");
    assert_eq!(engine.controls.dcas[0].fader_db.load(), -15.0, "VCA 1's fader out of scene");
    assert_ne!(engine.controls.dcas[1].fader_db.load(), -15.0);

    // Saved with the show, the screens' selections too.
    let xml = show.to_xml(&engine, &mut NoPlugins);
    let mut other = Show::new();
    other.load_from_xml(&engine, &mut NoPlugins, &xml, true).unwrap();
    assert_eq!(other.scene(a).unwrap().pro2_scope, show.scene(a).unwrap().pro2_scope);
    assert_eq!(other.scene(a).unwrap().number, 100);
    assert_eq!(other.pro2.recall_scope, show.pro2.recall_scope);
    assert_eq!(other.pro2.recall_scope.fx(), 0b10);
}

#[test]
fn the_store_scope_keeps_an_overwritten_scenes_values_and_leaves_a_new_scenes_out() {
    let engine = pro2();
    let mut show = Show::new();
    let ch1 = engine.strip_at(StripKind::Channel, 0).unwrap();
    ch1.params.fader_db.store(-10.0);
    let a = store_at(&mut show, &engine, 100, store::TO_EMPTY, "A");

    show.pro2.store_scope.set_strip(ch_ref(1), part::FADER);
    ch1.params.fader_db.store(-20.0);
    ch1.params.input.trim_db.store(5.0);
    store_at(&mut show, &engine, 100, store::OVERWRITE, "A");
    ch1.params.fader_db.store(-40.0);
    ch1.params.input.trim_db.store(0.0);
    show.recall_scene(&engine, &mut NoPlugins, a);
    assert_eq!(ch1.params.fader_db.load(), -10.0, "the scene kept its own fader");
    assert_eq!(ch1.params.input.trim_db.load(), 5.0, "the rest was stored");

    // A new scene holds no fader for channel 1: a recall leaves it.
    let b = store_at(&mut show, &engine, 200, store::TO_EMPTY, "B");
    assert_eq!(show.scene(b).unwrap().pro2_scope.strip(&ch_ref(1)), part::FADER);
    ch1.params.fader_db.store(-30.0);
    show.recall_scene(&engine, &mut NoPlugins, b);
    assert_eq!(ch1.params.fader_db.load(), -30.0);

    // Overwrite Safe parameters? stores it all, and the scene recalls it again.
    let row = row_of(&show, 200);
    pro2_scenes::store(&mut show, &engine, &mut NoPlugins, row, store::OVERWRITE, "B", "", true).unwrap();
    assert_eq!(show.scene(b).unwrap().pro2_scope.strip(&ch_ref(1)), 0);
    ch1.params.fader_db.store(-50.0);
    show.recall_scene(&engine, &mut NoPlugins, b);
    assert_eq!(ch1.params.fader_db.load(), -30.0);
}

#[test]
fn point_scenes_are_stored_inserted_pasted_reordered_and_expanded() {
    let engine = pro2();
    let mut show = Show::new();
    assert_eq!(pro2_scenes::rows(&show), vec![pro2_scenes::Row { number: 100, scene: None }], "an empty show offers 1.00");
    assert_eq!(pro2_scenes::store_options(&show, 0), 1 << store::INSERT_BEFORE | 1 << store::TO_EMPTY);
    let a = store_at(&mut show, &engine, 100, store::TO_EMPTY, "A");
    let row = row_of(&show, 100);
    assert_eq!(pro2_scenes::store_options(&show, row), 1 << store::INSERT_BEFORE | 1 << store::TO_NEXT | 1 << store::OVERWRITE);
    let b = pro2_scenes::store(&mut show, &engine, &mut NoPlugins, row, store::TO_NEXT, "B", "the second", false).unwrap();
    assert_eq!((a, b, show.current_scene()), (0, 1, 1));
    assert_eq!(show.scene(b).unwrap().notes, "the second");
    let numbers: Vec<i32> = pro2_scenes::rows(&show).iter().map(|r| r.number).collect();
    assert_eq!(numbers, vec![100, 200, 300]);

    // Insert before 2.00: point scene 1.10; 1.00 opens.
    let c = store_at(&mut show, &engine, 200, store::INSERT_BEFORE, "C");
    assert_eq!((c, pro2_scenes::numbers(show.scenes())), (1, vec![100, 110, 200]));
    let rows = pro2_scenes::rows(&show);
    assert_eq!(rows.iter().filter(|r| (110..200).contains(&r.number)).count(), 9, "1.10 to 1.90");
    let r = row_of(&show, 100);
    assert!(pro2_scenes::unexpand(&mut show, r).is_err(), "1.10 holds a scene");
    // EXPAND 2.00 and UNEXPAND it from one of its point scenes.
    let r = row_of(&show, 200);
    assert!(pro2_scenes::expand(&mut show, r));
    assert!(pro2_scenes::rows(&show).iter().any(|r| r.number == 250 && r.scene.is_none()));
    let r = row_of(&show, 250);
    assert!(pro2_scenes::unexpand(&mut show, r).is_ok());
    assert!(!pro2_scenes::rows(&show).iter().any(|r| r.number == 250));
    // A point scene opens its own ten; one under a point scene has none.
    let r = row_of(&show, 120);
    assert!(pro2_scenes::expand(&mut show, r));
    assert!(pro2_scenes::rows(&show).iter().any(|r| r.number == 121));
    let r = row_of(&show, 121);
    assert!(!pro2_scenes::expand(&mut show, r));
    let r = row_of(&show, 120);
    assert!(pro2_scenes::unexpand(&mut show, r).is_ok());

    // COPY 1.00, PASTE before 2.00 (1.20) and into the empty 3.00.
    let r = row_of(&show, 100);
    assert!(pro2_scenes::copy(&mut show, r));
    let r = row_of(&show, 200);
    let p = pro2_scenes::paste(&mut show, r).unwrap();
    assert_eq!((show.scene(p).unwrap().name.as_str(), show.scene(p).unwrap().number), ("A", 120));
    let r = row_of(&show, 300);
    let q = pro2_scenes::paste(&mut show, r).unwrap();
    assert_eq!(show.scene(q).unwrap().number, 300);
    assert_eq!(show.current_scene(), 1, "pasting leaves the current scene, the last stored (C)");
    assert_eq!(show.scene(1).unwrap().name, "C");

    // DELETE: not the scene last recalled; a point scene's place stays open.
    assert!(pro2_scenes::delete(&mut show, 1).is_err());
    pro2_scenes::delete(&mut show, p).unwrap();
    assert!(pro2_scenes::rows(&show).iter().any(|r| r.number == 120 && r.scene.is_none()));

    // REORDER SCENES: B (now third) then the first A go where B was; the numbers stay.
    let names = |s: &Show| s.scenes().iter().map(|x| x.name.clone()).collect::<Vec<_>>();
    assert_eq!(names(&show), ["A", "C", "B", "A"]);
    assert!(pro2_scenes::reorder(&mut show, &[2, 0]));
    assert_eq!(names(&show), ["C", "B", "A", "A"]);
    assert_eq!(pro2_scenes::numbers(show.scenes()), vec![100, 110, 200, 300]);
    assert_eq!(show.current_scene(), 0, "the current scene moved with C");

    // The numbers and the expanded scenes go with the show.
    show.pro2.expanded.push(300);
    let xml = show.to_xml(&engine, &mut NoPlugins);
    let mut other = Show::new();
    other.load_from_xml(&engine, &mut NoPlugins, &xml, true).unwrap();
    assert_eq!(pro2_scenes::rows(&other), pro2_scenes::rows(&show));
    assert!(other.pro2.copied.is_none(), "the copied scene is not saved");
}

#[test]
fn a_pro2_passes_over_skipped_scenes_only_in_a_rehearsal() {
    let engine = pro2();
    let mut show = Show::new();
    for (n, name) in [(100, "1"), (200, "2"), (300, "3")] {
        store_at(&mut show, &engine, n, store::TO_EMPTY, name);
    }
    show.scene_mut(1).unwrap().skip = true;
    show.recall_scene(&engine, &mut NoPlugins, 0);
    show.recall_next(&engine, &mut NoPlugins);
    assert_eq!(show.current_scene(), 1, "out of a rehearsal the skip is ignored");
    show.recall_scene(&engine, &mut NoPlugins, 0);
    show.pro2.rehearsal = true;
    show.recall_next(&engine, &mut NoPlugins);
    assert_eq!(show.current_scene(), 2, "a rehearsal misses it out");
    show.recall_previous(&engine, &mut NoPlugins);
    assert_eq!(show.current_scene(), 0);
    // Another console passes over it always.
    let wing = Engine::new(0);
    show.pro2.rehearsal = false;
    show.recall_scene(&wing, &mut NoPlugins, 0);
    show.recall_next(&wing, &mut NoPlugins);
    assert_eq!(show.current_scene(), 2);
}

#[test]
fn copy_and_paste_take_a_channels_detail_areas() {
    let engine = pro2();
    let (ch1, ch2, ch3) = (
        engine.strip_at(StripKind::Channel, 0).unwrap(),
        engine.strip_at(StripKind::Channel, 1).unwrap(),
        engine.strip_at(StripKind::Channel, 2).unwrap(),
    );
    ch1.set_name("Kick");
    ch1.params.eq().on.store(!ch2.params.eq().on.load(Relaxed), Relaxed);
    ch1.params.filter().low_cut.store(!ch2.params.filter().low_cut.load(Relaxed), Relaxed);
    ch1.params.gate().on.store(!ch2.params.gate().on.load(Relaxed), Relaxed);
    ch1.params.input.trim_db.store(7.0);
    ch1.params.fader_db.store(-12.0);
    ch1.pro2.direct_db.store(-6.0);
    ch1.pro2.safes.store(safe::EQ, Relaxed);
    let send = ch1.sends.get_or_create(0).unwrap();
    send.level_db.store(-3.0);

    // The EQ area: the EQ and the filters, nothing else; names and safes stay.
    let clip = pro2_copy::copy(&engine, &StripRef::of(&ch1), area::EQ).unwrap();
    assert!(pro2_copy::paste(&engine, &clip, &StripRef::of(&ch2)));
    assert_eq!(ch2.params.eq().on.load(Relaxed), ch1.params.eq().on.load(Relaxed));
    assert_eq!(ch2.params.filter().low_cut.load(Relaxed), ch1.params.filter().low_cut.load(Relaxed));
    assert_ne!(ch2.params.gate().on.load(Relaxed), ch1.params.gate().on.load(Relaxed));
    assert_eq!(ch2.params.input.trim_db.load(), 0.0);
    assert_ne!(ch2.params.fader_db.load(), -12.0);
    assert_ne!(ch2.name(), "Kick");
    assert_eq!(ch2.pro2.safes.load(Relaxed), 0);

    // Copy All, Paste To All: every other input channel takes all of it.
    let clip = pro2_copy::copy(&engine, &StripRef::of(&ch1), area::ALL).unwrap();
    let n = engine.strips(StripKind::Channel).len();
    assert_eq!(pro2_copy::paste_to_all(&engine, &clip, &StripRef::of(&ch1)), n - 1);
    for s in [&ch2, &ch3] {
        assert_eq!((s.params.input.trim_db.load(), s.params.fader_db.load(), s.pro2.direct_db.load()), (7.0, -12.0, -6.0));
        assert_eq!(s.params.gate().on.load(Relaxed), ch1.params.gate().on.load(Relaxed));
        assert_eq!(s.sends.find(0).unwrap().level_db.load(), -3.0);
        assert_ne!(s.name(), "Kick");
    }
    // Only across channels of the same type: an aux return does not take an input's.
    assert!(!pro2_copy::paste(&engine, &clip, &StripRef::new(StripKind::Aux, 0)));
    // An area the type has not got copies nothing: a return has no gate.
    assert!(pro2_copy::copy(&engine, &StripRef::new(StripKind::Aux, 0), area::GATE).is_none());
    // An aux send's mode goes to both of a linked pair (aux 9-10 are a stereo group).
    let aux1 = engine.strip_at(StripKind::Bus, 0).unwrap();
    engine.pro2_set_mix_mode(&aux1, mix_mode::MIX_MINUS);
    let clip = pro2_copy::copy(&engine, &StripRef::of(&aux1), area::CONFIG).unwrap();
    assert!(pro2_copy::paste(&engine, &clip, &StripRef::new(StripKind::Bus, 8)));
    assert_eq!(engine.strip_at(StripKind::Bus, 9).unwrap().pro2.mix_mode.load(Relaxed), mix_mode::MIX_MINUS);
}

#[test]
fn routing_and_mic_amp_out_of_scene_keep_the_patch_and_the_source_of_a_scene_that_recalls_its_routing() {
    let engine = pro2();
    let mut show = Show::new();
    let (ch1, ch2) = (engine.strip_at(StripKind::Channel, 0).unwrap(), engine.strip_at(StripKind::Channel, 1).unwrap());
    let source = source_index(ch1.params.input_left.load(Relaxed)).expect("channel 1 hears a source");
    let gain = &engine.sources().get(source).unwrap().gain_db;
    show.pro2.recall_scope.set_strip(StripRef::of(&ch1), part::MIC);
    show.pro2.recall_scope.set_strip(StripRef::of(&ch2), part::ROUTING);
    let a = store_at(&mut show, &engine, 100, store::TO_EMPTY, "A");
    show.scene_mut(a).unwrap().scope = section::ALL; // this scene recalls its routing too

    gain.store(gain.load() + 10.0);
    let changed = gain.load();
    ch1.params.input.trim_db.store(3.0);
    let patched = ch2.params.input_left.load(Relaxed);
    ch2.params.input_left.store(ch1.params.input_left.load(Relaxed), Relaxed);
    ch2.params.fader_db.store(-25.0);
    show.recall_scene(&engine, &mut NoPlugins, a);
    assert_eq!(gain.load(), changed, "the mic amp's gain is the source's: kept");
    assert_eq!(ch1.params.input.trim_db.load(), 3.0, "the trim too");
    assert_ne!(ch2.params.input_left.load(Relaxed), patched, "channel 2's patch out of scene");
    assert_ne!(ch2.params.fader_db.load(), -25.0, "its fader the scene's");

    // Without the scope, the scene's.
    show.scene_mut(a).unwrap().pro2_scope = Default::default();
    show.recall_scene(&engine, &mut NoPlugins, a);
    assert_ne!(gain.load(), changed);
    assert_eq!(ch2.params.input_left.load(Relaxed), patched);
}

// ---- the Monitors screen ------------------------------------------------------------------------

#[test]
fn a_show_keeps_the_monitors_but_not_sip_or_the_oscillator_switches() {
    use livedaw_engine::pro2::{generator, output, solo_mode, solo_switch, source, MON_A, MON_B};
    let engine = pro2();
    let m = &engine.pro2.monitor;
    m.press_source(MON_B, source::EXT);
    m.press_source(MON_B, source::TALK);
    m.output[MON_A].store(output::DIM | output::PHS, Relaxed);
    m.solo[MON_A].store(solo_switch::ADD, Relaxed);
    m.solo[MON_B].store(solo_switch::PFL | solo_switch::ADD, Relaxed);
    m.solo_mode.store(solo_mode::BROADCAST, Relaxed);
    m.pfl_db.store(4.0);
    m.afl_db.store(-6.0);
    m.talkback_db.store(-144.0);
    m.phones_db.store(-12.5);
    m.phones_out[1].store(7, Relaxed);
    m.talk_out.store(-1, Relaxed);
    m.talkback_in.store(50, Relaxed);
    m.ext_in[0].store(51, Relaxed);
    m.ext_in[1].store(52, Relaxed);
    m.pfl_in.store(53, Relaxed);
    m.afl_in[1].store(55, Relaxed);
    m.generator.store(generator::PINK | generator::OSC_INT | generator::OSC_EXT, Relaxed);
    m.gen_freq_hz.store(440.0);
    m.gen_level_db.store(6.0);
    m.sip.store(true, Relaxed);
    let ch = engine.strip_at(StripKind::Channel, 6).unwrap();
    ch.params.monitor_bus.store(1, Relaxed); // its B switch
    engine.controls.phones.level_db.store(-3.0); // monitor B's fader
    engine.controls.monitor.paths[MON_A].delay_on.store(true, Relaxed);
    engine.controls.monitor.paths[MON_A].delay_m.store(17.15); // 50 ms

    let console = save_console(&engine, &mut NoPlugins);
    let other = pro2();
    assert!(load_console(&other, &console, &mut NoPlugins, true).is_empty());
    let o = &other.pro2.monitor;
    assert_eq!(o.source[MON_B].load(Relaxed), source::EXT | source::TALK);
    assert_eq!(o.source[MON_A].load(Relaxed), source::ST);
    assert_eq!(o.output[MON_A].load(Relaxed), output::DIM | output::PHS);
    assert_eq!(
        (o.solo[MON_A].load(Relaxed), o.solo[MON_B].load(Relaxed)),
        (solo_switch::ADD, solo_switch::PFL | solo_switch::ADD)
    );
    assert!(o.broadcast());
    assert_eq!((o.pfl_db.load(), o.afl_db.load(), o.talkback_db.load(), o.phones_db.load()), (4.0, -6.0, -144.0, -12.5));
    assert_eq!((o.phones_out[0].load(Relaxed), o.phones_out[1].load(Relaxed), o.talk_out.load(Relaxed)), (30, 7, -1));
    assert_eq!((o.talkback_in.load(Relaxed), o.ext_in[0].load(Relaxed), o.ext_in[1].load(Relaxed)), (50, 51, 52));
    assert_eq!((o.pfl_in.load(Relaxed), o.afl_in[0].load(Relaxed), o.afl_in[1].load(Relaxed)), (53, -1, 55));
    assert_eq!(o.generator.load(Relaxed), generator::PINK, "not the OSC switches");
    assert_eq!((o.gen_freq_hz.load(), o.gen_level_db.load()), (440.0, 6.0));
    assert!(!o.sip.load(Relaxed), "nor SIP");
    assert_eq!(other.strip_at(StripKind::Channel, 6).unwrap().params.monitor_bus.load(Relaxed), 1);
    assert_eq!(other.controls.phones.level_db.load(), -3.0);
    assert!(other.controls.monitor.paths[MON_A].delay_on.load(Relaxed));
    assert_eq!(other.controls.monitor.paths[MON_A].delay_m.load(), 17.15);

    // A show without them (older, or another console's) leaves a new PRO2's.
    let wing = Engine::new(0);
    let console = save_console(&wing, &mut NoPlugins);
    assert!(console.child("Pro2Monitor").is_none());
    let console = save_console(&pro2(), &mut NoPlugins);
    let mut bare = console.clone();
    bare.remove_children("Pro2Monitor");
    load_console(&other, &bare, &mut NoPlugins, true);
    assert_eq!(other.pro2.monitor.source[MON_B].load(Relaxed), source::ST);
    assert_eq!(other.pro2.monitor.phones_out[1].load(Relaxed), 31, "the factory patch");
}

#[test]
fn a_scene_leaves_the_monitors_and_the_solo_b_switches() {
    use livedaw_engine::pro2::{output, MON_A};
    let engine = pro2();
    let mut show = Show::new();
    let ch = engine.strip_at(StripKind::Channel, 2).unwrap();
    let a = store_at(&mut show, &engine, 100, store::TO_EMPTY, "Act 1");
    ch.params.monitor_bus.store(1, Relaxed);
    ch.params.solo.store(true, Relaxed);
    engine.pro2.monitor.output[MON_A].store(output::MUTE_L, Relaxed);
    engine.controls.monitor_level_db.store(-8.0);
    show.recall_scene(&engine, &mut NoPlugins, a);
    assert_eq!(ch.params.monitor_bus.load(Relaxed), 1, "Solo B assignment: not in a scene (Appendix F)");
    assert!(ch.params.solo.load(Relaxed));
    assert_eq!(engine.pro2.monitor.output[MON_A].load(Relaxed), output::MUTE_L);
    assert_eq!(engine.controls.monitor_level_db.load(), -8.0, "the monitor controls aren't automated (p.109)");
}
