//! Console state per section: capture/recall for scenes and snippets, and the
//! full console (structure, DCAs, mute groups, FX slots) for show files.
//!
//! Strips are stored WING-style: one element per processing block, model
//! parameters by their console id (`<P n="thr" v="-40"/>`), so a show stays
//! readable when models gain parameters.

use crate::refs::StripRef;
use crate::xml::{fmt_f32, parse, Element};
use livedaw_dsp::dlive_fx::ultra::strip::STRIP as UFX_STRIP;
use livedaw_dsp::model::{model_index, ModelSpec};
use livedaw_dsp::wing::FILTER_TOOLS;
use livedaw_engine::amm::{AmmStripParams, MAX_AMMS};
use livedaw_engine::analyser::RtaViewSettings;
use livedaw_engine::atomic::AtomicF32;
use livedaw_engine::blocks::{BlockKind, BlockParams, PluginParams, Step};
use livedaw_engine::chain::Node;
use livedaw_engine::dlive::DLiveStripParams;
use livedaw_engine::params::mix_source;
use livedaw_engine::params::{
    ext, DynSlotParams, EqBlockParams, FilterParams, InsertParams, MatrixSendParams, StripParams, DELAY_FB_DEFAULT,
    DELAY_MIX_DEFAULT, FX_EXT, FX_NONE, MAX_FX,
};
use livedaw_engine::pro2::{direct_solo as pro2_direct_solo, flag as pro2_flag, safe as pro2_safe, Pro2StripParams};
use livedaw_engine::profile::{DLiveLayout, HostSize};
use livedaw_engine::routing::{bus_feeds_bus, matrix_direct, MATRIX_DIRECT_INPUTS};
use livedaw_engine::taps::FIRST_USER_TAP;
use livedaw_engine::ufx::DYN8_FX_BASE;
use livedaw_engine::{AtomicGroupSet, ConsoleConfig, Counts, Engine, GroupSet, Profile, Strip, StripKind, MAX_BUSES};
use std::collections::HashMap;
use std::sync::atomic::{AtomicBool, AtomicI32, Ordering::Relaxed};
use std::sync::Arc;

/// 4: the Universal core's console (`<Config>`: the configuration, strip
/// chains, any number of groups, mains and matrices); 3: the WING layout.
pub const CONSOLE_VERSION: i32 = 4;

// ---- sections -------------------------------------------------------------------

/// Parameter groups of a strip. Scenes and snippets recall a chosen set (their scope).
pub mod section {
    pub const NAME: u32 = 1 << 0; // name, colour, icon, scribble light
    pub const ROUTING: u32 = 1 << 1; // CONN: input patch, ALT input, mono/stereo, outputs, monitor bus (+ monitor setup, solo PFL/AFL, INPUT SELECT)
    pub const PREAMP: u32 = 1 << 2; // INPUT block (trim, balance, polarity, delay) and FILTER
    pub const GATE: u32 = 1 << 3;
    pub const EQ: u32 = 1 << 4;
    pub const DYNAMICS: u32 = 1 << 5;
    /// Older name of [`DYNAMICS`].
    pub const COMP: u32 = DYNAMICS;
    pub const INSERTS: u32 = 1 << 6; // insert points, process order, tap, a dLive's AMM (+ FX slot states, automix X/Y enables)
    pub const SENDS: u32 = 1 << 7; // bus, main and matrix sends, matrix direct input
    pub const FADER: u32 = 1 << 8; // fader, pan, width, mute (+ DCA levels)
    pub const GROUPS: u32 = 1 << 9; // DCA and mute group membership (+ mute group states)
    pub const ALL: u32 = 0x3ff;
}

// ---- plugins (hosted by the C++ side) ---------------------------------------------

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum InsertMode {
    /// Scene/snippet recall: only restore state into the same processor already loaded.
    StateOnly,
    /// Show load: create the processor.
    Instantiate,
}

pub struct CapturedInsert {
    /// The plugin description as an XML element (`<PLUGIN .../>`), or a chain
    /// of plugins (`<PLUGINCHAIN>`, holding each plugin's description and state;
    /// `state` is then empty).
    pub description: String,
    /// Plugin state, base64.
    pub state: String,
}

#[derive(Debug, Clone, PartialEq)]
pub enum RestoreError {
    /// StateOnly: a different plugin (or none) is loaded in the slot.
    Mismatch,
    /// The plugin could not be created or restored.
    Failed(String),
}

/// The FX slots' processors live in the host application; the session reaches
/// them through this.
pub trait PluginBridge {
    fn capture_fx(&mut self, slot: usize) -> Option<CapturedInsert>;
    fn restore_fx(&mut self, slot: usize, mode: InsertMode, description: &str, state: &str) -> Result<(), RestoreError>;
    /// Show load: empties a slot (before restoring the saved processors).
    fn clear_fx(&mut self, _slot: usize) {}
    /// A scene recall is about to run: plug-ins that can glide take `glide_seconds` to reach the scene's
    /// parameter values (0: they snap). Called again with 0 once the recall is done.
    fn begin_recall(&mut self, _glide_seconds: f64) {}
}

/// For sessions without plugin hosting (tests, safe tools).
pub struct NoPlugins;

impl PluginBridge for NoPlugins {
    fn capture_fx(&mut self, _: usize) -> Option<CapturedInsert> {
        None
    }
    fn restore_fx(&mut self, _: usize, _: InsertMode, _: &str, _: &str) -> Result<(), RestoreError> {
        Err(RestoreError::Failed("plugin hosting is not available".into()))
    }
}

/// A saved FX slot's plugin: its `<PLUGIN>` or, for a chain of plugins, its
/// `<PLUGINCHAIN>` (both have a `name`).
pub(crate) fn plugin_element(slot: &Element) -> Option<&Element> {
    slot.child("PLUGIN").or_else(|| slot.child("PLUGINCHAIN"))
}

// ---- results and fades -------------------------------------------------------------

#[derive(Debug, Default, Clone, PartialEq)]
pub struct ApplyResult {
    pub strips_applied: i32,
    pub strips_skipped_safe: i32,
    pub strips_missing: i32,
    pub warnings: Vec<String>,
}

impl ApplyResult {
    pub fn merge(&mut self, other: ApplyResult) {
        self.strips_applied += other.strips_applied;
        self.strips_skipped_safe += other.strips_skipped_safe;
        self.strips_missing += other.strips_missing;
        self.warnings.extend(other.warnings);
    }
}

/// A continuous value that glides on recall. Holds the strip alive, so a strip
/// removed during a fade is never written through a dangling pointer. DCAs are
/// part of the engine's controls and are found through the engine.
#[derive(Clone)]
pub enum FadeParam {
    Fader(Arc<Strip>),
    Pan(Arc<Strip>),
    Width(Arc<Strip>),
    SendLevel(Arc<Strip>, usize),
    SendPan(Arc<Strip>, usize),
    MainLevel(Arc<Strip>, usize),
    MatrixLevel(Arc<Strip>, usize),
    MatrixPan(Arc<Strip>, usize),
    Dca(usize),
}

impl FadeParam {
    /// A level in dB (fader, send, DCA), which fades along the fader's travel
    /// rather than straight in dB; pans and widths fade straight.
    pub fn is_level(&self) -> bool {
        !matches!(self, FadeParam::Pan(_) | FadeParam::Width(_) | FadeParam::SendPan(..) | FadeParam::MatrixPan(..))
    }

    pub fn value<'a>(&'a self, engine: &'a Engine) -> Option<&'a AtomicF32> {
        match self {
            FadeParam::Fader(s) => Some(&s.params.fader_db),
            FadeParam::Pan(s) => Some(&s.params.pan),
            FadeParam::Width(s) => Some(&s.params.width),
            FadeParam::SendLevel(s, slot) => s.sends.find(*slot).map(|p| &p.level_db),
            FadeParam::SendPan(s, slot) => s.sends.find(*slot).map(|p| &p.pan),
            FadeParam::MainLevel(s, i) => s.main_send(*i).map(|m| &m.level_db),
            FadeParam::MatrixLevel(s, i) => s.matrix_send(*i).map(|m| &m.level_db),
            FadeParam::MatrixPan(s, i) => s.matrix_send(*i).map(|m| &m.pan),
            FadeParam::Dca(i) => engine.controls.dcas.get(*i).map(|d| &d.fader_db),
        }
    }

    pub fn same(&self, other: &FadeParam) -> bool {
        use FadeParam::*;
        match (self, other) {
            (Fader(a), Fader(b)) | (Pan(a), Pan(b)) | (Width(a), Width(b)) => Arc::ptr_eq(a, b),
            (SendLevel(a, x), SendLevel(b, y))
            | (SendPan(a, x), SendPan(b, y))
            | (MainLevel(a, x), MainLevel(b, y))
            | (MatrixLevel(a, x), MatrixLevel(b, y))
            | (MatrixPan(a, x), MatrixPan(b, y)) => Arc::ptr_eq(a, b) && x == y,
            (Dca(x), Dca(y)) => x == y,
            _ => false,
        }
    }
}

#[derive(Clone)]
pub struct FadeTarget {
    pub param: FadeParam,
    pub target: f32,
}

// ---- attribute helpers --------------------------------------------------------------

fn put_b(e: &mut Element, name: &str, v: &AtomicBool) {
    e.set_bool(name, v.load(Relaxed));
}
fn put_i(e: &mut Element, name: &str, v: &AtomicI32) {
    e.set(name, v.load(Relaxed));
}
fn put_f(e: &mut Element, name: &str, v: &AtomicF32) {
    e.set(name, fmt_f32(v.load()));
}
/// A send's user tap (`livedaw_engine::taps`), written only when it has one.
fn put_tap(e: &mut Element, v: &AtomicI32) {
    let tap = v.load(Relaxed);
    if tap >= 0 {
        e.set("tap", tap);
    }
}

/// A send's user tap; none without the attribute (shows from before taps).
fn get_tap(e: &Element, v: &AtomicI32) {
    v.store(e.int_or("tap", -1), Relaxed);
}

/// A group set (DCAs, mute groups), as `GroupSet::to_attr`.
pub(crate) fn put_groups(e: &mut Element, name: &str, v: &AtomicGroupSet) {
    e.set(name, v.load().to_attr());
}
pub(crate) fn get_groups(e: &Element, name: &str, v: &AtomicGroupSet) {
    if e.has_attr(name) {
        v.store(crate::scope::groups_attr(e, name, GroupSet::EMPTY));
    }
}
fn get_b(e: &Element, name: &str, v: &AtomicBool) {
    if e.has_attr(name) {
        v.store(e.bool_or(name, false), Relaxed);
    }
}
fn get_i(e: &Element, name: &str, v: &AtomicI32) {
    if e.has_attr(name) {
        v.store(e.int_or(name, 0), Relaxed);
    }
}
fn get_f(e: &Element, name: &str, v: &AtomicF32) {
    if e.has_attr(name) {
        let x = e.double_or(name, 0.0) as f32;
        if x.is_finite() {
            v.store(x);
        }
    }
}

/// Sets a continuous value, or queues it for a fade.
fn get_fadable(e: &Element, name: &str, param: FadeParam, engine: &Engine, fades: &mut Option<&mut Vec<FadeTarget>>) {
    if !e.has_attr(name) {
        return;
    }
    let target = e.double_or(name, 0.0) as f32;
    if !target.is_finite() {
        return;
    }
    match fades {
        Some(f) => f.push(FadeTarget { param, target }),
        None => {
            if let Some(v) = param.value(engine) {
                v.store(target);
            }
        }
    }
}

/// Writes a model block's parameters as `<P n="id" v="value"/>` children.
fn put_model_params(e: &mut Element, spec: &ModelSpec, values: &[AtomicF32]) {
    for (p, v) in spec.params.iter().zip(values) {
        e.add_new("P").set("n", p.id).set("v", fmt_f32(v.load()));
    }
}

/// Selects the model named by `mdl` (if any) and restores the listed parameters.
fn get_model_params(e: &Element, table: &[ModelSpec], current: usize, values: &[AtomicF32], select: impl FnOnce(usize)) -> usize {
    let model = match e.attr("mdl").and_then(|t| model_index(table, t)) {
        Some(m) => {
            if m != current {
                select(m);
            }
            m
        }
        None => current,
    };
    let Some(spec) = table.get(model) else { return model };
    for p in e.children_named("P") {
        if let (Some(i), Some(v)) = (spec.param_index(p.str_or("n", "")), p.attr("v")) {
            let x = crate::xml::parse_double_prefix(v) as f32;
            values[i].store(spec.params[i].sanitise(x));
        }
    }
    model
}

