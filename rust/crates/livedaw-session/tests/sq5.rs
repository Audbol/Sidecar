//! An SQ-5's show: its Direct Out settings (the dLive's, with three more follows), its
//! Input to PAFL Source Point and its gates' and compressors' side chains; its scene recall
//! filters (Reference Guide 11.1, 11.3) and its Cue List (11.1-11.2).

use livedaw_engine::config::{ConsoleConfig, Counts};
use livedaw_engine::dlive::{direct_source, pafl_source};
use livedaw_engine::params::StripKind;
use livedaw_engine::profile::Profile;
use livedaw_engine::routing::{strip_source_input, DirectTap};
use livedaw_engine::Engine;
use livedaw_session::console::{load_console, save_console, section, NoPlugins};
use livedaw_session::cues::CueList;
use livedaw_session::sq_scenes::{item, kind};
use livedaw_session::Show;
use std::sync::atomic::Ordering::Relaxed;

fn sq5() -> Engine {
    let engine = Engine::new(0);
    engine.configure(&ConsoleConfig { profile: Profile::AhSq5, counts: Counts::SQ5 });
    engine
}

#[test]
fn a_show_keeps_the_sqs_direct_out_pafl_and_side_chain_settings() {
    let engine = sq5();
    let c = &engine.dlive;
    c.direct_source.store(direct_source::POST_GATE, Relaxed);
    c.direct_follow_mute.store(false, Relaxed);
    c.direct_follow_dca_fader.store(true, Relaxed);
    c.direct_follow_mute_group.store(true, Relaxed);
    c.pafl_source.store(pafl_source::POST_PEQ, Relaxed);
    c.pafl_ext_source.store(17, Relaxed);
    c.pafl_ext_on.store(true, Relaxed);
    c.pafl_ext_trim_db.store(-4.5);
    engine.sources().set_pad(3, true);
    let ch = engine.strip_at(StripKind::Channel, 4).unwrap();
    ch.dlive.direct_db.store(-9.0);
    let gate = ch.params.gate();
    gate.sc_source.store(11, Relaxed);
    gate.sc_tap.store(5, Relaxed);
    gate.sc_filter.store(3, Relaxed);
    gate.sc_freq.store(2500.0);

    let console = save_console(&engine, &mut NoPlugins);
    let other = sq5();
    let d = &other.dlive;
    assert_eq!(d.direct_source.load(Relaxed), direct_source::POST_COMP, "a new SQ's");
    assert!(d.direct_follow_mute.load(Relaxed));
    let warnings = load_console(&other, &console, &mut NoPlugins, true);
    assert!(warnings.is_empty(), "{warnings:?}");

    assert_eq!(d.direct_source.load(Relaxed), direct_source::POST_GATE);
    assert!(!d.direct_follow_mute.load(Relaxed) && !d.direct_follow_fader.load(Relaxed));
    assert!(d.direct_follow_dca_fader.load(Relaxed) && d.direct_follow_mute_group.load(Relaxed));
    assert!(!d.direct_follow_dca_mute.load(Relaxed));
    assert_eq!(d.pafl_source.load(Relaxed), pafl_source::POST_PEQ);
    assert_eq!((d.pafl_ext_source.load(Relaxed), d.pafl_ext_on.load(Relaxed), d.pafl_ext_trim_db.load()), (17, true, -4.5));
    assert!(other.sources().pad(3) && !other.sources().pad(2), "the Pad");
    let ch = other.strip_at(StripKind::Channel, 4).unwrap();
    assert_eq!(ch.dlive.direct_db.load(), -9.0);
    let gate = ch.params.gate();
    assert_eq!((gate.sc_source.load(Relaxed), gate.sc_tap.load(Relaxed), gate.sc_filter.load(Relaxed)), (11, 5, 3));
    assert_eq!(gate.sc_freq.load(), 2500.0);
}

/// A show with one scene of everything (as the SQ's Scene Manager stores them), the console
/// then changed by `change`; the Bus Config's four Groups (mixes 9-12).
fn scene_then(engine: &Engine, change: impl Fn(&Engine)) -> Show {
    let mut show = Show::new();
    show.sq.groups = 4;
    show.add_scene(engine, &mut NoPlugins, "Scene 1", -1);
    show.scene_mut(0).unwrap().scope = section::ALL;
    change(engine);
    show
}

