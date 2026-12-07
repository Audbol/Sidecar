//! COPY FROM: another console's settings copied into the running one
//! (`docs/COPY_BETWEEN_CONSOLES.md`).
//!
//! The other console is loaded into a scratch engine of its own, its chosen sections are
//! captured as a scene captures them, and that state is applied to the running console:
//! each strip onto the strip of the same kind and number (by position), sends only to the
//! buses, mains and matrices this console has. What has no place here is left out and
//! named in the report. Scenes, effects and a strip's extra blocks are never copied.
//!
//! An EQ of a model that isn't this console's own is fitted to this console's own EQ: set to
//! the curve that comes closest to the other console's (`livedaw_dsp::eq_fit`; FIT TO THIS
//! CONSOLE), or, asked for, kept as the other console's model (KEEP THEIRS, which the
//! Universal Mixer can show but the console's own pages can't edit). A gate or compressor
//! likewise goes onto this console's own model of its kind, its settings matched by meaning
//! (`livedaw_dsp::dyn_map`); one without settings to match (a vintage model's unitless knobs)
//! stays the other console's. A block whose model this console can't run is left as it was.

use crate::console::{self, section, NoPlugins, PluginBridge};
use crate::refs::StripRef;
use crate::show::Show;
use crate::xml::{Element, Node};
use livedaw_dsp::model::{model_index, ModelSpec};
use livedaw_dsp::{dyn_map, eq_fit};
use livedaw_engine::profile::DynSlot;
use livedaw_engine::{Engine, Strip, StripKind};
use std::collections::{BTreeSet, HashMap};
use std::path::Path;

/// The sections COPY FROM can take: everything a scene holds but the inserts (effects
/// and plug-ins belong to the console they were set up on).
pub const COPYABLE: u32 = section::ALL & !section::INSERTS;

/// What is copied by default: everything but routing (the other console may have been on
/// another interface) and groups.
pub const DEFAULT_SECTIONS: u32 =
    section::NAME | section::PREAMP | section::GATE | section::EQ | section::DYNAMICS | section::SENDS | section::FADER;

/// The strip kinds, in the order the report names them.
pub const KINDS: [StripKind; 5] = [StripKind::Channel, StripKind::Aux, StripKind::Bus, StripKind::Main, StripKind::Matrix];

/// What to copy.
#[derive(Clone, Debug, PartialEq, Eq)]
pub struct CopyPlan {
    /// `console::section` bits (outside `COPYABLE` ignored).
    pub sections: u32,
    /// The kinds of strip copied.
    pub kinds: Vec<StripKind>,
    /// Only these channels (1-based numbers, both included); `None`: all of them.
    pub channels: Option<(usize, usize)>,
    /// The channel here the first copied channel goes onto (1-based), the others after it in
    /// order (the WING's 1-40 onto a DM2000's 41-80); `None`: each onto the same number.
    pub onto: Option<usize>,
    /// FIT TO THIS CONSOLE: an EQ of another console's model becomes this console's own EQ,
    /// set to the closest curve, and a gate or compressor this console's own of its kind.
    /// Off: KEEP THEIRS, the other console's models as they were.
    pub fit: bool,
}

impl Default for CopyPlan {
    fn default() -> Self {
        Self { sections: DEFAULT_SECTIONS, kinds: KINDS.to_vec(), channels: None, onto: None, fit: true }
    }
}

/// What a copy did.
#[derive(Clone, Debug, Default, PartialEq, Eq)]
pub struct CopyReport {
    /// The other console's name.
    pub source: String,
    /// Strips copied onto.
    pub strips: usize,
    /// What had no place in this console, one line each ("Channels 41-48: this console has 40").
    pub left_out: Vec<String>,
    /// How the copy was fitted to this console ("EQ fitted to this console's own: within
    /// 0.4 dB of the original").
    pub notes: Vec<String>,
    /// Loading the other console's file.
    pub warnings: Vec<String>,
}

/// Copies from a show file (a kept console's or any show) into `engine`. Err: the file
/// couldn't be read; nothing changed then.
pub fn copy_from_file(
    engine: &Engine,
    path: &Path,
    plan: &CopyPlan,
    bridge: &mut dyn PluginBridge,
) -> Result<CopyReport, String> {
    let (source, warnings) = load_source(path)?;
    let mut report = copy_console(engine, &source, plan, bridge);
    report.warnings = warnings;
    Ok(report)
}

