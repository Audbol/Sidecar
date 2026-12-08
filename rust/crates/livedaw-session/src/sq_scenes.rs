//! An Allen & Heath SQ's scene recall filters (Reference Guide V1.6.0, 11.1 "Scene Filters" and
//! 11.3 "Global Filters") and the Scene Manager's mode (11.1, "Scene Manager Mode").
//!
//! A filter blocks kinds of setting per type of channel: an input's Fader, an Aux's Sends, the
//! DCAs' names, the local output sockets' patch... Every scene has one (its Recall Filter) and the
//! show has the global one; a recall leaves alone what either blocks (the global filter "takes
//! precedence", which with Allow and Block both ways comes to that). [`filtered`] takes the
//! scene's `<State>` and puts what is blocked back as the console has it now, so fades, undo and
//! the safes work as for any recall.
//!
//! As the guide says, the console's PAFL and Listen settings and the signal generator are the
//! show's, not a scene's: an SQ's recall always leaves them (and the PAFL Ext In's socket preamp)
//! alone.
//!
//! Sidecar's readings, where the guide's lists name what Sidecar keeps elsewhere: an input's
//! polarity goes with Processing/Other (its trim and delay's `In`), a mix's Ext In trim and
//! polarity with Ext In Preamp, an Aux's, Main's and Matrix's balance with their Fader (the
//! guide's "output balance"), a Group's LR assign with its Fader. The Control filters' SoftKeys,
//! Strip Assign, Footswitches and Ganging and the USB patch (Sidecar's USB recorder's inputs) are
//! the surface's, in the scene's `surface` text: the application recalls them through these
//! filters. Soft Rotaries and SQ-Control (an SQ-5 has neither) and the ME patch (no ME system
//! here) have nothing to block.

use crate::console::{self, FadeParam, NoPlugins, StripIndex};
use crate::refs::StripRef;
use crate::xml::Element;
use livedaw_engine::params::mix_source;
use livedaw_engine::routing::{strip_source, DirectSource, DirectTap};
use livedaw_engine::sources::{source_index, NUM_HW_SOURCES};
use livedaw_engine::{Engine, StripKind};
use std::collections::HashMap;

/// The filter types (the pop-up's columns), in the guide's order.
pub mod kind {
    pub const INPUTS: usize = 0;
    pub const FX: usize = 1;
    pub const GROUP: usize = 2;
    pub const AUX: usize = 3;
    pub const MAIN: usize = 4;
    pub const MATRIX: usize = 5;
    pub const DCA_MUTE: usize = 6;
    pub const INPUT_SOCKETS: usize = 7;
    pub const OUTPUT_SOCKETS: usize = 8;
    pub const CONTROL: usize = 9;
    pub const MIXER_CONFIG: usize = 10;
    pub const COUNT: usize = 11;
}

/// The items of the channel types (Inputs, FX, Group, Aux, Main, Matrix): each has those of
/// them the guide lists for it.
pub mod item {
    pub const PATCH: u32 = 1 << 0;
    /// An input's Preamp; a mix's Ext In Preamp.
    pub const PREAMP: u32 = 1 << 1;
    pub const NAME: u32 = 1 << 2;
    pub const INSERT: u32 = 1 << 3;
    pub const EQ: u32 = 1 << 4;
    pub const DYNAMICS: u32 = 1 << 5;
    pub const OTHER: u32 = 1 << 6;
    pub const FADER: u32 = 1 << 7;
    /// Pan/Balance; the FX's Return Balance.
    pub const PAN: u32 = 1 << 8;
    pub const MUTE: u32 = 1 << 9;
    /// Assigns to Group, Sends to Aux, Sends to FX, Sends to Matrix.
    pub const SENDS: u32 = 1 << 10;
    /// The FX's Parameters.
    pub const PARAMETERS: u32 = 1 << 11;
    pub const AMM: u32 = 1 << 12;

    // DCA/Mute Group.
    pub const DCA_NAME: u32 = 1 << 0;
    pub const MUTE_GROUP_NAME: u32 = 1 << 1;
    pub const DCA_FADER: u32 = 1 << 2;
    pub const DCA_MUTE: u32 = 1 << 3;
    pub const MUTE_GROUP_MUTE: u32 = 1 << 4;
    pub const DCA_ASSIGN: u32 = 1 << 5;
    pub const MUTE_GROUP_ASSIGN: u32 = 1 << 6;