fn put_dyn_slot(e: &mut Element, slot: &DynSlotParams) {
    let Some(spec) = slot.model_spec() else { return };
    put_b(e, "on", &slot.on);
    e.set("mdl", spec.token);
    put_f(e, "mix", &slot.mix);
    put_f(e, "gain", &slot.gain);
    put_i(e, "scf", &slot.sc_filter);
    put_f(e, "scfreq", &slot.sc_freq);
    put_f(e, "scq", &slot.sc_q);
    put_i(e, "scsrc", &slot.sc_source);
    put_i(e, "sctap", &slot.sc_tap);
    put_i(e, "xo", &slot.xo_kind);
    put_f(e, "xof", &slot.xo_freq);
    put_f(e, "xoq", &slot.xo_q);
    put_f(e, "xod", &slot.xo_depth);
    put_model_params(e, spec, &slot.values);
}

fn get_dyn_slot(e: &Element, slot: &DynSlotParams) {
    get_b(e, "on", &slot.on);
    get_f(e, "mix", &slot.mix);
    get_f(e, "gain", &slot.gain);
    get_i(e, "scf", &slot.sc_filter);
    get_f(e, "scfreq", &slot.sc_freq);
    get_f(e, "scq", &slot.sc_q);
    get_i(e, "scsrc", &slot.sc_source);
    get_i(e, "sctap", &slot.sc_tap);
    get_i(e, "xo", &slot.xo_kind);
    get_f(e, "xof", &slot.xo_freq);
    get_f(e, "xoq", &slot.xo_q);
    get_f(e, "xod", &slot.xo_depth);
    get_model_params(e, slot.table(), slot.model_index(), &slot.values, |m| slot.set_model(m));
}

fn put_eq(e: &mut Element, eq: &EqBlockParams) {
    let Some(spec) = eq.model_spec() else { return };
    put_b(e, "on", &eq.on);
    e.set("mdl", spec.token);
    put_f(e, "mix", &eq.mix);
    put_model_params(e, spec, &eq.values);
}

fn get_eq(e: &Element, eq: &EqBlockParams) {
    get_b(e, "on", &eq.on);
    get_f(e, "mix", &eq.mix);
    get_model_params(e, eq.table(), eq.model_index(), &eq.values, |m| eq.set_model(m));
}

fn put_filter(f: &mut Element, fp: &FilterParams) {
    put_b(f, "lc", &fp.low_cut);
    put_f(f, "lcf", &fp.low_cut_freq);
    put_i(f, "lcs", &fp.low_cut_slope);
    put_b(f, "hc", &fp.high_cut);
    put_f(f, "hcf", &fp.high_cut_freq);
    put_i(f, "hcs", &fp.high_cut_slope);
    put_b(f, "tf", &fp.tool);
    let tool = (fp.tool_model.load(Relaxed).max(0) as usize).min(FILTER_TOOLS.len() - 1);
    f.set("mdl", FILTER_TOOLS[tool].token);
    put_model_params(f, &FILTER_TOOLS[tool], &fp.tool_params);
}

fn get_filter(f: &Element, fp: &FilterParams) {
    get_b(f, "lc", &fp.low_cut);
    get_f(f, "lcf", &fp.low_cut_freq);
    get_i(f, "lcs", &fp.low_cut_slope);
    get_b(f, "hc", &fp.high_cut);
    get_f(f, "hcf", &fp.high_cut_freq);
    get_i(f, "hcs", &fp.high_cut_slope);
    get_b(f, "tf", &fp.tool);
    let current = fp.tool_model.load(Relaxed).max(0) as usize;
    get_model_params(f, FILTER_TOOLS, current, &fp.tool_params, |m| fp.set_tool_model(m));
}

// ---- extra blocks of a strip's chain (`livedaw_engine::blocks`) ---------------------

/// The section an extra block's settings belong to (scenes recall them with it).
pub fn block_section(kind: BlockKind) -> u32 {
    match kind {
        BlockKind::Filter | BlockKind::Delay => section::PREAMP,
        BlockKind::Eq => section::EQ,
        BlockKind::Dynamics => section::DYNAMICS,
        BlockKind::Insert | BlockKind::Plugin => section::INSERTS,
    }
}

/// `<Chain>`: the strip's extra blocks (`uid`, `kind`, `at`: the step they sit
/// at), each with its settings when its section is captured. Not written for a
/// strip running its template.
fn capture_chain(s: &Strip, sections: u32, e: &mut Element, bridge: &mut dyn PluginBridge) {
    let steps = s.steps();
    if s.layout().is_none() {
        return;
    }
    let c = e.add_new("Chain");
    for (at, step) in steps.iter().enumerate() {
        if let Step::Node(Node::Tap(id)) = step {
            if *id >= FIRST_USER_TAP {
                c.add_new("T").set("id", *id).set("at", at);
            }
            continue;
        }
        let Step::Block(b) = step else { continue };
        let x = c.add_new("B");
        x.set("uid", b.uid()).set("kind", b.kind().as_str()).set("at", at);
        if b.safe() {
            x.set("safe", true);
        }
        if b.host_rack() {
            x.set("rack", true);
        }
        if sections & block_section(b.kind()) == 0 {
            continue;
        }
        match &b.params {
            BlockParams::Filter(f) => put_filter(x, f),
            BlockParams::Eq(q) => put_eq(x, q),
            BlockParams::Dynamics(d) => put_dyn_slot(x, d),
            BlockParams::Insert(i) => put_insert(x, i),
            BlockParams::Delay(d) => {
                put_b(x, "on", &d.on);
                put_i(x, "mode", &d.mode);
                put_f(x, "dly", &d.delay);
            }
            BlockParams::Plugin(p) => put_plugin_block(x, p, bridge),
        }
    }
}

/// The bridge's slot number of a plug-in block (FX slots are below it).
pub const PLUGIN_BLOCK_SLOT_BASE: usize = 1 << 20;

/// A plug-in block: bypass, and the plug-in's description and state (as a
/// `<Slot>` holds them), or those of one that could not be loaded.
fn put_plugin_block(x: &mut Element, p: &PluginParams, bridge: &mut dyn PluginBridge) {
    x.set("byp", !p.on.load(Relaxed));
    let captured = if p.is_loaded() {
        bridge.capture_fx(PLUGIN_BLOCK_SLOT_BASE + p.pid() as usize)
    } else {
        p.missing().map(|(description, state)| CapturedInsert { description, state })
    };
    let Some(captured) = captured else { return };
    if let Ok(desc) = parse(&captured.description) {
        x.add(desc);
    }
    x.add_new("State").add_text(captured.state);
}

/// What `apply_strip` needs to bring plug-in blocks back.
pub(crate) struct PluginRestore<'a> {
    pub bridge: &'a mut dyn PluginBridge,
    /// None: plug-ins are left alone (safe mode).
    pub mode: Option<InsertMode>,
    /// The plug-in host's recall: the strip's blocks become the scene's (see `recall_structure`).
    pub structure: bool,
    /// SAFE blocks are left alone (a scene recall; a RESTORE and a show load do not keep them).
    pub keep_safe: bool,
}

/// Restores a plug-in block from its `<B>`: a recall puts state into the same
/// plug-in already loaded; a show load creates it, and a plug-in that can't be
/// created leaves the block bypassed with its saved identity (and name) kept.
fn get_plugin_block(x: &Element, p: &PluginParams, plug: &mut PluginRestore, warnings: &mut Vec<String>) {
    if let Some(b) = x.attr("byp") {
        p.on.store(!(b == "1" || b == "true"), Relaxed);
    }
    let (Some(mode), Some(desc)) = (plug.mode, plugin_element(x)) else { return };
    let name = desc.str_or("name", "plug-in").to_string();
    let state = x.child("State").map(Element::text).unwrap_or_default();
    let slot = PLUGIN_BLOCK_SLOT_BASE + p.pid() as usize;
    match plug.bridge.restore_fx(slot, mode, &desc.to_compact(), &state) {
        Ok(()) => {}
        Err(RestoreError::Mismatch) => {
            warnings.push(format!("Plug-in block: expected {name}, not recalled"));
        }
        Err(RestoreError::Failed(msg)) => {
            warnings.push(format!("Plug-in block: {name} ({msg})"));
            if mode == InsertMode::Instantiate {
                p.set_missing(Some((desc.to_compact(), state)));
                p.on.store(false, Relaxed);
            }
        }
    }
}

/// The plug-in host's scene recall: the strip's blocks become the scene's. The blocks the scene lacks
/// go (a plug-in is closed first), the ones it has and the strip lacks come back empty (their settings
/// and plug-ins follow in `apply_chain`, the host creating a plug-in from its saved description), and
/// they take the scene's order. A SAFE block stays as it is, present and in its place.
fn recall_structure(engine: &Engine, s: &Strip, e: &Element, plug: &mut PluginRestore) {
    let mut wanted: Vec<(u32, BlockKind, usize, bool)> = e
        .child("Chain")
        .map(|c| {
            c.children_named("B")
                .filter_map(|x| {
                    let kind = BlockKind::parse(x.str_or("kind", ""))?;
                    Some((
                        u32::try_from(x.int_or("uid", -1)).ok()?,
                        kind,
                        usize::try_from(x.int_or("at", -1)).ok()?,
                        x.bool_or("rack", false),
                    ))
                })
                .collect()
        })
        .unwrap_or_default();
    wanted.sort_by_key(|w| w.2);
    for b in s.blocks() {
        if (plug.keep_safe && b.safe()) || wanted.iter().any(|w| w.0 == b.uid()) {
            continue;
        }
        if let BlockParams::Plugin(p) = &b.params {
            plug.bridge.clear_fx(PLUGIN_BLOCK_SLOT_BASE + p.pid() as usize);
        }
        engine.remove_block(s, b.uid());
    }
    for &(uid, kind, at, rack) in &wanted {
        if !s.blocks().iter().any(|b| b.uid() == uid) {
            if let Some(b) = engine.restore_block(s, uid, kind, at) {
                b.set_host_rack(rack);
            }
        }
    }
    for &(uid, _, at, _) in &wanted {
        let blocks = s.blocks();
        let Some(b) = blocks.iter().find(|b| b.uid() == uid) else { continue };
        if (plug.keep_safe && b.safe()) || matches!(s.steps().get(at), Some(Step::Block(x)) if x.uid() == uid) {
            continue;
        }
        engine.move_block(s, uid, at);
    }
}

/// Console load: rebuilds the strip's extra blocks from `<Chain>` (none
/// without one: the template); their settings come with `apply_chain`.
fn restore_chain(engine: &Engine, s: &Strip, e: &Element) {
    engine.clear_blocks(s);
    let Some(c) = e.child("Chain") else { return };
    // Blocks and user taps, each put back at its step (in step order).
    enum Item {
        Block(u32, BlockKind, bool, bool),
        Tap(u8),
    }
    let mut items: Vec<(usize, Item)> = c
        .elements()
        .filter_map(|x| {
            let at = usize::try_from(x.int_or("at", -1)).ok()?;
            let item = match x.name.as_str() {
                "B" => Item::Block(
                    u32::try_from(x.int_or("uid", -1)).ok()?,
                    BlockKind::parse(x.str_or("kind", ""))?,
                    x.bool_or("safe", false),
                    x.bool_or("rack", false),
                ),
                "T" => Item::Tap(u8::try_from(x.int_or("id", -1)).ok()?),
                _ => return None,
            };
            Some((at, item))
        })
        .collect();
    items.sort_by_key(|i| i.0);
    for (at, item) in items {
        match item {
            Item::Block(uid, kind, safe, rack) => {
                if let Some(b) = engine.restore_block(s, uid, kind, at) {
                    b.set_safe(safe);
                    b.set_host_rack(rack);
                }
            }
            Item::Tap(id) => {
                engine.restore_tap(s, id, at);
            }
        }
    }
}

/// The settings of the strip's extra blocks in `<Chain>`, by id, within `sections`.
fn apply_chain(s: &Strip, e: &Element, sections: u32, plug: &mut PluginRestore, warnings: &mut Vec<String>) {
    let Some(c) = e.child("Chain") else { return };
    let blocks = s.blocks();
    for x in c.children_named("B") {
        let uid = x.int_or("uid", -1);
        let Some(b) = blocks.iter().find(|b| b.uid() as i64 == i64::from(uid)) else { continue };
        if plug.keep_safe && b.safe() {
            continue;
        }
        if sections & block_section(b.kind()) == 0 || x.str_or("kind", "") != b.kind().as_str() {
            continue;
        }
        match &b.params {
            BlockParams::Filter(f) => get_filter(x, f),
            BlockParams::Eq(q) => get_eq(x, q),
            BlockParams::Dynamics(d) => get_dyn_slot(x, d),
            BlockParams::Insert(i) => get_insert(x, i),
            BlockParams::Delay(d) => {
                get_b(x, "on", &d.on);
                get_i(x, "mode", &d.mode);
                get_f(x, "dly", &d.delay);
            }
            BlockParams::Plugin(p) => get_plugin_block(x, p, plug, warnings),
        }
    }
}

