//! Recall scopes beyond console sections, global safes beyond strips, partial
//! updates and snippet recording (the WING's LIBRARY: SCOPE, GLOBAL, PARTIAL
//! LOAD / UPDATE, RESTORE, snippet REC / STOP).
//!
//! A [`Scope`] says what a recall touches: the strip sections (the CONTENTS
//! keys), which strips, which DCAs, mute groups and FX slots, and whether the
//! console-wide settings (monitor setup, INPUT SELECT, automix enables) come
//! along. DCAs, mute groups and FX slots still follow their section (DCA
//! levels with FADER, mute group states with GROUPS, FX slots with INSERTS);
//! the masks choose which of them.
//!
//! Scopes work on captured `<State>` elements: [`filter_state`] keeps what a
//! scope (minus the [`GlobalSafe`]s) lets through, and the regular
//! `console::apply` does the rest. [`merge_state`] puts a partial capture into
//! a stored one (PARTIAL UPDATE). [`Recording`] compares the console with the
//! one it saw at REC to find the parameters that changed.

use crate::console::{self, section, ApplyResult, FadeTarget, NoPlugins, PluginBridge};
use crate::refs::{refs_from_string, refs_to_string, StripRef};
use crate::xml::{parse_int_prefix, Element, Node};
use livedaw_engine::groups::ALL_GROUPS;
use livedaw_engine::params::MAX_FX;
use livedaw_engine::Engine;
use livedaw_engine::GroupSet;
use std::collections::HashMap;

/// The number of changed values per strip and section (one bit).
pub type ChangeCounts = HashMap<(StripRef, u32), usize>;

/// Every DCA and every mute group the engine holds.
pub const ALL_DCAS: GroupSet = ALL_GROUPS;
pub const ALL_MUTE_GROUPS: GroupSet = ALL_GROUPS;
/// Every FX slot the engine holds (bit n = FX n+1).
pub const ALL_FX: u64 = u64::MAX >> (64 - MAX_FX);

/// Console-wide parts of a state that belong to no strip, DCA, mute group or
/// FX slot (the monitor setup, INPUT SELECT, the automix enables and anything
/// added later).
fn is_console_part(name: &str) -> bool {
    !matches!(name, "Strip" | "Dcas" | "MuteGroups" | "Fx")
}

/// What a recall, a partial update or a snippet touches.
#[derive(Clone, Debug, PartialEq)]
pub struct Scope {
    /// Strip sections (`console::section`).
    pub sections: u32,
    /// The strips; `None` = every strip.
    pub strips: Option<Vec<StripRef>>,
    /// DCAs (0-based), recalled with FADER (levels, mutes) and NAME.
    pub dcas: GroupSet,
    /// Mute groups (0-based), recalled with GROUPS.
    pub mute_groups: GroupSet,
    /// FX slots (bit n = FX n+1), recalled with INSERTS.
    pub fx: u64,
    /// The console-wide settings: monitor setup and INPUT SELECT (with
    /// ROUTING), automix enables (with INSERTS).
    pub console: bool,
}

impl Default for Scope {
    fn default() -> Self {
        Self::console(section::ALL)
    }
}

impl Scope {
    /// The whole console within `sections`.
    pub fn console(sections: u32) -> Self {
        Self {
            sections: sections & section::ALL,
            strips: None,
            dcas: ALL_DCAS,
            mute_groups: ALL_MUTE_GROUPS,
            fx: ALL_FX,
            console: true,
        }
    }

    /// Only `sections` of `strips` (a snippet's classic scope).
    pub fn strips(sections: u32, strips: Vec<StripRef>) -> Self {
        Self {
            sections: sections & section::ALL,
            strips: Some(strips),
            dcas: GroupSet::EMPTY,
            mute_groups: GroupSet::EMPTY,
            fx: 0,
            console: false,
        }
    }

    pub fn includes_strip(&self, r: &StripRef) -> bool {
        self.strips.as_ref().is_none_or(|s| s.contains(r))
    }

    /// True when the scope reaches beyond its strips.
    pub fn has_globals(&self) -> bool {
        !self.dcas.is_empty() || !self.mute_groups.is_empty() || self.fx != 0 || self.console
    }

    /// Nothing at all.
    pub fn is_empty(&self) -> bool {
        (self.sections == 0 || self.strips.as_ref().is_some_and(Vec::is_empty)) && !self.has_globals()
    }

    /// Clamps the masks to the console's items.
    pub fn sanitised(mut self) -> Self {
        self.sections &= section::ALL;
        self.dcas &= ALL_DCAS;
        self.mute_groups &= ALL_MUTE_GROUPS;
        self.fx &= ALL_FX;
        self
    }

    /// Writes the scope as attributes (`<prefix>Strips` only when limited).
    /// `sections_attr` names the sections attribute (scenes keep "scope").
    pub fn write_attrs(&self, e: &mut Element, sections_attr: &str) {
        e.set(sections_attr, self.sections as i32);
        if let Some(strips) = &self.strips {
            e.set("scopeStrips", refs_to_string(strips));
        }
        e.set("scopeDca", self.dcas.to_attr())
            .set("scopeMgrp", self.mute_groups.to_attr())
            .set("scopeFx", self.fx)
            .set_bool("scopeConsole", self.console);
    }