fn ch(engine: &Engine, i: usize) -> std::sync::Arc<livedaw_engine::Strip> {
    engine.strip_at(StripKind::Channel, i).unwrap()
}

#[test]
fn the_global_filter_keeps_what_it_blocks_through_a_recall() {
    let engine = sq5();
    let mut show = scene_then(&engine, |e| {
        let c = ch(e, 0);
        c.params.fader_db.store(-12.0);
        c.params.pan.store(30.0);
        c.params.mute.store(true, Relaxed);
        ch(e, 1).params.fader_db.store(-20.0);
    });
    show.sq.global.set(kind::INPUTS, item::FADER);
    show.recall_scene(&engine, &mut NoPlugins, 0);
    let c = ch(&engine, 0);
    assert_eq!(c.params.fader_db.load(), -12.0, "blocked: as it was");
    assert_eq!(ch(&engine, 1).params.fader_db.load(), -20.0);
    assert_eq!(c.params.pan.load(), 0.0, "allowed: the scene's");
    assert!(!c.params.mute.load(Relaxed));

    // Nothing blocked: everything comes back.
    show.sq.global = Default::default();
    show.recall_scene(&engine, &mut NoPlugins, 0);
    assert!(c.params.fader_db.load() != -12.0);
}

#[test]
fn a_scenes_recall_filter_adds_to_the_global_one() {
    let engine = sq5();
    // Mix 1 an Aux, mix 9 a Group (four Groups).
    let mut show = scene_then(&engine, |e| {
        let c = ch(e, 2);
        c.sends.get_or_create(0).unwrap().level_db.store(-7.0);
        c.sends.get_or_create(8).unwrap().enabled.store(true, Relaxed);
        c.params.gate().on.store(true, Relaxed);
        e.strip_at(StripKind::Bus, 0).unwrap().params.mute.store(true, Relaxed);
    });
    show.scene_mut(0).unwrap().sq_filter.set(kind::AUX, item::SENDS | item::MUTE);
    show.sq.global.set(kind::INPUTS, item::DYNAMICS);
    show.recall_scene(&engine, &mut NoPlugins, 0);
    let c = ch(&engine, 2);
    assert_eq!(c.sends.find(0).unwrap().level_db.load(), -7.0, "Sends to Aux: blocked");
    assert!(!c.sends.find(8).unwrap().enabled.load(Relaxed), "Assigns to Group: recalled");
    assert!(c.params.gate().on.load(Relaxed), "the global filter's Dynamics");
    assert!(engine.strip_at(StripKind::Bus, 0).unwrap().params.mute.load(Relaxed), "the Aux's mute");
}

#[test]
fn patch_and_output_socket_filters_keep_the_patch() {
    let engine = sq5();
    let direct = DirectTap { kind: StripKind::Channel, number: 5, side: 0, tap: 0 }.code();
    let mix3 = strip_source_input(StripKind::Bus, 2, 0);
    let before_0 = ch(&engine, 0).params.input_left.load(Relaxed);
    let mut show = scene_then(&engine, |e| {
        ch(e, 0).params.input_left.store(9, Relaxed);
        e.output_patch().set(4, direct);
        e.output_patch().set(0, mix3 + 1);
    });
    show.sq.global.set(kind::INPUTS, item::PATCH);
    show.recall_scene(&engine, &mut NoPlugins, 0);
    assert_eq!(ch(&engine, 0).params.input_left.load(Relaxed), 9, "Inputs Patch: the socket stays");
    assert_eq!(engine.output_patch().get(4), direct, "a socket carrying a direct out keeps it");
    assert_ne!(engine.output_patch().get(0), mix3 + 1, "a mix's output is the Aux's Patch: recalled");

    // Local Patch blocked: socket 1 keeps what it has.
    engine.output_patch().set(0, mix3 + 1);
    show.sq.global = Default::default();
    show.sq.global.set(kind::OUTPUT_SOCKETS, item::LOCAL_PATCH);
    show.recall_scene(&engine, &mut NoPlugins, 0);
    assert_eq!(engine.output_patch().get(0), mix3 + 1);
    assert_eq!(engine.output_patch().get(4), direct, "and port 5 too");
    assert_eq!(ch(&engine, 0).params.input_left.load(Relaxed), before_0, "the input patch is recalled");
}