fn put_insert(e: &mut Element, ins: &InsertParams) {
    put_b(e, "on", &ins.on);
    put_i(e, "fx", &ins.fx);
    put_i(e, "mode", &ins.mode);
    put_f(e, "w", &ins.weight);
}

fn get_insert(e: &Element, ins: &InsertParams) {
    get_b(e, "on", &ins.on);
    get_i(e, "fx", &ins.fx);
    get_i(e, "mode", &ins.mode);
    get_f(e, "w", &ins.weight);
}

// ---- strip lookup -------------------------------------------------------------------

/// All strips of the console, indexed by reference, for one capture/apply pass.
pub struct StripIndex {
    pub strips: Vec<Arc<Strip>>,
    by_ref: HashMap<StripRef, Arc<Strip>>,
}

impl StripIndex {
    pub fn new(engine: &Engine) -> Self {
        let mut strips = Vec::new();
        for kind in StripKind::ALL {
            strips.extend(engine.strips(kind));
        }
        let by_ref = strips.iter().map(|s| (StripRef::of(s), s.clone())).collect();
        Self { strips, by_ref }
    }

    pub fn find(&self, r: &StripRef) -> Option<&Arc<Strip>> {
        self.by_ref.get(r)
    }

    pub(crate) fn bus_slots(&self) -> Vec<usize> {
        self.strips.iter().filter(|s| s.kind() == StripKind::Bus).map(|b| b.id() as usize).collect()
    }
}

/// Finds a strip by reference (message thread).
pub fn find_strip(engine: &Engine, r: &StripRef) -> Option<Arc<Strip>> {
    match r.kind {
        StripKind::Channel => engine.find_channel(r.id),
        StripKind::Bus => engine.bus_in_slot(r.id),
        kind => engine.strip_at(kind, usize::try_from(r.id).ok()?),
    }
}

fn contains(only: Option<&[StripRef]>, r: &StripRef) -> bool {
    only.is_none_or(|o| o.contains(r))
}

// ---- capture --------------------------------------------------------------------------

/// `mains`, `matrices`: the console's (the strip's sends to each are saved).
pub(crate) fn capture_strip(
    s: &Strip,
    sections: u32,
    slots: &[usize],
    mains: usize,
    matrices: usize,
    bridge: &mut dyn PluginBridge,
) -> Element {
    use section::*;
    let p = &s.params;
    let kind = s.kind();
    let mut e = Element::new("Strip");
    e.set("ref", StripRef::of(s)).set("sections", sections);

    if sections & NAME != 0 {
        e.set("name", s.name());
        put_i(&mut e, "colour", &p.colour);
        put_i(&mut e, "icon", &p.icon);
        put_b(&mut e, "led", &p.led);
        if kind.is_input() {
            put_b(&mut e, "clink", &p.cust_link);
        }
    }
    if sections & ROUTING != 0 {
        let r = e.add_new("Route");
        put_b(r, "stereo", &p.stereo);
        put_i(r, "inL", &p.input_left);
        put_i(r, "inR", &p.input_right);
        put_i(r, "outL", &p.output_left);
        put_i(r, "outR", &p.output_right);
        put_i(r, "mon", &p.monitor_bus);
        put_b(r, "solosafe", &p.solo_safe);
        put_b(r, "mono", &p.mono);
        if kind.is_input() {
            put_i(r, "altL", &p.alt_input_left);
            put_i(r, "altR", &p.alt_input_right);
            put_b(r, "altSel", &p.alt_selected);
            put_b(r, "srcAuto", &p.src_auto);
        }
    }
    if sections & PREAMP != 0 {
        let i = e.add_new("In");
        put_f(i, "trim", &p.input.trim_db);
        put_f(i, "bal", &p.input.balance_db);
        put_b(i, "inv", &p.input.invert);
        put_b(i, "dlyon", &p.input.delay_on);
        put_b(i, "bypass", &p.input.bypass);
        put_i(i, "dlymode", &p.input.delay_mode);
        put_f(i, "dly", &p.input.delay);
        put_f(i, "dlymix", &p.input.delay_mix);
        put_f(i, "dlyfb", &p.input.delay_fb);
        if kind == StripKind::Channel {
            put_filter(e.add_new("Flt"), p.filter());
        }
    }
    if sections & GATE != 0 && kind == StripKind::Channel {
        put_dyn_slot(e.add_new("Gate"), p.gate());
    }
    if sections & EQ != 0 {
        put_eq(e.add_new("Eq"), p.eq());
    }
    if sections & DYNAMICS != 0 {
        put_dyn_slot(e.add_new("Dyn"), p.dynamics());
    }
    if sections & INSERTS != 0 {
        let ins = e.add_new("Ins");
        put_i(ins, "proc", &p.process_order);
        put_i(ins, "tap", &p.tap);
        put_insert(ins.add_new("Pre"), p.pre_insert());
        put_insert(ins.add_new("Post"), p.post_insert());
        if s.has_amm() {
            put_strip_amm(ins, &s.amm);
        }
    }
    if sections & ROUTING != 0 && !kind.is_input() {
        let m = &s.mix_input;
        if m.ext_source.load(Relaxed) >= 0
            || m.ext_trim_db.load() != 0.0
            || m.ext_invert.load(Relaxed)
            || m.mix_source.load(Relaxed) != mix_source::POST_DELAY
        {
            let x = e.add_new("MixInput");
            put_i(x, "source", &m.ext_source);
            put_f(x, "trim", &m.ext_trim_db);
            put_b(x, "invert", &m.ext_invert);
            put_i(x, "mixSource", &m.mix_source);
        }
    }
    if sections & ROUTING != 0 && !s.dlive.is_default() {
        put_strip_dlive(e.add_new("DLive"), &s.dlive);
    }
    // A PRO2's mix modes, links, MCAs, direct output and SIS: always on its own strips,
    // elsewhere when set.
    if sections & SENDS != 0 && (s.profile() == Profile::MidasPro2 || !s.pro2.is_factory(s.spec(), kind, strip_slot(s))) {
        put_strip_pro2(e.add_new("Pro2"), &s.pro2);
    }
    if sections & SENDS != 0 {
        if kind != StripKind::Matrix {
            let m = e.add_new("Mtx");
            for (i, ms) in (0..matrices).filter_map(|i| Some((i, s.matrix_send(i)?))) {
                let x = m.add_new("S");
                x.set("i", i);
                put_b(x, "on", &ms.on);
                put_b(x, "pre", &ms.pre);
                put_b(x, "ignmute", &ms.ignore_mute);
                put_f(x, "lvl", &ms.level_db);
                put_f(x, "pan", &ms.pan);
                put_b(x, "plink", &ms.pan_link);
                put_b(x, "prev", &ms.pan_reversed);
                put_tap(x, &ms.tap);
            }
        }
        if !matches!(kind, StripKind::Main | StripKind::Matrix) {
            let m = e.add_new("Mains");
            for (i, ms) in (0..mains).filter_map(|i| Some((i, s.main_send(i)?))) {
                let x = m.add_new("S");
                x.set("i", i);
                put_b(x, "on", &ms.on);
                put_b(x, "pre", &ms.pre);
                put_f(x, "lvl", &ms.level_db);
                put_tap(x, &ms.tap);
            }
            let sends = e.add_new("Sends");
            for &slot in slots {
                if kind == StripKind::Bus && !bus_feeds_bus(s.id() as usize, slot) {
                    continue; // a bus feeds every other bus (manual 5.10), not itself
                }
                let x = sends.add_new("S");
                x.set("slot", slot);
                match s.sends.find(slot) {
                    Some(send) => {
                        put_b(x, "on", &send.enabled);
                        put_f(x, "lvl", &send.level_db);
                        put_i(x, "mode", &send.mode);
                        put_f(x, "pan", &send.pan);
                        put_b(x, "plink", &send.pan_link);
                        put_b(x, "prev", &send.pan_reversed);
                        put_b(x, "ignmute", &send.ignore_mute);
                        put_tap(x, &send.tap);
                    }
                    None => {
                        // Never touched: record the defaults so a recall resets it.
                        x.set("on", 0)
                            .set("lvl", livedaw_engine::sends::DEFAULT_SEND_LEVEL_DB)
                            .set("mode", s.sends.default_mode(slot))
                            .set("pan", 0)
                            .set("plink", livedaw_engine::sends::default_pan_link(s.sends.default_mode(slot)) as i32)
                            .set("prev", 0)
                            .set("ignmute", 0);
                    }
                }
            }
        }
        if kind == StripKind::Channel {
            capture_tap(&mut e, p);
        }
        if kind == StripKind::Matrix {
            // DIRECT IN by the WING's name (`in`, manual 6.4); `src` was a channel before.
            let d = e.add_new("Dir");
            put_b(d, "on", &p.direct_on);
            put_b(d, "inv", &p.direct_invert);
            let choice = (p.direct_source.load(Relaxed).max(0) as usize).min(MATRIX_DIRECT_INPUTS.len() - 1);
            d.set("in", MATRIX_DIRECT_INPUTS[choice]);
            put_f(d, "lvl", &p.direct_level_db);
        }
    }
    if sections & FADER != 0 {
        let o = e.add_new("Fdr");
        put_f(o, "lvl", &p.fader_db);
        put_f(o, "pan", &p.pan);
        put_f(o, "wid", &p.width);
        put_b(o, "mute", &p.mute);
        if p.ms_side.load(Relaxed) {
            o.set_bool("ms", true);
        }
    }
    if sections & GROUPS != 0 {
        let g = e.add_new("Grp");
        put_groups(g, "dca", &p.dca_mask);
        put_groups(g, "mgrp", &p.mute_group_mask);
        let tags = s.tags();
        if !tags.is_empty() {
            g.set("tags", tags);
        }
    }
    capture_chain(s, sections, &mut e, bridge);
    e
}

/// TAP WIDTH and TAP EQ (input channels; recalled with SENDS):
/// `<Tap wid="100" eq="0"><B i="0" g="0" f="100" q="0.7"/>...</Tap>`.
fn capture_tap(e: &mut Element, p: &StripParams) {
    let t = e.add_new("Tap");
    put_f(t, "wid", &p.tap_width);
    put_b(t, "eq", &p.tap_eq.on);
    for (i, b) in p.tap_eq.bands.iter().enumerate() {
        let x = t.add_new("B");
        x.set("i", i);
        put_f(x, "g", &b.gain_db);
        put_f(x, "f", &b.freq);
        put_f(x, "q", &b.q);
    }
}

/// Shows from before TAP WIDTH / TAP EQ have no `<Tap>`: the strip keeps its values.
fn apply_tap(t: &Element, p: &StripParams) {
    get_f(t, "wid", &p.tap_width);
    get_b(t, "eq", &p.tap_eq.on);
    for x in t.children_named("B") {
        let Some(b) = usize::try_from(x.int_or("i", -1)).ok().and_then(|i| p.tap_eq.bands.get(i)) else { continue };
        get_f(x, "g", &b.gain_db);
        get_f(x, "f", &b.freq);
        get_f(x, "q", &b.q);
    }
}

/// RTA SETTINGS and EQ/RTA SETTINGS and FILTER's RTA SOURCE (console
/// settings, kept with the show; scenes don't recall them). The BAND SOLO
/// boost belongs to the monitor paths (`globals.rs`).
fn capture_rta(engine: &Engine, parent: &mut Element) {
    let c = engine.analysis().controls();
    let r = parent.add_new("Rta");
    put_i(r, "filterTap", &c.filter_tap);
    for (tag, v) in [("Home", &c.home), ("Eq", &c.eq)] {
        let x = r.add_new(tag);
        put_rta_view(x, v);
    }
}

fn put_rta_view(x: &mut Element, v: &RtaViewSettings) {
    put_i(x, "display", &v.display);
    put_i(x, "colour", &v.colour);
    put_i(x, "tap", &v.tap);
    put_i(x, "range", &v.range);
    put_i(x, "decay", &v.decay);
    put_i(x, "detector", &v.detector);
    put_b(x, "autogain", &v.autogain);
    put_f(x, "gain", &v.gain_db);
}

