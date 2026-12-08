//! A PRO2's Show Editor (`livedaw_session::pro2_editor`, Owner's Manual p.86 and Appendix K):
//! the chosen sources' settings as they are now, pasted into the chosen scenes by section.

use livedaw_engine::config::{ConsoleConfig, Counts};
use livedaw_engine::params::StripKind;
use livedaw_engine::profile::Profile;
use livedaw_engine::{Engine, GroupSet};
use livedaw_session::console::NoPlugins;
use livedaw_session::pro2_editor::{self as editor, part, Source};
use livedaw_session::pro2_scenes::{self, store};
use livedaw_session::pro2_scope::part as scope;
use livedaw_session::{Show, StripRef};
use std::sync::atomic::Ordering::Relaxed;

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

/// Scenes 1.00, 2.00 and 3.00, all with channel 1 at -10 dB, its EQ as it was and no trim.
fn three_scenes(engine: &Engine, show: &mut Show) -> [i32; 3] {
    let ch1 = engine.strip_at(StripKind::Channel, 0).unwrap();
    ch1.params.fader_db.store(-10.0);
    [store_at(show, engine, 100, "A"), store_at(show, engine, 200, "B"), store_at(show, engine, 300, "C")]
}

#[test]
fn a_section_goes_into_the_chosen_scenes_and_leaves_the_rest_of_them() {
    let engine = pro2();
    let mut show = Show::new();
    let ch1 = engine.strip_at(StripKind::Channel, 0).unwrap();
    let eq = ch1.params.eq().on.load(Relaxed);
    let [a, b, c] = three_scenes(&engine, &mut show);

    ch1.params.eq().on.store(!eq, Relaxed);
    ch1.params.fader_db.store(0.0);
    ch1.params.input.trim_db.store(7.0);
    let n = editor::paste(&mut show, &engine, &mut NoPlugins, &[Source::Strip(ch_ref(1))], part::EQ, &[a, b]);
    assert_eq!(n, 2);

    show.recall_scene(&engine, &mut NoPlugins, a);
    assert_eq!(ch1.params.eq().on.load(Relaxed), !eq, "the EQ pasted");
    assert_eq!(ch1.params.fader_db.load(), -10.0, "the fader the scene's own");
    assert_eq!(ch1.params.input.trim_db.load(), 0.0, "the trim the scene's own");
    show.recall_scene(&engine, &mut NoPlugins, c);
    assert_eq!(ch1.params.eq().on.load(Relaxed), eq, "a scene not chosen keeps its EQ");
    show.recall_scene(&engine, &mut NoPlugins, b);
    assert_eq!(ch1.params.eq().on.load(Relaxed), !eq);

    // Config and the fader section together; another channel isn't a source.
    let ch2 = engine.strip_at(StripKind::Channel, 1).unwrap();
    ch1.params.input.trim_db.store(5.0);
    ch1.params.fader_db.store(-4.0);
    ch1.set_name("Vox");
    ch2.params.fader_db.store(-40.0);
    let n = editor::paste(&mut show, &engine, &mut NoPlugins, &[Source::Strip(ch_ref(1))], part::CONFIG | part::FADER, &[c]);
    assert_eq!(n, 1);
    ch1.params.input.trim_db.store(0.0);
    ch1.params.fader_db.store(-60.0);
    ch1.set_name("");
    show.recall_scene(&engine, &mut NoPlugins, c);
    assert_eq!(ch1.params.input.trim_db.load(), 5.0);
    assert_eq!(ch1.params.fader_db.load(), -4.0);
    assert_eq!(ch1.name(), "Vox");
    assert_ne!(ch2.params.fader_db.load(), -40.0, "channel 2 the scene's");
}