    /// Reads attributes written by [`Scope::write_attrs`]; anything missing
    /// (older shows) comes from `defaults`.
    pub fn read_attrs(e: &Element, sections_attr: &str, defaults: &Scope) -> Scope {
        let mask = |name: &str, default: u32| e.attr(name).map_or(default, |v| parse_int_prefix(v) as u32);
        Scope {
            sections: mask(sections_attr, defaults.sections),
            strips: match e.attr("scopeStrips") {
                Some(s) => Some(refs_from_string(s)),
                None => defaults.strips.clone(),
            },
            dcas: groups_attr(e, "scopeDca", defaults.dcas),
            mute_groups: groups_attr(e, "scopeMgrp", defaults.mute_groups),
            fx: e.attr("scopeFx").map_or(defaults.fx, fx_mask),
            console: e.bool_or("scopeConsole", defaults.console),
        }
        .sanitised()
    }
}

/// GLOBAL safes beyond the per-strip recall safe: DCAs, mute groups, FX slots,
/// content sections and the console-wide settings that scene recalls leave
/// alone. RESTORE and PARTIAL LOAD with NO GLOB ignore them.
#[derive(Clone, Debug, Default, PartialEq)]
pub struct GlobalSafe {
    pub sections: u32,
    pub dcas: GroupSet,
    pub mute_groups: GroupSet,
    pub fx: u64,
    pub console: bool,
}

impl GlobalSafe {
    pub fn is_empty(&self) -> bool {
        *self == GlobalSafe::default()
    }

    pub fn sanitised(mut self) -> Self {
        self.sections &= section::ALL;
        self.dcas &= ALL_DCAS;
        self.mute_groups &= ALL_MUTE_GROUPS;
        self.fx &= ALL_FX;
        self
    }

    pub fn to_xml(&self) -> Element {
        let mut e = Element::new("GlobalSafe");
        e.set("sections", self.sections)
            .set("dcas", self.dcas.to_attr())
            .set("mgrps", self.mute_groups.to_attr())
            .set("fx", self.fx)
            .set_bool("console", self.console);
        e
    }

    pub fn from_xml(e: &Element) -> Self {
        let mask = |name: &str| e.attr(name).map_or(0, |v| parse_int_prefix(v) as u32);
        GlobalSafe {
            sections: mask("sections"),
            dcas: groups_attr(e, "dcas", GroupSet::EMPTY),
            mute_groups: groups_attr(e, "mgrps", GroupSet::EMPTY),
            fx: e.attr("fx").map_or(0, fx_mask),
            console: e.bool_or("console", false),
        }
        .sanitised()
    }
}

/// A group set attribute (`GroupSet::to_attr`; older shows: a decimal mask).
pub(crate) fn groups_attr(e: &Element, name: &str, default: GroupSet) -> GroupSet {
    e.attr(name).map_or(default, |v| {
        GroupSet::parse_attr(v).unwrap_or_else(|| GroupSet::from_mask(u64::from(parse_int_prefix(v) as u32)))
    })
}

/// An FX slot mask attribute: 64 bits (shows from before more FX slots hold 16).
fn fx_mask(v: &str) -> u64 {
    v.trim().parse::<u64>().unwrap_or_else(|_| u64::from(parse_int_prefix(v) as u32))
}

fn index_bit(i: i32) -> u64 {
    if (0..64).contains(&i) {
        1 << i
    } else {
        0
    }
}

/// Index `i` is in `set`.
fn in_set(set: GroupSet) -> impl Fn(i32) -> bool {
    move |i| usize::try_from(i).is_ok_and(|i| set.contains(i))
}

/// Index `i` is in the FX slot mask.
fn in_mask(mask: u64) -> impl Fn(i32) -> bool {
    move |i| mask & index_bit(i) != 0
}

fn index_of(e: &Element) -> i32 {
    e.int_or("i", -1)
}

/// Keeps the children of `e` named `name` whose "i" `keep` takes.
fn keep_indexed(e: &Element, name: &str, keep: impl Fn(i32) -> bool) -> Element {
    let mut out = Element { name: e.name.clone(), attrs: e.attrs.clone(), children: Vec::new() };
    for c in e.elements() {
        if c.name != name || keep(index_of(c)) {
            out.add(c.clone());
        }
    }
    out
}