fn apply_rta(engine: &Engine, parent: &Element) {
    let Some(r) = parent.child("Rta") else { return };
    let c = engine.analysis().controls();
    get_i(r, "filterTap", &c.filter_tap);
    // Shows from before the monitor paths' BAND SOLO kept one trim: both
    // paths take it (a newer show's paths override it).
    for p in &engine.controls.monitor.paths {
        get_f(r, "bandSoloTrim", &p.band_solo_db);
    }
    for (tag, v) in [("Home", &c.home), ("Eq", &c.eq)] {
        if let Some(x) = r.child(tag) {
            get_i(x, "display", &v.display);
            get_i(x, "colour", &v.colour);
            get_i(x, "tap", &v.tap);
            get_i(x, "range", &v.range);
            get_i(x, "decay", &v.decay);
            get_i(x, "detector", &v.detector);
            get_b(x, "autogain", &v.autogain);
            get_f(x, "gain", &v.gain_db);
        }
    }
}

/// A matrix send's PAN LINK. Shows from before it balanced the channel's
/// panned output with the send's pan: a send left centred loads linked (as
/// it sounded), one with a pan loads with its own pan.
fn get_matrix_pan_link(e: &Element, ms: &MatrixSendParams) {
    // The saved pan, not the current one: a fade may not have set it yet.
    let linked = e.bool_or("plink", e.double_or("pan", f64::from(ms.pan.load())) == 0.0);
    ms.pan_link.store(linked, Relaxed);
    ms.pan_reversed.store(e.bool_or("prev", false), Relaxed);
}

/// A matrix DIRECT IN saved before it took the WING's choices (`src`: an
/// input channel's index, `pre`: its PFL, else its panned output). The WING
/// sends a channel to a matrix with the channel's matrix send, so it becomes
/// that: on, at the direct input's level, PRE (TAP) or post-fader with PAN
/// LINK (the panned output, as before), unless the send is already in use.
/// A polarity flip (a mix-minus) can't come along: it is reported.
fn apply_legacy_direct_input(engine: &Engine, mtx: &Strip, d: &Element, warnings: &mut Vec<String>) {
    let p = &mtx.params;
    p.direct_source.store(matrix_direct::OFF, Relaxed);
    let was_on = p.direct_on.swap(false, Relaxed);
    let Ok(ch) = usize::try_from(d.int_or("src", -1)) else { return };
    if !was_on {
        return;
    }
    let (number, mtx_number) = (ch + 1, mtx.id() + 1);
    let Some(channel) = engine.channel_at(ch) else {
        warnings.push(format!("MTX {mtx_number}: the direct input from CH {number} was dropped (no such channel)"));
        return;
    };
    let Some(ms) = channel.matrix_send(mtx.id().max(0) as usize) else { return };
    if ms.on.load(Relaxed) {
        warnings.push(format!("MTX {mtx_number}: the direct input from CH {number} was dropped (its matrix send is in use)"));
        return;
    }
    ms.on.store(true, Relaxed);
    ms.level_db.store(p.direct_level_db.load());
    ms.pre.store(d.bool_or("pre", false), Relaxed);
    ms.pan_link.store(true, Relaxed);
    ms.pan_reversed.store(false, Relaxed);
    if p.direct_invert.swap(false, Relaxed) {
        warnings
            .push(format!("MTX {mtx_number}: the direct input from CH {number} is now CH {number}'s matrix send, not inverted"));
    }
}

/// IGNORE CHANNEL MUTE. Shows from before the flag had pre-fader sends that
/// never followed the channel mute: such a send (`pre`) loads with the flag on.
fn get_ignore_mute(e: &Element, v: &AtomicBool, pre: bool) {
    v.store(e.bool_or("ignmute", pre), Relaxed);
}

/// The monitor setup (scenes recall it with ROUTING). `keys` adds the monitor
/// keys (DIM, mute, MONO, swap), which only show files keep.
fn capture_monitor(engine: &Engine, parent: &mut Element, keys: bool) {
    let c = &engine.controls;
    let m = parent.add_new("Monitor");
    put_b(m, "afl", &c.solo_afl);
    put_b(m, "aflBus", &c.bus_solo_afl);
    put_b(m, "aflMain", &c.main_solo_afl);
    put_b(m, "aflMtx", &c.matrix_solo_afl);
    put_f(m, "levelDb", &c.monitor_level_db);
    put_f(m, "dimDb", &c.monitor_dim_db);
    put_i(m, "outL", &c.monitor_output_left);
    put_i(m, "outR", &c.monitor_output_right);
    if keys {
        put_b(m, "dim", &c.monitor_dim);
        put_b(m, "mute", &c.monitor_mute);
        put_b(m, "mono", &c.monitor_mono);
        put_b(m, "swap", &c.monitor_swap);
    }
    crate::globals::capture_monitor_paths(engine, m);
}

/// Missing attributes (older shows) leave today's values: shows load into a
/// reset engine (buses, mains and matrices solo AFL, as before per-type solo).
fn apply_monitor(engine: &Engine, parent: &Element) {
    if let Some(m) = parent.child("Monitor") {
        let c = &engine.controls;
        get_b(m, "afl", &c.solo_afl);
        get_b(m, "aflBus", &c.bus_solo_afl);
        get_b(m, "aflMain", &c.main_solo_afl);
        get_b(m, "aflMtx", &c.matrix_solo_afl);
        get_f(m, "levelDb", &c.monitor_level_db);
        get_f(m, "dimDb", &c.monitor_dim_db);
        get_i(m, "outL", &c.monitor_output_left);
        get_i(m, "outR", &c.monitor_output_right);
        get_b(m, "dim", &c.monitor_dim);
        get_b(m, "mute", &c.monitor_mute);
        get_b(m, "mono", &c.monitor_mono);
        get_b(m, "swap", &c.monitor_swap);
        crate::globals::apply_monitor_paths(engine, m);
    }
}

/// INPUT SELECT: the global MAIN / ALT switch (scenes recall it with ROUTING;
/// each strip's GLOBAL INPUT SELECT ENABLE, `srcAuto`, is the strip's, and
/// GLOBAL INPUT SELECT OVERRIDE a preference).
fn capture_input_select(engine: &Engine, parent: &mut Element) {
    let i = parent.add_new("InputSelect");
    put_b(i, "alt", &engine.controls.global_alt);
}

/// After the strips: shows and scenes from before GLOBAL INPUT SELECT ENABLE
/// had one console-wide `global` (every input strip follows the global
/// switch); they load with every input and aux channel GLOBAL and on the
/// switch's MAIN / ALT, or every one INDIVIDUAL, so they sound as then.
fn apply_input_select(engine: &Engine, parent: &Element) {
    let Some(i) = parent.child("InputSelect") else { return };
    get_b(i, "alt", &engine.controls.global_alt);
    if !i.has_attr("global") {
        return;
    }
    let (global, alt) = (i.bool_or("global", false), engine.controls.global_alt.load(Relaxed));
    for kind in [StripKind::Channel, StripKind::Aux] {
        for s in engine.strips(kind) {
            s.params.src_auto.store(global, Relaxed);
            if global {
                s.params.alt_selected.store(alt, Relaxed);
            }
        }
    }
}

/// Automix X/Y ENABLE (scenes recall them with INSERTS).
fn capture_automix(engine: &Engine, parent: &mut Element) {
    let a = parent.add_new("Automix");
    put_b(a, "x", &engine.controls.automix_enable[0]);
    put_b(a, "y", &engine.controls.automix_enable[1]);
}

fn apply_automix(engine: &Engine, parent: &Element) {
    if let Some(a) = parent.child("Automix") {
        get_b(a, "x", &engine.controls.automix_enable[0]);
        get_b(a, "y", &engine.controls.automix_enable[1]);
    }
}

/// A dLive's AMM settings, console-wide (scenes recall them with INSERTS). Written
/// only by a dLive; a show without them leaves them as they are.
fn capture_amm(engine: &Engine, parent: &mut Element) {
    if !matches!(engine.profile(), Profile::AhDLive(_)) {
        return;
    }
    let (c, a) = (&engine.amm, parent.add_new("Amm"));
    put_i(a, "mode", &c.mode);
    put_i(a, "count", &c.count);
    put_f(a, "off", &c.off_atten_db);
    put_f(a, "hold", &c.on_hold_s);
    put_f(a, "nom", &c.nom_atten_db);
    put_f(a, "chairSens", &c.chair_sensitivity);
    put_f(a, "chairDuck", &c.chair_duck_db);
    put_f(a, "hpf", &c.key_hpf_hz);
    put_f(a, "lpf", &c.key_lpf_hz);
    for i in 0..MAX_AMMS {
        let z = a.add_new("A");
        z.set("i", i);
        put_b(z, "bestMic", &c.best_mic[i]);
        put_b(z, "solo", &c.solo[i]);
    }
}

fn apply_amm(engine: &Engine, parent: &Element) {
    let Some(a) = parent.child("Amm") else { return };
    let c = &engine.amm;
    get_i(a, "mode", &c.mode);
    get_i(a, "count", &c.count);
    get_f(a, "off", &c.off_atten_db);
    get_f(a, "hold", &c.on_hold_s);
    get_f(a, "nom", &c.nom_atten_db);
    get_f(a, "chairSens", &c.chair_sensitivity);
    get_f(a, "chairDuck", &c.chair_duck_db);
    get_f(a, "hpf", &c.key_hpf_hz);
    get_f(a, "lpf", &c.key_lpf_hz);
    for z in a.children_named("A") {
        if let Some(i) = usize::try_from(z.int_or("i", -1)).ok().filter(|&i| i < MAX_AMMS) {
            get_b(z, "bestMic", &c.best_mic[i]);
            get_b(z, "solo", &c.solo[i]);
        }
    }
}

/// A dLive channel's AMM settings, always written there, so that a recalled scene
/// also takes a channel out of its AMM; absent, they stay as they are.
fn put_strip_dlive(x: &mut Element, d: &DLiveStripParams) {
    put_i(x, "image", &d.stereo_image);
    put_f(x, "width", &d.image_width);
    put_b(x, "follow", &d.follow_main_pan);
    put_b(x, "invert", &d.follow_invert);
    put_f(x, "divergence", &d.divergence);
    put_i(x, "panMode", &d.pan_mode);
    put_f(x, "rear", &d.surround_rear);
    put_f(x, "lfe", &d.lfe_db);
    put_f(x, "nonLfe", &d.non_lfe_db);
    put_f(x, "direct", &d.direct_db);
    put_b(x, "abcd", &d.abcd_on);
    put_i(x, "abcdActive", &d.abcd_active);
    for (i, (l, r)) in d.abcd_left.iter().zip(&d.abcd_right).enumerate() {
        x.set(format!("abcdL{i}").as_str(), l.load(Relaxed));
        x.set(format!("abcdR{i}").as_str(), r.load(Relaxed));
    }
    put_i(x, "groupSource", &d.group_source);
}

/// The slot a strip's factory settings are those of: a channel's id is 1-based.
fn strip_slot(s: &Strip) -> usize {
    let id = usize::try_from(s.id()).unwrap_or(0);
    if s.kind() == StripKind::Channel {
        id.saturating_sub(1)
    } else {
        id
    }
}

fn put_strip_pro2(x: &mut Element, p: &Pro2StripParams) {
    put_i(x, "mode", &p.mix_mode);
    put_b(x, "link", &p.linked);
    put_b(x, "sis", &p.sis);
    put_f(x, "image", &p.sis_image);
    put_i(x, "dirMode", &p.direct_mode);
    put_f(x, "dir", &p.direct_db);
    put_b(x, "dirMute", &p.direct_mute);
    // The direct output's SOLO B (Appendix F); its SOLO isn't kept, as a strip's own.
    if p.direct_solo.load(Relaxed) & pro2_direct_solo::B != 0 {
        x.set_bool("dirB", true);
    }
    let flags = p.flags.load(Relaxed);
    for (name, bit) in PRO2_FLAGS {
        x.set_bool(name, flags & bit != 0);
    }
    for (i, m) in p.mca_db.iter().enumerate() {
        put_f(x, format!("mca{i}").as_str(), m);
    }
}

/// A PRO2 strip's input switches (`pro2::flag`) as `<Pro2>`'s attributes.
const PRO2_FLAGS: [(&str, u8); 2] = [("hp30", pro2_flag::HP30), ("zone", pro2_flag::INPUT_ZONE)];

fn get_strip_pro2(x: &Element, p: &Pro2StripParams) {
    get_i(x, "mode", &p.mix_mode);
    get_b(x, "link", &p.linked);
    get_b(x, "sis", &p.sis);
    get_f(x, "image", &p.sis_image);
    get_i(x, "dirMode", &p.direct_mode);
    get_f(x, "dir", &p.direct_db);
    get_b(x, "dirMute", &p.direct_mute);
    if x.bool_or("dirB", false) {
        p.direct_solo.fetch_or(pro2_direct_solo::B, Relaxed);
    } else {
        p.direct_solo.fetch_and(!pro2_direct_solo::B, Relaxed);
    }
    for (name, bit) in PRO2_FLAGS.iter().filter(|(name, _)| x.has_attr(name)) {
        if x.bool_or(name, false) {
            p.flags.fetch_or(*bit, Relaxed);
        } else {
            p.flags.fetch_and(!bit, Relaxed);
        }
    }
    for (i, m) in p.mca_db.iter().enumerate() {
        get_f(x, format!("mca{i}").as_str(), m);
    }
}

