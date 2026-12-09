//! A Midas PRO2's Show Editor (Owner's Manual DOC02-DL2 Issue A, "OM", p.86 and Appendix K
//! pp.511-): the settings of the chosen sources, as they are now, pasted into the chosen scenes,
//! section by section ("copy through scenes"). The sources are channels, GEQs, effects units and
//! VCA groups; the sections ([`part`]) are the detail areas, the sends, the fader section, the
//! recall scope and the routing.
//!
//! A scene keeps what it doesn't hold: a section a scene was stored without stays out of it, as
//! the safes' `take` does. Sidecar's readings: the remote amplifier's gain and 48V are the stage
//! box source's, shared by the channels patched to it, so Config leaves them; a GEQ is the
//! output's EQ when a GEQ takes its place (`Pro2Surface::setGeq`), pasted whole with the EQ
//! section; an effects unit takes its type and settings with any section but Recall Scope and
//! Routing, and its input patch with Routing; a VCA group its membership on every strip of the
//! scene with any section but Recall Scope. Sidecar keeps no store scope in a scene (a store leaves its
//! sections out of the scene), so there is no Store Scope section; POPulation groups are the
//! surface's and not in a scene, so the groups are the VCAs.

use crate::console::{capture_fx_slot, PluginBridge, StripIndex};
use crate::pro2_safes::{attrs, blocks, list, now, whole};
use crate::pro2_scope::part as scope;
use crate::refs::StripRef;
use crate::show::Show;
use crate::xml::Element;
use livedaw_engine::{Engine, GroupSet, StripKind};

/// The Show Editor's sections (p.86, Appendix K).
pub mod part {
    /// Config: an input's trim, phase, delay, processing order, direct output (level, tap-off
    /// point, mute) and 30 Hz filter; an output's bus trim, delay, direct input and mode.
    pub const CONFIG: i32 = 1 << 0;
    /// Comp. / Output Dyn.
    pub const DYN: i32 = 1 << 1;
    /// Gates (input channels).
    pub const GATE: i32 = 1 << 2;
    /// EQs and the filters.
    pub const EQ: i32 = 1 << 3;
    /// Aux Sends (1-16).
    pub const AUX_SENDS: i32 = 1 << 4;
    /// Matrix Sends (1-8).
    pub const MTX_SENDS: i32 = 1 << 5;
    /// Fader Sections: the name and colour, the mute, ST and MON, SIS, the pan and the level
    /// (an aux send's bus mode too).
    pub const FADER: i32 = 1 << 6;
    /// Recall Scope: the Recall Scope screen's selection for the source, into the scene's own.
    pub const RECALL_SCOPE: i32 = 1 << 7;
    /// Routing: the INS switches and the primary and tape input sources (ALT); an effects
    /// unit's input patch.
    pub const ROUTING: i32 = 1 << 8;
    pub const ALL: i32 = (1 << 9) - 1;
}

/// A source the Show Editor copies from (its lists on the left, p.86).
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Source {
    Strip(StripRef),
    /// The GEQ of an output (its EQ while a GEQ takes its place).
    Geq(StripRef),
    /// An effects unit, 0-based.
    Fx(usize),
    /// A VCA group's membership, 0-based.
    Vca(usize),
}

/// The scene's `<Strip>` of `r`.
fn strip_of<'a>(state: &'a mut Element, r: &StripRef) -> Option<&'a mut Element> {
    state.children_named_mut("Strip").find(|e| StripRef::parse(e.str_or("ref", "")) == *r)
}

/// Into `e` (a scene's `<Strip>`), `parts` of `from` (the strip now).
fn take(e: &mut Element, from: &Element, parts: i32, kind: StripKind) {
    let on = |bit: i32| parts & bit != 0;
    let input = kind.is_input();
    if on(part::CONFIG) {
        whole(e, from, "In");
        attrs(e, from, &["Ins"], &["proc"]);
        blocks(e, from, &["delay"], &[]);
        if input {
            attrs(e, from, &["Pro2"], &["dir", "dirMode", "dirMute", "hp30", "zone"]);
        } else {
            whole(e, from, "MixInput");
            whole(e, from, "Dir");
            attrs(e, from, &["Pro2"], &["zone"]);
        }
    }
    if on(part::DYN) {
        whole(e, from, "Dyn");
        blocks(e, from, &["dyn"], &[]);
    }
    if on(part::GATE) && input {
        whole(e, from, "Gate");
    }
    if on(part::EQ) {
        whole(e, from, "Eq");
        whole(e, from, "Flt");
        blocks(e, from, &["eq", "filter"], &[]);
    }
    if on(part::AUX_SENDS) {
        whole(e, from, "Sends");
    }
    if on(part::MTX_SENDS) {
        whole(e, from, "Mtx");
    }
    if on(part::FADER) {
        attrs(e, from, &[], &["name", "colour"]);
        attrs(e, from, &["Fdr"], &["lvl", "pan", "wid", "mute"]);
        attrs(e, from, &["Pro2"], &["sis", "image"]);
        list(e, from, "Mains", &["on", "pre", "lvl"]);
        if kind == StripKind::Bus {
            attrs(e, from, &["Pro2"], &["mode"]);
        }
    }
    if on(part::ROUTING) {
        attrs(e, from, &["Route"], &["inL", "inR", "altL", "altR", "altSel", "srcAuto"]);
        attrs(e, from, &["Ins", "Pre"], &["on"]);
        attrs(e, from, &["Ins", "Post"], &["on"]);
        blocks(e, from, &["ins"], &["on"]);
    }
}