/// What of `state` a recall within `scope` touches, minus the global safes.
/// The mute group states outside the scope are set to the console's current
/// ones, so applying the result leaves them alone.
pub fn filter_state(engine: &Engine, state: &Element, scope: &Scope, safe: Option<&GlobalSafe>) -> Element {
    let none = GlobalSafe::default();
    let safe = safe.unwrap_or(&none);
    let dcas = scope.dcas & !safe.dcas;
    let groups = scope.mute_groups & !safe.mute_groups;
    let fx = scope.fx & !safe.fx;
    let console = scope.console && !safe.console;

    let mut out = Element { name: state.name.clone(), attrs: state.attrs.clone(), children: Vec::new() };
    for c in state.elements() {
        match c.name.as_str() {
            "Strip" => {
                if scope.includes_strip(&StripRef::parse(c.str_or("ref", ""))) {
                    out.add(c.clone());
                }
            }
            "Dcas" if !dcas.is_empty() => {
                out.add(keep_indexed(c, "Dca", in_set(dcas)));
            }
            "MuteGroups" if !groups.is_empty() => {
                let mut m = keep_indexed(c, "G", in_set(groups));
                if c.has_attr("on") {
                    let saved = groups_attr(c, "on", GroupSet::EMPTY);
                    let current = engine.controls.mute_groups.load();
                    m.set("on", ((current & !groups) | (saved & groups)).to_attr());
                }
                out.add(m);
            }
            "Fx" if fx != 0 => {
                out.add(keep_indexed(c, "Slot", in_mask(fx)));
            }
            name if is_console_part(name) && console => {
                out.add(c.clone());
            }
            _ => {}
        }
    }
    out
}

/// Applies `state` within `scope`, leaving out the global safes (and with
/// `respect_recall_safe`, the recall-safe strips).
pub fn apply_scoped(
    engine: &Engine,
    state: &Element,
    scope: &Scope,
    safe: Option<&GlobalSafe>,
    respect_recall_safe: bool,
    fades: Option<&mut Vec<FadeTarget>>,
    bridge: &mut dyn PluginBridge,
) -> ApplyResult {
    let filtered = filter_state(engine, state, scope, safe);
    let sections = scope.sections & !safe.map_or(0, |s| s.sections);
    console::apply(engine, &filtered, sections, None, respect_recall_safe, fades, bridge)
}

/// The sections that carry the scope's DCAs (FADER, NAME), mute groups
/// (GROUPS, NAME), FX slots (INSERTS) and console-wide settings (ROUTING,
/// INSERTS) in a capture.
pub fn global_sections(scope: &Scope) -> u32 {
    let mut s = 0;
    if !scope.dcas.is_empty() {
        s |= section::FADER | section::NAME;
    }
    if !scope.mute_groups.is_empty() {
        s |= section::GROUPS | section::NAME;
    }
    if scope.fx != 0 {
        s |= section::INSERTS;
    }
    if scope.console {
        s |= section::ROUTING | section::INSERTS;
    }
    s
}

/// Captures what `scope` covers: its strips with its sections, and its
/// DCAs, mute groups, FX slots and console-wide settings whatever its
/// sections (a recall still applies them only with their section).
pub fn capture_scoped(engine: &Engine, scope: &Scope, bridge: &mut dyn PluginBridge) -> Element {
    let strips = console::capture(engine, scope.sections, scope.strips.as_deref(), bridge);
    let globals = global_sections(scope);
    let mut out = Element::new("State");
    out.attrs.clone_from(&strips.attrs);
    out.set("sections", scope.sections | globals);
    for c in strips.children_named("Strip") {
        out.add(c.clone());
    }
    if globals == 0 {
        return out;
    }
    // A capture of every strip, for its console-wide parts.
    let full = console::capture(engine, globals, None, bridge);
    for c in full.elements() {
        match c.name.as_str() {
            "Strip" => {}
            "Dcas" if !scope.dcas.is_empty() => {
                out.add(keep_indexed(c, "Dca", in_set(scope.dcas)));
            }
            "MuteGroups" if !scope.mute_groups.is_empty() => {
                // `on` holds every group's state: the groups in scope go along, so a merge
                // changes only theirs.
                let mut groups = keep_indexed(c, "G", in_set(scope.mute_groups));
                groups.set(SCOPE_ATTR, scope.mute_groups.to_attr());
                out.add(groups);
            }
            "Fx" if scope.fx != 0 => {
                out.add(keep_indexed(c, "Slot", in_mask(scope.fx)));
            }
            name if is_console_part(name) && scope.console => {
                out.add(c.clone());
            }
            _ => {}
        }
    }
    out
}

fn child_index_mut<'a>(e: &'a mut Element, name: &str, key: &str, value: &str) -> Option<&'a mut Element> {
    e.children.iter_mut().find_map(|c| match c {
        Node::Element(x) if x.name == name && x.attr(key) == Some(value) => Some(x),
        _ => None,
    })
}

/// The groups a partial capture's `MuteGroups` covers (its `on` holds them all).
const SCOPE_ATTR: &str = "scope";

/// As `merge_attrs` for a scoped `MuteGroups`: of `on`, only the groups in scope.
fn merge_group_attrs(into: &mut Element, from: &Element) {
    let scope = groups_attr(from, SCOPE_ATTR, GroupSet::EMPTY);
    for (k, v) in &from.attrs {
        match k.as_str() {
            SCOPE_ATTR => {}
            "on" => {
                let kept = groups_attr(into, "on", GroupSet::EMPTY) & !scope;
                let taken = groups_attr(from, "on", GroupSet::EMPTY) & scope;
                into.set("on", (kept | taken).to_attr());
            }
            _ => {
                into.set(k, v);
            }
        }
    }
}