fn get_strip_dlive(x: &Element, d: &DLiveStripParams) {
    get_i(x, "image", &d.stereo_image);
    get_f(x, "width", &d.image_width);
    get_b(x, "follow", &d.follow_main_pan);
    get_b(x, "invert", &d.follow_invert);
    get_f(x, "divergence", &d.divergence);
    get_i(x, "panMode", &d.pan_mode);
    get_f(x, "rear", &d.surround_rear);
    get_f(x, "lfe", &d.lfe_db);
    get_f(x, "nonLfe", &d.non_lfe_db);
    get_f(x, "direct", &d.direct_db);
    get_b(x, "abcd", &d.abcd_on);
    get_i(x, "abcdActive", &d.abcd_active);
    for (i, (l, r)) in d.abcd_left.iter().zip(&d.abcd_right).enumerate() {
        get_i(x, format!("abcdL{i}").as_str(), l);
        get_i(x, format!("abcdR{i}").as_str(), r);
    }
    get_i(x, "groupSource", &d.group_source);
}

/// A dLive's Direct Out settings and Source Selectors; an SQ's Direct Out settings (the
/// dLive's, with its three more follows), Input to PAFL Source Point and PAFL Ext In.
fn capture_dlive(engine: &Engine, parent: &mut Element) {
    if !matches!(engine.profile(), Profile::AhDLive(_) | Profile::AhSq5) {
        return;
    }
    let c = &engine.dlive;
    let x = parent.add_new("DLive");
    put_i(x, "directSource", &c.direct_source);
    put_b(x, "directFader", &c.direct_follow_fader);
    put_b(x, "directMute", &c.direct_follow_mute);
    put_b(x, "directAll", &c.direct_follow_all);
    if engine.profile() == Profile::AhSq5 {
        put_b(x, "directDcaFader", &c.direct_follow_dca_fader);
        put_b(x, "directDcaMute", &c.direct_follow_dca_mute);
        put_b(x, "directMuteGroup", &c.direct_follow_mute_group);
        put_i(x, "paflSource", &c.pafl_source);
        put_i(x, "paflExt", &c.pafl_ext_source);
        put_b(x, "paflExtOn", &c.pafl_ext_on);
        put_f(x, "paflExtTrim", &c.pafl_ext_trim_db);
    }
    for (i, sel) in c.selectors.iter().enumerate().filter(|(_, s)| !s.is_default()) {
        let e = x.add_new("Selector");
        e.set("i", i);
        put_i(e, "outKind", &sel.output_kind);
        put_i(e, "out", &sel.output);
        put_i(e, "active", &sel.active);
        put_f(e, "fadeIn", &sel.fade_in_s);
        put_f(e, "fadeOut", &sel.fade_out_s);
        for (j, m) in sel.sources.iter().enumerate().filter(|(_, m)| m.kind.load(Relaxed) >= 0) {
            let y = e.add_new("Source");
            y.set("i", j);
            put_i(y, "kind", &m.kind);
            put_i(y, "number", &m.number);
            put_f(y, "on", &m.on_db);
        }
    }
}

fn apply_dlive(engine: &Engine, parent: &Element) {
    let Some(x) = parent.child("DLive") else { return };
    let c = &engine.dlive;
    get_i(x, "directSource", &c.direct_source);
    get_b(x, "directFader", &c.direct_follow_fader);
    get_b(x, "directMute", &c.direct_follow_mute);
    get_b(x, "directAll", &c.direct_follow_all);
    get_b(x, "directDcaFader", &c.direct_follow_dca_fader);
    get_b(x, "directDcaMute", &c.direct_follow_dca_mute);
    get_b(x, "directMuteGroup", &c.direct_follow_mute_group);
    get_i(x, "paflSource", &c.pafl_source);
    get_i(x, "paflExt", &c.pafl_ext_source);
    get_b(x, "paflExtOn", &c.pafl_ext_on);
    get_f(x, "paflExtTrim", &c.pafl_ext_trim_db);
    for e in x.children_named("Selector") {
        let Some(sel) = usize::try_from(e.int_or("i", -1)).ok().and_then(|i| c.selectors.get(i)) else { continue };
        get_i(e, "outKind", &sel.output_kind);
        get_i(e, "out", &sel.output);
        get_i(e, "active", &sel.active);
        get_f(e, "fadeIn", &sel.fade_in_s);
        get_f(e, "fadeOut", &sel.fade_out_s);
        for y in e.children_named("Source") {
            let Some(m) = usize::try_from(y.int_or("i", -1)).ok().and_then(|j| sel.sources.get(j)) else { continue };
            get_i(y, "kind", &m.kind);
            get_i(y, "number", &m.number);
            get_f(y, "on", &m.on_db);
        }
    }
}

fn put_strip_amm(e: &mut Element, m: &AmmStripParams) {
    let x = e.add_new("Amm");
    put_i(x, "amm", &m.amm);
    put_b(x, "on", &m.on);
    put_b(x, "chair", &m.chair);
    put_b(x, "solo", &m.solo);
    put_f(x, "priority", &m.priority_db);
}

fn get_strip_amm(x: &Element, m: &AmmStripParams) {
    get_i(x, "amm", &m.amm);
    get_b(x, "on", &m.on);
    get_b(x, "chair", &m.chair);
    get_b(x, "solo", &m.solo);
    get_f(x, "priority", &m.priority_db);
}

/// SETUP > PREFERENCES kept with the show (scenes don't recall them).
fn capture_prefs(engine: &Engine, parent: &mut Element) {
    let c = &engine.controls;
    let p = parent.add_new("Prefs");
    put_b(p, "dcaMuteGroups", &c.dca_mute_groups);
    put_i(p, "mainLink", &c.main_link);
    put_b(p, "startupMainMute", &c.startup_main_mute);
    put_b(p, "inputSelectOverride", &c.input_select_override);
}

fn apply_prefs(engine: &Engine, parent: &Element) {
    if let Some(p) = parent.child("Prefs") {
        let c = &engine.controls;
        get_b(p, "dcaMuteGroups", &c.dca_mute_groups);
        get_i(p, "mainLink", &c.main_link);
        get_b(p, "startupMainMute", &c.startup_main_mute);
        get_b(p, "inputSelectOverride", &c.input_select_override);
    }
}

fn capture_dcas(engine: &Engine, parent: &mut Element, names: bool) {
    let d = parent.add_new("Dcas");
    for (i, dca) in engine.controls.dcas.iter().enumerate().take(engine.num_dcas()) {
        let x = d.add_new("Dca");
        x.set("i", i);
        if names {
            x.set("name", engine.dca_name(i));
            put_i(x, "colour", &dca.colour);
            put_i(x, "icon", &dca.icon);
            put_b(x, "led", &dca.led);
            put_i(x, "mon", &dca.mon);
        }
        put_f(x, "lvl", &dca.fader_db);
        put_b(x, "mute", &dca.mute);
    }
}

/// With `respect_recall_safe`, a PRO2 VCA's MUTE and FADER safes keep its mute and level.
fn apply_dcas(engine: &Engine, parent: &Element, fades: &mut Option<&mut Vec<FadeTarget>>, respect_recall_safe: bool) {
    let Some(d) = parent.child("Dcas") else { return };
    for x in d.children_named("Dca") {
        let i = x.int_or("i", -1);
        let Some(dca) = usize::try_from(i).ok().and_then(|i| engine.controls.dcas.get(i)) else { continue };
        // A show of a console with more DCAs brings them into use.
        if i as usize >= engine.num_dcas() {
            engine.set_num_dcas(i as usize + 1);
        }
        if let Some(n) = x.attr("name") {
            engine.set_dca_name(i as usize, n);
        }
        get_i(x, "colour", &dca.colour);
        get_i(x, "icon", &dca.icon);
        get_b(x, "led", &dca.led);
        get_i(x, "mon", &dca.mon);
        let safes = if respect_recall_safe { engine.pro2.vca_safes(i as usize) } else { 0 };
        if safes & pro2_safe::FADER == 0 {
            get_fadable(x, "lvl", FadeParam::Dca(i as usize), engine, fades);
        }
        if safes & pro2_safe::MUTE == 0 {
            get_b(x, "mute", &dca.mute);
        }
    }
}

fn capture_mute_groups(engine: &Engine, parent: &mut Element, names: bool) {
    let g = parent.add_new("MuteGroups");
    put_groups(g, "on", &engine.controls.mute_groups);
    if names {
        for i in 0..engine.num_mute_groups() {
            g.add_new("G").set("i", i).set("name", engine.mute_group_name(i));
        }
    }
}

fn apply_mute_groups(engine: &Engine, parent: &Element) {
    let Some(g) = parent.child("MuteGroups") else { return };
    get_groups(g, "on", &engine.controls.mute_groups);
    for x in g.children_named("G") {
        if let (Ok(i), Some(n)) = (usize::try_from(x.int_or("i", -1)), x.attr("name")) {
            if i >= engine.num_mute_groups() {
                engine.set_num_mute_groups(i + 1);
            }
            engine.set_mute_group_name(i, n);
        }
    }
}

fn capture_fx(engine: &Engine, parent: &mut Element, bridge: &mut dyn PluginBridge) {
    let fx = parent.add_new("Fx");
    // The Global Key (`livedaw_engine::ufx`): a dLive's always, another console's when set.
    let key = &engine.ufx.global_key;
    if engine.ufx.live() || key.key() != 0 || key.scale() != 0 {
        fx.set("gkey", key.key()).set("gscale", key.scale());
    }
    for i in 0..engine.num_fx() {
        fx.add(capture_fx_slot(engine, i, bridge));
    }
    capture_dyn8(engine, fx);
}

/// An FX engine's key source (`ufx::FxKey`), written only when it has one.
fn put_fx_key(x: &mut Element, engine: &Engine, i: usize) {
    if let Some(key) = engine.fx_key(i).filter(|k| k.source.load(Relaxed) >= 0) {
        put_i(x, "key", &key.source);
        put_i(x, "keyTap", &key.tap);
    }
}

/// Restores an FX engine's key source: none when the element has none.
fn get_fx_key(x: &Element, engine: &Engine, i: usize) {
    if let Some(key) = engine.fx_key(i) {
        key.reset();
        get_i(x, "key", &key.source);
        get_i(x, "keyTap", &key.tap);
    }
}

/// A dLive's Dyn8 engines as `<Dyn8 i=..>` in `<Fx>`: the ones an insert names and
/// the ones that aren't on their defaults (the others are as a new console's).
fn capture_dyn8(engine: &Engine, fx: &mut Element) {
    if !engine.ufx.live() {
        return;
    }
    let table = engine.fx_models();
    let in_use = engine.dyn8_in_use();
    for (n, p) in engine.ufx.dyn8_params.iter().enumerate() {
        let spec = &table[p.model_index_in(table)];
        let slot = DYN8_FX_BASE + n;
        let keyed = engine.fx_key(slot).is_some_and(|k| k.source.load(Relaxed) >= 0);
        let changed = p.bypass.load(Relaxed)
            || p.mix.load() != 100.0
            || keyed
            || spec.params.iter().zip(&p.values).any(|(s, v)| v.load() != s.default);
        if in_use & (1 << n) == 0 && !changed {
            continue;
        }
        let x = fx.add_new("Dyn8");
        x.set("i", n);
        put_b(x, "bypass", &p.bypass);
        put_f(x, "mix", &p.mix);
        put_fx_key(x, engine, slot);
        put_model_params(x, spec, &p.values);
    }
}

/// Restores the `<Dyn8>` engines of `<Fx>` (a dLive's; the model is always Dyn8).
fn apply_dyn8(engine: &Engine, fx: &Element) {
    if !engine.ufx.live() {
        return;
    }
    let table = engine.fx_models();
    for x in fx.children_named("Dyn8") {
        let Ok(n) = usize::try_from(x.int_or("i", -1)) else { continue };
        let Some(p) = engine.ufx.dyn8_params.get(n) else { continue };
        get_b(x, "bypass", &p.bypass);
        get_f(x, "mix", &p.mix);
        get_fx_key(x, engine, DYN8_FX_BASE + n);
        let spec = &table[p.model_index_in(table)];
        for e in x.children_named("P") {
            if let (Some(i), Some(v)) = (spec.param_index(e.str_or("n", "")), e.attr("v")) {
                p.values[i].store(spec.params[i].sanitise(crate::xml::parse_double_prefix(v) as f32));
            }
        }
    }
}