    // Input Sockets.
    pub const TIE_LINE_PREAMPS: u32 = 1 << 0;

    // Output Sockets.
    pub const LOCAL_PATCH: u32 = 1 << 0;
    pub const SLINK_PATCH: u32 = 1 << 1;
    pub const USB_PATCH: u32 = 1 << 2;
    pub const ME_PATCH: u32 = 1 << 3;
    pub const IO_PORT_PATCH: u32 = 1 << 4;

    // Control.
    pub const SOFTKEYS: u32 = 1 << 0;
    pub const STRIP_ASSIGN: u32 = 1 << 1;
    pub const SOFT_ROTARIES: u32 = 1 << 2;
    pub const FOOTSWITCHES: u32 = 1 << 3;
    pub const GANGING: u32 = 1 << 4;
    pub const SQ_CONTROL: u32 = 1 << 5;

    // Mixer Config.
    pub const INPUT_STEREO: u32 = 1 << 0;
    pub const MIX_STEREO: u32 = 1 << 1;
}

/// The items each type has, in the guide's order (11.3's tables).
pub fn items(kind: usize) -> &'static [u32] {
    use item::*;
    match kind {
        kind::INPUTS => &[PATCH, PREAMP, NAME, INSERT, EQ, DYNAMICS, OTHER, FADER, PAN, MUTE, AMM],
        kind::FX => &[PATCH, NAME, PARAMETERS, FADER, PAN, MUTE, SENDS],
        kind::GROUP => &[PATCH, PREAMP, NAME, INSERT, EQ, DYNAMICS, OTHER, FADER, PAN, MUTE, SENDS],
        kind::AUX | kind::MATRIX => &[PATCH, PREAMP, NAME, INSERT, EQ, DYNAMICS, OTHER, FADER, MUTE, SENDS],
        kind::MAIN => &[PATCH, PREAMP, NAME, INSERT, EQ, DYNAMICS, OTHER, FADER, MUTE],
        kind::DCA_MUTE => &[DCA_NAME, MUTE_GROUP_NAME, DCA_FADER, DCA_MUTE, MUTE_GROUP_MUTE, DCA_ASSIGN, MUTE_GROUP_ASSIGN],
        kind::INPUT_SOCKETS => &[TIE_LINE_PREAMPS],
        kind::OUTPUT_SOCKETS => &[LOCAL_PATCH, SLINK_PATCH, USB_PATCH, ME_PATCH, IO_PORT_PATCH],
        kind::CONTROL => &[SOFTKEYS, STRIP_ASSIGN, SOFT_ROTARIES, FOOTSWITCHES, GANGING, SQ_CONTROL],
        kind::MIXER_CONFIG => &[INPUT_STEREO, MIX_STEREO],
        _ => &[],
    }
}

/// Whether blocking an item changes anything here (false: Sidecar's scenes don't hold it).
pub fn is_modelled(kind: usize, it: u32) -> bool {
    match kind {
        kind::CONTROL => it & (item::SOFT_ROTARIES | item::SQ_CONTROL) == 0 && items(kind).contains(&it),
        kind::OUTPUT_SOCKETS => it & item::ME_PATCH == 0 && items(kind).contains(&it),
        _ => items(kind).contains(&it),
    }
}

fn all_items(kind: usize) -> u32 {
    items(kind).iter().fold(0, |m, i| m | i)
}

/// What a filter blocks: per type, a mask of its items (0: everything allowed).
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct Filter {
    pub blocked: [u32; kind::COUNT],
}

impl Filter {
    pub fn is_empty(&self) -> bool {
        self.blocked.iter().all(|&m| m == 0)
    }

    pub fn get(&self, kind: usize) -> u32 {
        self.blocked.get(kind).copied().unwrap_or(0)
    }

    /// Sets type `kind`'s mask (its items only).
    pub fn set(&mut self, kind: usize, mask: u32) {
        if let Some(m) = self.blocked.get_mut(kind) {
            *m = mask & all_items(kind);
        }
    }

    pub fn blocks(&self, kind: usize, it: u32) -> bool {
        self.get(kind) & it != 0
    }

    /// What this or `other` blocks.
    pub fn union(&self, other: &Filter) -> Filter {
        Filter { blocked: std::array::from_fn(|i| self.blocked[i] | other.blocked[i]) }
    }

