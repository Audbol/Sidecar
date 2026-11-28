//! A Midas PRO2's Recall Scope and Store Scope (Owner's Manual DOC02-DL2 Issue A, "OM",
//! pp.177-184 and Appendix F pp.337-380): the parameter sections of each channel, of each VCA
//! and of each effect that a scene recall leaves as they are ("out of scene"), or that a store
//! leaves out of the scene.
//!
//! The Recall Scope screen's selection is the show's ([`Pro2Scope`] in
//! `pro2_scenes::Pro2Automation`) and goes into each scene the PRO2 stores (OM p.183: "Scope
//! parameters have to be saved in a scene"). A recall of the scene then leaves the sections it
//! holds as the console has them, as a channel safe of the same name would ([`filter_recall`],
//! `pro2_safes::take`; OM p.337: the scopes' parameter areas and the safes' "are basically the
//! same"). The Store Scope screen's selection leaves its sections out of a store
//! ([`apply_store_scope`]): an overwritten scene keeps its own values of them, a new one has
//! none, so they are out of its recall scope from then on.
//!
//! Sidecar's readings, where the manual leaves it open: a recall doesn't change the screen's
//! selection ("it remains stored in the current condition until you alter it again", p.179);
//! a VCA's All is its mute and level; an output's GEQ is its EQ (Sidecar's GEQ takes the
//! PEQ's place, `Pro2Surface::setGeq`), so its EQ section scopes it; a channel's bus section is
//! all of its sends together (the bus select window, p.182, isn't built).

use crate::console::StripIndex;
use crate::pro2_safes;
use crate::refs::StripRef;
use crate::xml::{Element, Node};
use livedaw_engine::params::MAX_DCAS;
use livedaw_engine::sources::source_index;
use livedaw_engine::Engine;
use std::collections::{BTreeMap, HashMap};
use std::sync::atomic::Ordering::Relaxed;

/// The parameter sections of the scope screens (OM p.179, Appendix F p.337: A to H).
pub mod part {
    use livedaw_engine::pro2::safe;
    use livedaw_engine::StripKind;

    /// D: the EQ, the filters and (inputs) the C/O order: the EQ safe's.
    pub const EQ: i32 = safe::EQ;
    /// E: the gate and the compressor.
    pub const DYN: i32 = safe::DYN;
    /// C, Mic Amp: the configuration the MIC safe keeps.
    pub const MIC: i32 = safe::MIC;
    /// G: the mute (and an input's direct output's).
    pub const MUTE: i32 = safe::MUTE;
    /// H: the fader, the master routing, SIS and the pan; an output's trim, delay and mode.
    pub const FADER: i32 = safe::FADER;
    /// A: the input patch.
    pub const ROUTING: i32 = 1 << 5;
    /// F: the aux and matrix sends.
    pub const BUSSES: i32 = 1 << 6;
    /// B: everything of the channel.
    pub const ALL: i32 = 1 << 7;
    /// Every section.
    pub const EVERY: i32 = EQ | DYN | MIC | MUTE | FADER | ROUTING | BUSSES | ALL;
    /// A VCA's (OM p.179): All, Mute and Fader.
    pub const VCA: i32 = ALL | MUTE | FADER;

    /// The sections a strip of `kind` has on the scope screens (OM p.179): aux returns have no
    /// dynamics, the outputs no routing or mic amp, the matrices no bus sends.
    pub fn of(kind: StripKind) -> i32 {
        match kind {
            StripKind::Channel => EVERY,
            StripKind::Aux => EVERY & !DYN,
            StripKind::Bus | StripKind::Main => ALL | EQ | DYN | BUSSES | MUTE | FADER,
            StripKind::Matrix => ALL | EQ | DYN | MUTE | FADER,
        }
    }
}

/// The effects rack's units a scope can hold (bit n = unit n + 1, FX slot n).
pub const NUM_FX: usize = 6;
const ALL_FX: u64 = (1 << NUM_FX) - 1;