/// One FX slot as a `<Slot i=..>`: its device and parameters, or its plugin
/// (description and state through the bridge).
pub(crate) fn capture_fx_slot(engine: &Engine, i: usize, bridge: &mut dyn PluginBridge) -> Element {
    let mut x = Element::new("Slot");
    x.set("i", i);
    let Some(p) = engine.controls.fx.get(i) else { return x };
    put_b(&mut x, "bypass", &p.bypass);
    put_f(&mut x, "mix", &p.mix);
    let fx = engine.fx_models();
    let model = p.model_index_in(fx);
    x.set("mdl", fx[model].token);
    // FX SEND (the outboard insert's outputs; ROUTING > OUTPUTS).
    put_i(&mut x, "sendL", &p.send_left);
    put_i(&mut x, "sendR", &p.send_right);
    // A send effect's sources (an X32's FX 1-4 SOURCE; -1 = an insert).
    put_i(&mut x, "srcL", &p.source_left);
    put_i(&mut x, "srcR", &p.source_right);
    put_fx_key(&mut x, engine, i);
    // A dLive's RackUltra engine: its channel strip.
    if let Some(strip) = engine.ufx.strip_of(i) {
        put_model_params(x.add_new("Ufx"), &UFX_STRIP, &strip.values);
    }
    // EXT's parameters too: the outboard insert, and the SOURCE.
    put_model_params(&mut x, &fx[model], &p.values);
    if fx[model].token == "PCORR" {
        // PITCH FIX's note keys: on = the note is disabled (older files: enabled).
        x.set("keys", "disable");
    }
    if model != FX_EXT || !engine.fx(i).is_some_and(|r| r.is_loaded()) {
        return x;
    }
    let Some(captured) = bridge.capture_fx(i) else { return x };
    if let Ok(desc) = parse(&captured.description) {
        x.add(desc);
    }
    x.add_new("State").add_text(captured.state);
    x
}

/// Restores the FX slots. Built-in devices are selected and set (creating a
/// device is safe at any time); plugins (EXT) follow `mode`: none in safe mode
/// (`None`), state only for recalls, instantiated for show loads. A recall never
/// removes or creates a plugin.
fn apply_fx(
    engine: &Engine,
    parent: &Element,
    mode: Option<InsertMode>,
    bridge: &mut dyn PluginBridge,
    warnings: &mut Vec<String>,
) {
    let Some(fx) = parent.child("Fx") else { return };
    if fx.has_attr("gkey") {
        engine.ufx.global_key.set(fx.int_or("gkey", 0), fx.int_or("gscale", 0));
    }
    for x in fx.children_named("Slot") {
        let Ok(i) = usize::try_from(x.int_or("i", -1)) else { continue };
        apply_fx_slot(engine, x, i, mode, bridge, warnings);
    }
    apply_dyn8(engine, fx);
}

/// Restores a `<Slot>` element into FX slot `i` (see [`apply_fx`]).
pub(crate) fn apply_fx_slot(
    engine: &Engine,
    x: &Element,
    i: usize,
    mode: Option<InsertMode>,
    bridge: &mut dyn PluginBridge,
    warnings: &mut Vec<String>,
) {
    let (Some(p), Some(rack)) = (engine.controls.fx.get(i), engine.fx(i)) else { return };
    get_b(x, "bypass", &p.bypass);
    get_f(x, "mix", &p.mix);
    // Saved before FX SEND: leave the current outputs.
    get_i(x, "sendL", &p.send_left);
    get_i(x, "sendR", &p.send_right);
    get_i(x, "srcL", &p.source_left);
    get_i(x, "srcR", &p.source_right);
    get_fx_key(x, engine, i);
    if let (Some(strip), Some(u)) = (engine.ufx.strip_of(i), x.child("Ufx")) {
        for e in u.children_named("P") {
            if let (Some(k), Some(v)) = (UFX_STRIP.param_index(e.str_or("n", "")), e.attr("v")) {
                strip.set_value(k, crate::xml::parse_double_prefix(v) as f32);
            }
        }
    }

    // Shows from before the FX rack hold plugins only.
    let fx = engine.fx_models();
    let saved = match x.attr("mdl") {
        Some(t) => model_index(fx, t).unwrap_or(FX_NONE),
        None if plugin_element(x).is_some() => FX_EXT,
        None => FX_NONE,
    };
    let current = p.model_index_in(fx);
    let recall = mode == Some(InsertMode::StateOnly);
    // The EXT device as an outboard insert recalls like a built-in device.
    let outboard = saved == FX_EXT
        && plugin_element(x).is_none()
        && x.children_named("P").any(|e| e.attr("n") == Some("src") && e.double_or("v", 0.0) >= 0.5);

    if saved != FX_EXT || outboard {
        if current == FX_EXT && rack.is_loaded() {
            if recall {
                warnings.push(format!("FX {}: a plugin is loaded, {} not recalled", i + 1, fx[saved].name));
                return;
            }
            bridge.clear_fx(i);
        }
        get_model_params(x, fx, current, &p.values, |m| p.set_model_in(fx, m, true));
        if fx[saved].token == "PCORR" && x.attr("keys").is_none() {
            // Saved when a PITCH FIX key switched on enabled its note.
            for (sp, v) in fx[saved].params.iter().zip(&p.values) {
                if sp.id.starts_with("sw_") {
                    v.store(if v.load() >= 0.5 { 0.0 } else { 1.0 });
                }
            }
        }
        if !engine.set_fx_model(i, saved, false) {
            let m = engine.profile().spec().models;
            let (first, last) = (m.fx_premium_first + 1, m.fx_premium_slots);
            let slots = if first == last { format!("FX {first}") } else { format!("FX {first}-{last}") };
            warnings.push(format!("FX {}: {} needs a premium slot ({slots})", i + 1, fx[saved].name));
            engine.set_fx_model(i, FX_NONE, true);
        }
        return;
    }

    let Some(mode) = mode else { return };
    let Some(desc) = plugin_element(x) else { return };
    let name = desc.str_or("name", "plugin");
    if recall && current != FX_EXT {
        warnings.push(format!("FX {}: {name} isn't loaded, not recalled", i + 1));
        return;
    }
    let state = x.child("State").map(Element::text).unwrap_or_default();
    match bridge.restore_fx(i, mode, &desc.to_compact(), &state) {
        Ok(()) if p.model_index_in(fx) == FX_EXT => {
            // The EXT device's other settings (an outboard insert's, kept for later).
            get_model_params(x, fx, FX_EXT, &p.values, |_| {});
            p.values[ext::SOURCE].store(ext::SOURCE_PLUGIN);
        }
        Ok(()) => {}
        Err(RestoreError::Mismatch) => warnings.push(format!("FX {}: expected {name}, not recalled", i + 1)),
        Err(RestoreError::Failed(msg)) => warnings.push(format!("FX {}: {name} ({msg})", i + 1)),
    }
}

/// Captures `sections` of every strip (or only `only`) into a `<State>` element.
/// Console-wide parts (DCAs, mute groups, FX, monitor) are captured when the
/// whole console is in the scope (`only` is None).
pub fn capture(engine: &Engine, sections: u32, only: Option<&[StripRef]>, bridge: &mut dyn PluginBridge) -> Element {
    let index = StripIndex::new(engine);
    let slots = index.bus_slots();
    let (mains, matrices) = (engine.num_strips(StripKind::Main), engine.num_strips(StripKind::Matrix));
    let mut state = Element::new("State");
    state.set("version", CONSOLE_VERSION).set("sections", sections);
    crate::device_ports::mark(engine, &mut state);

    for s in &index.strips {
        if contains(only, &StripRef::of(s)) {
            state.add(capture_strip(s, sections, &slots, mains, matrices, bridge));
        }
    }
    if only.is_none() {
        if sections & section::ROUTING != 0 {
            capture_monitor(engine, &mut state, false);
            capture_input_select(engine, &mut state);
            // The sources (the scope's SOURCE groups, manual 5.6 p. 55).
            crate::globals::capture_sources(engine, &mut state);
            crate::globals::capture_routing(engine, &mut state);
        }
        if sections & section::FADER != 0 {
            capture_dcas(engine, &mut state, sections & section::NAME != 0);
        }
        if sections & section::GROUPS != 0 {
            capture_mute_groups(engine, &mut state, sections & section::NAME != 0);
        }
        if sections & section::INSERTS != 0 {
            capture_fx(engine, &mut state, bridge);
            capture_automix(engine, &mut state);
            capture_amm(engine, &mut state);
        }
        if sections & CONSOLE_STATE_SECTIONS != 0 {
            capture_console_state(engine, &mut state);
        }
    }
    state
}

/// `<ConsoleState>`: the console's own state beyond its strips (a ProMix 01's
/// pairs, groups, processors: `Engine::console_text`), its lines `;`-separated.
fn capture_console_state(engine: &Engine, parent: &mut Element) {
    let (text, _) = engine.console_text();
    if !text.is_empty() {
        parent.add_new("ConsoleState").set("profile", engine.profile().id()).set("state", text.trim_end().replace('\n', ";"));
    }
}

/// Restores `<ConsoleState>` if it is this console's profile's.
fn apply_console_state(engine: &Engine, parent: &Element) {
    if let Some(c) = parent.child("ConsoleState").filter(|c| c.str_or("profile", "") == engine.profile().id()) {
        engine.set_console_text(&c.str_or("state", "").replace(';', "\n"));
    }
}

/// `<ConsoleData>`: the console's own data a show keeps and its scenes don't
/// (an 02R's automix: `Engine::console_data`), as its text.
fn capture_console_data(engine: &Engine, parent: &mut Element) {
    let (text, _) = engine.console_data();
    if !text.is_empty() {
        let e = parent.add_new("ConsoleData");
        e.set("profile", engine.profile().id());
        e.add_text(text);
    }
}

/// Restores `<ConsoleData>` if it is this console's profile's; none clears it.
fn apply_console_data(engine: &Engine, parent: &Element) {
    let text = parent.child("ConsoleData").filter(|c| c.str_or("profile", "") == engine.profile().id()).map(Element::text);
    engine.set_console_data(&text.unwrap_or_default());
}

/// The sections a console's own state goes with: it ties faders, sends,
/// groups and dynamics together (a ProMix 01's pairs and processors).
const CONSOLE_STATE_SECTIONS: u32 = section::FADER | section::SENDS | section::GROUPS | section::DYNAMICS;

// ---- apply ----------------------------------------------------------------------------