#[test]
fn the_sends_and_a_vcas_membership_go_into_the_scenes() {
    let engine = pro2();
    let mut show = Show::new();
    let (ch1, ch2) = (engine.strip_at(StripKind::Channel, 0).unwrap(), engine.strip_at(StripKind::Channel, 1).unwrap());
    ch1.sends.get_or_create(0).unwrap().level_db.store(-20.0);
    let [a, _, c] = three_scenes(&engine, &mut show);

    ch1.sends.get_or_create(0).unwrap().level_db.store(-3.0);
    let mut vca1 = GroupSet::EMPTY;
    vca1.insert(0);
    ch2.params.dca_mask.store(vca1);
    let sources = [Source::Strip(ch_ref(1)), Source::Vca(0)];
    assert_eq!(editor::paste(&mut show, &engine, &mut NoPlugins, &sources, part::AUX_SENDS, &[a]), 1);

    ch1.sends.get_or_create(0).unwrap().level_db.store(-50.0);
    ch2.params.dca_mask.store(GroupSet::EMPTY);
    show.recall_scene(&engine, &mut NoPlugins, a);
    assert_eq!(ch1.sends.find(0).unwrap().level_db.load(), -3.0, "the aux send pasted");
    assert!(ch2.params.dca_mask.load().contains(0), "channel 2 joined VCA 1 in the scene");
    assert!(!ch1.params.dca_mask.load().contains(0));
    show.recall_scene(&engine, &mut NoPlugins, c);
    assert_eq!(ch1.sends.find(0).unwrap().level_db.load(), -20.0);
    assert!(!ch2.params.dca_mask.load().contains(0));
}

#[test]
fn an_effects_unit_takes_its_settings_and_its_input_patch_only_with_routing() {
    let engine = pro2();
    let mut show = Show::new();
    let fx = &engine.controls.fx[0];
    fx.mix.store(0.25);
    let src = fx.source_left.load(Relaxed);
    let [a, b, _] = three_scenes(&engine, &mut show);

    fx.mix.store(0.75);
    fx.source_left.store(src + 1, Relaxed);
    assert_eq!(editor::paste(&mut show, &engine, &mut NoPlugins, &[Source::Fx(0)], part::DYN, &[a]), 1);
    assert_eq!(editor::paste(&mut show, &engine, &mut NoPlugins, &[Source::Fx(0)], part::ROUTING, &[b]), 1);

    show.recall_scene(&engine, &mut NoPlugins, a);
    assert_eq!(fx.mix.load(), 0.75, "the unit's settings");
    assert_eq!(fx.source_left.load(Relaxed), src, "its input patch the scene's");
    show.recall_scene(&engine, &mut NoPlugins, b);
    assert_eq!(fx.source_left.load(Relaxed), src + 1, "with Routing, the patch too");
}

#[test]
fn the_recall_scope_section_copies_the_screens_selection_into_the_scenes() {
    let engine = pro2();
    let mut show = Show::new();
    let [a, b, _] = three_scenes(&engine, &mut show);
    show.pro2.recall_scope.set_strip(ch_ref(1), scope::EQ | scope::MUTE);
    show.pro2.recall_scope.set_strip(ch_ref(2), scope::ALL);
    show.pro2.recall_scope.set_vca(2, scope::FADER);
    show.pro2.recall_scope.set_fx(0b100);
    let sources = [Source::Strip(ch_ref(1)), Source::Vca(2), Source::Fx(2)];
    assert_eq!(editor::paste(&mut show, &engine, &mut NoPlugins, &sources, part::RECALL_SCOPE, &[a]), 1);

    let s = &show.scene(a).unwrap().pro2_scope;
    assert_eq!(s.strip(&ch_ref(1)), scope::EQ | scope::MUTE);
    assert_eq!(s.strip(&ch_ref(2)), 0, "channel 2 isn't a source");
    assert_eq!(s.vca(2), scope::FADER);
    assert_eq!(s.fx(), 0b100);
    assert!(show.scene(b).unwrap().pro2_scope.is_empty());
}

#[test]
fn a_geq_goes_in_with_the_eq_and_the_sections_follow_the_strips_kind() {
    let engine = pro2();
    let mut show = Show::new();
    let bus = engine.strip_at(StripKind::Bus, 0).unwrap();
    let eq = bus.params.eq().on.load(Relaxed);
    let [a, ..] = three_scenes(&engine, &mut show);
    bus.params.eq().on.store(!eq, Relaxed);
    let geq = Source::Geq(StripRef::of(&bus));
    assert_eq!(editor::paste(&mut show, &engine, &mut NoPlugins, &[geq], part::EQ, &[a]), 1);
    bus.params.eq().on.store(eq, Relaxed);
    show.recall_scene(&engine, &mut NoPlugins, a);
    assert_eq!(bus.params.eq().on.load(Relaxed), !eq);

    assert_eq!(editor::parts_of(StripKind::Channel), part::ALL);
    assert_eq!(editor::parts_of(StripKind::Aux) & (part::DYN | part::GATE), 0);
    assert_eq!(editor::parts_of(StripKind::Matrix) & (part::AUX_SENDS | part::MTX_SENDS), 0);
}