/// PASTE TO SCENES (p.86): `parts` of `sources`, as they are now, into scenes `scenes` (indices).
/// How many scenes took something. Scenes that are files added to the show are left.
pub fn paste(
    show: &mut Show,
    engine: &Engine,
    bridge: &mut dyn PluginBridge,
    sources: &[Source],
    parts: i32,
    scenes: &[i32],
) -> usize {
    let index = StripIndex::new(engine);
    // The sources as they are now.
    let mut strips: Vec<(Source, StripRef, StripKind, Element)> = Vec::new();
    let mut fx: Vec<(usize, Element)> = Vec::new();
    let mut vcas: Vec<(usize, Vec<(StripRef, bool)>)> = Vec::new();
    for &src in sources {
        match src {
            Source::Strip(r) | Source::Geq(r) => {
                if let Some(s) = index.find(&r) {
                    strips.push((src, r, s.kind(), now(engine, &index, s)));
                }
            }
            Source::Fx(i) if i < engine.num_fx() => fx.push((i, capture_fx_slot(engine, i, bridge))),
            Source::Vca(v) if v < engine.num_dcas() && parts & !part::RECALL_SCOPE != 0 => {
                let members = [StripKind::Channel, StripKind::Aux, StripKind::Bus, StripKind::Matrix, StripKind::Main]
                    .into_iter()
                    .flat_map(|k| engine.strips(k))
                    .map(|s| (StripRef::of(&s), s.params.dca_mask.load().contains(v)))
                    .collect();
                vcas.push((v, members));
            }
            _ => {}
        }
    }
    let recall_scope = show.pro2.recall_scope.clone();
    let mut changed = 0;
    for &i in scenes {
        let Some(scene) = show.scene_mut(i).filter(|s| s.item.is_none()) else { continue };
        let mut took = false;
        if parts & part::RECALL_SCOPE != 0 {
            for &src in sources {
                match src {
                    Source::Strip(r) => scene.pro2_scope.set_strip(r, recall_scope.strip(&r)),
                    Source::Geq(r) => {
                        let eq = recall_scope.strip(&r) & scope::EQ;
                        scene.pro2_scope.set_strip(r, (scene.pro2_scope.strip(&r) & !scope::EQ) | eq);
                    }
                    Source::Fx(u) => {
                        let bit = 1u64 << u.min(63);
                        let fx = (scene.pro2_scope.fx() & !bit) | (recall_scope.fx() & bit);
                        scene.pro2_scope.set_fx(fx);
                    }
                    Source::Vca(v) => scene.pro2_scope.set_vca(v, recall_scope.vca(v)),
                }
            }
            took = true;
        }
        let Some(state) = scene.state.as_mut() else {
            changed += took as usize;
            continue;
        };
        for (src, r, kind, from) in &strips {
            let Some(e) = strip_of(state, r) else { continue };
            match src {
                Source::Geq(_) if parts & part::EQ == 0 => continue,
                Source::Geq(_) => {
                    whole(e, from, "Eq");
                    blocks(e, from, &["eq"], &[]);
                }
                _ => take(e, from, parts, *kind),
            }
            took = true;
        }
        if let Some(slots) = state.child_mut("Fx") {
            for (u, from) in &fx {
                let Some(slot) = slots.children_named_mut("Slot").find(|x| x.int_or("i", -1) == *u as i32) else { continue };
                // The unit's type and settings; its input patch only with Routing.
                let patch = ["srcL", "srcR"];
                let keep: Vec<(&str, String)> = if parts & part::ROUTING == 0 {
                    patch.iter().filter_map(|n| Some((*n, slot.attr(n)?.to_owned()))).collect()
                } else {
                    patch.iter().filter_map(|n| Some((*n, from.attr(n)?.to_owned()))).collect()
                };
                if parts & !(part::RECALL_SCOPE | part::ROUTING) != 0 {
                    *slot = from.clone();
                }
                for (n, v) in keep {
                    slot.set(n, v);
                }
                took = true;
            }
        }
        for (v, members) in &vcas {
            for (r, on) in members {
                let Some(g) = strip_of(state, r).and_then(|e| e.child_mut("Grp")) else { continue };
                let mut set = crate::scope::groups_attr(g, "dca", GroupSet::EMPTY);
                if *on {
                    set.insert(*v);
                } else {
                    set.remove(*v);
                }
                g.set("dca", set.to_attr());
                took = true;
            }
        }
        changed += took as usize;
    }
    changed
}

/// The sections a source of this kind has (the others are greyed): an aux return no dynamics,
/// only input channels a gate; returns, matrices and masters no aux sends, matrices and masters
/// no matrix sends; the outputs no routing but the INS switch.
pub fn parts_of(kind: StripKind) -> i32 {
    use part::*;
    match kind {
        StripKind::Channel => ALL,
        StripKind::Aux => CONFIG | EQ | AUX_SENDS | MTX_SENDS | FADER | RECALL_SCOPE | ROUTING,
        StripKind::Bus => CONFIG | DYN | EQ | MTX_SENDS | FADER | RECALL_SCOPE | ROUTING,
        StripKind::Matrix | StripKind::Main => CONFIG | DYN | EQ | FADER | RECALL_SCOPE | ROUTING,
    }
}
