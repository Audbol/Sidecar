//! A Midas PRO2's copy and paste of a channel's settings (Owner's Manual DOC02-DL2 Issue A,
//! "OM", pp.87, 151 and Appendix I pp.431-460): the status bar's copy takes the selected
//! channel's detail area, or all of them (Copy All); paste puts them onto another channel of the
//! same type, or onto all the others (Paste To All), as often as wanted.
//!
//! The detail areas ([`area`]) are cut from the channel's `<Strip>` as a scene holds it, so a
//! paste is an apply of the target's own state with the copied parts put in. Channel names, the
//! safes, the routing and the group memberships are never copied (p.87). Sidecar's readings: the
//! mic gain is the stage box source's (Sidecar's sources are shared by the channels patched to
//! them), so it isn't copied; the insert has no area of its own (Appendix I lists none).

use crate::console::{self, section, NoPlugins, StripIndex};
use crate::pro2_safes::{attrs, blocks, list, now, whole};
use crate::refs::StripRef;
use crate::xml::Element;
use livedaw_engine::{Engine, StripKind};

/// The detail areas copy and paste work on (Appendix I, p.431).
pub mod area {
    /// Configuration: an input's trim, phase, delay, direct output level and mode, 30 Hz filter
    /// and C/O; an output's bus trim, delay, mode, direct input and C/O.
    pub const CONFIG: i32 = 1 << 0;
    /// The compressor.
    pub const COMP: i32 = 1 << 1;
    /// The gate (input channels).
    pub const GATE: i32 = 1 << 2;
    /// The EQ (an output's GEQ when it has one), the filters and the C/O order.
    pub const EQ: i32 = 1 << 3;
    /// The aux and matrix sends.
    pub const SENDS: i32 = 1 << 4;
    /// The master routing and fader section: ST, MON, SIS, the pan, the fader and the mute.
    pub const MASTER: i32 = 1 << 5;
    /// Copy All.
    pub const ALL: i32 = CONFIG | COMP | GATE | EQ | SENDS | MASTER;

    use livedaw_engine::StripKind;
    /// The areas a channel of `kind` has (p.431): returns no dynamics, matrices no sends,
    /// masters no sends either; only input channels have a gate.
    pub fn of(kind: StripKind) -> i32 {
        match kind {
            StripKind::Channel => ALL,
            StripKind::Aux => CONFIG | EQ | SENDS | MASTER,
            StripKind::Bus => CONFIG | COMP | EQ | SENDS | MASTER,
            StripKind::Matrix | StripKind::Main => CONFIG | COMP | EQ | MASTER,
        }
    }
}

/// What copy took: a channel's settings and the areas a paste puts down.
#[derive(Clone, Debug, PartialEq)]
pub struct Clip {
    pub kind: StripKind,
    pub areas: i32,
    strip: Element,
}

impl Clip {
    pub(crate) fn new(kind: StripKind, areas: i32, strip: Element) -> Self {
        Self { kind, areas: areas & area::of(kind), strip }
    }

    /// The channel's settings it holds (a `<Strip>`).
    pub(crate) fn strip(&self) -> &Element {
        &self.strip
    }
}

/// Copy: `areas` of the channel `from` (those its kind has). None: no such channel, or none of
/// the areas.
pub fn copy(engine: &Engine, from: &StripRef, areas: i32) -> Option<Clip> {
    let areas = areas & area::of(from.kind);
    if areas == 0 {
        return None;
    }
    let index = StripIndex::new(engine);
    let s = index.find(from)?;
    Some(Clip { kind: from.kind, areas, strip: now(engine, &index, s) })
}

/// Puts `clip`'s areas of `from` into `e`, a channel's `<Strip>` of the same kind.
fn take_areas(e: &mut Element, from: &Element, areas: i32, kind: StripKind) {
    let on = |bit: i32| areas & bit != 0;
    let input = kind.is_input();
    if on(area::CONFIG) {
        whole(e, from, "In");
        attrs(e, from, &["Ins"], &["proc"]);
        blocks(e, from, &["delay"], &[]);
        if input {
            attrs(e, from, &["Pro2"], &["dir", "dirMode", "hp30"]);
        } else {
            whole(e, from, "MixInput");
            whole(e, from, "Dir");
            attrs(e, from, &["Pro2"], &["mode", "zone"]);
        }
    }
    if on(area::COMP) {
        whole(e, from, "Dyn");
        blocks(e, from, &["dyn"], &[]);
    }
    if on(area::GATE) {
        whole(e, from, "Gate");
    }
    if on(area::EQ) {
        whole(e, from, "Eq");
        whole(e, from, "Flt");
        attrs(e, from, &["Ins"], &["proc"]);
        blocks(e, from, &["eq", "filter"], &[]);
    }
    if on(area::SENDS) {
        whole(e, from, "Sends");
        whole(e, from, "Mtx");
    }
    if on(area::MASTER) {
        attrs(e, from, &["Fdr"], &["lvl", "pan", "wid", "mute"]);
        attrs(e, from, &["Pro2"], &["sis", "image"]);
        list(e, from, "Mains", &["on", "pre", "lvl"]);
    }
}

/// Paste: `clip` onto the channel `to`, of the same kind (p.87); the channel's own name,
/// routing, groups and safes stay. False: it can't go there.
pub fn paste(engine: &Engine, clip: &Clip, to: &StripRef) -> bool {
    if to.kind != clip.kind {
        return false; // only across channels of the same type (p.87)
    }
    let applied = apply_to(engine, to, |e| take_areas(e, &clip.strip, clip.areas, clip.kind));
    // An aux send's mode goes to both of a linked pair, as its MODE switch sends it.
    if let Some(s) =
        StripIndex::new(engine).find(to).filter(|_| applied && clip.areas & area::CONFIG != 0 && to.kind == StripKind::Bus)
    {
        engine.pro2_set_mix_mode(s, s.pro2.mix_mode.load(std::sync::atomic::Ordering::Relaxed));
    }
    applied
}

/// The channel `to` as it is now, changed by `change` and applied (not its name or groups).
pub(crate) fn apply_to(engine: &Engine, to: &StripRef, change: impl FnOnce(&mut Element)) -> bool {
    let index = StripIndex::new(engine);
    let Some(s) = index.find(to).cloned() else { return false };
    let mut e = now(engine, &index, &s);
    change(&mut e);
    e.set("ref", to);
    let mut state = Element::new("State");
    state.set("version", console::CONSOLE_VERSION).set("sections", section::ALL);
    state.add(e);
    let sections = section::ALL & !(section::NAME | section::GROUPS);
    console::apply(engine, &state, sections, Some(std::slice::from_ref(to)), false, None, &mut NoPlugins).strips_applied > 0
}

/// Paste To All: `clip` onto every other channel of its kind (not `from`, the one copied from).
/// How many took it.
pub fn paste_to_all(engine: &Engine, clip: &Clip, from: &StripRef) -> usize {
    let targets: Vec<StripRef> = engine.strips(clip.kind).iter().map(|s| StripRef::of(s)).filter(|r| r != from).collect();
    targets.iter().filter(|r| paste(engine, clip, r)).count()
}