fn merge_attrs(into: &mut Element, from: &Element) {
    for (k, v) in &from.attrs {
        into.set(k, v);
    }
}

/// Replaces the children named like `from`'s, and its attributes.
fn merge_strip(into: &mut Element, from: &Element) {
    let sections = into.int_or("sections", 0) as u32 | from.int_or("sections", 0) as u32;
    for (k, v) in &from.attrs {
        if k != "ref" && k != "sections" {
            into.set(k, v);
        }
    }
    into.set("sections", sections);
    // A capture leaves these routing parts out at their defaults (a missing one recalls
    // the default): with ROUTING updated, stored ones the console no longer has go.
    if from.int_or("sections", 0) as u32 & section::ROUTING != 0 {
        into.children.retain(|x| !matches!(x, Node::Element(e) if e.name == "MixInput" || e.name == "DLive"));
    }
    for c in from.elements() {
        into.children.retain(|x| !matches!(x, Node::Element(e) if e.name == c.name));
        into.add(c.clone());
    }
}

/// PARTIAL UPDATE: puts `partial` (a scoped capture) into `stored`: the
/// strips' captured sections, the DCAs, mute groups and FX slots it holds and
/// its console-wide parts replace the stored ones; the rest stays.
pub fn merge_state(stored: &mut Element, partial: &Element) {
    for c in partial.elements() {
        match c.name.as_str() {
            "Strip" => {
                let r = c.str_or("ref", "");
                match child_index_mut(stored, "Strip", "ref", r) {
                    Some(s) => merge_strip(s, c),
                    None => {
                        stored.add(c.clone());
                    }
                }
            }
            "Dcas" | "MuteGroups" => {
                let item = if c.name == "Dcas" { "Dca" } else { "G" };
                if stored.child(&c.name).is_none() {
                    stored.add_new(&c.name);
                }
                let Some(target) = stored.children.iter_mut().find_map(|x| match x {
                    Node::Element(e) if e.name == c.name => Some(e),
                    _ => None,
                }) else {
                    continue;
                };
                match c.has_attr(SCOPE_ATTR) {
                    true => merge_group_attrs(target, c),
                    false => merge_attrs(target, c),
                }
                for x in c.children_named(item) {
                    let i = x.str_or("i", "");
                    match child_index_mut(target, item, "i", i) {
                        Some(t) => merge_attrs(t, x),
                        None => {
                            target.add(x.clone());
                        }
                    }
                }
            }
            "Fx" => {
                if stored.child("Fx").is_none() {
                    stored.add_new("Fx");
                }
                let Some(target) = stored.children.iter_mut().find_map(|x| match x {
                    Node::Element(e) if e.name == "Fx" => Some(e),
                    _ => None,
                }) else {
                    continue;
                };
                for x in c.children_named("Slot") {
                    let i = x.str_or("i", "").to_owned();
                    target
                        .children
                        .retain(|n| !matches!(n, Node::Element(e) if e.name == "Slot" && e.attr("i") == Some(i.as_str())));
                    target.add(x.clone());
                }
            }
            _ => {
                stored.children.retain(|x| !matches!(x, Node::Element(e) if e.name == c.name));
                stored.add(c.clone());
            }
        }
    }
}

// ---- snippet recording -------------------------------------------------------------------

/// The key of a child for pairing it between two captures.
fn pair_key(e: &Element) -> String {
    for key in ["ref", "i", "slot", "n", "uid"] {
        if let Some(v) = e.attr(key) {
            return format!("{}:{key}={v}", e.name);
        }
    }
    e.name.clone()
}

/// The children with their pairing keys: `pair_key`, and for a later child with the same key its
/// place among them (`#1`, `#2`...), so repeated children without an index (a patch's outputs)
/// pair in order.
fn keyed_children(e: &Element) -> Vec<(String, &Element)> {
    let mut seen: HashMap<String, usize> = HashMap::new();
    e.elements()
        .map(|c| {
            let key = pair_key(c);
            let n = seen.entry(key.clone()).or_default();
            let keyed = if *n == 0 { key } else { format!("{key}#{n}") };
            *n += 1;
            (keyed, c)
        })
        .collect()
}

/// How many values differ between two captures of the same thing: changed,
/// added or removed attributes (except the bookkeeping `ref` and `sections`),
/// recursively through children paired by their index.
pub fn count_differences(a: &Element, b: &Element) -> usize {
    let skip = |k: &str| k == "ref" || k == "sections";
    let mut n = 0;
    for (k, v) in &a.attrs {
        if !skip(k) && b.attr(k) != Some(v.as_str()) {
            n += 1;
        }
    }
    for (k, _) in &b.attrs {
        if !skip(k) && !a.has_attr(k) {
            n += 1;
        }
    }
    let mut theirs: HashMap<String, &Element> = keyed_children(b).into_iter().collect();
    for (key, c) in keyed_children(a) {
        match theirs.remove(&key) {
            Some(other) => n += count_differences(c, other),
            None => n += c.attrs.len().max(1),
        }
    }
    n += theirs.values().map(|e| e.attrs.len().max(1)).sum::<usize>();
    let (ta, tb) = (direct_text(a), direct_text(b));
    if ta != tb {
        n += 1;
    }
    n
}