/// COPY FROM as the app does it: the file read first, then the step back for UNDO set
/// (`Show::mark_recall_undo`), then the copy. A file that can't be read changes nothing.
pub fn copy_into_show(
    show: &mut Show,
    engine: &Engine,
    path: &Path,
    plan: &CopyPlan,
    bridge: &mut dyn PluginBridge,
) -> Result<CopyReport, String> {
    let (source, warnings) = load_source(path)?;
    show.mark_recall_undo(engine, bridge);
    let mut report = copy_console(engine, &source, plan, bridge);
    report.warnings = warnings;
    Ok(report)
}

/// The console of a show file, in an engine of its own (no audio, no plug-ins).
fn load_source(path: &Path) -> Result<(Engine, Vec<String>), String> {
    let source = Engine::new(0);
    let warnings = Show::new().load_from_file(&source, &mut NoPlugins, path, false)?;
    Ok((source, warnings))
}

/// Copies `plan` from the console in `source` (an engine of its own) into `engine`.
pub fn copy_console(engine: &Engine, source: &Engine, plan: &CopyPlan, bridge: &mut dyn PluginBridge) -> CopyReport {
    let sections = plan.sections & COPYABLE;
    let mut report = CopyReport { source: source.profile().spec().name.to_owned(), ..CopyReport::default() };
    let mut left = LeftOut::default();

    // Each of the other console's strips onto this console's at the same place (channels
    // moved along by `onto`, when asked).
    let mut targets: HashMap<StripRef, Strip2> = HashMap::new();
    let first_channel = plan.channels.map_or(1, |(a, _)| a.max(1));
    let shift = plan.onto.map_or(0, |onto| onto.max(1) as isize - first_channel as isize);
    for kind in KINDS {
        let (from, to) = (source.strips(kind), engine.strips(kind));
        let wanted = plan.kinds.contains(&kind);
        let mut missing = false;
        for (i, s) in from.iter().enumerate() {
            let number = i + 1;
            if !wanted || (kind == StripKind::Channel && plan.channels.is_some_and(|(a, b)| !(a..=b).contains(&number))) {
                continue;
            }
            let at = if kind == StripKind::Channel { i.checked_add_signed(shift) } else { Some(i) };
            match at.and_then(|at| to.get(at)) {
                Some(t) => {
                    targets.insert(StripRef::of(s), Strip2 { to: StripRef::of(t), strip: t.clone(), from: s.clone() });
                }
                None => {
                    left.strips.entry(kind_index(kind)).or_default().insert(number);
                    missing = true;
                }
            }
        }
        if missing {
            left.counts.insert(kind_index(kind), to.len());
        }
    }
    left.channels_moved = shift != 0;

    // This console's buses (by slot), mains and matrices: the only sends kept.
    let bus_slots: BTreeSet<usize> = engine.strips(StripKind::Bus).iter().filter_map(|b| usize::try_from(b.id()).ok()).collect();
    let (mains, matrices) = (engine.num_strips(StripKind::Main), engine.num_strips(StripKind::Matrix));

    let own = engine.profile().spec().models;
    let captured = console::capture(source, sections, None, &mut NoPlugins);
    let mut state = Element::new("State");
    state.attrs = captured.attrs.clone();
    for node in &captured.children {
        let Node::Element(e) = node else { continue };
        if e.name != "Strip" {
            state.add(e.clone()); // the console's own parts: DCAs, mute groups, monitor, sources
            continue;
        }
        let Some(target) = targets.get(&StripRef::parse(e.str_or("ref", ""))) else { continue };
        let mut e = e.clone();
        e.set("ref", target.to);
        if sections & section::NAME != 0 && target.from.kind().is_input() {
            // The name, colour and icon as the other console showed them (a strip linked to its
            // source shows the source's), kept as the strip's own here: linked, it would show
            // this console's source names instead.
            if let Some((name, colour, icon)) = shown_look(source, &target.from) {
                e.set("name", name).set("colour", colour).set("icon", icon);
            }
            e.set_bool("clink", false);
        }
        // A strip's extra blocks are matched by id, which means nothing on another console.
        e.children.retain(|n| !matches!(n, Node::Element(c) if c.name == "Chain"));
        keep_sends(&mut e, "Sends", "slot", |slot| bus_slots.contains(&slot), &mut left.buses);
        keep_sends(&mut e, "Mains", "i", |i| i < mains, &mut left.mains);
        keep_sends(&mut e, "Mtx", "i", |i| i < matrices, &mut left.matrices);
        // An EQ of another console's model: fitted to this console's own.
        let p = &target.strip.params;
        let eq_at = e.children.iter().position(|n| matches!(n, Node::Element(c) if c.name == "Eq"));
        // (The Universal Mixer edits any console's EQ: there it is kept as it was.)
        let universal = std::ptr::eq(own, &livedaw_dsp::universal::MODELS);
        if let (true, false, Some(i)) = (plan.fit, universal, eq_at) {
            let Node::Element(eq) = &e.children[i] else { unreachable!() };
            let mdl = eq.attr("mdl").unwrap_or("");
            let foreign = !livedaw_dsp::universal::is_own(own, mdl);
            let from = target.from.params.eq().table().iter().find(|m| m.token == mdl);
            if let (true, Some(from)) = (foreign, from) {
                let mine: Vec<&'static ModelSpec> =
                    p.eq().table().iter().filter(|m| livedaw_dsp::universal::is_own(own, m.token)).collect();
                let current = p.eq().model_spec().filter(|m| livedaw_dsp::universal::is_own(own, m.token));
                let (fitted, worst) = fit_eq(eq, from, &mine, current);
                left.fitted = Some(left.fitted.map_or(worst, |w: f64| w.max(worst)));
                e.children[i] = Node::Element(fitted);
            }
        }
        // A gate or compressor of another console's model: this console's own of its kind.
        if plan.fit && !universal {
            let spec = engine.profile().spec();
            for (tag, slot, theirs, mine, default) in [
                ("Gate", DynSlot::Gate, target.from.params.gate(), p.gate(), own.gate_default),
                ("Dyn", DynSlot::Dynamics, target.from.params.dynamics(), p.dynamics(), own.comp_default),
            ] {
                let Some(i) = e.children.iter().position(|n| matches!(n, Node::Element(c) if c.name == tag)) else { continue };
                let Node::Element(block) = &e.children[i] else { unreachable!() };
                let mdl = block.attr("mdl").unwrap_or("");
                if livedaw_dsp::universal::is_own(own, mdl) {
                    continue;
                }
                let Some(from) = theirs.table().iter().find(|m| m.token == mdl) else { continue };
                let kind = target.strip.kind();
                let candidates: Vec<&'static ModelSpec> =
                    own.dynamics.iter().filter(|m| spec.may_hold_on(kind, slot, m.token)).collect();
                let current = mine.model_spec().filter(|m| livedaw_dsp::universal::is_own(own, m.token));
                let preferred: Vec<&str> = current.map(|m| m.token).into_iter().chain([default]).collect();
                match fit_dynamics(block, from, &candidates, &preferred) {
                    Some((fitted, unmatched)) => {
                        left.dyn_fitted += 1;
                        left.dyn_unmatched.extend(unmatched);
                        e.children[i] = Node::Element(fitted);
                    }
                    None => {
                        left.dyn_kept.insert(from.name);
                    }
                }
            }
        }
        // A model this console can't run: that block is left as it was.
        for (tag, table, what) in
            [("Eq", p.eq().table(), "EQ"), ("Gate", p.gate().table(), "gate"), ("Dyn", p.dynamics().table(), "dynamics")]
        {
            let unknown = e.child(tag).and_then(|x| x.attr("mdl")).is_some_and(|t| model_index(table, t).is_none());
            if unknown {
                e.children.retain(|n| !matches!(n, Node::Element(c) if c.name == tag));
                left.models.insert(what);
            }
        }
        state.add(e);
    }

    let result = console::apply(engine, &state, sections, None, false, None, bridge);
    report.strips = usize::try_from(result.strips_applied).unwrap_or(0);
    report.left_out = left.lines();
    if let Some(worst) = left.fitted {
        report.notes.push(format!("EQ fitted to this console's own: within {worst:.1} dB of the original"));
    }
    if left.dyn_fitted > 0 {
        let mut line = String::from("Gate and dynamics set on this console's own models");
        if !left.dyn_unmatched.is_empty() {
            let names: Vec<&str> = left.dyn_unmatched.iter().map(|r| r.name()).collect();
            line += &format!("; no control here for their {}", names.join(", "));
        }
        report.notes.push(line);
    }
    if !left.dyn_kept.is_empty() {
        let names: Vec<&str> = left.dyn_kept.iter().copied().collect();
        report.notes.push(format!("Kept as the other console's (no settings to match): {}", names.join(", ")));
    }
    report
}