fn apply_strip(
    engine: &Engine,
    s: &Arc<Strip>,
    e: &Element,
    requested: u32,
    fades: &mut Option<&mut Vec<FadeTarget>>,
    result: &mut ApplyResult,
    plug: &mut PluginRestore,
) {
    use section::*;
    // Only touch what was both captured and requested.
    let sections = requested & (e.int_or("sections", ALL as i32) as u32);
    let p = &s.params;
    let kind = s.kind();

    if sections & NAME != 0 {
        if let Some(n) = e.attr("name") {
            s.set_name(n);
        }
        get_i(e, "colour", &p.colour);
        get_i(e, "icon", &p.icon);
        get_b(e, "led", &p.led);
        if kind.is_input() {
            // Shows from before LINK CUSTOMIZATION TO SOURCE keep the strip's own look.
            p.cust_link.store(e.bool_or("clink", false), Relaxed);
        }
    }
    if sections & ROUTING != 0 && !kind.is_input() {
        let (m, x) = (&s.mix_input, e.child("MixInput"));
        m.ext_source.store(x.map_or(-1, |x| x.int_or("source", -1)), Relaxed);
        m.ext_trim_db.store(x.map_or(0.0, |x| x.double_or("trim", 0.0) as f32));
        m.ext_invert.store(x.is_some_and(|x| x.bool_or("invert", false)), Relaxed);
        m.mix_source.store(x.map_or(mix_source::POST_DELAY, |x| x.int_or("mixSource", mix_source::POST_DELAY)), Relaxed);
    }
    if sections & ROUTING != 0 {
        s.dlive.reset();
        if let Some(x) = e.child("DLive") {
            get_strip_dlive(x, &s.dlive);
        }
    }
    if let Some(r) = e.child("Route").filter(|_| sections & ROUTING != 0) {
        if kind.is_input() {
            get_b(r, "stereo", &p.stereo);
        }
        get_i(r, "inL", &p.input_left);
        get_i(r, "inR", &p.input_right);
        get_i(r, "outL", &p.output_left);
        get_i(r, "outR", &p.output_right);
        get_i(r, "mon", &p.monitor_bus);
        get_b(r, "solosafe", &p.solo_safe);
        get_b(r, "mono", &p.mono);
        // Shows from before ALT inputs keep the current ones.
        get_i(r, "altL", &p.alt_input_left);
        get_i(r, "altR", &p.alt_input_right);
        get_b(r, "altSel", &p.alt_selected);
        get_b(r, "srcAuto", &p.src_auto);
    }
    if sections & PREAMP != 0 {
        if let Some(i) = e.child("In") {
            get_f(i, "trim", &p.input.trim_db);
            get_f(i, "bal", &p.input.balance_db);
            get_b(i, "inv", &p.input.invert);
            get_b(i, "dlyon", &p.input.delay_on);
            get_b(i, "bypass", &p.input.bypass);
            get_i(i, "dlymode", &p.input.delay_mode);
            get_f(i, "dly", &p.input.delay);
            // Shows from before the delay's MIX and FB.GAIN: a plain delay.
            p.input.delay_mix.store(DELAY_MIX_DEFAULT);
            p.input.delay_fb.store(DELAY_FB_DEFAULT);
            get_f(i, "dlymix", &p.input.delay_mix);
            get_f(i, "dlyfb", &p.input.delay_fb);
        }
        if let Some(f) = e.child("Flt") {
            get_filter(f, p.filter());
        }
    }
    if let Some(g) = e.child("Gate").filter(|_| sections & GATE != 0) {
        get_dyn_slot(g, p.gate());
    }
    if let Some(q) = e.child("Eq").filter(|_| sections & EQ != 0) {
        get_eq(q, p.eq());
    }
    if let Some(d) = e.child("Dyn").filter(|_| sections & DYNAMICS != 0) {
        get_dyn_slot(d, p.dynamics());
    }
    if plug.structure && sections & INSERTS != 0 && matches!(s.profile(), Profile::PluginHost(_)) {
        recall_structure(engine, s, e, plug);
    }
    apply_chain(s, e, sections, plug, &mut result.warnings);
    if let Some(ins) = e.child("Ins").filter(|_| sections & INSERTS != 0) {
        get_i(ins, "proc", &p.process_order);
        get_i(ins, "tap", &p.tap);
        if let Some(x) = ins.child("Pre") {
            get_insert(x, p.pre_insert());
        }
        if let Some(x) = ins.child("Post") {
            get_insert(x, p.post_insert());
        }
        if let Some(x) = ins.child("Amm").filter(|_| s.has_amm()) {
            get_strip_amm(x, &s.amm);
        }
    }
    if sections & SENDS != 0 {
        s.pro2.reset(s.spec(), kind, strip_slot(s));
        if let Some(x) = e.child("Pro2") {
            get_strip_pro2(x, &s.pro2);
        }
        if let Some(m) = e.child("Mtx") {
            for x in m.children_named("S") {
                let Ok(i) = usize::try_from(x.int_or("i", -1)) else { continue };
                let Some(ms) = s.matrices.get_or_create(i) else { continue };
                get_b(x, "on", &ms.on);
                get_b(x, "pre", &ms.pre);
                get_ignore_mute(x, &ms.ignore_mute, ms.pre.load(Relaxed));
                get_fadable(x, "lvl", FadeParam::MatrixLevel(s.clone(), i), engine, fades);
                get_fadable(x, "pan", FadeParam::MatrixPan(s.clone(), i), engine, fades);
                get_matrix_pan_link(x, ms);
                get_tap(x, &ms.tap);
            }
        }
        if let Some(m) = e.child("Mains") {
            for x in m.children_named("S") {
                let Ok(i) = usize::try_from(x.int_or("i", -1)) else { continue };
                let Some(ms) = s.mains.get_or_create(i) else { continue };
                get_b(x, "on", &ms.on);
                get_b(x, "pre", &ms.pre);
                get_fadable(x, "lvl", FadeParam::MainLevel(s.clone(), i), engine, fades);
                get_tap(x, &ms.tap);
            }
        }
        if let Some(sends) = e.child("Sends") {
            for x in sends.children_named("S") {
                let Ok(slot) = usize::try_from(x.int_or("slot", -1)) else { continue };
                if slot >= MAX_BUSES {
                    continue;
                }
                let Some(send) = s.sends.get_or_create(slot) else { continue };
                get_b(x, "on", &send.enabled);
                get_fadable(x, "lvl", FadeParam::SendLevel(s.clone(), slot), engine, fades);
                get_i(x, "mode", &send.mode);
                get_fadable(x, "pan", FadeParam::SendPan(s.clone(), slot), engine, fades);
                get_b(x, "plink", &send.pan_link);
                send.pan_reversed.store(x.bool_or("prev", false), Relaxed);
                get_ignore_mute(x, &send.ignore_mute, send.mode.load(Relaxed) == livedaw_engine::sends::send_mode::PRE);
                get_tap(x, &send.tap);
            }
        }
        if let Some(t) = e.child("Tap") {
            apply_tap(t, p);
        }
        if let Some(d) = e.child("Dir") {
            get_b(d, "on", &p.direct_on);
            get_b(d, "inv", &p.direct_invert);
            get_f(d, "lvl", &p.direct_level_db);
            match d.attr("in") {
                Some(name) => {
                    let choice = MATRIX_DIRECT_INPUTS.iter().position(|x| *x == name).unwrap_or(0);
                    p.direct_source.store(choice as i32, Relaxed);
                }
                None => apply_legacy_direct_input(engine, s, d, &mut result.warnings),
            }
        }
    }
    if let Some(o) = e.child("Fdr").filter(|_| sections & FADER != 0) {
        get_fadable(o, "lvl", FadeParam::Fader(s.clone()), engine, fades);
        get_fadable(o, "pan", FadeParam::Pan(s.clone()), engine, fades);
        get_fadable(o, "wid", FadeParam::Width(s.clone()), engine, fades);
        get_b(o, "mute", &p.mute);
        p.ms_side.store(o.bool_or("ms", false), Relaxed);
    }
    if let Some(g) = e.child("Grp").filter(|_| sections & GROUPS != 0) {
        get_groups(g, "dca", &p.dca_mask);
        get_groups(g, "mgrp", &p.mute_group_mask);
        s.set_tags(g.attr("tags").unwrap_or_default());
    }

    result.strips_applied += 1;
}

/// Applies a `<State>` element. Only the intersection of `sections` and what was
/// captured is touched. FX processors are never created or destroyed: their
/// state is recalled only into the same plugin already loaded. With `fades`,
/// continuous values are queued there instead of being set.
pub fn apply(
    engine: &Engine,
    state: &Element,
    sections: u32,
    only: Option<&[StripRef]>,
    respect_recall_safe: bool,
    mut fades: Option<&mut Vec<FadeTarget>>,
    bridge: &mut dyn PluginBridge,
) -> ApplyResult {
    // From before the computer's devices had groups: their ports move to INTERFACE.
    let migrated = crate::device_ports::migrated(engine, state);
    let state = migrated.as_ref().unwrap_or(state);
    let index = StripIndex::new(engine);
    let mut result = ApplyResult::default();
    let captured = state.int_or("sections", section::ALL as i32) as u32;
    let effective = sections & captured;
    // Safe outputs keep their patch (GLOBAL SAFE, G5.6.3).
    let outputs_before = (respect_recall_safe && engine.io_safes().outputs.any()).then(|| output_patches(engine, &index));
    // A PRO2's MIC safes keep the sources and direct output patch their inputs had.
    let (mic_sources, direct_patch) = if respect_recall_safe {
        (crate::pro2_safes::mic_sources(engine), crate::pro2_safes::DirectPatch::before(engine))
    } else {
        (Vec::new(), None)
    };

    for e in state.children_named("Strip") {
        let r = StripRef::parse(e.str_or("ref", ""));
        if !contains(only, &r) {
            continue;
        }
        let Some(strip) = index.find(&r) else {
            result.strips_missing += 1;
            continue;
        };
        if respect_recall_safe && strip.params.recall_safe.load(Relaxed) {
            result.strips_skipped_safe += 1;
            continue;
        }
        // A PRO2's channel safes but AUTO keep their parts as they are.
        let kept = match crate::pro2_safes::safes_of(strip) {
            safes if respect_recall_safe && safes != 0 => Some(crate::pro2_safes::keep(engine, &index, strip, e, safes)),
            _ => None,
        };
        apply_strip(
            engine,
            strip,
            kept.as_ref().unwrap_or(e),
            sections,
            &mut fades,
            &mut result,
            &mut PluginRestore {
                bridge: &mut *bridge,
                mode: Some(InsertMode::StateOnly),
                structure: true,
                keep_safe: respect_recall_safe,
            },
        );
    }

    if only.is_none() && effective & CONSOLE_STATE_SECTIONS != 0 {
        apply_console_state(engine, state);
    }
    if only.is_none() {
        let main_safe = respect_recall_safe
            && index.find(&StripRef::new(StripKind::Main, 0)).is_some_and(|m| m.params.recall_safe.load(Relaxed));
        if effective & section::ROUTING != 0 && !main_safe {
            apply_monitor(engine, state);
        }
        if effective & section::ROUTING != 0 {
            apply_input_select(engine, state);
            crate::globals::apply_scene_sources(engine, state, respect_recall_safe, &mic_sources);
            crate::globals::apply_routing(engine, state);
            if let Some(d) = &direct_patch {
                d.restore(engine);
            }
        }
        if effective & section::FADER != 0 {
            apply_dcas(engine, state, &mut fades, respect_recall_safe);
        }
        if effective & section::GROUPS != 0 {
            apply_mute_groups(engine, state);
        }
        if effective & section::INSERTS != 0 {
            apply_fx(engine, state, Some(InsertMode::StateOnly), bridge, &mut result.warnings);
            apply_automix(engine, state);
            apply_amm(engine, state);
        }
    }
    if let Some(before) = outputs_before {
        keep_safe_outputs(engine, &index, &before);
    }
    fit_fx_slots(engine);
    result
}

/// More FX slots in use if what was loaded or recalled fills or assigns a
/// slot beyond them (a show saved with more FX slots); never fewer.
pub(crate) fn fit_fx_slots(engine: &Engine) {
    engine.set_num_fx(engine.num_fx());
}

/// Every output patch of the console, in a fixed order: each strip's left and
/// right output, the monitor paths' and each FX slot's FX SEND.
fn for_each_output(engine: &Engine, index: &StripIndex, mut f: impl FnMut(&AtomicI32)) {
    for s in &index.strips {
        f(&s.params.output_left);
        f(&s.params.output_right);
    }
    let c = &engine.controls;
    for o in [&c.monitor_output_left, &c.monitor_output_right, &c.phones.output_left, &c.phones.output_right] {
        f(o);
    }
    for p in &c.fx {
        f(&p.send_left);
        f(&p.send_right);
    }
}

fn output_patches(engine: &Engine, index: &StripIndex) -> Vec<i32> {
    let mut v = Vec::new();
    for_each_output(engine, index, |o| v.push(o.load(Relaxed)));
    v
}

/// After a recall: a patch that moved onto or off a safe output goes back,
/// so every safe output keeps the signal it had (a signal whose former output
/// the recall gave to another one is left unpatched).
fn keep_safe_outputs(engine: &Engine, index: &StripIndex, before: &[i32]) {
    let safes = &engine.io_safes().outputs;
    let safe = |port: i32| livedaw_engine::sources::hw_slot(port).is_some_and(|p| safes.get(p));
    let after = output_patches(engine, index);
    if after.len() != before.len() {
        return;
    }
    let restore: Vec<bool> = before.iter().zip(&after).map(|(&b, &a)| b != a && (safe(b) || safe(a))).collect();
    let mut k = 0;
    for_each_output(engine, index, |o| {
        if restore[k] {
            let old = before[k];
            let taken = !safe(old) && old >= 0 && after.iter().zip(&restore).any(|(&a, &r)| !r && a == old);
            o.store(if taken { -1 } else { old }, Relaxed);
        }
        k += 1;
    });
}

// ---- full console (show files) ----------------------------------------------------------

const LISTS: [(StripKind, &str); 5] = [
    (StripKind::Channel, "Channels"),
    (StripKind::Aux, "Aux"),
    (StripKind::Bus, "Buses"),
    (StripKind::Main, "Mains"),
    (StripKind::Matrix, "Matrices"),
];