/// What a scope screen has selected: per channel and VCA its [`part`] bits, and the effects.
#[derive(Clone, Debug, Default, PartialEq)]
pub struct Pro2Scope {
    strips: HashMap<StripRef, i32>,
    vcas: BTreeMap<usize, i32>,
    /// The effects rack's units (bit n = unit n + 1).
    fx: u64,
}

impl Pro2Scope {
    /// Strip `r`'s sections.
    pub fn strip(&self, r: &StripRef) -> i32 {
        self.strips.get(r).copied().unwrap_or(0)
    }

    /// Sets strip `r`'s sections (those its kind has).
    pub fn set_strip(&mut self, r: StripRef, parts: i32) {
        match parts & part::of(r.kind) {
            0 => {
                self.strips.remove(&r);
            }
            p => {
                self.strips.insert(r, p);
            }
        }
    }

    /// VCA `vca`'s (0-based) sections.
    pub fn vca(&self, vca: usize) -> i32 {
        self.vcas.get(&vca).copied().unwrap_or(0)
    }

    pub fn set_vca(&mut self, vca: usize, parts: i32) {
        match parts & part::VCA {
            p if p != 0 && vca < MAX_DCAS => {
                self.vcas.insert(vca, p);
            }
            _ => {
                self.vcas.remove(&vca);
            }
        }
    }

    /// The effects (bit n = unit n + 1).
    pub fn fx(&self) -> u64 {
        self.fx
    }

    pub fn set_fx(&mut self, fx: u64) {
        self.fx = fx & ALL_FX;
    }

    pub fn is_empty(&self) -> bool {
        self.strips.is_empty() && self.vcas.is_empty() && self.fx == 0
    }

    /// Adds `other`'s sections to these.
    pub fn add(&mut self, other: &Pro2Scope) {
        for (r, &p) in &other.strips {
            self.set_strip(*r, self.strip(r) | p);
        }
        for (&v, &p) in &other.vcas {
            self.set_vca(v, self.vca(v) | p);
        }
        self.fx |= other.fx;
    }

    /// The strips with sections, in a fixed order.
    pub fn strips(&self) -> Vec<(StripRef, i32)> {
        let mut v: Vec<(StripRef, i32)> = self.strips.iter().map(|(r, &p)| (*r, p)).collect();
        v.sort_by_key(|(r, _)| (r.kind as i32, r.id));
        v
    }

    /// `<name fx=".."><S ref="ch:1" parts=".."/>..<Vca i="0" parts=".."/>..</name>`.
    pub fn to_xml(&self, name: &str) -> Element {
        let mut e = Element::new(name);
        if self.fx != 0 {
            e.set("fx", self.fx);
        }
        for (r, p) in self.strips() {
            e.add_new("S").set("ref", r).set("parts", p);
        }
        for (i, &p) in &self.vcas {
            e.add_new("Vca").set("i", i).set("parts", p);
        }
        e
    }

    pub fn from_xml(e: &Element) -> Self {
        let mut scope = Self::default();
        scope.set_fx(e.attr("fx").and_then(|v| v.trim().parse().ok()).unwrap_or(0));
        for x in e.children_named("S") {
            scope.set_strip(StripRef::parse(x.str_or("ref", "")), x.int_or("parts", 0));
        }
        for x in e.children_named("Vca") {
            if let Ok(i) = usize::try_from(x.int_or("i", -1)) {
                scope.set_vca(i, x.int_or("parts", 0));
            }
        }
        scope
    }
}

/// The elements of `e` named `name`, to change or drop: `f` gives each its new self (None:
/// dropped).
fn edit_children(e: &mut Element, name: &str, mut f: impl FnMut(Element) -> Option<Element>) {
    let children = std::mem::take(&mut e.children);
    for node in children {
        match node {
            Node::Element(x) if x.name == name => {
                if let Some(x) = f(x) {
                    e.children.push(Node::Element(x));
                }
            }
            other => e.children.push(other),
        }
    }
}