fn direct_text(e: &Element) -> String {
    e.children.iter().filter_map(|c| if let Node::Text(t) = c { Some(t.as_str()) } else { None }).collect()
}

/// What changed since REC: per strip the changed sections, the changed DCAs,
/// mute groups and FX slots, and the number of changed parameters.
#[derive(Clone, Debug, Default, PartialEq)]
pub struct RecordedChanges {
    pub strips: Vec<(StripRef, u32)>,
    pub dcas: GroupSet,
    pub mute_groups: GroupSet,
    pub fx: u64,
    pub console: bool,
    /// Every section with a change (the console-wide ones included).
    pub sections: u32,
    pub count: usize,
}

impl RecordedChanges {
    pub fn is_empty(&self) -> bool {
        self.count == 0
    }

    /// Only what `focus` (REC FOCUS) lets through. The count goes down by an
    /// estimate: changes of dropped items are no longer counted.
    pub fn limited_to(&self, focus: &Scope, counts: &ChangeCounts) -> RecordedChanges {
        let mut out = RecordedChanges {
            dcas: self.dcas & focus.dcas,
            mute_groups: self.mute_groups & focus.mute_groups,
            fx: self.fx & focus.fx,
            console: self.console && focus.console,
            ..Default::default()
        };
        for (r, mask) in &self.strips {
            let m = mask & focus.sections;
            if m != 0 && focus.includes_strip(r) {
                out.strips.push((*r, m));
                out.sections |= m;
            }
        }
        out.count = out
            .strips
            .iter()
            .map(|(r, m)| {
                section_bits().filter(|b| m & b != 0).map(|b| counts.get(&(*r, b)).copied().unwrap_or(1)).sum::<usize>()
            })
            .sum();
        out.count += out.dcas.count() + out.mute_groups.count() + out.fx.count_ones() as usize + usize::from(out.console);
        if !out.dcas.is_empty() {
            out.sections |= section::FADER;
        }
        if !out.mute_groups.is_empty() {
            out.sections |= section::GROUPS;
        }
        if out.fx != 0 {
            out.sections |= section::INSERTS;
        }
        out
    }

    /// The scope a snippet of these changes recalls.
    pub fn scope(&self) -> Scope {
        Scope {
            sections: self.sections,
            strips: Some(self.strips.iter().map(|(r, _)| *r).collect()),
            dcas: self.dcas,
            mute_groups: self.mute_groups,
            fx: self.fx,
            console: self.console,
        }
    }

    /// Captures the changed values: each strip with only its changed sections,
    /// and the changed DCAs, mute groups, FX slots and console-wide settings.
    pub fn capture(&self, engine: &Engine, bridge: &mut dyn PluginBridge) -> Element {
        let mut state = Element::new("State");
        state.set("version", console::CONSOLE_VERSION).set("sections", self.sections);
        for (r, mask) in &self.strips {
            let one = console::capture(engine, *mask, Some(std::slice::from_ref(r)), bridge);
            for s in one.children_named("Strip") {
                state.add(s.clone());
            }
        }
        if !self.dcas.is_empty() || !self.mute_groups.is_empty() || self.fx != 0 || self.console {
            let globals = Scope { strips: Some(Vec::new()), ..self.scope() };
            let captured = capture_scoped(engine, &globals, bridge);
            for c in captured.elements().filter(|c| c.name != "Strip") {
                state.add(c.clone());
            }
        }
        state
    }
}

/// Snippet REC: the console as it was at REC, section by section, to compare
/// with later. Plugins are left out (their state is not recorded).
pub struct Recording {
    base: Vec<Element>,
}

/// The ten strip sections, one bit each.
fn section_bits() -> impl Iterator<Item = u32> {
    (0..32).map(|b| 1u32 << b).filter(|b| section::ALL & b != 0)
}

fn capture_sections(engine: &Engine) -> Vec<Element> {
    section_bits().map(|b| console::capture(engine, b, None, &mut NoPlugins)).collect()
}

impl Recording {
    pub fn start(engine: &Engine) -> Self {
        Self { base: capture_sections(engine) }
    }