#[test]
fn preamps_dcas_and_fx_parameters_can_be_blocked() {
    let engine = sq5();
    let mut show = scene_then(&engine, |e| {
        e.sources().get(0).unwrap().gain_db.store(42.5);
        e.sources().get(9).unwrap().gain_db.store(32.5);
        e.controls.dcas[0].fader_db.store(-15.0);
        e.controls.dcas[0].mute.store(true, Relaxed);
        e.controls.fx[0].mix.store(40.0);
    });
    show.sq.global.set(kind::INPUTS, item::PREAMP);
    show.sq.global.set(kind::DCA_MUTE, item::DCA_FADER);
    show.sq.global.set(kind::FX, item::PARAMETERS);
    show.recall_scene(&engine, &mut NoPlugins, 0);
    assert_eq!(engine.sources().get(0).unwrap().gain_db.load(), 42.5, "channel 1's socket");
    assert_eq!(engine.controls.dcas[0].fader_db.load(), -15.0, "DCA Fader: blocked");
    assert!(!engine.controls.dcas[0].mute.load(Relaxed), "DCA Mute: recalled");
    assert_eq!(engine.controls.fx[0].mix.load(), 40.0, "FX Parameters: blocked");
    // The Pad is the preamp's: recalled with it.
    show.sq.global = Default::default();
    engine.sources().set_pad(0, true);
    show.recall_scene(&engine, &mut NoPlugins, 0);
    assert!(!engine.sources().pad(0), "the scene's: no pad");

    // A socket no channel takes: Tie Line Only Preamps.
    show.sq.global = Default::default();
    engine.sources().get(0).unwrap().gain_db.store(42.5);
    let tie_line = 15;
    engine.sources().get(tie_line).unwrap().gain_db.store(20.0);
    for c in engine.strips(StripKind::Channel) {
        if c.params.input_left.load(Relaxed) == tie_line as i32 {
            c.params.input_left.store(-1, Relaxed);
        }
    }
    let mut show = scene_then(&engine, |e| e.sources().get(tie_line).unwrap().gain_db.store(30.0));
    show.sq.global.set(kind::INPUT_SOCKETS, item::TIE_LINE_PREAMPS);
    engine.sources().get(0).unwrap().gain_db.store(10.0);
    show.recall_scene(&engine, &mut NoPlugins, 0);
    assert_eq!(engine.sources().get(tie_line).unwrap().gain_db.load(), 30.0, "kept");
    assert_eq!(engine.sources().get(0).unwrap().gain_db.load(), 42.5, "a channel's: recalled");
}

#[test]
fn an_sqs_scenes_never_recall_its_pafl_settings() {
    let engine = sq5();
    // The PAFL Ext In on socket 20 (an ST input no channel takes here).
    for c in engine.strips(StripKind::Channel) {
        if c.params.input_left.load(Relaxed) == 20 {
            c.params.input_left.store(-1, Relaxed);
        }
    }
    engine.dlive.pafl_ext_source.store(20, Relaxed);
    let mut show = scene_then(&engine, |e| {
        e.controls.solo_afl.store(true, Relaxed);
        e.controls.monitor_level_db.store(-9.0);
        e.sources().get(20).unwrap().gain_db.store(25.0);
    });
    show.recall_scene(&engine, &mut NoPlugins, 0);
    assert!(engine.controls.solo_afl.load(Relaxed));
    assert_eq!(engine.controls.monitor_level_db.load(), -9.0);
    assert_eq!(engine.sources().get(20).unwrap().gain_db.load(), 25.0, "the Ext In's preamp is the show's");
}