fn attr_from(to: &mut Element, from: &Element, name: &str) {
    if let (true, Some(v)) = (to.has_attr(name), from.attr(name)) {
        to.set(name, v);
    }
}

/// What a recall of `state` (a scene's `<State>`) applies when `scope` (its recall scope) is out
/// of scene: those sections of each strip, VCA and effect as the console has them now, and,
/// for an input whose mic amp or everything is out, its sources (the gain and 48V, OM p.340;
/// a scene applies them with its routing). The rest is the scene's.
pub fn filter_recall(engine: &Engine, state: &Element, scope: &Pro2Scope) -> Element {
    let mut out = state.clone();
    if scope.is_empty() {
        return out;
    }
    let index = StripIndex::new(engine);
    let mut sources = Vec::new();
    edit_children(&mut out, "Strip", |mut e| {
        let r = StripRef::parse(e.str_or("ref", ""));
        let parts = scope.strip(&r);
        if parts == 0 {
            return Some(e);
        }
        let Some(strip) = index.find(&r) else { return Some(e) };
        if r.kind.is_input() && parts & (part::MIC | part::ALL) != 0 {
            for port in [strip.params.input_left.load(Relaxed), strip.params.input_right.load(Relaxed)] {
                sources.extend(source_index(port));
            }
        }
        if parts & part::ALL != 0 {
            return None; // out of scene: the recall leaves the strip
        }
        let now = pro2_safes::now(engine, &index, strip);
        pro2_safes::take(&mut e, &now, parts, r.kind.is_input());
        Some(e)
    });
    if !sources.is_empty() {
        if let Some(scene) = out.child_mut("Sources") {
            let mut current = Element::new("Now");
            crate::globals::capture_sources(engine, &mut current);
            let current = current.child("Sources").cloned().unwrap_or_default();
            let kept = |x: &Element| usize::try_from(x.int_or("i", -1)).is_ok_and(|i| sources.contains(&i));
            edit_children(scene, "Source", |x| (!kept(&x)).then_some(x));
            for x in current.children_named("Source").filter(|x| kept(x)) {
                scene.add(x.clone());
            }
        }
    }
    if let Some(dcas) = out.child_mut("Dcas") {
        edit_children(dcas, "Dca", |mut x| {
            let Ok(i) = usize::try_from(x.int_or("i", -1)) else { return Some(x) };
            let parts = scope.vca(i);
            if parts & part::ALL != 0 {
                return None;
            }
            if let Some(dca) = engine.controls.dcas.get(i) {
                if parts & part::FADER != 0 && x.has_attr("lvl") {
                    x.set("lvl", crate::xml::fmt_f32(dca.fader_db.load()));
                }
                if parts & part::MUTE != 0 && x.has_attr("mute") {
                    x.set_bool("mute", dca.mute.load(Relaxed));
                }
            }
            Some(x)
        });
    }
    if scope.fx != 0 {
        if let Some(fx) = out.child_mut("Fx") {
            edit_children(fx, "Slot", |x| {
                let out = usize::try_from(x.int_or("i", -1)).is_ok_and(|i| i < NUM_FX && scope.fx & (1 << i) != 0);
                (!out).then_some(x)
            });
        }
    }
    out
}

fn find_child<'a>(e: &'a Element, name: &'a str, key: &str, value: &str) -> Option<&'a Element> {
    e.children_named(name).find(|x| x.attr(key) == Some(value))
}