    /// What changed since REC, and the number of changed values per strip and
    /// section (for REC FOCUS).
    pub fn changes(&self, engine: &Engine) -> (RecordedChanges, ChangeCounts) {
        let now = capture_sections(engine);
        let mut out = RecordedChanges::default();
        let mut per_strip: HashMap<StripRef, u32> = HashMap::new();
        let mut counts: ChangeCounts = HashMap::new();
        let mut order: Vec<StripRef> = Vec::new();

        for (bit, (base, now)) in section_bits().zip(self.base.iter().zip(&now)) {
            let before: HashMap<&str, &Element> = base.children_named("Strip").map(|s| (s.str_or("ref", ""), s)).collect();
            for s in now.children_named("Strip") {
                let Some(old) = before.get(s.str_or("ref", "")) else { continue }; // strips added since REC
                let n = count_differences(old, s);
                if n > 0 {
                    let r = StripRef::parse(s.str_or("ref", ""));
                    if !per_strip.contains_key(&r) {
                        order.push(r);
                    }
                    *per_strip.entry(r).or_default() |= bit;
                    counts.insert((r, bit), n);
                    out.sections |= bit;
                    out.count += n;
                }
            }
            for c in now.elements().filter(|c| c.name != "Strip") {
                let old = base.child(&c.name);
                match c.name.as_str() {
                    "Dcas" | "MuteGroups" | "Fx" => {
                        let item = match c.name.as_str() {
                            "Dcas" => "Dca",
                            "MuteGroups" => "G",
                            _ => "Slot",
                        };
                        let mut changed = GroupSet::EMPTY;
                        for x in c.children_named(item) {
                            let i = x.str_or("i", "");
                            let n = old
                                .and_then(|o| o.children_named(item).find(|y| y.str_or("i", "") == i))
                                .map_or(1, |y| count_differences(y, x));
                            if n > 0 {
                                if let Ok(i) = usize::try_from(parse_int_prefix(i)) {
                                    changed.insert(i);
                                }
                                out.count += n;
                            }
                        }
                        if c.name == "MuteGroups" {
                            let on = |e: Option<&Element>| e.map_or(GroupSet::EMPTY, |e| groups_attr(e, "on", GroupSet::EMPTY));
                            let (now_on, old_on) = (on(Some(c)), on(old));
                            let engaged = (now_on & !old_on) | (old_on & !now_on);
                            out.count += engaged.count();
                            changed |= engaged;
                        }
                        if !changed.is_empty() {
                            out.sections |= bit;
                            match c.name.as_str() {
                                "Dcas" => out.dcas |= changed,
                                "MuteGroups" => out.mute_groups |= changed,
                                _ => out.fx |= changed.low(),
                            }
                        }
                    }
                    _ => {
                        let n = old.map_or(1, |o| count_differences(o, c));
                        if n > 0 {
                            out.console = true;
                            out.sections |= bit;
                            out.count += n;
                        }
                    }
                }
            }
        }
        out.dcas &= ALL_DCAS;
        out.mute_groups &= ALL_MUTE_GROUPS;
        out.fx &= ALL_FX;
        out.strips = order.into_iter().map(|r| (r, per_strip[&r])).collect();
        (out, counts)
    }
}

// ---- Update's changes (a dLive's Scenes > Update, Firmware Reference Guide 7.4) ------------------

/// A level the Relative mode moves: its range in dB, and whether its bottom is off (-inf).
struct Level {
    min: f64,
    max: f64,
    bottom_is_off: bool,
}

/// The levels 7.4 names (gain, fader, send, master): the preamp gain, the trim, faders, sends to
/// mixes, mains and matrices, a matrix's direct level and the DCAs.
fn level_of(element: &str, attr: &str) -> Option<Level> {
    let off = f64::from(livedaw_engine::sends::DEFAULT_SEND_LEVEL_DB);
    match (element, attr) {
        ("Fdr" | "S" | "Dca" | "Dir", "lvl") => Some(Level { min: off, max: 10.0, bottom_is_off: true }),
        ("In", "trim") => Some(Level { min: -24.0, max: 24.0, bottom_is_off: false }),
        ("Source", "gain") => Some(Level { min: -24.0, max: 80.0, bottom_is_off: false }),
        _ => None,
    }
}

/// `stored` moved by as many dB as the console moved from `base` to `now`, or None where it can't
/// be: not numbers, or the console's level taken to or from -inf (that goes in as it is). A level
/// off in the scene stays off.
fn moved_level(stored: &str, base: &str, now: &str, level: &Level) -> Option<String> {
    let (s, b, n) = (stored.parse::<f64>().ok()?, base.parse::<f64>().ok()?, now.parse::<f64>().ok()?);
    if !(s.is_finite() && b.is_finite() && n.is_finite()) {
        return None;
    }
    if level.bottom_is_off && (b <= level.min || n <= level.min) {
        return None;
    }
    if level.bottom_is_off && s <= level.min {
        return Some(stored.to_owned());
    }
    Some(crate::xml::fmt_f32((s + n - b).clamp(level.min, level.max) as f32))
}

/// The places in `e.children` of its children, by their keys (`keyed_children`).
fn child_places(e: &Element) -> HashMap<String, usize> {
    let mut seen: HashMap<String, usize> = HashMap::new();
    let mut out = HashMap::new();
    for (i, c) in e.children.iter().enumerate() {
        if let Node::Element(x) = c {
            let key = pair_key(x);
            let n = seen.entry(key.clone()).or_default();
            out.insert(if *n == 0 { key } else { format!("{key}#{n}") }, i);
            *n += 1;
        }
    }
    out
}