    /// "kind:mask,..." of the types that block something ("" when none does).
    pub fn to_attr(&self) -> String {
        self.blocked.iter().enumerate().filter(|(_, &m)| m != 0).map(|(k, m)| format!("{k}:{m}")).collect::<Vec<_>>().join(",")
    }

    pub fn from_attr(s: &str) -> Filter {
        let mut f = Filter::default();
        for part in s.split(',') {
            let mut kv = part.splitn(2, ':');
            if let (Some(k), Some(m)) =
                (kv.next().and_then(|k| k.trim().parse::<usize>().ok()), kv.next().and_then(|m| m.trim().parse::<u32>().ok()))
            {
                f.set(k, m);
            }
        }
        f
    }
}

/// The show's part of an SQ's scenes: the Scene Manager's mode and the global filter (both "Stored
/// in each Show", 11.0), and the Bus Config the filters need to tell Groups from Auxes (the app's;
/// not saved here).
#[derive(Clone, Debug, Default, PartialEq, Eq)]
pub struct SqScenes {
    /// Cue List, not All Scenes.
    pub cue_mode: bool,
    pub global: Filter,
    /// Bus Config: the last `groups` of the twelve mixes are Groups (Reference Guide p.87).
    pub groups: usize,
}

impl SqScenes {
    pub fn is_default(&self) -> bool {
        !self.cue_mode && self.global.is_empty()
    }

    pub fn to_xml(&self) -> Element {
        let mut e = Element::new("SqScenes");
        e.set_bool("cueMode", self.cue_mode);
        let f = self.global.to_attr();
        if !f.is_empty() {
            e.set("filter", f);
        }
        e
    }

    /// From `<SqScenes>` (None: a new show's); `groups` stays the app's.
    pub fn from_xml(e: Option<&Element>, groups: usize) -> Self {
        e.map_or(SqScenes { groups, ..SqScenes::default() }, |e| SqScenes {
            cue_mode: e.bool_or("cueMode", false),
            global: Filter::from_attr(e.str_or("filter", "")),
            groups,
        })
    }
}

/// The filter type of a strip of an SQ (`groups` mixes being Groups); None for a strip an SQ has
/// none of.
pub fn kind_of(r: &StripRef, groups: usize) -> Option<usize> {
    let id = usize::try_from(r.id).ok()?;
    Some(match r.kind {
        StripKind::Channel => kind::INPUTS,
        StripKind::Aux => kind::FX,
        StripKind::Bus => bus_kind(id, groups)?,
        StripKind::Main => kind::MAIN,
        StripKind::Matrix => kind::MATRIX,
    })
}

/// Bus slot `slot`: mixes 1-12 (the Auxes first), then FX sends 1-4.
fn bus_kind(slot: usize, groups: usize) -> Option<usize> {
    const MIXES: usize = 12;
    match slot {
        s if s < MIXES => Some(if s >= MIXES - groups.min(MIXES) { kind::GROUP } else { kind::AUX }),
        s if s < MIXES + 4 => Some(kind::FX),
        _ => None,
    }
}

/// Whether a scene's Crossfade Time leaves `param` out (11.1: it "transitions send levels and
/// panning/balance"): the masters' faders (an Aux's, an FX send's, LR's, a Matrix's) and the DCAs
/// take the scene's value at once. An input's, an FX return's and a Group's fader are their sends
/// to LR (as the MIDI protocol's levels have them), so they fade.
pub fn crossfade_jumps(param: &FadeParam, groups: usize) -> bool {
    match param {
        FadeParam::Fader(s) => match kind_of(&StripRef::of(s), groups) {
            Some(kind::INPUTS | kind::GROUP) => false,
            // An FX send's master jumps; an FX return's fader is its send to LR.
            Some(kind::FX) => s.kind() == StripKind::Bus,
            _ => true,
        },
        FadeParam::Dca(_) => true,
        _ => false,
    }
}