#[test]
fn the_cue_list_mode_and_filters_are_saved_with_the_show() {
    let engine = sq5();
    let mut show = scene_then(&engine, |_| {});
    show.add_scene(&engine, &mut NoPlugins, "Scene 2", -1);
    let mut list = CueList { name: "Cue List".into(), cues: Vec::new() };
    list.sq_add(-1, 1);
    list.sq_add(0, 0);
    list.sq_add(0, 1);
    show.set_cue_list(0, list);
    show.sq.cue_mode = true;
    show.sq.global.set(kind::GROUP, item::NAME | item::PAN);
    show.scene_mut(1).unwrap().sq_filter.set(kind::CONTROL, item::SOFTKEYS);
    // The surface's own text (its SoftKeys, Strip Assign... : the application's).
    let surface = r#"<SqSurface softkeys="1:2:0,0:0:0" usb="-1,5"/>"#;
    show.scene_mut(1).unwrap().surface = surface.into();
    let text = show.to_xml(&engine, &mut NoPlugins).to_document();

    let other = sq5();
    let mut loaded = Show::new();
    loaded.sq.groups = 4;
    loaded.load_from_text(&other, &mut NoPlugins, &text, true).unwrap();
    assert!(loaded.sq.cue_mode);
    assert_eq!(loaded.sq.groups, 4, "Bus Config stays the app's");
    assert_eq!(loaded.sq.global.get(kind::GROUP), item::NAME | item::PAN);
    assert_eq!(loaded.scene(1).unwrap().sq_filter.get(kind::CONTROL), item::SOFTKEYS);
    assert!(loaded.scene(0).unwrap().sq_filter.is_empty());
    assert_eq!(loaded.scene(1).unwrap().surface, surface);
    assert!(loaded.scene(0).unwrap().surface.is_empty());
    let cues = &loaded.cue_lists[0].cues;
    assert_eq!(cues.iter().map(|c| (c.scene, c.number)).collect::<Vec<_>>(), vec![(1, 100), (1, 110), (0, 200)]);

    // A scene deleted: its cues go, the others keep their numbers.
    loaded.remove_scene(0);
    assert_eq!(loaded.cue_lists[0].cues.iter().map(|c| (c.scene, c.number)).collect::<Vec<_>>(), vec![(0, 100), (0, 110)]);
    // A new show starts in All Scenes with nothing blocked.
    loaded.clear(&other, 48);
    assert!(!loaded.sq.cue_mode && loaded.sq.global.is_empty() && loaded.sq.groups == 4);
}

#[test]
fn a_scenes_crossfade_glides_its_sends_and_pans_and_not_its_masters() {
    // Crossfade Time (Reference Guide 11.1): send levels and panning glide; the masters and
    // DCAs are the scene's at once. An input's fader is its send to LR.
    let engine = sq5();
    let aux = || engine.strip_at(StripKind::Bus, 0).unwrap();
    let main = || engine.strip_at(StripKind::Main, 0).unwrap();
    let send = |e: &Engine| ch(e, 0).sends.get_or_create(0).unwrap().level_db.load();
    ch(&engine, 0).sends.get_or_create(0).unwrap().level_db.store(-10.0);
    let mut show = scene_then(&engine, |e| {
        ch(e, 0).params.fader_db.store(-30.0);
        ch(e, 0).params.pan.store(-40.0);
        ch(e, 0).sends.get_or_create(0).unwrap().level_db.store(-40.0);
        e.strip_at(StripKind::Bus, 0).unwrap().params.fader_db.store(-25.0);
        e.strip_at(StripKind::Main, 0).unwrap().params.fader_db.store(-20.0);
        e.controls.dcas[0].fader_db.store(-18.0);
    });
    show.scene_mut(0).unwrap().fade_seconds = 4.0;
    show.recall_scene(&engine, &mut NoPlugins, 0);
    let start = show.fade_started();
    assert!(show.is_fading());
    assert_eq!(ch(&engine, 0).params.fader_db.load(), -30.0, "an input's fader glides from where it was");
    assert_eq!(ch(&engine, 0).params.pan.load(), -40.0, "its pan too");
    assert_eq!(send(&engine), -40.0, "and its sends");
    assert_ne!(aux().params.fader_db.load(), -25.0, "an Aux master: the scene's at once");
    assert_ne!(main().params.fader_db.load(), -20.0, "LR's master too");
    assert_ne!(engine.controls.dcas[0].fader_db.load(), -18.0, "a DCA too");
    show.tick_at(&engine, start + std::time::Duration::from_secs(2));
    let half = ch(&engine, 0).params.pan.load();
    assert!(half > -40.0 && half < 0.0, "half way: {half}");
    show.tick_at(&engine, start + std::time::Duration::from_secs(5));
    assert!(!show.is_fading());
    assert_eq!(ch(&engine, 0).params.pan.load(), 0.0);
    assert_eq!(send(&engine), -10.0);
}