/// A store into a scene with `store` (the Store Scope) out of it: `state`, the console just
/// captured, takes those sections from `old` (the scene's state and recall scope before: an
/// overwrite). What `old` doesn't hold (a new scene, or one that never held it) is returned: it
/// goes out of the scene's recall scope, so that a recall leaves it.
pub fn apply_store_scope(state: &mut Element, old: Option<(&Element, &Pro2Scope)>, store: &Pro2Scope) -> Pro2Scope {
    let mut unstored = Pro2Scope::default();
    if store.is_empty() {
        return unstored;
    }
    let old_state = old.map(|(s, _)| s);
    let old_scope = old.map(|(_, s)| s.clone()).unwrap_or_default();
    edit_children(state, "Strip", |mut e| {
        let r = StripRef::parse(e.str_or("ref", ""));
        let parts = store.strip(&r);
        if parts == 0 {
            return Some(e);
        }
        let before = old_state.and_then(|s| find_child(s, "Strip", "ref", &r.to_string()));
        let Some(before) = before else {
            unstored.set_strip(r, parts);
            return Some(e);
        };
        unstored.set_strip(r, old_scope.strip(&r) & parts);
        if parts & part::ALL != 0 {
            return Some(before.clone());
        }
        pro2_safes::take(&mut e, before, parts, r.kind.is_input());
        Some(e)
    });
    if let Some(dcas) = state.child_mut("Dcas") {
        let old_dcas = old_state.and_then(|s| s.child("Dcas"));
        edit_children(dcas, "Dca", |mut x| {
            let Ok(i) = usize::try_from(x.int_or("i", -1)) else { return Some(x) };
            let parts = store.vca(i);
            if parts == 0 {
                return Some(x);
            }
            let Some(before) = old_dcas.and_then(|d| find_child(d, "Dca", "i", &i.to_string())) else {
                unstored.set_vca(i, parts);
                return Some(x);
            };
            unstored.set_vca(i, old_scope.vca(i) & parts);
            if parts & part::ALL != 0 {
                return Some(before.clone());
            }
            if parts & part::FADER != 0 {
                attr_from(&mut x, before, "lvl");
            }
            if parts & part::MUTE != 0 {
                attr_from(&mut x, before, "mute");
            }
            Some(x)
        });
    }
    if store.fx != 0 {
        let old_fx = old_state.and_then(|s| s.child("Fx"));
        let mut fx_unstored = 0;
        if let Some(fx) = state.child_mut("Fx") {
            edit_children(fx, "Slot", |x| {
                let Some(i) = usize::try_from(x.int_or("i", -1)).ok().filter(|&i| i < NUM_FX && store.fx & (1 << i) != 0) else {
                    return Some(x);
                };
                match old_fx.and_then(|f| find_child(f, "Slot", "i", &i.to_string())) {
                    Some(before) => {
                        fx_unstored |= old_scope.fx & (1 << i);
                        Some(before.clone())
                    }
                    None => {
                        fx_unstored |= 1 << i;
                        Some(x)
                    }
                }
            });
        }
        unstored.set_fx(fx_unstored);
    }
    unstored
}

#[cfg(test)]
mod tests {
    use super::*;
    use livedaw_engine::StripKind;

    #[test]
    fn each_kind_has_the_screens_sections() {
        assert_eq!(part::of(StripKind::Channel), part::EVERY);
        assert_eq!(part::of(StripKind::Aux) & part::DYN, 0, "aux returns have no dynamics");
        assert_eq!(part::of(StripKind::Matrix) & part::BUSSES, 0);
        assert_eq!(part::of(StripKind::Bus) & (part::ROUTING | part::MIC), 0);
        let mut s = Pro2Scope::default();
        s.set_strip(StripRef::new(StripKind::Aux, 0), part::DYN | part::EQ);
        assert_eq!(s.strip(&StripRef::new(StripKind::Aux, 0)), part::EQ);
        s.set_vca(2, part::EVERY);
        assert_eq!(s.vca(2), part::VCA);
        s.set_fx(u64::MAX);
        assert_eq!(s.fx(), 0b11_1111);
        let back = Pro2Scope::from_xml(&s.to_xml("RecallScope"));
        assert_eq!(back, s);
        s.set_strip(StripRef::new(StripKind::Aux, 0), 0);
        s.set_vca(2, 0);
        s.set_fx(0);
        assert!(s.is_empty());
    }
}