/// The scene's `<State>` as an SQ recalls it through `blocked`: what that blocks, and what an SQ
/// never recalls from a scene, as the console has it now.
pub fn filtered(engine: &Engine, state: &Element, blocked: &Filter, groups: usize) -> Element {
    let now = console::capture(engine, crate::console::section::ALL, None, &mut NoPlugins);
    let index = StripIndex::new(engine);
    let mut out = state.clone();
    // PAFL and Listen settings are the show's (11.0); so is the signal generator.
    out.remove_children("Monitor");
    let now_strips: HashMap<String, &Element> =
        now.children_named("Strip").map(|s| (s.str_or("ref", "").to_owned(), s)).collect();
    let empty = Element::new("Strip");

    for e in out.children_named_mut("Strip") {
        let key = e.str_or("ref", "").to_owned();
        let r = StripRef::parse(&key);
        let Some(t) = kind_of(&r, groups) else { continue };
        let n = now_strips.get(&key).copied().unwrap_or(&empty);
        let preamp_uid = index.find(&r).and_then(|s| s.preamp_block()).map(|b| b.uid() as i32);
        keep_own(e, n, &r, t, blocked.get(t), preamp_uid);
        keep_received(e, n, blocked, groups);
        let dcas = blocked.get(kind::DCA_MUTE);
        if dcas & item::DCA_ASSIGN != 0 {
            attrs(e, n, &["Grp"], &["dca"]);
        }
        if dcas & item::MUTE_GROUP_ASSIGN != 0 {
            attrs(e, n, &["Grp"], &["mgrp"]);
        }
        let config = blocked.get(kind::MIXER_CONFIG);
        if t == kind::INPUTS && config & item::INPUT_STEREO != 0 {
            attrs(e, n, &["Route"], &["stereo"]);
        }
        if matches!(t, kind::GROUP | kind::AUX | kind::MATRIX) && config & item::MIX_STEREO != 0 {
            attrs(e, n, &["Route"], &["mono"]);
        }
    }

    keep_dcas(&mut out, &now, blocked.get(kind::DCA_MUTE));
    keep_fx(&mut out, &now, blocked.get(kind::FX));
    keep_sources(&mut out, &now, state, blocked, groups, engine.dlive.pafl_ext_source.load(std::sync::atomic::Ordering::Relaxed));
    keep_patch(&mut out, &now, engine, blocked, groups);
    out
}

/// A strip's own items (its type's filter).
fn keep_own(e: &mut Element, n: &Element, r: &StripRef, t: usize, mask: u32, preamp_uid: Option<i32>) {
    use item::*;
    if mask == 0 {
        return;
    }
    let on = |bit: u32| mask & bit != 0;
    let input = t == kind::INPUTS;
    let fx = t == kind::FX;
    let mix = !input && !fx;
    if on(PATCH) {
        if mix {
            attrs(e, n, &["Route"], &["outL", "outR"]);
        } else {
            attrs(e, n, &["Route"], &["inL", "inR", "altL", "altR", "altSel", "srcAuto", "outL", "outR"]);
        }
    }
    if mix && (on(PATCH) || on(PREAMP)) {
        keep_mix_input(e, n, on(PATCH), on(PREAMP));
    }
    if on(NAME) {
        attrs(e, n, &[], &["name", "colour", "icon", "led", "clink"]);
    }
    if on(INSERT) && !fx {
        attrs(e, n, &["Ins"], &["proc", "tap"]);
        child_at(e, n, &["Ins"], "Pre");
        child_at(e, n, &["Ins"], "Post");
        blocks(e, n, |b| b.str_or("kind", "") == "ins");
    }
    if on(EQ) && !fx {
        child_at(e, n, &[], "Flt");
        child_at(e, n, &[], "Eq");
        blocks(e, n, |b| matches!(b.str_or("kind", ""), "eq" | "filter"));
    }
    if on(DYNAMICS) && !fx {
        child_at(e, n, &[], "Gate");
        child_at(e, n, &[], "Dyn");
        blocks(e, n, |b| b.str_or("kind", "") == "dyn" && Some(b.int_or("uid", -1)) != preamp_uid);
    }
    if on(OTHER) && !fx {
        child_at(e, n, &[], "In");
        if input {
            attrs(e, n, &["Fdr"], &["wid"]);
        }
        blocks(e, n, |b| b.str_or("kind", "") == "delay" || (preamp_uid.is_some() && Some(b.int_or("uid", -1)) == preamp_uid));
    }
    if on(FADER) {
        attrs(e, n, &["Fdr"], &["lvl"]);
        if matches!(t, kind::AUX | kind::MAIN | kind::MATRIX) {
            attrs(e, n, &["Fdr"], &["pan"]);
        }
        // An input's, a Group's and an FX return's LR assign (an Aux has none to keep).
        if matches!(t, kind::INPUTS | kind::GROUP) || (fx && r.kind == StripKind::Aux) {
            list(e, n, "Mains", "i", |_| true, Some(&["on"]));
        }
    }
    if on(PAN) && matches!(t, kind::INPUTS | kind::GROUP | kind::FX) {
        attrs(e, n, &["Fdr"], &["pan"]);
    }
    if on(MUTE) {
        attrs(e, n, &["Fdr"], &["mute"]);
    }
    if on(AMM) && input {
        child_at(e, n, &["Ins"], "Amm");
    }
}