/// Update (a dLive's, 7.4): what changed from `base` to `now` goes into `stored`, value by value; the
/// rest of `stored` stays as it was. In Relative mode a level (gain, trim, fader, send, DCA master)
/// moves by as many dB as it moved on the console (one taken to or from -inf goes in as it is) and
/// any other value goes in as it is now (7.4's note); Absolute puts every changed value in as it is.
/// Children pair by their index (`ref`, `i`, `slot`...); one `stored` lacks goes in whole. A scoped
/// capture's mute group states change only for its groups. Returns how many values changed.
pub fn apply_changes(stored: &mut Element, base: &Element, now: &Element, relative: bool) -> usize {
    let mut n = 0;
    let scoped_groups =
        (now.name == "MuteGroups" && now.has_attr(SCOPE_ATTR)).then(|| groups_attr(now, SCOPE_ATTR, GroupSet::EMPTY));
    for (k, v) in &now.attrs {
        if k == "ref" || k == "sections" || (k == SCOPE_ATTR && scoped_groups.is_some()) || base.attr(k) == Some(v.as_str()) {
            continue;
        }
        if let (Some(scope), "on") = (scoped_groups, k.as_str()) {
            let on = |e: &Element| groups_attr(e, "on", GroupSet::EMPTY);
            let changed = ((on(now) & !on(base)) | (on(base) & !on(now))) & scope;
            if !changed.is_empty() {
                stored.set("on", ((on(stored) & !changed) | (on(now) & changed)).to_attr());
                n += changed.count();
            }
            continue;
        }
        let moved = match (relative, level_of(&now.name, k), stored.attr(k), base.attr(k)) {
            (true, Some(level), Some(s), Some(b)) => moved_level(s, b, v, &level),
            _ => None,
        };
        stored.set(k, moved.unwrap_or_else(|| v.clone()));
        n += 1;
    }
    let before: HashMap<String, &Element> = keyed_children(base).into_iter().collect();
    let places = child_places(stored);
    for (key, c) in keyed_children(now) {
        let place = places.get(&key).copied();
        match (before.get(&key), place) {
            (Some(b), Some(i)) => {
                if let Node::Element(s) = &mut stored.children[i] {
                    n += apply_changes(s, b, c, relative);
                }
            }
            (Some(b), None) => {
                let d = count_differences(b, c);
                if d > 0 {
                    stored.add(c.clone());
                    n += d;
                }
            }
            (None, _) => {
                // New since `base`: in whole.
                match place {
                    Some(i) => stored.children[i] = Node::Element(c.clone()),
                    None => {
                        stored.add(c.clone());
                    }
                }
                n += c.attrs.len().max(1);
            }
        }
    }
    // A strip's routing parts a capture leaves out at their defaults (see `merge_strip`): back to
    // the default on the console, gone from the scene.
    if now.name == "Strip" && now.child("Route").is_some() {
        for gone in ["MixInput", "DLive"] {
            if base.child(gone).is_some() && now.child(gone).is_none() && stored.child(gone).is_some() {
                stored.children.retain(|x| !matches!(x, Node::Element(e) if e.name == gone));
                n += 1;
            }
        }
    }
    let text = direct_text(now);
    if text != direct_text(base) {
        stored.children.retain(|x| !matches!(x, Node::Text(_)));
        if !text.is_empty() {
            stored.children.push(Node::Text(text));
        }
        n += 1;
    }
    n
}

#[cfg(test)]
mod tests {
    use super::*;
    use livedaw_engine::StripKind;

    fn el(xml: &str) -> Element {
        crate::xml::parse(xml).unwrap()
    }