/// The other console's EQ block `eq` (model `from`) as one of `table`'s models set to the
/// closest curve, with how close it came in dB. The strip's own model and the console's
/// first (its standard EQ) are tried, and the closer kept.
fn fit_eq(eq: &Element, from: &ModelSpec, table: &[&'static ModelSpec], current: Option<&'static ModelSpec>) -> (Element, f64) {
    let mut values = vec![0.0f32; livedaw_dsp::wing::MAX_EQ_PARAMS];
    from.defaults_into(&mut values);
    for p in eq.children_named("P") {
        if let (Some(i), Some(v)) = (from.param_index(p.str_or("n", "")), p.attr("v")) {
            values[i] = from.params[i].sanitise(crate::xml::parse_double_prefix(v) as f32);
        }
    }
    let wanted = eq_fit::curve(from, &values, eq.double_or("mix", 100.0) as f32);
    let mut best: Option<(&ModelSpec, eq_fit::Fit)> = None;
    for spec in current.into_iter().chain(table.first().copied()) {
        if best.as_ref().is_some_and(|(b, _)| b.token == spec.token) {
            continue;
        }
        let f = eq_fit::fit(spec, &wanted);
        if best.as_ref().is_none_or(|(_, b)| f.worst_db < b.worst_db) {
            best = Some((spec, f));
        }
    }
    let mut out = Element::new("Eq");
    out.set_bool("on", eq.bool_or("on", true));
    let Some((spec, f)) = best else { return (out, 0.0) };
    out.set("mdl", spec.token).set("mix", 100);
    for (p, v) in spec.params.iter().zip(&f.values) {
        out.add_new("P").set("n", p.id).set("v", crate::xml::fmt_f32(*v));
    }
    (out, f.worst_db)
}

/// The other console's gate or dynamics block `block` (model `from`) on the best of
/// `candidates` with its settings matched, and the settings that found no control there;
/// `None` when nothing can be matched.
fn fit_dynamics(
    block: &Element,
    from: &ModelSpec,
    candidates: &[&'static ModelSpec],
    preferred: &[&str],
) -> Option<(Element, Vec<dyn_map::Role>)> {
    let to = dyn_map::choose(from, candidates, preferred)?;
    let mut values: Vec<f32> = from.params.iter().map(|p| p.default).collect();
    for p in block.children_named("P") {
        if let (Some(i), Some(v)) = (from.param_index(p.str_or("n", "")), p.attr("v")) {
            values[i] = from.params[i].sanitise(crate::xml::parse_double_prefix(v) as f32);
        }
    }
    let mapped = dyn_map::map(from, &values, to)?;
    let mut out = block.clone(); // on, mix, side chain and the rest stay
    out.children.retain(|n| !matches!(n, Node::Element(c) if c.name == "P"));
    out.set("mdl", to.token);
    for (p, v) in to.params.iter().zip(&mapped.values) {
        out.add_new("P").set("n", p.id).set("v", crate::xml::fmt_f32(*v));
    }
    Some((out, mapped.unmatched))
}

struct Strip2 {
    to: StripRef,
    strip: std::sync::Arc<Strip>,
    from: std::sync::Arc<Strip>,
}

/// The name, colour and icon of the source an input strip is linked to (LINK CUSTOMIZATION
/// TO SOURCE), as the strip shows them; `None` when it isn't linked to one.
fn shown_look(engine: &Engine, s: &Strip) -> Option<(String, i32, i32)> {
    use std::sync::atomic::Ordering::Relaxed;
    let p = &s.params;
    if !s.kind().is_input() || !p.cust_link.load(Relaxed) {
        return None;
    }
    let port = if s.uses_alt_input() { p.alt_input_left.load(Relaxed) } else { p.input_left.load(Relaxed) };
    let index = livedaw_engine::sources::source_index(port)?;
    let source = engine.sources().get(index)?;
    Some((engine.sources().name(index), source.colour.load(Relaxed), source.icon.load(Relaxed)))
}

fn kind_index(kind: StripKind) -> usize {
    KINDS.iter().position(|k| *k == kind).unwrap_or(0)
}

/// Drops the sends of `<tag>` whose `attr` (0-based) this console has no destination for.
fn keep_sends(e: &mut Element, tag: &str, attr: &str, keep: impl Fn(usize) -> bool, dropped: &mut BTreeSet<usize>) {
    let Some(list) = e.child_mut(tag) else { return };
    list.children.retain(|n| match n {
        Node::Element(s) if s.name == "S" => match usize::try_from(s.int_or(attr, -1)) {
            Ok(i) if keep(i) => true,
            Ok(i) => {
                if s.bool_or("on", false) {
                    dropped.insert(i + 1); // only a send that was in use is worth a line
                }
                false
            }
            Err(_) => false,
        },
        _ => true,
    });
}

/// What was left out, gathered while copying.
#[derive(Default)]
struct LeftOut {
    /// By kind (`KINDS` order): the strip numbers with no counterpart.
    strips: HashMap<usize, BTreeSet<usize>>,
    /// By kind: how many this console has, where it has fewer.
    counts: HashMap<usize, usize>,
    /// The channels went onto other numbers here (`CopyPlan::onto`).
    channels_moved: bool,
    buses: BTreeSet<usize>,
    mains: BTreeSet<usize>,
    matrices: BTreeSet<usize>,
    models: BTreeSet<&'static str>,
    /// The worst EQ fit, in dB, when any EQ was fitted.
    fitted: Option<f64>,
    /// Gate and dynamics blocks set on this console's own models, the settings that found no
    /// control, and the models kept as they were (nothing to match).
    dyn_fitted: usize,
    dyn_unmatched: BTreeSet<dyn_map::Role>,
    dyn_kept: BTreeSet<&'static str>,
}

impl LeftOut {
    fn lines(&self) -> Vec<String> {
        const NAMES: [(&str, &str); 5] = [
            ("Channel", "channels"),
            ("Aux channel", "aux channels"),
            ("Bus", "buses"),
            ("Main", "mains"),
            ("Matrix", "matrices"),
        ];
        let mut lines = Vec::new();
        for (k, (one, many)) in NAMES.iter().enumerate() {
            let Some(numbers) = self.strips.get(&k).filter(|n| !n.is_empty()) else { continue };
            let have = self.counts.get(&k).copied().unwrap_or(0);
            lines.push(match have {
                0 => format!("{}: this console has none", capitalise(many)),
                _ => {
                    let label = if numbers.len() == 1 { (*one).to_owned() } else { capitalise(many) };
                    if k == 0 && self.channels_moved {
                        let it = if numbers.len() == 1 { "it" } else { "they" };
                        format!("{label} {}: {it} would go past this console's {have}", ranges(numbers))
                    } else {
                        format!("{label} {}: this console has {have}", ranges(numbers))
                    }
                }
            });
        }
        for (set, one, many) in
            [(&self.buses, "bus", "buses"), (&self.mains, "main", "mains"), (&self.matrices, "matrix", "matrices")]
        {
            if !set.is_empty() {
                let (what, it) = if set.len() == 1 { (one, "it") } else { (many, "them") };
                lines.push(format!("Sends to {what} {}: this console doesn't have {it}", ranges(set)));
            }
        }
        if !self.models.is_empty() {
            let list: Vec<&str> = self.models.iter().copied().collect();
            lines.push(format!("Some {}: a model this console can't run, left as it was", list.join(" and ")));
        }
        lines
    }
}

fn capitalise(s: &str) -> String {
    let mut c = s.chars();
    c.next().map(|f| f.to_uppercase().collect::<String>() + c.as_str()).unwrap_or_default()
}

/// "1-8, 12, 14-16".
fn ranges(numbers: &BTreeSet<usize>) -> String {
    let mut parts = Vec::new();
    let mut it = numbers.iter().copied().peekable();
    while let Some(start) = it.next() {
        let mut end = start;
        while it.peek() == Some(&(end + 1)) {
            end += 1;
            it.next();
        }
        parts.push(if end == start { start.to_string() } else { format!("{start}-{end}") });
    }
    parts.join(", ")
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn numbers_are_written_as_ranges() {
        let set: BTreeSet<usize> = [1, 2, 3, 5, 7, 8].into_iter().collect();
        assert_eq!(ranges(&set), "1-3, 5, 7-8");
        assert_eq!(ranges(&BTreeSet::new()), "");
    }
}