/// The sends a strip makes to mixes whose type blocks its Sends (Assigns to Group, Sends to Aux,
/// Sends to FX, Sends to Matrix).
fn keep_received(e: &mut Element, n: &Element, blocked: &Filter, groups: usize) {
    let sends_blocked = |t: usize| blocked.blocks(t, item::SENDS);
    if [kind::GROUP, kind::AUX, kind::FX].iter().any(|&t| sends_blocked(t)) {
        list(
            e,
            n,
            "Sends",
            "slot",
            |slot| usize::try_from(slot).ok().and_then(|s| bus_kind(s, groups)).is_some_and(sends_blocked),
            None,
        );
    }
    if sends_blocked(kind::MATRIX) {
        list(e, n, "Mtx", "i", |_| true, None);
    }
}

/// A mix's `<MixInput>` with its source (Patch) or its trim and polarity (Ext In Preamp) as now.
fn keep_mix_input(e: &mut Element, n: &Element, source: bool, preamp: bool) {
    let scene = e.child("MixInput").cloned();
    let now = n.child("MixInput");
    let post_delay = mix_source::POST_DELAY.to_string();
    let mut x = Element::new("MixInput");
    for (name, default, from_now) in
        [("source", "-1", source), ("trim", "0", preamp), ("invert", "0", preamp), ("mixSource", post_delay.as_str(), false)]
    {
        let from = if from_now { now } else { scene.as_ref() };
        x.set(name, from.and_then(|f| f.attr(name)).unwrap_or(default));
    }
    e.remove_children("MixInput");
    e.add(x);
}

/// The DCAs' and mute groups' names, levels and mutes (the strips' assigns are theirs).
fn keep_dcas(out: &mut Element, now: &Element, mask: u32) {
    use item::*;
    let on = |bit: u32| mask & bit != 0;
    if mask == 0 {
        return;
    }
    let mut names: Vec<&str> = Vec::new();
    if on(DCA_NAME) {
        names.extend(["name", "colour", "icon", "led", "mon"]);
    }
    if on(DCA_FADER) {
        names.push("lvl");
    }
    if on(DCA_MUTE) {
        names.push("mute");
    }
    if !names.is_empty() {
        list(out, now, "Dcas", "i", |_| true, Some(&names));
    }
    if on(MUTE_GROUP_MUTE) {
        attrs(out, now, &["MuteGroups"], &["on"]);
    }
    if on(MUTE_GROUP_NAME) {
        if let (Some(g), Some(ng)) = (out.child_mut("MuteGroups"), now.child("MuteGroups")) {
            g.remove_children("G");
            for x in ng.children_named("G") {
                g.add(x.clone());
            }
        }
    }
}

/// The FX units: their parameters and wet/dry (Parameters), their sources and outputs (Patch).
fn keep_fx(out: &mut Element, now: &Element, mask: u32) {
    const PATCH_ATTRS: [&str; 4] = ["sendL", "sendR", "srcL", "srcR"];
    let (params, patch) = (mask & item::PARAMETERS != 0, mask & item::PATCH != 0);
    if !params && !patch {
        return;
    }
    let (Some(fx), Some(nfx)) = (out.child_mut("Fx"), now.child("Fx")) else { return };
    for x in fx.children_named_mut("Slot") {
        let i = x.int_or("i", -1);
        let Some(from) = nfx.children_named("Slot").find(|y| y.int_or("i", -2) == i) else { continue };
        if params {
            let mine = x.clone();
            *x = from.clone();
            if !patch {
                copy_attrs(x, &mine, &PATCH_ATTRS);
            }
        } else {
            copy_attrs(x, from, &PATCH_ATTRS);
        }
    }
}