    #[test]
    fn scope_attributes_round_trip_with_defaults() {
        let mut e = Element::new("Scene");
        let s = Scope {
            sections: section::FADER | section::EQ,
            strips: Some(vec![StripRef::new(StripKind::Channel, 3), StripRef::new(StripKind::Bus, 0)]),
            dcas: GroupSet::from_mask(0b101),
            mute_groups: GroupSet::EMPTY,
            fx: 1 << 15,
            console: false,
        };
        s.write_attrs(&mut e, "scope");
        assert_eq!(Scope::read_attrs(&e, "scope", &Scope::default()), s);

        // Older scenes: only "scope" (sections), everything else defaults.
        let old = el(r#"<Scene scope="256"/>"#);
        let read = Scope::read_attrs(&old, "scope", &Scope::default());
        assert_eq!(read, Scope::console(section::FADER));
        let snippet = Scope::read_attrs(&el(r#"<Snippet sections="99999"/>"#), "sections", &Scope::strips(0, vec![]));
        assert_eq!(snippet.sections, 99999 & section::ALL);
        assert!(!snippet.has_globals());
    }

    #[test]
    fn global_safe_round_trip() {
        // FX slots beyond the WING's 16, up to the 64th; DCAs beyond 64.
        let g = GlobalSafe {
            sections: section::EQ,
            dcas: GroupSet::from_mask(3) | GroupSet::single(200),
            mute_groups: GroupSet::single(7),
            fx: 1 << 20 | 1 << 63,
            console: true,
        }
        .sanitised();
        assert_eq!(g.fx, 1 << 20 | 1 << 63);
        assert_eq!(GlobalSafe::from_xml(&g.to_xml()), g);
        assert!(GlobalSafe::from_xml(&el("<GlobalSafe/>")).is_empty());
        // Shows from before: a 16-slot mask.
        assert_eq!(GlobalSafe::from_xml(&el(r#"<GlobalSafe fx="65535"/>"#)).fx, 0xffff);
    }

    #[test]
    fn scope_fx_masks_reach_the_64th_slot() {
        let state =
            el(r#"<State sections="1023"><Fx><Slot i="3" mdl="A"/><Slot i="40" mdl="B"/><Slot i="63" mdl="C"/></Fx></State>"#);
        let fx = state.child("Fx").unwrap();
        let kept = keep_indexed(fx, "Slot", in_mask(1u64 << 40 | 1 << 63));
        let slots: Vec<_> = kept.children_named("Slot").map(|s| s.int_or("i", -1)).collect();
        assert_eq!(slots, [40, 63]);

        let mut e = Element::new("Scene");
        let s = Scope { fx: 1 << 63, ..Scope::default() };
        s.write_attrs(&mut e, "scope");
        assert_eq!(Scope::read_attrs(&e, "scope", &Scope::default()).fx, 1 << 63);
        assert_eq!(Scope::default().fx, ALL_FX);
    }

    #[test]
    fn merge_replaces_only_the_partial_parts() {
        let mut stored =
            el(r#"<State sections="1023"><Strip ref="ch:1" sections="1023" name="Kick"><Fdr lvl="-5"/><Eq on="1"/></Strip>
               <Strip ref="ch:2" sections="1023" name="Snare"><Fdr lvl="0"/></Strip>
               <Dcas><Dca i="0" name="Drums" lvl="0"/><Dca i="1" name="Vox" lvl="-3"/></Dcas>
               <Fx><Slot i="0" mdl="A"><P n="x" v="1"/></Slot><Slot i="1" mdl="B"/></Fx>
               <Monitor levelDb="0"/></State>"#);
        let partial = el(r#"<State sections="256"><Strip ref="ch:1" sections="256"><Fdr lvl="3"/></Strip>
               <Strip ref="ch:9" sections="256"><Fdr lvl="-1"/></Strip>
               <Dcas><Dca i="1" lvl="5"/></Dcas><Fx><Slot i="0" mdl="C"/></Fx><Monitor levelDb="-10"/></State>"#);
        merge_state(&mut stored, &partial);
        let strip = |r: &str| stored.children_named("Strip").find(|s| s.str_or("ref", "") == r).cloned().unwrap();
        let kick = strip("ch:1");
        assert_eq!(kick.str_or("name", ""), "Kick");
        assert_eq!(kick.child("Fdr").unwrap().str_or("lvl", ""), "3");
        assert_eq!(kick.child("Eq").unwrap().str_or("on", ""), "1");
        assert_eq!(strip("ch:2").child("Fdr").unwrap().str_or("lvl", ""), "0");
        assert_eq!(strip("ch:9").child("Fdr").unwrap().str_or("lvl", ""), "-1");
        let dcas = stored.child("Dcas").unwrap();
        let vox = dcas.children_named("Dca").find(|d| d.str_or("i", "") == "1").unwrap();
        assert_eq!((vox.str_or("name", ""), vox.str_or("lvl", "")), ("Vox", "5"));
        let fx = stored.child("Fx").unwrap();
        let slot0 = fx.children_named("Slot").find(|d| d.str_or("i", "") == "0").unwrap();
        assert_eq!(slot0.str_or("mdl", ""), "C");
        assert!(slot0.child("P").is_none());
        assert_eq!(fx.children_named("Slot").count(), 2);
        assert_eq!(stored.child("Monitor").unwrap().str_or("levelDb", ""), "-10");
    }

    #[test]
    fn differences_are_counted_per_value() {
        let a = el(
            r#"<Strip ref="ch:1" sections="8"><Gate on="0" mdl="GATE"><P n="thr" v="-40"/><P n="rng" v="60"/></Gate></Strip>"#,
        );
        let b = el(
            r#"<Strip ref="ch:1" sections="16"><Gate on="1" mdl="GATE"><P n="thr" v="-30"/><P n="rng" v="60"/></Gate></Strip>"#,
        );
        assert_eq!(count_differences(&a, &a), 0);
        assert_eq!(count_differences(&a, &b), 2);
        let c = el(r#"<Strip ref="ch:1"><Gate on="0" mdl="GATE"><P n="thr" v="-40"/></Gate><Extra x="1"/></Strip>"#);
        assert_eq!(count_differences(&a, &c), 2 + 1); // "rng" missing (2 attrs), Extra added
    }
}
