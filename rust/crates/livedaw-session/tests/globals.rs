//! Console-level state in shows and scenes: solo mode, override, talkback,
//! talk tags, the monitor paths, sources and MON DCAs.

use livedaw_engine::sources::source_mode;
use livedaw_engine::talk::talk_tag;
use livedaw_engine::GroupSet;
use livedaw_engine::{Engine, StripKind};
use livedaw_session::console::{self, find_strip, section};
use livedaw_session::xml;
use livedaw_session::{NoPlugins, StripRef};
use std::sync::atomic::Ordering::Relaxed;

/// Saves the console, parses the XML back and loads it into a fresh engine.
fn round_trip(engine: &Engine) -> Engine {
    let text = console::save_console(engine, &mut NoPlugins).to_document();
    let parsed = xml::parse(&text).unwrap();
    let other = Engine::new(0);
    let warnings = console::load_console(&other, &parsed, &mut NoPlugins, false);
    assert!(warnings.is_empty(), "{warnings:?}");
    other
}

#[test]
fn console_level_state_survives_a_show_round_trip() {
    let engine = Engine::new(0);
    engine.set_num_channels(40);
    let c = &engine.controls;
    c.solo_mode.store(2, Relaxed);
    c.solo_bus.store(1, Relaxed);
    c.mute_override.store(true, Relaxed);

    let t = &c.talk;
    t.assign_kind.store(StripKind::Channel as i32, Relaxed);
    t.assign_index.store(39, Relaxed);
    t.level_db.store(-3.5);
    t.paths[0].buses.store(livedaw_engine::GroupSet::from_mask(0b1111));
    t.paths[0].individual.store(true, Relaxed);
    t.paths[0].mon_dim_db.store(12.0);
    t.paths[1].mode.store(2, Relaxed);
    t.paths[1].matrices.store(livedaw_engine::GroupSet::from_mask(0b1000_0001));
    t.paths[1].mains.store(livedaw_engine::GroupSet::from_mask(0b10));
    t.paths[1].bus_dim_db.store(3.0);
    t.paths[1].on.store(true, Relaxed); // a key state: not saved

    c.speakers.source.store(4, Relaxed);
    c.speakers.pfl_dim_db.store(6.0);
    c.phones.source.source.store(30, Relaxed);
    c.phones.source.source_mix_db.store(-20.0);
    c.phones.level_db.store(-12.0);
    c.phones.dim_db.store(30.0);
    c.phones.output_left.store(6, Relaxed);
    c.phones.output_right.store(7, Relaxed);

    let src = engine.sources();
    src.params()[0].gain_db.store(25.0);
    src.params()[0].phantom.store(true, Relaxed);
    src.params()[0].colour.store(9, Relaxed);
    src.params()[0].icon.store(12, Relaxed);
    src.set_name(0, "Kick In");
    src.set_mode(2, source_mode::STEREO);
    src.params()[2].invert.store(true, Relaxed);
    let osc = src.osc(1).unwrap();
    osc.mode.store(2, Relaxed);
    osc.level_db.store(-30.0);
    osc.freq_hz.store(63.0);
    src.params()[3].invert.store(true, Relaxed);
    src.set_mode(600, source_mode::MID_SIDE);
    src.params()[601].mute.store(true, Relaxed);

    engine.channel_at(3).unwrap().console.talk_tags.store(talk_tag::A_ON | talk_tag::SOLO, Relaxed);
    engine.strip_at(StripKind::Aux, 7).unwrap().console.talk_tags.store(talk_tag::B_SOLO, Relaxed);
    engine.set_dca_name(4, "MON A");

    let other = round_trip(&engine);
    let o = &other.controls;
    assert_eq!(o.solo_mode.load(Relaxed), 2);
    assert_eq!(o.solo_bus.load(Relaxed), 1);
    assert!(o.mute_override.load(Relaxed));

    let ot = &o.talk;
    assert_eq!(ot.assignment(), Some((StripKind::Channel, 39)));
    assert_eq!(ot.level_db.load(), -3.5);
    assert_eq!(ot.paths[0].buses.load().low(), 0b1111);
    assert!(ot.paths[0].individual.load(Relaxed));
    assert_eq!(ot.paths[0].mon_dim_db.load(), 12.0);
    assert_eq!(ot.paths[1].mode.load(Relaxed), 2);
    assert_eq!(ot.paths[1].matrices.load().low(), 0b1000_0001);
    assert_eq!(ot.paths[1].mains.load().low(), 0b10);
    assert_eq!(ot.paths[1].bus_dim_db.load(), 3.0);
    assert!(!ot.paths[1].on.load(Relaxed), "talk keys start off");

    assert_eq!(o.speakers.source.load(Relaxed), 4);
    assert_eq!(o.speakers.pfl_dim_db.load(), 6.0);
    assert_eq!(o.phones.source.source.load(Relaxed), 30);
    assert_eq!(o.phones.source.source_mix_db.load(), -20.0);
    assert_eq!(o.phones.level_db.load(), -12.0);
    assert_eq!(o.phones.dim_db.load(), 30.0);
    assert_eq!((o.phones.output_left.load(Relaxed), o.phones.output_right.load(Relaxed)), (6, 7));

    let os = other.sources();
    let p = os.params();
    assert_eq!(p[0].gain_db.load(), 25.0);
    assert!(p[0].phantom.load(Relaxed));
    assert_eq!((p[0].colour.load(Relaxed), p[0].icon.load(Relaxed)), (9, 12));
    assert_eq!(os.name(0), "Kick In");
    assert_eq!((p[2].mode.load(Relaxed), p[3].mode.load(Relaxed)), (source_mode::STEREO, source_mode::STEREO));
    assert!(p[2].invert.load(Relaxed) && p[3].invert.load(Relaxed));
    assert_eq!(p[601].mode.load(Relaxed), source_mode::MID_SIDE);
    assert!(p[601].mute.load(Relaxed));
    assert!(p[1].is_default() && p[599].is_default());
    let osc = os.osc(1).unwrap();
    assert_eq!((osc.mode.load(Relaxed), osc.level_db.load(), osc.freq_hz.load()), (2, -30.0, 63.0));
    assert!(os.osc(0).unwrap().is_default());
    // The USB player's first pair keeps its factory "2TR" customization.
    let player = livedaw_engine::sources::USB_PLAYER_SOURCE_INDEX;
    assert!(os.is_factory(player) && os.is_factory(player + 1));
    assert_eq!(
        (os.name(player), p[player].icon.load(Relaxed), p[player].mode.load(Relaxed)),
        ("2TR".into(), 608, source_mode::STEREO)
    );

    let tags = |kind, id| find_strip(&other, &StripRef::new(kind, id)).unwrap().console.talk_tags.load(Relaxed);
    let ch4 = engine.channel_at(3).unwrap().id();
    assert_eq!(tags(StripKind::Channel, ch4), talk_tag::A_ON | talk_tag::SOLO);
    assert_eq!(tags(StripKind::Aux, 7), talk_tag::B_SOLO);
    assert_eq!(tags(StripKind::Channel, 1), 0);
    assert_eq!(other.dca_monitor_paths(4), 2, "MON DCAs follow their names (MON A: phones)");

    // Older shows (no console-level elements) load the defaults, and the
    // sources they left out as they were then: the USB player plain and the
    // oscillators at -20 dB.
    let bare = xml::parse(r#"<Console version="3"><Channels/></Console>"#).unwrap();
    console::load_console(&other, &bare, &mut NoPlugins, false);
    assert_eq!(other.controls.solo_mode.load(Relaxed), 0, "LIVE, as a WING after INITIALIZE");
    assert_eq!(other.controls.talk.assignment(), None);
    assert!(other.sources().params()[0].is_default());
    assert!(other.sources().params()[player].is_default() && other.sources().name(player).is_empty());
    assert_eq!(other.sources().osc(1).unwrap().level_db.load(), livedaw_engine::sources::OSC_LEGACY_LEVEL_DB);
    assert_eq!(other.controls.phones.output_left.load(Relaxed), -1);
}

/// Shows saved when every source's GAIN went from -12 to +60 dB load with
/// each gain in its group's WING range and on its steps.
#[test]
fn old_source_gains_clamp_to_the_groups_range() {
    let old = xml::parse(
        r#"<Console version="3" devicePorts="1"><Channels/><Sources factory="wing">
             <Source i="0" gain="60"/><Source i="1" gain="-12"/><Source i="2" gain="6"/>
             <Source i="48" gain="60"/><Source i="49" gain="-12"/><Source i="50" gain="6.2"/>
             <Source i="576" gain="12"/>
           </Sources></Console>"#,
    )
    .unwrap();
    let engine = Engine::new(0);
    console::load_console(&engine, &old, &mut NoPlugins, false);
    let gain = |i: usize| engine.sources().params()[i].gain_db.load();
    assert_eq!([gain(0), gain(1), gain(2)], [45.0, -2.5, 5.0], "LOCAL IN: -2.5 .. +45 dB in 2.5 dB steps");
    assert_eq!([gain(48), gain(49), gain(50)], [45.5, -3.0, 6.0], "AES50: -3 .. +45.5 dB in 0.5 dB steps");
    assert_eq!(gain(576), 0.0, "WLIVE PLAY has no gain");
}

/// A WING show from before the computer's devices had groups: what the audio
/// interface played on the console's own ports moves to INTERFACE, with the
/// sources' settings, and sounds as before; saved again, it loads as it is.
#[test]
fn old_shows_move_their_ports_to_the_interface() {
    use livedaw_engine::sources::{source_index, INTERFACE_SOURCE_BASE};
    let old = xml::parse(
        r#"<Console version="4" profile="wing"><Channels>
             <Strip id="1"><Route inL="2" outL="-1"/></Strip>
           </Channels><Sources factory="wing"><Source i="2" name="Kick" gain="30"/></Sources>
           <Monitor outL="4" outR="5"/><Patch><Out port="6" src="7"/></Patch></Console>"#,
    )
    .unwrap();
    let engine = Engine::new(0);
    console::load_console(&engine, &old, &mut NoPlugins, false);
    let iface = |n: i32| INTERFACE_SOURCE_BASE + n;
    let ch = engine.channel_at(0).unwrap();
    assert_eq!(ch.params.input_left.load(Relaxed), iface(2), "LOCAL IN 3 was the interface's input 3");
    let i = source_index(iface(2)).unwrap();
    assert_eq!((engine.sources().name(i), engine.sources().params()[i].gain_db.load()), ("Kick".to_owned(), 30.0));
    assert!(engine.sources().params()[2].is_default() && engine.sources().name(2).is_empty(), "LOCAL IN 3 is left as new");
    let c = &engine.controls;
    assert_eq!((c.monitor_output_left.load(Relaxed), c.monitor_output_right.load(Relaxed)), (iface(4), iface(5)));
    assert_eq!(engine.output_patch().get(iface(6)), iface(7));
    assert_eq!(engine.output_patch().get(6), -1);

    // Saved now, it says so, and loads as it is (nothing moves twice).
    let saved = console::save_console(&engine, &mut NoPlugins);
    assert_eq!(saved.int_or("devicePorts", 0), 1);
    let again = Engine::new(0);
    console::load_console(&again, &saved, &mut NoPlugins, false);
    assert_eq!(again.channel_at(0).unwrap().params.input_left.load(Relaxed), iface(2));
    assert_eq!(again.sources().params()[i].gain_db.load(), 30.0);
}

/// An X32 show from before: the X32's card slot is the computer's interface
/// now, so what the interface played on the X32's own ports moves to the card
/// (INTERFACE, `x32_ports::CARD`) and sounds as before.
#[test]
fn old_x32_shows_move_their_ports_to_the_card() {
    use livedaw_engine::profile::x32_ports::{CARD, LOCAL_OUT};
    use livedaw_engine::routing::strip_source_input;
    let bus1 = strip_source_input(StripKind::Bus, 0, 0);
    let old = xml::parse(&format!(
        r#"<Console version="4" profile="x32"><Config/><Channels>
             <Strip id="1"><Route inL="0" outL="-1"/></Strip>
           </Channels><Patch><Out port="0" src="{bus1}"/></Patch></Console>"#
    ))
    .unwrap();
    let engine = Engine::new(0);
    console::load_console(&engine, &old, &mut NoPlugins, false);
    assert_eq!(engine.profile(), livedaw_engine::Profile::X32);
    let ch = engine.channel_at(0).unwrap();
    assert_eq!(ch.params.input_left.load(Relaxed), CARD, "LOCAL IN 1 was the interface's input 1: the card's 1");
    assert_eq!(engine.output_patch().get(CARD + LOCAL_OUT), bus1, "local output 1 was the interface's output 1");
    assert_eq!(engine.output_patch().get(LOCAL_OUT), -1);
    let saved = console::save_console(&engine, &mut NoPlugins);
    assert_eq!(saved.int_or("devicePorts", 0), 1);
}

#[test]
fn scenes_recall_the_monitor_paths_with_routing() {
    let engine = Engine::new(0);
    let c = &engine.controls;
    c.phones.level_db.store(-9.0);
    c.speakers.source.store(12, Relaxed);
    let state = console::capture(&engine, section::ALL, None, &mut NoPlugins);
    c.phones.level_db.store(0.0);
    c.speakers.source.store(0, Relaxed);
    console::apply(&engine, &state, section::FADER, None, false, None, &mut NoPlugins);
    assert_eq!(c.phones.level_db.load(), 0.0, "not in the scope");
    console::apply(&engine, &state, section::ROUTING, None, false, None, &mut NoPlugins);
    assert_eq!(c.phones.level_db.load(), -9.0);
    assert_eq!(c.speakers.source.load(Relaxed), 12);
}

#[test]
fn monitor_processing_source_solo_and_source_tags_survive_a_show() {
    let engine = Engine::new(0);
    engine.set_num_channels(40);
    let m = &engine.controls.monitor;
    for (i, p) in m.paths.iter().enumerate() {
        let k = i as f32;
        p.direct_source.store(45 + i as i32, Relaxed);
        p.direct_level_db.store(-6.0 - k);
        p.band_solo_db.store(9.0 + k);
        p.eq_on.store(true, Relaxed);
        p.eq[0].gain_db.store(3.0 + k);
        p.eq[4].freq.store(1800.0 + k);
        p.eq[6].q.store(2.5 + k);
        p.pan.store(-20.0 + k);
        p.width.store(80.0 - k);
        p.invert.store(i == 1, Relaxed);
        p.delay_on.store(true, Relaxed);
        p.delay_m.store(12.5 + k);
        p.limiter_db.store(-6.0 - k);
    }
    m.source_solo.store(2, Relaxed);
    m.source_solo_on.store(true, Relaxed); // a key state: not saved
    engine.sources().params()[5].mute_groups.store(GroupSet::from_mask(0b1001));

    let other = round_trip(&engine);
    let o = &other.controls.monitor;
    for (i, p) in o.paths.iter().enumerate() {
        let k = i as f32;
        assert_eq!(p.direct_source.load(Relaxed), 45 + i as i32);
        assert_eq!(p.direct_level_db.load(), -6.0 - k);
        assert_eq!(p.band_solo_db.load(), 9.0 + k);
        assert!(p.eq_on.load(Relaxed));
        assert_eq!(p.eq[0].gain_db.load(), 3.0 + k);
        assert_eq!(p.eq[4].freq.load(), 1800.0 + k);
        assert_eq!(p.eq[6].q.load(), 2.5 + k);
        assert_eq!((p.pan.load(), p.width.load()), (-20.0 + k, 80.0 - k));
        assert_eq!(p.invert.load(Relaxed), i == 1);
        assert!(p.delay_on.load(Relaxed));
        assert_eq!(p.delay_m.load(), 12.5 + k);
        assert_eq!(p.limiter_db.load(), -6.0 - k);
    }
    assert_eq!(o.source_solo.load(Relaxed), 2);
    assert!(!o.source_solo_on.load(Relaxed), "a source solo isn't saved");
    assert_eq!(other.sources().params()[5].mute_groups.load().low(), 0b1001);

    // Scenes recall the paths' processing with ROUTING.
    let state = console::capture(&other, section::ALL, None, &mut NoPlugins);
    o.paths[1].limiter_db.store(0.0);
    o.paths[0].eq_on.store(false, Relaxed);
    console::apply(&other, &state, section::FADER, None, false, None, &mut NoPlugins);
    assert_eq!(o.paths[1].limiter_db.load(), 0.0, "not in the scope");
    console::apply(&other, &state, section::ROUTING, None, false, None, &mut NoPlugins);
    assert_eq!(o.paths[1].limiter_db.load(), -7.0);
    assert!(o.paths[0].eq_on.load(Relaxed));

    // A show from before (one BAND SOLO trim with the RTA settings, no <Dsp>).
    let old = xml::parse(r#"<Console version="3"><Channels/><Rta bandSoloTrim="5"/></Console>"#).unwrap();
    console::load_console(&other, &old, &mut NoPlugins, false);
    assert_eq!(o.paths[0].band_solo_db.load(), 5.0);
    assert_eq!(o.paths[1].band_solo_db.load(), 5.0);
    assert!(!o.paths[1].eq_on.load(Relaxed), "the defaults");
    assert_eq!(o.source_solo.load(Relaxed), 0);
}

#[test]
fn a_show_with_more_fx_slots_brings_them_along() {
    use livedaw_dsp::model::model_index;
    use livedaw_dsp::wing::FX_MODELS;
    use livedaw_engine::params::WING_FX;
    let deesser = model_index(FX_MODELS, "DE-S2").unwrap();
    let engine = Engine::new(0);
    engine.set_num_channels(2);
    engine.set_num_fx(40);
    // A device in FX 30 and a channel insert assigned to FX 36.
    assert!(engine.set_fx_model(29, deesser, true));
    engine.controls.fx[29].mix.store(42.0);
    engine.channel_at(1).unwrap().params.pre_insert().fx.store(35, Relaxed);

    let other = round_trip(&engine);
    assert_eq!(other.controls.fx[29].model_index(), deesser);
    assert_eq!(other.controls.fx[29].mix.load(), 42.0);
    assert_eq!(other.channel_at(1).unwrap().params.pre_insert().fx.load(Relaxed), 35);
    // The slots in use come along; the empty ones above them don't.
    assert_eq!(other.num_fx(), 36);

    // An older show (16 slots) leaves a larger count alone.
    let old = Engine::new(0);
    let fresh = round_trip(&old);
    assert_eq!(fresh.num_fx(), WING_FX);
    fresh.set_num_fx(24);
    let text = console::save_console(&old, &mut NoPlugins).to_document();
    console::load_console(&fresh, &xml::parse(&text).unwrap(), &mut NoPlugins, false);
    assert_eq!(fresh.num_fx(), 24);
}

#[test]
fn output_polarity_survives_a_show_and_a_show_without_it_turns_it_back() {
    let engine = Engine::new(0);
    engine.console_io.set_output_inverted(3, true);
    engine.console_io.set_output_inverted(200, true);
    let other = round_trip(&engine);
    assert!(other.console_io.output_inverted(3) && other.console_io.output_inverted(200));
    assert!(!other.console_io.output_inverted(4));
    // A show with no output turned over turns them back.
    let text = console::save_console(&Engine::new(0), &mut NoPlugins).to_document();
    console::load_console(&other, &xml::parse(&text).unwrap(), &mut NoPlugins, false);
    assert!(!other.console_io.output_inverted(3) && !other.console_io.output_inverted(200));
}