/// The full console, including structure and FX processors.
pub fn save_console(engine: &Engine, bridge: &mut dyn PluginBridge) -> Element {
    let index = StripIndex::new(engine);
    let slots = index.bus_slots();
    let (mains, matrices) = (engine.num_strips(StripKind::Main), engine.num_strips(StripKind::Matrix));
    let mut console = Element::new("Console");
    console.set("version", CONSOLE_VERSION).set("profile", engine.profile().id());
    crate::device_ports::mark(engine, &mut console);
    capture_config(engine, &mut console);
    put_b(&mut console, "outputProtection", &engine.controls.output_protection);
    put_f(&mut console, "outputCeilingDb", &engine.controls.output_ceiling_db);
    capture_monitor(engine, &mut console, true);
    capture_input_select(engine, &mut console);
    crate::globals::capture_routing(engine, &mut console);
    capture_prefs(engine, &mut console);
    capture_rta(engine, &mut console);
    capture_automix(engine, &mut console);
    capture_amm(engine, &mut console);
    capture_dlive(engine, &mut console);
    capture_dcas(engine, &mut console, true);
    capture_mute_groups(engine, &mut console, true);
    capture_fx(engine, &mut console, bridge);

    for (kind, tag) in LISTS {
        let list = console.add_new(tag);
        for s in index.strips.iter().filter(|s| s.kind() == kind) {
            let mut e = capture_strip(s, section::ALL, &slots, mains, matrices, bridge);
            e.set("id", s.id()).set_bool("recallSafe", s.params.recall_safe.load(Relaxed));
            if s.pro2.safes.load(Relaxed) != 0 {
                e.set("pro2Safes", s.pro2.safes.load(Relaxed)); // a PRO2's channel safes but AUTO
            }
            list.add(e);
        }
    }
    crate::globals::capture(engine, &mut console);
    capture_console_state(engine, &mut console);
    capture_console_data(engine, &mut console);
    let io = engine.io_safes();
    if io.any() {
        console.add_new("IoSafes").set("sources", io.sources.to_ranges()).set("outputs", io.outputs.to_ranges());
    }
    capture_pro2_vca_safes(engine, &mut console);
    crate::pro2_monitor::capture(engine, &mut console);
    console
}

/// `<Pro2VcaSafes>`: a PRO2's VCA safes (`pro2::Pro2Controls`), when any is on.
fn capture_pro2_vca_safes(engine: &Engine, console: &mut Element) {
    let safes: Vec<(usize, i32)> =
        (0..engine.num_dcas()).map(|i| (i, engine.pro2.vca_safes(i))).filter(|&(_, safes)| safes != 0).collect();
    if safes.is_empty() {
        return;
    }
    let x = console.add_new("Pro2VcaSafes");
    for (i, safes) in safes {
        x.add_new("V").set("i", i).set("safes", safes);
    }
}

fn apply_pro2_vca_safes(engine: &Engine, console: &Element) {
    engine.pro2.reset_vca_safes();
    let Some(x) = console.child("Pro2VcaSafes") else { return };
    for v in x.children_named("V") {
        if let Some(s) = usize::try_from(v.int_or("i", -1)).ok().and_then(|i| engine.pro2.vca_safes.get(i)) {
            s.store(v.int_or("safes", 0) & pro2_safe::VCA, Relaxed);
        }
    }
}

/// `<Config>`: the console's configuration (`Engine::config`).
fn capture_config(engine: &Engine, console: &mut Element) {
    let c = engine.config().counts;
    console
        .add_new("Config")
        .set("channels", c.channels)
        .set("aux", c.aux)
        .set("buses", c.buses)
        .set("mains", c.mains)
        .set("matrices", c.matrices)
        .set("dcas", c.dcas)
        .set("mgrps", c.mute_groups)
        .set("fx", c.fx);
    if let Profile::AhDLive(layout) = engine.profile() {
        if layout != DLiveLayout::FOH {
            if let Some(config) = console.child_mut("Config") {
                config.set("layout", layout.to_text());
            }
        }
    }
}

/// A dLive's IP Stereo Config changed: each channel moves to its new place with its
/// settings and id; one that is mono or stereo differently now starts on its defaults.
fn remap_dlive_channels(console: &mut Element, old: DLiveLayout, new: DLiveLayout) {
    let Some(list) = console.child_mut("Channels") else { return };
    let mut kept: std::collections::HashMap<(usize, bool), Element> =
        old.channel_inputs().into_iter().zip(list.children_named("Strip").cloned()).collect();
    let mut next_id = list.children_named("Strip").map(|e| e.int_or("id", 0)).max().unwrap_or(0);
    list.remove_children("Strip");
    for channel in new.channel_inputs() {
        let strip = kept.remove(&channel).unwrap_or_else(|| {
            next_id += 1;
            let mut fresh = Element::new("Strip");
            fresh.set("id", next_id);
            fresh
        });
        list.add(strip);
    }
}

/// A dLive's Mixer Config (Firmware Reference Guide, MixRack Setup): its mix busses
/// laid out anew. As on the console, that "resets mix parameters" and leaves "all
/// current settings other than the bus configuration": the Groups, Aux, FX sends and
/// Matrices start on their defaults, and the inputs' sends to them with them; the
/// channels, FX, DCAs and the LR stay. Scenes saved before keep their old mix numbers.
pub fn apply_dlive_layout(engine: &Engine, layout: DLiveLayout, bridge: &mut dyn PluginBridge) -> Result<Vec<String>, String> {
    let Profile::AhDLive(old) = engine.profile() else {
        return Err("This console isn't a dLive".into());
    };
    if !layout.is_valid() {
        return Err("That mixer configuration doesn't fit the 64 busses".into());
    }
    let mut console = save_console(engine, bridge);
    if let Some(config) = console.child_mut("Config") {
        let c = layout.counts();
        config
            .set("channels", c.channels)
            .set("buses", c.buses)
            .set("mains", c.mains)
            .set("matrices", c.matrices)
            .set("layout", layout.to_text());
    }
    if layout.stereo_inputs != old.stereo_inputs {
        remap_dlive_channels(&mut console, old, layout);
    }
    console.remove_children("Buses");
    console.remove_children("Matrices");
    // The Mains another Main mode doesn't have go with it (the LR stays).
    if let Some(list) = console.child_mut("Mains") {
        let kept: Vec<Element> = list
            .children_named("Strip")
            .filter(|m| usize::try_from(m.int_or("id", 0)).is_ok_and(|id| id < layout.main.mains()))
            .cloned()
            .collect();
        list.remove_children("Strip");
        for strip in kept {
            list.add(strip);
        }
    }
    for tag in ["Channels", "Aux"] {
        if let Some(list) = console.child_mut(tag) {
            for strip in list.children_named_mut("Strip") {
                strip.remove_children("Sends");
                strip.remove_children("Mtx");
            }
        }
    }
    let warnings = load_console(engine, &console, bridge, true);
    engine.settle_mix_layout(layout);
    Ok(warnings)
}

/// The configuration a `<Console>` describes: its profile and `<Config>`, or
/// the WING (consoles before format 4 were WINGs; a profile this version
/// doesn't know is a warning, and the console loads as a WING if it is one,
/// else as the Universal). The FX slots in use stay an app setting (a show
/// brings along the slots it uses: `fit_fx_slots`).
fn read_config(console: &Element, warnings: &mut Vec<String>) -> ConsoleConfig {
    let Some(x) = console.child("Config") else { return ConsoleConfig::wing() };
    let profile = match console.attr("profile") {
        None => Profile::Wing,
        Some(id) => Profile::from_id(id).unwrap_or_else(|| {
            warnings.push(format!("The show was made for a console this version doesn't know (\"{id}\")"));
            Profile::Wing
        }),
    };
    // A dLive's Mixer Config, if it isn't the FoH template's.
    let profile = match (profile, x.attr("layout").and_then(DLiveLayout::from_text)) {
        (Profile::AhDLive(_), Some(layout)) if layout.is_valid() => Profile::AhDLive(layout),
        (p, _) => p,
    };
    let w = profile.spec().counts;
    let n = |name: &str, default: usize| usize::try_from(x.int_or(name, default as i32)).unwrap_or(default);
    // A dLive's FX returns and UFX sends are its RackUltra card's too: a show saved
    // before they were strips has 16 aux and no UFX sends, and gets them.
    let dlive = matches!(profile, Profile::AhDLive(_));
    let at_least = |name: &str, default: usize| if dlive { n(name, default).max(default) } else { n(name, default) };
    let counts = Counts {
        channels: n("channels", w.channels),
        aux: at_least("aux", w.aux),
        buses: at_least("buses", w.buses),
        mains: n("mains", w.mains),
        matrices: n("matrices", w.matrices),
        dcas: n("dcas", w.dcas),
        mute_groups: n("mgrps", w.mute_groups),
        // A dLive's FX are its engines, whatever the show says: one saved before its
        // RackUltra engines (FX 17-24) says 16, and is the same console still.
        fx: if dlive { w.fx } else { n("fx", w.fx) },
    };
    // A plug-in host's size is its channel count.
    let profile = match profile {
        Profile::PluginHost(_) => HostSize::from_channels(counts.channels).map_or(profile, Profile::PluginHost),
        p => p,
    };
    ConsoleConfig { profile: profile.or_universal(&counts), counts }
}

/// Rebuilds the console from a `<Console>` element (version 4, or 3: a WING;
/// older consoles are converted by `legacy` first): its configuration first,
/// then everything in it. With `load_plugins` false (safe mode) no FX
/// processor is instantiated. Returns the warnings.
pub fn load_console(engine: &Engine, console: &Element, bridge: &mut dyn PluginBridge, load_plugins: bool) -> Vec<String> {
    let mut result = ApplyResult::default();
    let config = read_config(console, &mut result.warnings);
    engine.set_config(&config);
    // From before the computer's devices had groups: their ports move to INTERFACE
    // (now that the console it is for is set up).
    let migrated = crate::device_ports::migrated(engine, console);
    let console = migrated.as_ref().unwrap_or(console);

    get_b(console, "outputProtection", &engine.controls.output_protection);
    get_f(console, "outputCeilingDb", &engine.controls.output_ceiling_db);
    apply_monitor(engine, console);
    crate::globals::apply_routing(engine, console);
    apply_prefs(engine, console);
    apply_rta(engine, console);
    apply_automix(engine, console);
    apply_amm(engine, console);
    apply_dlive(engine, console);
    apply_dcas(engine, console, &mut None, false);
    apply_mute_groups(engine, console);
    apply_console_state(engine, console);
    apply_console_data(engine, console);
    for i in 0..MAX_FX {
        bridge.clear_fx(i);
    }
    apply_fx(engine, console, load_plugins.then_some(InsertMode::Instantiate), bridge, &mut result.warnings);

    // Build the structure first, then apply: creating a bus resets every send
    // to its slot, so sends must only be restored once all buses exist.
    let mut loaded = Vec::new();
    for (kind, tag) in LISTS {
        let Some(list) = console.child(tag) else { continue };
        for (index, e) in list.children_named("Strip").enumerate() {
            let id = e.int_or("id", -1);
            if kind == StripKind::Channel && index >= livedaw_engine::config::MAX_CHANNELS {
                // A damaged file: more channels than any console has.
                result.warnings.push(format!("Only the first {} channels were loaded", livedaw_engine::config::MAX_CHANNELS));
                break;
            }
            let strip = match kind {
                StripKind::Channel => Some(engine.add_channel(id)),
                StripKind::Bus => {
                    if (0..config.counts.buses as i32).contains(&id) {
                        engine.bus_in_slot(id)
                    } else {
                        engine.add_bus(id)
                    }
                }
                _ => usize::try_from(id).ok().and_then(|i| engine.strip_at(kind, i)),
            };
            match strip {
                Some(s) => loaded.push((s, e)),
                None if kind == StripKind::Bus => result.warnings.push("Bus could not be created (all slots in use)".into()),
                None => result.warnings.push(format!("Unknown {} {} skipped", kind.as_str(), id)),
            }
        }
    }
    for (s, e) in loaded {
        restore_chain(engine, &s, e);
        apply_strip(
            engine,
            &s,
            e,
            section::ALL,
            &mut None,
            &mut result,
            &mut PluginRestore {
                bridge: &mut *bridge,
                mode: load_plugins.then_some(InsertMode::Instantiate),
                structure: false,
                keep_safe: false,
            },
        );
        s.params.recall_safe.store(e.bool_or("recallSafe", false), Relaxed);
        s.pro2.safes.store(e.int_or("pro2Safes", 0) & livedaw_engine::pro2::safe::ALL, Relaxed);
    }
    // A show from before a dLive had them, and a channel a Mixer Config put back on its defaults.
    engine.add_factory_preamp_blocks();
    apply_input_select(engine, console);
    crate::globals::apply(engine, console);
    if let Some(x) = console.child("IoSafes") {
        engine.io_safes().sources.set_ranges(x.str_or("sources", ""));
        engine.io_safes().outputs.set_ranges(x.str_or("outputs", ""));
    }
    apply_pro2_vca_safes(engine, console);
    crate::pro2_monitor::apply(engine, console);
    if !console.child("Solo").is_some_and(|s| s.has_attr("muteOverride")) {
        // Saved before MUTEGROUP/SIP OVERRIDE: off, as then (a new console has it on).
        engine.controls.mute_override.store(false, Relaxed);
    }
    fit_fx_slots(engine);
    result.warnings
}
