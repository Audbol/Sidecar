//! A PRO2's user library (`livedaw_session::pro2_presets`, Owner's Manual pp.88, 199-202).

use livedaw_engine::config::{ConsoleConfig, Counts};
use livedaw_engine::params::StripKind;
use livedaw_engine::profile::Profile;
use livedaw_engine::Engine;
use livedaw_session::console::NoPlugins;
use livedaw_session::pro2_copy::area;
use livedaw_session::pro2_presets::{kind, Label, Library, StoreError};
use livedaw_session::pro2_scope::{part, Pro2Scope};
use livedaw_session::StripRef;
use std::sync::atomic::Ordering::Relaxed;

fn pro2() -> Engine {
    let engine = Engine::new(0);
    engine.configure(&ConsoleConfig { profile: Profile::MidasPro2, counts: Counts::PRO2 });
    engine
}

fn label(name: &str) -> Label<'_> {
    Label { name, notes: "for the singer", author: "Engineer", time: "2026-12-08 10:00" }
}

#[test]
fn a_channels_eq_preset_loads_onto_another_input_and_asks_before_overwriting() {
    let engine = pro2();
    let (ch1, ch2) = (engine.strip_at(StripKind::Channel, 0).unwrap(), engine.strip_at(StripKind::Channel, 1).unwrap());
    let r1 = StripRef::of(&ch1);
    let eq = ch1.params.eq().on.load(Relaxed);
    ch1.params.eq().on.store(!eq, Relaxed);
    ch1.params.fader_db.store(-7.0);
    let mut lib = Library::new("Tour", "Engineer");
    assert!(!lib.dirty);
    let i = lib.store_channel(&engine, &r1, area::EQ, label("Singer"), false).unwrap();
    assert!(lib.dirty);
    assert_eq!(lib.presets[i].type_text(), "Input EQ");
    assert_eq!(lib.store_channel(&engine, &r1, area::EQ, label("Singer"), false), Err(StoreError::Exists));
    assert_eq!(lib.store_channel(&engine, &r1, area::EQ, label("Singer"), true), Ok(i));
    assert_eq!(lib.presets.len(), 1);

    assert!(lib.load_channel(i, &engine, &StripRef::of(&ch2)));
    assert_eq!(ch2.params.eq().on.load(Relaxed), !eq, "the EQ loaded");
    assert_ne!(ch2.params.fader_db.load(), -7.0, "not the fader");
    let bus = engine.strip_at(StripKind::Bus, 0).unwrap();
    assert!(!lib.load_channel(i, &engine, &StripRef::of(&bus)), "only onto an input");

    let all = lib.store_channel(&engine, &r1, area::ALL, label("Whole"), false).unwrap();
    assert_eq!(lib.presets[all].type_text(), "Input Channel");
}

#[test]
fn geq_effect_and_scope_presets() {
    let engine = pro2();
    let (a1, mtx) = (engine.strip_at(StripKind::Bus, 0).unwrap(), engine.strip_at(StripKind::Matrix, 0).unwrap());
    let eq = a1.params.eq().on.load(Relaxed);
    a1.params.eq().on.store(!eq, Relaxed);
    let mut lib = Library::new("Tour", "");
    let g = lib.store_geq(&engine, &StripRef::of(&a1), label("Wedge"), false).unwrap();
    assert_eq!(lib.presets[g].kind, kind::GEQ);
    assert!(lib.load_geq(g, &engine, &StripRef::of(&mtx)), "onto any output");
    assert_eq!(mtx.params.eq().on.load(Relaxed), !eq);
    let ch1 = engine.strip_at(StripKind::Channel, 0).unwrap();
    assert_eq!(lib.store_geq(&engine, &StripRef::of(&ch1), label("No"), false), Err(StoreError::Nothing));

    let fx = &engine.controls.fx[0];
    fx.mix.store(0.3);
    let src = fx.source_left.load(Relaxed);
    let e = lib.store_effect(&engine, &mut NoPlugins, 0, label("Plate"), false).unwrap();
    assert!(lib.presets[e].type_text().starts_with("Effect"));
    let other = &engine.controls.fx[2];
    let other_src = other.source_left.load(Relaxed);
    assert!(lib.load_effect(e, &engine, &mut NoPlugins, 2).is_ok());
    assert_eq!(other.mix.load(), 0.3);
    assert_eq!(other.source_left.load(Relaxed), other_src, "its input patch stays");
    assert_eq!(fx.source_left.load(Relaxed), src);
    assert!(lib.load_effect(e, &engine, &mut NoPlugins, 99).is_err());

    let mut scope = Pro2Scope::default();
    scope.set_strip(StripRef::of(&ch1), part::EQ | part::MUTE);
    scope.set_vca(1, part::FADER);
    let s = lib.store_scope(&scope, label("Festival"), false).unwrap();
    assert_eq!(lib.load_scope(s), Some(scope));
    assert_eq!(lib.load_scope(g), None, "not a scope preset");
}

#[test]
fn a_library_saves_loads_imports_and_deletes() {
    let engine = pro2();
    let ch1 = engine.strip_at(StripKind::Channel, 0).unwrap();
    let mut lib = Library::new("Tour", "Engineer");
    lib.store_channel(&engine, &StripRef::of(&ch1), area::GATE, label("Kick"), false).unwrap();
    lib.store_scope(&Pro2Scope::default(), label("Empty"), false).unwrap();
    let dir = std::env::temp_dir().join(format!("pro2lib-{}", std::process::id()));
    let path = dir.join("Tour.pro2lib");
    lib.save(&path).unwrap();
    assert!(!lib.dirty);
    let back = Library::load(&path).unwrap();
    assert_eq!(back, lib);

    let mut other = Library::new("Festival", "");
    other.store_scope(&Pro2Scope::default(), label("Empty"), false).unwrap();
    other.store_scope(&Pro2Scope::default(), label("Rain"), false).unwrap();
    assert_eq!(lib.import(&other), 2);
    assert_eq!(lib.presets.len(), 3, "Empty replaced, Rain added");
    assert!(lib.dirty);
    assert!(lib.delete(0) && lib.presets.len() == 2 && !lib.delete(5));
    assert!(Library::load(&dir.join("missing.pro2lib")).is_err());
    let _ = std::fs::remove_dir_all(&dir);
}