/// The sources (the sockets' preamps) a recall leaves: those of inputs blocking Preamp, of mixes'
/// Ext Ins blocking Ext In Preamp, the sockets no channel takes when Tie Line Only Preamps is
/// blocked, and the signal generator always. Sockets taken now or in the scene count.
fn keep_sources(out: &mut Element, now: &Element, scene: &Element, blocked: &Filter, groups: usize, pafl_ext: i32) {
    let mut keep = vec![false; livedaw_engine::sources::NUM_SOURCES];
    let mut used = vec![false; NUM_HW_SOURCES];
    for state in [now, scene] {
        for s in state.children_named("Strip") {
            let r = StripRef::parse(s.str_or("ref", ""));
            let Some(t) = kind_of(&r, groups) else { continue };
            let mut ports = Vec::new();
            if t == kind::INPUTS {
                if let Some(route) = s.child("Route") {
                    ports.extend(["inL", "inR", "altL", "altR"].iter().map(|a| route.int_or(a, -1)));
                }
            } else if let Some(m) = s.child("MixInput") {
                let first = m.int_or("source", -1);
                let stereo = s.child("Route").is_some_and(|r| !r.bool_or("mono", false));
                ports.push(first);
                if stereo && first >= 0 {
                    ports.push(first + 1);
                }
            }
            let preamp_blocked = t != kind::FX && blocked.blocks(t, item::PREAMP);
            for i in ports.into_iter().filter_map(source_index) {
                if let Some(u) = used.get_mut(i) {
                    *u = true;
                }
                if preamp_blocked {
                    keep[i] = true;
                }
            }
        }
    }
    // The PAFL Ext In's socket: its preamp is the show's (11.3).
    if let Some(i) = source_index(pafl_ext) {
        keep[i] = true;
    }
    if blocked.blocks(kind::INPUT_SOCKETS, item::TIE_LINE_PREAMPS) {
        for (i, u) in used.iter().enumerate() {
            keep[i] |= !u;
        }
    }
    let Some(sources) = out.child_mut("Sources") else { return };
    let empty = Element::new("Sources");
    let ns = now.child("Sources").unwrap_or(&empty);
    let listed = |e: &Element, i: usize| e.children_named("Source").find(|x| x.int_or("i", -1) == i as i32).cloned();
    let mut rebuilt: Vec<Element> = Vec::new();
    for (i, &k) in keep.iter().enumerate() {
        rebuilt.extend(if k { listed(ns, i) } else { listed(sources, i) });
    }
    sources.remove_children("Source");
    sources.remove_children("Osc");
    for x in rebuilt {
        sources.add(x);
    }
    for x in ns.children_named("Osc") {
        sources.add(x.clone());
    }
}

/// The output patch (`<Patch>`'s `<Out>`s): the blocked sockets' and the ports that carry (now or
/// in the scene) a signal of a type blocking its Patch keep what they have now.
fn keep_patch(out: &mut Element, now: &Element, engine: &Engine, blocked: &Filter, groups: usize) {
    let sockets = blocked.get(kind::OUTPUT_SOCKETS);
    let patch_blocked = |t: usize| blocked.blocks(t, item::PATCH);
    let owner_blocked = |src: i32| owner_kind(src, groups).is_some_and(patch_blocked);
    let ranges = socket_ranges(engine);
    let socket_blocked = |port: i32| ranges.iter().any(|&(bit, lo, hi)| sockets & bit != 0 && (lo..hi).contains(&port));
    if sockets == 0
        && ![kind::INPUTS, kind::FX, kind::GROUP, kind::AUX, kind::MAIN, kind::MATRIX].iter().any(|&t| patch_blocked(t))
    {
        return;
    }
    let Some(p) = out.child_mut("Patch") else { return };
    let outs = |e: &Element| -> HashMap<i32, i32> {
        e.children_named("Out").map(|x| (x.int_or("port", -1), x.int_or("src", -1))).collect()
    };
    let mine = outs(p);
    let theirs = now.child("Patch").map(outs).unwrap_or_default();
    let mut ports: Vec<i32> = mine.keys().chain(theirs.keys()).copied().filter(|&p| p >= 0).collect();
    ports.sort_unstable();
    ports.dedup();
    p.remove_children("Out");
    let mut list: Vec<(i32, i32)> = Vec::new();
    for port in ports {
        let (scene_src, now_src) = (mine.get(&port).copied().unwrap_or(-1), theirs.get(&port).copied().unwrap_or(-1));
        let keep = socket_blocked(port) || owner_blocked(scene_src) || owner_blocked(now_src);
        let src = if keep { now_src } else { scene_src };
        if src >= 0 {
            list.push((port, src));
        }
    }
    // `<Out>`s first, as the capture writes them.
    let rest: Vec<_> = std::mem::take(&mut p.children);
    for (port, src) in list {
        p.add_new("Out").set("port", port).set("src", src);
    }
    p.children.extend(rest);
}

/// The type a signal patched to an output belongs to: an input's direct out, a mix's, LR's or a
/// matrix's output, an FX send's.
fn owner_kind(src: i32, groups: usize) -> Option<usize> {
    if src < 0 {
        return None;
    }
    let direct = DirectSource::from_code(src).map(|d| d.kind).or_else(|| DirectTap::from_code(src).map(|d| d.kind));
    if direct == Some(StripKind::Channel) {
        return Some(kind::INPUTS);
    }
    match strip_source(src)? {
        (StripKind::Bus, slot, _) => bus_kind(slot, groups),
        (StripKind::Main, _, _) => Some(kind::MAIN),
        (StripKind::Matrix, _, _) => Some(kind::MATRIX),
        _ => None,
    }
}

/// The output sockets by filter item: (item, first port, end), from the console's port groups.
fn socket_ranges(engine: &Engine) -> Vec<(u32, i32, i32)> {
    let mut v = Vec::new();
    for g in engine.profile().spec().port_groups.iter().filter(|g| g.output) {
        let bit = match g.name {
            "LOCAL OUT" | "AES OUT" => item::LOCAL_PATCH,
            "SLINK" => item::SLINK_PATCH,
            "I/O PORT" => item::IO_PORT_PATCH,
            _ => continue,
        };
        if let Some(first) = g.first {
            v.push((bit, first, first + g.max_size.max(g.size)));
        }
    }
    v
}

// ---- copying from the console as it is now ----------------------------------------------------

fn at<'a>(e: &'a Element, path: &[&str]) -> Option<&'a Element> {
    path.iter().try_fold(e, |e, name| e.child(name))
}

fn at_mut<'a>(e: &'a mut Element, path: &[&str]) -> Option<&'a mut Element> {
    path.iter().try_fold(e, |e, name| e.child_mut(name))
}

/// `names` as `from` has them; one `from` hasn't got goes from `to` (a recall then leaves it).
fn copy_attrs(to: &mut Element, from: &Element, names: &[&str]) {
    for name in names {
        match from.attr(name) {
            Some(v) => {
                to.set(name, v.to_owned());
            }
            None => to.attrs.retain(|(k, _)| k != name),
        }
    }
}

/// The attributes `names` of the element at `path` as now (when the scene has that element).
fn attrs(e: &mut Element, now: &Element, path: &[&str], names: &[&str]) {
    let (Some(to), Some(from)) = (at_mut(e, path), at(now, path)) else { return };
    copy_attrs(to, from, names);
}

/// The child `name` of the element at `path` as now: a copy of the console's, or none if it has
/// none (its defaults, or a part the strip hasn't got).
fn child_at(e: &mut Element, now: &Element, path: &[&str], name: &str) {
    let Some(to) = at_mut(e, path) else { return };
    let from = at(now, path).and_then(|p| p.child(name)).cloned();
    to.remove_children(name);
    to.add_opt(from);
}

/// The items of `list` (`<S>`, `<Dca>`... keyed by the attribute `key`) for which `pick` holds,
/// as now: whole, or only the attributes `names`.
fn list(e: &mut Element, now: &Element, list: &str, key: &str, pick: impl Fn(i32) -> bool, names: Option<&[&str]>) {
    let (Some(to), Some(from)) = (e.child_mut(list), now.child(list)) else { return };
    for x in to.elements_mut() {
        let k = x.int_or(key, -1);
        if !x.has_attr(key) || !pick(k) {
            continue;
        }
        let Some(y) = from.elements().find(|y| y.name == x.name && y.int_or(key, -2) == k) else { continue };
        match names {
            Some(names) => copy_attrs(x, y, names),
            None => *x = y.clone(),
        }
    }
}

/// The chain's blocks for which `pick` holds, as now (by their uid).
fn blocks(e: &mut Element, now: &Element, pick: impl Fn(&Element) -> bool) {
    let (Some(c), Some(n)) = (e.child_mut("Chain"), now.child("Chain")) else { return };
    for x in c.children_named_mut("B") {
        if !pick(x) {
            continue;
        }
        let uid = x.int_or("uid", -1);
        if let Some(from) = n.children_named("B").find(|y| y.int_or("uid", -2) == uid) {
            *x = from.clone();
        }
    }
}

trait ElementExt {
    fn add_opt(&mut self, child: Option<Element>);
    fn elements_mut(&mut self) -> Box<dyn Iterator<Item = &mut Element> + '_>;
}

impl ElementExt for Element {
    fn add_opt(&mut self, child: Option<Element>) {
        if let Some(c) = child {
            self.add(c);
        }
    }

    fn elements_mut(&mut self) -> Box<dyn Iterator<Item = &mut Element> + '_> {
        Box::new(self.children.iter_mut().filter_map(|n| match n {
            crate::xml::Node::Element(e) => Some(e),
            crate::xml::Node::Text(_) => None,
        }))
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn filters_keep_their_types_items_and_read_back() {
        let mut f = Filter::default();
        f.set(kind::INPUTS, item::FADER | item::MUTE | (1 << 30));
        f.set(kind::MAIN, item::SENDS); // a Main has no Sends
        f.set(kind::CONTROL, item::SOFTKEYS);
        assert_eq!(f.get(kind::INPUTS), item::FADER | item::MUTE);
        assert_eq!(f.get(kind::MAIN), 0);
        assert_eq!(Filter::from_attr(&f.to_attr()), f);
        assert_eq!(Filter::default().to_attr(), "");
        let mut g = Filter::default();
        g.set(kind::INPUTS, item::PAN);
        assert_eq!(f.union(&g).get(kind::INPUTS), item::FADER | item::MUTE | item::PAN);
        assert!(!is_modelled(kind::CONTROL, item::SOFT_ROTARIES) && !is_modelled(kind::CONTROL, item::SQ_CONTROL));
        assert!(!is_modelled(kind::OUTPUT_SOCKETS, item::ME_PATCH));
        assert!(is_modelled(kind::CONTROL, item::SOFTKEYS) && is_modelled(kind::CONTROL, item::GANGING));
        assert!(is_modelled(kind::OUTPUT_SOCKETS, item::USB_PATCH));
        assert!(is_modelled(kind::OUTPUT_SOCKETS, item::LOCAL_PATCH) && is_modelled(kind::FX, item::PARAMETERS));
    }

    #[test]
    fn a_crossfade_moves_sends_and_pans_not_the_masters() {
        use livedaw_engine::{ConsoleConfig, Counts, Profile};
        let e = Engine::new(0);
        e.configure(&ConsoleConfig { profile: Profile::AhSq5, counts: Counts::SQ5 });
        let strip = |k, i| e.strip_at(k, i).unwrap();
        let fader = |k, i| FadeParam::Fader(strip(k, i));
        assert!(!crossfade_jumps(&fader(StripKind::Channel, 0), 0), "an input's fader: its send to LR");
        assert!(!crossfade_jumps(&fader(StripKind::Aux, 0), 0), "an FX return's");
        assert!(crossfade_jumps(&fader(StripKind::Bus, 11), 0), "an Aux master");
        assert!(!crossfade_jumps(&fader(StripKind::Bus, 11), 4), "a Group's: its send to LR");
        assert!(crossfade_jumps(&fader(StripKind::Bus, 12), 4), "an FX send master");
        assert!(crossfade_jumps(&fader(StripKind::Main, 0), 0) && crossfade_jumps(&fader(StripKind::Matrix, 0), 0));
        assert!(crossfade_jumps(&FadeParam::Dca(0), 0));
        assert!(!crossfade_jumps(&FadeParam::Pan(strip(StripKind::Main, 0)), 0), "LR's balance");
        assert!(!crossfade_jumps(&FadeParam::SendLevel(strip(StripKind::Channel, 3), 2), 0));
    }

    #[test]
    fn mixes_are_auxes_then_groups() {
        let bus = |slot| StripRef::new(StripKind::Bus, slot);
        assert_eq!(kind_of(&bus(0), 4), Some(kind::AUX));
        assert_eq!(kind_of(&bus(7), 4), Some(kind::AUX));
        assert_eq!(kind_of(&bus(8), 4), Some(kind::GROUP));
        assert_eq!(kind_of(&bus(11), 0), Some(kind::AUX));
        assert_eq!(kind_of(&bus(12), 4), Some(kind::FX));
        assert_eq!(kind_of(&bus(16), 4), None);
        assert_eq!(kind_of(&StripRef::new(StripKind::Aux, 3), 0), Some(kind::FX));
    }
}
