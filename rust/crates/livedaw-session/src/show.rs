//! A show: the console setup plus an ordered list of scenes, each of which can
//! hold snippets.
//!
//! * Show    - the whole file: console structure (channels, buses, plugins,
//!   patching), layers and every scene.
//! * Scene   - a snapshot of the console. Recalling it applies the sections in
//!   its recall scope to every strip that isn't recall-safe, optionally gliding
//!   the continuous values (faders, DCA faders, pans, widths, send levels and
//!   pans) over a fade time. Everything else (mutes, switches, modes, models,
//!   EQ and dynamics settings) jumps when the fade starts. A value moved during
//!   the fade (surface, MIDI, a remote) leaves the fade and stays where it is put.
//! * Snippet - a partial snapshot that belongs to a scene: chosen strips x chosen
//!   sections. Fired on its own, or automatically straight after its scene.
//!
//! As on the WING (manual 5.6 p. 52, fig. 45), a scene can also be a file
//! added to the show ([`SceneItem`]): a snippet, an audio clip (played on the
//! USB player), an FX preset (loaded into an FX slot) or a channel preset
//! (loaded onto a strip). Recalling such a scene loads the item.
//!
//! As on the WING's LIBRARY screen, a scene can carry a tag (#1-#128, for
//! recall by tag), be skipped (GO PREV/NEXT and recalls pass over it) and be
//! linked to the scene below it (recalling it recalls that one too; the link
//! follows the scene, so after a move it links to its new neighbour).
//!
//! A scene's recall scope can name strips, DCAs, mute groups and FX slots as
//! well as sections (`scope::Scope`). GLOBAL safes keep DCAs, mute groups, FX
//! slots, sections and the console-wide settings out of scene recalls, beside
//! the per-strip recall safe. PARTIAL LOAD recalls a chosen scope (NO GLOB:
//! ignoring the safes), RESTORE the whole scene, PARTIAL UPDATE stores a
//! chosen scope into it. Snippet REC / STOP records which parameters changed.
//!
//! A scene recall can be undone (`undo_recall`, a [`RecallUndo`]): the 01V's
//! RECALL UNDO, the dLive's Undo Go. It is one step that toggles, kept apart
//! from the scenes and never saved.
//!
//! Scene and snippet recall never create or destroy channels or plugins, so
//! recalling during a show can't cause dropouts. Message thread only.

use crate::console::{self, section, ApplyResult, FadeParam, FadeTarget, PluginBridge};
use crate::cues::{self, CueList};
use crate::custom::CustomControls;
use crate::layers::LayerSet;
use crate::legacy::{self, Converter};
use crate::library;
use crate::presets;
use crate::pro2_events::Pro2SceneEvents;
use crate::pro2_scenes::Pro2Automation;
use crate::pro2_scope::{self, Pro2Scope};
use crate::refs::{refs_from_string, refs_to_string, StripRef};
use crate::scope::{self, ChangeCounts, GlobalSafe, RecordedChanges, Recording, Scope};
use crate::sq_scenes::{Filter as SqFilter, SqScenes};
use crate::xml::{self, Element, Node};
use livedaw_engine::params::MAX_FX;
use livedaw_engine::{Engine, GroupSet, Profile, Strip};
use std::collections::HashMap;
use std::fs;
use std::io::Write as _;
use std::path::{Path, PathBuf};
use std::sync::atomic::Ordering::Relaxed;
use std::sync::Arc;
use std::time::Instant;

/// 4: the Universal core's (the console's `<Config>`); 3: the WING layout.
pub const SHOW_VERSION: i32 = 4;
pub const MAX_FADE_SECONDS: f64 = 60.0;

/// EMBEDDED RECALL's longest delay (a dLive's: four minutes, Firmware Reference Guide 7.3).
pub const MAX_EMBEDDED_DELAY_MS: u32 = 240_000;
/// The most embedded recalls a scene holds (Sidecar's limit; the guide gives none).
pub const MAX_EMBEDDED: usize = 32;

/// EMBEDDED RECALL (a dLive's, Firmware Reference Guide 7.3): another scene of the show recalled a
/// while after the scene that holds it.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub struct EmbeddedRecall {
    /// The scene recalled (an index into the show's scenes: it follows a move, and drops out
    /// when that scene is removed).
    pub scene: i32,
    /// How long after the host scene's recall, 0 to [`MAX_EMBEDDED_DELAY_MS`].
    pub delay_ms: u32,
}

/// Embedded recalls as a scene's `embedded` attribute: "scene:delay,..." (milliseconds).
fn embedded_to_attr(list: &[EmbeddedRecall]) -> String {
    list.iter().map(|e| format!("{}:{}", e.scene, e.delay_ms)).collect::<Vec<_>>().join(",")
}

fn embedded_from_attr(text: &str) -> Vec<EmbeddedRecall> {
    text.split(',')
        .filter_map(|item| {
            let (scene, delay) = item.trim().split_once(':')?;
            let scene = scene.trim().parse::<i32>().ok().filter(|s| *s >= 0)?;
            let delay_ms = delay.trim().parse::<u32>().ok()?.min(MAX_EMBEDDED_DELAY_MS);
            Some(EmbeddedRecall { scene, delay_ms })
        })
        .take(MAX_EMBEDDED)
        .collect()
}

/// Scene tags are #1..#128 (0 = no tag).
pub const MAX_SCENE_TAG: i32 = 128;

#[derive(Debug, Clone)]
pub struct Snippet {
    pub name: String,
    pub sections: u32,
    pub strips: Vec<StripRef>,
    /// DCAs, mute groups and FX slots it recalls (bit n = item n+1), and the
    /// console-wide settings (see `scope::Scope`).
    pub dcas: GroupSet,
    pub mute_groups: GroupSet,
    pub fx: u64,
    pub console: bool,
    pub fire_with_scene: bool,
    /// The number of parameters REC recorded (0: not recorded).
    pub recorded_parameters: usize,
    /// Each `<Strip>` holds the sections it recalls (a recorded snippet's
    /// strips can differ).
    pub state: Option<Element>,
}

impl Default for Snippet {
    fn default() -> Self {
        Self {
            name: String::new(),
            sections: section::FADER | section::SENDS,
            strips: Vec::new(),
            dcas: GroupSet::EMPTY,
            mute_groups: GroupSet::EMPTY,
            fx: 0,
            console: false,
            fire_with_scene: false,
            recorded_parameters: 0,
            state: None,
        }
    }
}

impl Snippet {
    /// What the snippet recalls.
    pub fn scope(&self) -> Scope {
        Scope {
            sections: self.sections,
            strips: Some(self.strips.clone()),
            dcas: self.dcas,
            mute_groups: self.mute_groups,
            fx: self.fx,
            console: self.console,
        }
    }

    fn set_scope(&mut self, scope: &Scope) {
        // Its DCAs, mute groups and FX slots recall with their sections.
        self.sections = (scope.sections | (scope::global_sections(scope) & !section::NAME)) & section::ALL;
        self.strips = scope.strips.clone().unwrap_or_default();
        self.dcas = scope.dcas & scope::ALL_DCAS;
        self.mute_groups = scope.mute_groups & scope::ALL_MUTE_GROUPS;
        self.fx = scope.fx & scope::ALL_FX;
        self.console = scope.console;
    }

    /// The parameter count shown for it: what REC recorded, else the values it holds.
    pub fn parameter_count(&self) -> usize {
        if self.recorded_parameters > 0 {
            return self.recorded_parameters;
        }
        let Some(state) = &self.state else { return 0 };
        let empty = Element::new("");
        state.elements().map(|e| scope::count_differences(&empty, e)).sum()
    }
}

/// A scene that isn't a console snapshot: a file added to the show with ADD
/// ITEM TO SHOW or SAVE + ADD (manual 5.6 p. 52: "Any filetype (Snapshot,
/// Snippet, Clip or FX preset) added to a Show is referred to as a Scene").
/// The show keeps the snippet's and presets' contents, so it stays complete
/// on its own; a clip is the audio file's path.
#[derive(Debug, Clone)]
pub enum SceneItem {
    /// Recalling the scene applies the snippet (recall safes don't apply, as
    /// for a snippet loaded by hand).
    Snippet(Snippet),
    /// Recalling the scene plays the clip on the USB player (the host plays
    /// it: [`Show::take_pending_clips`]).
    Clip(PathBuf),
    /// An FX preset (`.lfx` content) loaded into FX slot `slot` (0-based).
    Fx { preset: Element, slot: usize },
    /// A channel preset (`.lchn` content) loaded onto `strip` with its own scope.
    Channel { preset: Element, strip: StripRef },
}

/// [`SceneItem`] kinds as numbers (the C ABI): 0 is a console snapshot.
pub mod item_kind {
    pub const SNAPSHOT: i32 = 0;
    pub const SNIPPET: i32 = 1;
    pub const CLIP: i32 = 2;
    pub const FX: i32 = 3;
    pub const CHANNEL: i32 = 4;
}

impl SceneItem {
    pub fn kind(&self) -> i32 {
        match self {
            Self::Snippet(_) => item_kind::SNIPPET,
            Self::Clip(_) => item_kind::CLIP,
            Self::Fx { .. } => item_kind::FX,
            Self::Channel { .. } => item_kind::CHANNEL,
        }
    }

    /// Where it loads: the clip's path, "FX 3", "ch:4"; empty for a snippet.
    pub fn target(&self) -> String {
        match self {
            Self::Snippet(_) => String::new(),
            Self::Clip(path) => path.to_string_lossy().into_owned(),
            Self::Fx { slot, .. } => format!("FX {}", slot + 1),
            Self::Channel { strip, .. } => strip.to_string(),
        }
    }

    fn to_xml(&self, origin: &str) -> Element {
        let mut x = Element::new("Item");
        x.set("origin", origin);
        match self {
            Self::Snippet(sn) => {
                x.set("type", "snip");
                x.add(snippet_to_xml(sn));
            }
            Self::Clip(path) => {
                x.set("type", "clip").set("file", path.to_string_lossy().as_ref());
            }
            Self::Fx { preset, slot } => {
                x.set("type", "fx").set("slot", *slot as i32 + 1);
                x.add(preset.clone());
            }
            Self::Channel { preset, strip } => {
                x.set("type", "chan").set("strip", strip);
                x.add(preset.clone());
            }
        }
        x
    }

    /// `None` for an item this version doesn't know (a newer file's).
    fn read(
        x: &Element,
        state_of: &mut dyn FnMut(&Element) -> Option<Element>,
        refs_of: &dyn Fn(&str) -> Vec<StripRef>,
    ) -> Option<Self> {
        let preset = || x.child("LiveDAWPreset").cloned();
        Some(match x.str_or("type", "") {
            "snip" => Self::Snippet(read_snippet(x.child("Snippet")?, state_of, refs_of)),
            "clip" => Self::Clip(PathBuf::from(x.str_or("file", ""))),
            "fx" => {
                let slot = usize::try_from(x.int_or("slot", 1) - 1).ok().filter(|s| *s < MAX_FX)?;
                Self::Fx { preset: preset()?, slot }
            }
            "chan" => Self::Channel { preset: preset()?, strip: StripRef::parse(x.str_or("strip", "")) },
            _ => return None,
        })
    }
}

#[derive(Debug, Clone)]
pub struct Scene {
    pub name: String,
    pub notes: String,
    /// The sections the scene recalls (its scope's CONTENTS).
    pub scope: u32,
    /// The rest of the recall scope: strips (`None` = all), DCAs, mute groups,
    /// FX slots and the console-wide settings (see [`Scene::recall_scope`]).
    pub scope_strips: Option<Vec<StripRef>>,
    pub scope_dcas: GroupSet,
    pub scope_mute_groups: GroupSet,
    pub scope_fx: u64,
    pub scope_console: bool,
    pub fade_seconds: f64,
    /// GLIDE (the plug-in host): plug-ins with continuous parameters reach the scene's values over the
    /// fade time; otherwise (SNAP) their states apply at once.
    pub glide: bool,
    /// EDIT TAG: #1..#128, 0 = none.
    pub tag: i32,
    /// SKIP: GO PREV/NEXT and recalls ignore the scene.
    pub skip: bool,
    /// LINK: recalling this scene also recalls the one below it.
    pub link_next: bool,
    /// SEND MIDI: MIDI data sent each time the scene is recalled, as the
    /// console's EDIT MIDI TEXT STRING has it (hexadecimal bytes, "U:" / "D:"
    /// for the USB / DIN port; the application parses and sends it).
    pub midi: String,
    /// EMBEDDED RECALL: other scenes recalled after this one, each after its delay (the
    /// application keeps the time).
    pub embedded: Vec<EmbeddedRecall>,
    pub state: Option<Element>,
    pub snippets: Vec<Snippet>,
    /// A file added to the show instead of a snapshot (no state, no snippets).
    pub item: Option<SceneItem>,
    /// The name of the file an item came from: shown with its file type once
    /// the scene is renamed (RENAME, manual 5.6 p. 53).
    pub origin: String,
    /// The scene file (`.lsnap`) the scene is a link to: on the WING a show
    /// lists files on INT or USB rather than holding them. The show keeps a
    /// copy (used while the file is missing): it takes the file's console
    /// state and scope when the show opens or the file is saved at INT / USB,
    /// and UPDATE, PARTIAL UPDATE and EDIT SCOPE write them to the file too.
    /// The name, tag, SKIP, LINK, MIDI, fade and snippets are the show's.
    pub file: Option<PathBuf>,
    /// A PRO2's scene number, in hundredths (200: scene 2.00, 210: point scene 2.10); 0: none
    /// (`pro2_scenes::numbers` gives it one).
    pub number: i32,
    /// A PRO2's recall scope saved with the scene: what a recall of it leaves as it is
    /// (`pro2_scope`).
    pub pro2_scope: Pro2Scope,
    /// A PRO2's events and lock (`pro2_events`).
    pub pro2_events: Pro2SceneEvents,
    /// An SQ's Recall Filter (`sq_scenes`, Reference Guide 11.1): what recalling it leaves.
    pub sq_filter: SqFilter,
    /// What a console's surface keeps in a scene of its own (the application's text, stored with
    /// the scene and handed back after its recall): an SQ's SoftKeys, Strip Assign, Footswitches,
    /// Ganging and USB patch, which its Control and Output Sockets filters can block. Empty: none.
    pub surface: String,
}

impl Default for Scene {
    fn default() -> Self {
        Self {
            name: String::new(),
            notes: String::new(),
            scope: section::ALL & !section::ROUTING,
            scope_strips: None,
            scope_dcas: scope::ALL_DCAS,
            scope_mute_groups: scope::ALL_MUTE_GROUPS,
            scope_fx: scope::ALL_FX,
            scope_console: true,
            fade_seconds: 0.0,
            glide: false,
            tag: 0,
            skip: false,
            link_next: false,
            midi: String::new(),
            embedded: Vec::new(),
            state: None,
            snippets: Vec::new(),
            item: None,
            origin: String::new(),
            file: None,
            number: 0,
            pro2_scope: Pro2Scope::default(),
            pro2_events: Pro2SceneEvents::default(),
            sq_filter: SqFilter::default(),
            surface: String::new(),
        }
    }
}

impl Scene {
    /// A scene for a file added to the show, named after it.
    pub fn of_item(item: SceneItem, name: &str) -> Self {
        Self { name: name.into(), origin: name.into(), item: Some(item), ..Self::default() }
    }

    /// Its [`item_kind`] (0: a console snapshot).
    pub fn item_kind(&self) -> i32 {
        self.item.as_ref().map_or(item_kind::SNAPSHOT, SceneItem::kind)
    }

    /// What recalling the scene applies.
    pub fn recall_scope(&self) -> Scope {
        Scope {
            sections: self.scope,
            strips: self.scope_strips.clone(),
            dcas: self.scope_dcas,
            mute_groups: self.scope_mute_groups,
            fx: self.scope_fx,
            console: self.scope_console,
        }
    }

    pub fn set_recall_scope(&mut self, scope: &Scope) {
        let scope = scope.clone().sanitised();
        self.scope = scope.sections;
        self.scope_strips = scope.strips;
        self.scope_dcas = scope.dcas;
        self.scope_mute_groups = scope.mute_groups;
        self.scope_fx = scope.fx;
        self.scope_console = scope.console;
    }
}

/// A valid scene tag (0 = none).
pub fn clamp_scene_tag(tag: i32) -> i32 {
    if (1..=MAX_SCENE_TAG).contains(&tag) {
        tag
    } else {
        0
    }
}

struct Fade {
    param: FadeParam,
    start: f32,
    target: f32,
    /// The value the fade last wrote: anything else means it was moved.
    written: f32,
    /// How long it takes (the scene's fade time, or its fader's own).
    seconds: f64,
}

/// A fader's own recall behaviour, as the 02R has it (SCENE MEMORY: fader
/// recall safe and fade times): a safe fader keeps its level when a scene is
/// recalled; a fader with a fade time glides to the scene's level over that
/// time, whatever the scene's own fade.
#[derive(Clone)]
pub struct FaderRecall {
    pub strip: Arc<Strip>,
    pub safe: bool,
    pub seconds: f64,
}

/// How far a fading value may drift from what the fade wrote before it counts
/// as moved by hand (dB, pan and width units), so a remote echoing a value
/// back with a little rounding doesn't stop the fade.
const FADE_TAKEOVER: f32 = 0.01;

impl Fade {
    fn moved(&self, current: f32) -> bool {
        (current - self.written).abs() > FADE_TAKEOVER
    }
}

/// One part of what a scene recall changed: a scope with the safes already
/// taken out of it, and whether safes still count when it is undone (a
/// recall's own part does; an auto-fire snippet's, like the snippet, doesn't).
#[derive(Clone, Debug, PartialEq)]
struct UndoPart {
    scope: Scope,
    respect_safes: bool,
}

impl UndoPart {
    /// What a recall within `scope` touches, the safes as they stand now
    /// out of it: the global safes and (`respect_safes`) the recall-safe strips.
    fn recalled(engine: &Engine, scope: &Scope, safe: Option<&GlobalSafe>, respect_safes: bool) -> Self {
        let mut scope = scope.clone().sanitised();
        if let Some(safe) = safe {
            scope.sections &= !safe.sections;
            scope.dcas &= !safe.dcas;
            scope.mute_groups &= !safe.mute_groups;
            scope.fx &= !safe.fx;
            scope.console &= !safe.console;
        }
        if respect_safes {
            let index = console::StripIndex::new(engine);
            if index.strips.iter().any(|s| s.params.recall_safe.load(Relaxed)) {
                let reached = |s: &Arc<Strip>| !s.params.recall_safe.load(Relaxed) && scope.includes_strip(&StripRef::of(s));
                scope.strips = Some(index.strips.iter().filter(|s| reached(s)).map(|s| StripRef::of(s)).collect());
            }
        }
        Self { scope, respect_safes }
    }

    /// The console's own (`apply_scoped` with no safes).
    fn unsafe_scope(scope: Scope) -> Self {
        Self { scope, respect_safes: false }
    }

    /// What loading an item scene changes (nothing for a clip).
    fn of_item(item: &SceneItem) -> Option<Self> {
        Some(Self::unsafe_scope(match item {
            SceneItem::Snippet(sn) => sn.state.as_ref().map(|_| sn.scope())?,
            SceneItem::Clip(_) => return None,
            SceneItem::Fx { slot, .. } => {
                let mut scope = Scope::strips(section::INSERTS, Vec::new());
                scope.fx = 1u64.checked_shl(*slot as u32).unwrap_or(0);
                scope
            }
            SceneItem::Channel { strip, .. } => Scope::strips(section::ALL, vec![*strip]),
        }))
    }
}

/// The step back from the last scene recall (`Show::undo_recall`): what the
/// console held of what that recall changed, as a `<State>`. It stays out of
/// the show's scenes and isn't saved, and only one is kept. Undoing swaps it
/// with the console as it is then, so pressing again redoes the recall.
///
/// It puts back only what the recall changed, the safes and the recall filter
/// of that moment having been taken out (`UndoPart::recalled`), so a safe
/// strip moved since keeps its move. Something made safe since the recall is
/// left alone too. An FX slot's plugin stays loaded: as a recall, this restores
/// the state of what's there.
struct RecallUndo {
    /// The console it was taken on: other strips, other scenes, no undo.
    profile: Profile,
    state: Element,
    /// What of the console `state` holds (`console::section`).
    sections: u32,
    parts: Vec<UndoPart>,
    /// Faders the recall left where they were (an 02R's fader recall safe).
    kept_faders: Vec<Arc<Strip>>,
    /// The current scene before the recall, kept in step with the scene list.
    scene: i32,
}

/// `current` (a scene index) after scene `index` was removed.
fn scene_after_remove(current: i32, index: i32) -> i32 {
    match current {
        c if c == index => -1,
        c if c > index => c - 1,
        c => c,
    }
}

/// `current` after the scene at `from` moved to `to`.
fn scene_after_move(current: i32, from: i32, to: i32) -> i32 {
    if current == from {
        to
    } else if from < current && to >= current {
        current - 1
    } else if from > current && to <= current {
        current + 1
    } else {
        current
    }
}

pub struct Show {
    pub name: String,
    pub layers: LayerSet,
    /// The CUSTOM CONTROLS assignments (CC EDIT).
    pub custom: CustomControls,
    /// The PLUGIN HOST's MIDI mappings of its keys and hot knobs, as a `<PluginHostControl>` element
    /// in text (kept as the application wrote it; empty: none).
    pub host_control: String,
    /// GLOBAL safes beyond the strips' recall safe.
    pub global_safe: GlobalSafe,
    /// The scope PARTIAL LOAD and PARTIAL UPDATE last used (they keep it, 3.0).
    pub partial_scope: Scope,
    scenes: Vec<Scene>,
    recording: Option<Recording>,
    recorded: Option<(RecordedChanges, ChangeCounts)>,
    current_scene: i32,
    /// SEND MIDI of the scenes the last recall recalled, in order.
    pending_midi: Vec<String>,
    /// EMBEDDED RECALL of the scenes the last recall recalled, in order.
    pending_embedded: Vec<EmbeddedRecall>,
    /// Clips of the clip scenes the last recall recalled, for the host to play.
    pending_clips: Vec<PathBuf>,
    fades: Vec<Fade>,
    fade_start: Instant,
    /// The faders' own recall behaviour for the next scene recall
    /// (`set_fader_recall`); cleared once it has run.
    fader_recall: Vec<FaderRecall>,
    /// The step back from the last scene recall (never in the show's files).
    recall_undo: Option<RecallUndo>,
    /// Cue lists (a dLive's Cue List Editor, `cues`): their cues follow the scenes' moves.
    pub cue_lists: Vec<CueList>,
    /// Update's Auto Tracking (a dLive's): the console when it started (never in the show's files).
    tracking: Option<Element>,
    /// A PRO2's Automation screen: its scopes, expanded scenes, copied scene and rehearsal.
    pub pro2: Pro2Automation,
    /// An SQ's Scene Manager mode and global filter (`sq_scenes`).
    pub sq: SqScenes,
}

impl Default for Show {
    fn default() -> Self {
        Self {
            name: "Untitled show".into(),
            layers: LayerSet::default(),
            custom: CustomControls::default(),
            host_control: String::new(),
            global_safe: GlobalSafe::default(),
            partial_scope: Scope::default(),
            scenes: Vec::new(),
            recording: None,
            recorded: None,
            current_scene: -1,
            pending_midi: Vec::new(),
            pending_embedded: Vec::new(),
            pending_clips: Vec::new(),
            fades: Vec::new(),
            fade_start: Instant::now(),
            fader_recall: Vec::new(),
            recall_undo: None,
            cue_lists: Vec::new(),
            tracking: None,
            pro2: Pro2Automation::default(),
            sq: SqScenes::default(),
        }
    }
}

impl Show {
    pub fn new() -> Self {
        Self::default()
    }

    // ---- scenes ----------------------------------------------------------------------

    pub fn num_scenes(&self) -> usize {
        self.scenes.len()
    }

    pub fn scenes(&self) -> &[Scene] {
        &self.scenes
    }

    pub fn scene(&self, index: i32) -> Option<&Scene> {
        usize::try_from(index).ok().and_then(|i| self.scenes.get(i))
    }

    pub fn scene_mut(&mut self, index: i32) -> Option<&mut Scene> {
        usize::try_from(index).ok().and_then(|i| self.scenes.get_mut(i))
    }

    pub fn snippet_mut(&mut self, scene: i32, snippet: i32) -> Option<&mut Snippet> {
        let i = usize::try_from(snippet).ok()?;
        self.scene_mut(scene)?.snippets.get_mut(i)
    }

    pub fn snippet(&self, scene: i32, snippet: i32) -> Option<&Snippet> {
        let i = usize::try_from(snippet).ok()?;
        self.scene(scene)?.snippets.get(i)
    }

    pub fn current_scene(&self) -> i32 {
        self.current_scene
    }

    /// Captures the console as a new scene (appended, or inserted at `index`).
    pub fn add_scene(&mut self, engine: &Engine, bridge: &mut dyn PluginBridge, name: &str, index: i32) -> i32 {
        let scene =
            Scene { name: name.into(), state: Some(console::capture(engine, section::ALL, None, bridge)), ..Scene::default() };
        self.insert_current(scene, index)
    }

    /// Adds a scene just stored (appended, or inserted at `index`); it becomes the current one.
    pub(crate) fn insert_current(&mut self, scene: Scene, index: i32) -> i32 {
        let n = self.scenes.len() as i32;
        let index = if (0..=n).contains(&index) { index } else { n };
        self.remap_embedded(|s| Some(if s >= index { s + 1 } else { s }));
        self.scenes.insert(index as usize, scene);
        self.current_scene = index;
        // UNDO RECALL goes back to the scene it was at, wherever that moved.
        if let Some(undo) = self.recall_undo.as_mut().filter(|u| u.scene >= index) {
            undo.scene += 1;
        }
        index
    }

    /// Scene `index` (stored into) is the current one.
    pub(crate) fn set_current_scene(&mut self, index: i32) {
        if self.scene(index).is_some() {
            self.current_scene = index;
        }
    }

    /// Adds a scene made elsewhere (a scene file): appended, or inserted at
    /// `index`. The current scene stays the current one.
    pub fn insert_scene(&mut self, scene: Scene, index: i32) -> i32 {
        let n = self.scenes.len() as i32;
        let index = if (0..=n).contains(&index) { index } else { n };
        self.remap_embedded(|s| Some(if s >= index { s + 1 } else { s }));
        self.scenes.insert(index as usize, scene);
        if self.current_scene >= index {
            self.current_scene += 1;
        }
        if let Some(undo) = self.recall_undo.as_mut().filter(|u| u.scene >= index) {
            undo.scene += 1;
        }
        index
    }

    /// UPDATE (a snapshot scene; an item scene stays as it is).
    pub fn store_scene(&mut self, engine: &Engine, bridge: &mut dyn PluginBridge, index: i32) {
        if self.scene(index).is_some_and(|s| s.item.is_none()) {
            let state = console::capture(engine, section::ALL, None, bridge);
            if let Some(scene) = self.scene_mut(index) {
                scene.state = Some(state);
            }
            self.current_scene = index;
            self.share_linked(index);
        }
    }

    /// PARTIAL UPDATE: stores only what `scope` covers into the scene; the
    /// rest of it stays as it was.
    pub fn store_scene_partial(&mut self, engine: &Engine, bridge: &mut dyn PluginBridge, index: i32, scope: &Scope) {
        if self.scene(index).is_none_or(|s| s.item.is_some()) {
            return;
        }
        let partial = scope::capture_scoped(engine, scope, bridge);
        if let Some(scene) = self.scene_mut(index) {
            match &mut scene.state {
                Some(state) => scope::merge_state(state, &partial),
                None => scene.state = Some(partial),
            }
        }
        self.partial_scope = scope.clone();
        self.current_scene = index;
        self.share_linked(index);
    }

    // ---- a dLive's Update (Firmware Reference Guide 7.4) and cue lists (7.5) ------------------

    /// Auto Tracking: remembers the console, to find the parameters changed from now on (a
    /// plug-in's own state isn't tracked).
    pub fn start_update_tracking(&mut self, engine: &Engine) {
        self.tracking = Some(console::capture(engine, section::ALL, None, &mut console::NoPlugins));
    }

    pub fn is_update_tracking(&self) -> bool {
        self.tracking.is_some()
    }

    /// Cancel on the Update page: tracking ends, nothing is stored.
    pub fn cancel_update_tracking(&mut self) {
        self.tracking = None;
    }

    /// The values changed since Auto Tracking started (0 when it isn't on).
    pub fn update_tracking_count(&self, engine: &Engine) -> usize {
        self.tracking.as_ref().map_or(0, |base| {
            scope::count_differences(base, &console::capture(engine, section::ALL, None, &mut console::NoPlugins))
        })
    }

    /// Update's Apply into scenes `targets` (snapshot scenes; the others are passed over). `scope`
    /// Some is Manual: Absolute stores what it covers as it is (as PARTIAL UPDATE does), Relative
    /// only what changed since the last recalled scene (7.4's note on Manual-Relative). None is Auto
    /// Tracking: what changed since it started, which ends it. Relative moves levels by as much as
    /// they moved (`scope::apply_changes`). The last recalled scene stays the current one. Returns
    /// how many scenes took it, or -1 with nothing to compare with (Manual-Relative before any
    /// recall, Auto Tracking not on).
    pub fn update_scenes(
        &mut self,
        engine: &Engine,
        bridge: &mut dyn PluginBridge,
        targets: &[i32],
        scope: Option<&Scope>,
        relative: bool,
    ) -> i32 {
        let mut targets: Vec<i32> =
            targets.iter().copied().filter(|&t| self.scene(t).is_some_and(|s| s.item.is_none())).collect();
        targets.sort_unstable();
        targets.dedup();
        let (base, now) = match scope {
            Some(scope) if !relative => {
                let partial = scope::capture_scoped(engine, scope, bridge);
                for &t in &targets {
                    if let Some(scene) = self.scene_mut(t) {
                        match &mut scene.state {
                            Some(state) => scope::merge_state(state, &partial),
                            None => scene.state = Some(partial.clone()),
                        }
                    }
                    self.share_linked(t);
                }
                return targets.len() as i32;
            }
            Some(scope) => {
                let Some(base) = self.scene(self.current_scene).filter(|s| s.item.is_none()).and_then(|s| s.state.clone()) else {
                    return -1;
                };
                (base, scope::capture_scoped(engine, scope, bridge))
            }
            None => {
                let Some(base) = self.tracking.take() else { return -1 };
                (base, console::capture(engine, section::ALL, None, &mut console::NoPlugins))
            }
        };
        let mut n = 0;
        for &t in &targets {
            let Some(state) = self.scene_mut(t).and_then(|s| s.state.as_mut()) else { continue };
            scope::apply_changes(state, &base, &now, relative);
            self.share_linked(t);
            n += 1;
        }
        n
    }

    /// Sets cue list `index` (the number of lists or more: a new one, while there are fewer than
    /// `cues::MAX_CUE_LISTS`). Returns its index, or -1.
    pub fn set_cue_list(&mut self, index: i32, list: CueList) -> i32 {
        let list = list.sanitised(self.scenes.len());
        let count = self.cue_lists.len();
        match usize::try_from(index).ok().filter(|&i| i < count) {
            Some(i) => {
                self.cue_lists[i] = list;
                index
            }
            None if count < cues::MAX_CUE_LISTS => {
                self.cue_lists.push(list);
                count as i32
            }
            None => -1,
        }
    }

    pub fn remove_cue_list(&mut self, index: i32) {
        if let Some(i) = usize::try_from(index).ok().filter(|&i| i < self.cue_lists.len()) {
            self.cue_lists.remove(i);
        }
    }

    // ---- scene files on their own, and scenes linked to them -----------------------------
    //
    // On the WING a snap is a file on INT or USB, saved, updated and loaded
    // without any show; a show is a list of links to such files (manual 5.6).

    /// Writes scene `index` to the file it links to, if it does. A file that
    /// can't be written keeps what it had; the show's copy has the change.
    pub fn write_linked(&self, index: i32) -> Result<(), String> {
        match self.scene(index) {
            Some(scene) if scene.item.is_none() => match &scene.file {
                Some(path) => library::write_scene_file(path, scene),
                None => Ok(()),
            },
            _ => Ok(()),
        }
    }

    /// Writes scene `index` to the file it links to, and the show's other scenes
    /// linked to that file take the change too (they'd recall the old state, and
    /// overwrite the file with it when stored).
    pub fn share_linked(&mut self, index: i32) {
        let file = self.scene(index).and_then(|s| s.file.clone());
        if let (Some(file), Ok(())) = (file, self.write_linked(index)) {
            self.refresh_linked(Some(&file));
        }
    }

    /// The scenes linked to `path` (all linked ones: None) take their
    /// file's console state and scope. A file that's missing or not a scene
    /// file leaves the copy the show has. Returns how many changed.
    pub fn refresh_linked(&mut self, path: Option<&Path>) -> usize {
        let mut changed = 0;
        for scene in self.scenes.iter_mut().filter(|s| s.item.is_none()) {
            let Some(file) = scene.file.clone() else { continue };
            if path.is_some_and(|p| p != file.as_path()) {
                continue;
            }
            let Ok(from) = library::read_scene_file(&file) else { continue };
            scene.set_recall_scope(&from.recall_scope());
            scene.state = from.state;
            changed += 1;
        }
        changed
    }

    /// Links scene `index` to the scene file `path` (None: no link).
    pub fn set_scene_file(&mut self, index: i32, path: Option<PathBuf>) {
        if let Some(scene) = self.scene_mut(index).filter(|s| s.item.is_none()) {
            scene.file = path;
        }
    }

    /// SAVE / SAVE +SCOPE at INT or USB: the console as a scene file named
    /// `name` at `path`, with `scope` (None: a scene's default). The show
    /// is not touched.
    pub fn save_scene_file(
        &self,
        engine: &Engine,
        bridge: &mut dyn PluginBridge,
        path: &Path,
        name: &str,
        scope: Option<&Scope>,
    ) -> Result<(), String> {
        let mut scene =
            Scene { name: name.into(), state: Some(console::capture(engine, section::ALL, None, bridge)), ..Scene::default() };
        if let Some(scope) = scope {
            scene.set_recall_scope(scope);
        }
        library::write_scene_file(path, &scene)
    }

    /// UPDATE (`partial` None) or PARTIAL UPDATE of the scene file at `path`:
    /// the console stored into it, the rest of the file kept. The show's
    /// scenes linked to it follow.
    pub fn update_scene_file(
        &mut self,
        engine: &Engine,
        bridge: &mut dyn PluginBridge,
        path: &Path,
        partial: Option<&Scope>,
    ) -> Result<(), String> {
        let mut scene = library::read_scene_file(path)?;
        match partial {
            None => scene.state = Some(console::capture(engine, section::ALL, None, bridge)),
            Some(scope) => {
                let part = scope::capture_scoped(engine, scope, bridge);
                match &mut scene.state {
                    Some(state) => scope::merge_state(state, &part),
                    None => scene.state = Some(part),
                }
                self.partial_scope = scope.clone();
            }
        }
        library::write_scene_file(path, &scene)?;
        self.refresh_linked(Some(path));
        Ok(())
    }

    /// EDIT SCOPE of the scene file at `path`. The show's scenes linked to it follow.
    pub fn set_scene_file_scope(&mut self, path: &Path, scope: &Scope) -> Result<(), String> {
        let mut scene = library::read_scene_file(path)?;
        scene.set_recall_scope(scope);
        library::write_scene_file(path, &scene)?;
        self.refresh_linked(Some(path));
        Ok(())
    }

    /// LOAD (`partial` None: its scope and auto-fire snippets, the GLOBAL
    /// safes respected), PARTIAL LOAD (`ignore_safes`: NO GLOB) or RESTORE
    /// (`restore`: all of it, safes included) of the scene file at `path`,
    /// as for a scene of the show; the show's scenes are not touched.
    pub fn recall_scene_file(
        &mut self,
        engine: &Engine,
        bridge: &mut dyn PluginBridge,
        path: &Path,
        partial: Option<&Scope>,
        ignore_safes: bool,
        restore: bool,
    ) -> Result<ApplyResult, String> {
        let scene = library::read_scene_file(path)?;
        if !restore && partial.is_none() {
            return Ok(self.apply_scene(engine, bridge, &scene));
        }
        let Some(state) = scene.state else { return Ok(ApplyResult::default()) };
        self.cancel_fade(engine);
        let safe = self.global_safe.clone();
        Ok(match partial.filter(|_| !restore) {
            Some(scope) => {
                self.partial_scope = scope.clone();
                scope::apply_scoped(engine, &state, scope, (!ignore_safes).then_some(&safe), !ignore_safes, None, bridge)
            }
            None => scope::apply_scoped(engine, &state, &Scope::console(section::ALL), None, false, None, bridge),
        })
    }

    /// CREATE and CLOSE on the WING's LIBRARY: a show with no scenes, named
    /// `name`; the console stays as it is (a WING show is a list of scenes,
    /// not a console state).
    pub fn clear_scenes(&mut self, engine: &Engine, name: &str) {
        self.cancel_fade(engine);
        self.scenes.clear();
        self.recall_undo = None;
        self.current_scene = -1;
        self.name = name.into();
        self.cue_lists.clear();
        self.tracking = None;
    }

    /// OPEN on the WING's LIBRARY: the name and scenes of the show file at
    /// `path`, its linked scenes from their files; the console stays as it is
    /// and nothing is recalled.
    pub fn load_scenes_from_file(&mut self, engine: &Engine, path: &Path) -> Result<(), String> {
        let file = read_show_scenes(path)?;
        self.clear_scenes(engine, &file.name);
        self.scenes = file.scenes;
        self.refresh_linked(None);
        Ok(())
    }

    /// Scene Import (a dLive's, Firmware Reference Guide 7.6): scenes `which` (indices, in that
    /// order) of the show file at `path` inserted at `index` (appended when out of range), the
    /// console left as it is. A scene's embedded recalls stay behind: they name scenes of the
    /// other show. Only a show of this console (`engine`'s) can give its scenes. Returns the
    /// index of the first scene imported (and as many follow as `which` names that exist).
    pub fn import_show_scenes(&mut self, engine: &Engine, path: &Path, which: &[i32], index: i32) -> Result<i32, String> {
        let file = read_show_scenes(path)?;
        if file.profile.as_deref().is_some_and(|p| p != engine.profile().id()) {
            return Err(
                "That show is another console's: its scenes can't be imported here (COPY FROM copies between consoles)".into()
            );
        }
        let picked: Vec<Scene> = which
            .iter()
            .filter_map(|&i| usize::try_from(i).ok().and_then(|i| file.scenes.get(i)))
            .map(|s| Scene { embedded: Vec::new(), ..s.clone() })
            .collect();
        if picked.is_empty() {
            return Err("No scenes chosen".into());
        }
        let n = self.scenes.len() as i32;
        let first = if (0..=n).contains(&index) { index } else { n };
        for (k, scene) in picked.into_iter().enumerate() {
            self.insert_scene(scene, first + k as i32);
        }
        Ok(first)
    }

    pub fn remove_scene(&mut self, index: i32) {
        if self.scene(index).is_none() {
            return;
        }
        self.scenes.remove(index as usize);
        self.remap_embedded(|s| match scene_after_remove(s, index) {
            -1 => None,
            s => Some(s),
        });
        self.current_scene = scene_after_remove(self.current_scene, index);
        if let Some(undo) = &mut self.recall_undo {
            undo.scene = scene_after_remove(undo.scene, index);
        }
    }

    pub fn move_scene(&mut self, from: i32, to: i32) {
        let n = self.scenes.len() as i32;
        if self.scene(from).is_none() || !(0..n).contains(&to) || from == to {
            return;
        }
        let scene = self.scenes.remove(from as usize);
        self.scenes.insert(to as usize, scene);
        self.remap_embedded(|s| Some(scene_after_move(s, from, to)));
        self.current_scene = scene_after_move(self.current_scene, from, to);
        if let Some(undo) = &mut self.recall_undo {
            undo.scene = scene_after_move(undo.scene, from, to);
        }
    }

    /// Recalls a scene (and its auto-fire snippets), then the scenes it is
    /// linked to. A skipped scene is not recalled (and ends a chain of links).
    /// In a chain each scene applies in turn, so a later one wins where they
    /// overlap and only the last one's fade glides. The current scene becomes
    /// the last one recalled.
    pub fn recall_scene(&mut self, engine: &Engine, bridge: &mut dyn PluginBridge, index: i32) -> ApplyResult {
        let mut result = ApplyResult::default();
        self.pending_midi.clear();
        self.pending_embedded.clear();
        self.pending_clips.clear();
        let chain = self.recall_chain(engine, index);
        let parts = chain.iter().flat_map(|&i| self.recall_parts(engine, i)).collect();
        // A PRO2's events: what the recall triggers, and its crossfades' controls before it.
        let pro2 = crate::pro2_events::before_recall(self, engine, index);
        self.mark_undo(engine, bridge, parts);
        for i in chain {
            result.merge(self.recall_one(engine, bridge, i));
        }
        if let Some(triggered) = pro2 {
            self.pro2.safe_scene = false;
            crate::pro2_events::after_recall(self, engine, triggered, Instant::now());
        }
        self.fader_recall.clear();
        result
    }

    /// The scenes a recall of `index` recalls: it, then the ones it is linked
    /// to, each at most once (indices only grow), up to a skipped one.
    fn recall_chain(&self, engine: &Engine, index: i32) -> Vec<i32> {
        let mut chain = Vec::new();
        for i in index.. {
            let Some(scene) = self.scene(i).filter(|s| !self.skipped(engine, s)) else { break };
            chain.push(i);
            if !scene.link_next {
                break;
            }
        }
        chain
    }

    /// What recalling scene `index` changes, as `recall_one` applies it.
    fn recall_parts(&self, engine: &Engine, index: i32) -> Vec<UndoPart> {
        let Some(scene) = self.scene(index) else { return Vec::new() };
        if let Some(item) = &scene.item {
            return UndoPart::of_item(item).into_iter().collect();
        }
        if scene.state.is_none() {
            return Vec::new();
        }
        let mut parts = vec![UndoPart::recalled(engine, &scene.recall_scope(), Some(&self.global_safe), true)];
        for sn in scene.snippets.iter().filter(|s| s.fire_with_scene && s.state.is_some()) {
            parts.push(UndoPart::unsafe_scope(sn.scope()));
        }
        parts
    }

    /// Takes the step back for a recall about to change `parts`, after a fade
    /// still running has ended. A recall that changes nothing (a clip scene,
    /// everything safe) leaves the step there was.
    fn mark_undo(&mut self, engine: &Engine, bridge: &mut dyn PluginBridge, parts: Vec<UndoPart>) {
        if parts.iter().all(|p| p.scope.is_empty()) {
            return;
        }
        self.cancel_fade(engine);
        let sections = parts.iter().fold(0, |s, p| s | p.scope.sections | scope::global_sections(&p.scope));
        self.recall_undo = Some(RecallUndo {
            profile: engine.profile(),
            state: console::capture(engine, sections, None, bridge),
            sections,
            parts,
            kept_faders: self.fader_recall.iter().filter(|f| f.safe).map(|f| f.strip.clone()).collect(),
            scene: self.current_scene,
        });
    }

    /// Takes the step back for a recall the host does outside the show's
    /// scenes (the 01V's scene 00, the initial data): the whole console.
    pub fn mark_recall_undo(&mut self, engine: &Engine, bridge: &mut dyn PluginBridge) {
        self.mark_undo(engine, bridge, vec![UndoPart::unsafe_scope(Scope::console(section::ALL))]);
    }

    /// Whether a scene recall can be undone (or its undo redone) on this console.
    pub fn can_undo_recall(&self, engine: &Engine) -> bool {
        self.recall_undo.as_ref().is_some_and(|u| u.profile == engine.profile())
    }

    /// RECALL UNDO: back to the console as it was before the last scene
    /// recall, or before the last undo (it toggles: 01V Owner's Manual p.189).
    /// A fade still running ends first. The current scene goes back with it.
    pub fn undo_recall(&mut self, engine: &Engine, bridge: &mut dyn PluginBridge) -> ApplyResult {
        if !self.can_undo_recall(engine) {
            return ApplyResult::default();
        }
        let Some(mut undo) = self.recall_undo.take() else { return ApplyResult::default() };
        self.cancel_fade(engine);
        self.pending_midi.clear();
        self.pending_embedded.clear();
        self.pending_clips.clear();
        let now = console::capture(engine, undo.sections, None, bridge);
        let kept: Vec<f32> = undo.kept_faders.iter().map(|s| s.params.fader_db.load()).collect();
        let mut result = ApplyResult::default();
        for part in &undo.parts {
            let safe = part.respect_safes.then_some(&self.global_safe);
            result.merge(scope::apply_scoped(engine, &undo.state, &part.scope, safe, part.respect_safes, None, bridge));
        }
        for (strip, db) in undo.kept_faders.iter().zip(kept) {
            strip.params.fader_db.store(db);
        }
        undo.state = now;
        std::mem::swap(&mut undo.scene, &mut self.current_scene);
        self.recall_undo = Some(undo);
        result
    }

    /// The faders' own recall behaviour (the 02R's fader recall safe and fade
    /// times) for the next scene recall (`recall_scene`, GO NEXT / PREV, by
    /// tag); the host sets it just before, from the console's state.
    pub fn set_fader_recall(&mut self, faders: Vec<FaderRecall>) {
        self.fader_recall = faders;
    }

    /// SEND MIDI of the scenes the last recall (`recall_scene`, GO NEXT /
    /// PREV, by tag) recalled, linked ones included; taking them clears them.
    pub fn take_pending_midi(&mut self) -> Vec<String> {
        std::mem::take(&mut self.pending_midi)
    }

    /// EMBEDDED RECALL of the scenes the last recall (`recall_scene`, GO NEXT / PREV, by tag)
    /// recalled, linked ones included, in order; taking them clears them. The application
    /// recalls each scene once its delay has passed.
    pub fn take_pending_embedded(&mut self) -> Vec<EmbeddedRecall> {
        std::mem::take(&mut self.pending_embedded)
    }

    /// Sets a scene's embedded recalls: delays held to four minutes, at most [`MAX_EMBEDDED`],
    /// none of the scene itself.
    pub fn set_scene_embedded(&mut self, index: i32, list: &[EmbeddedRecall]) {
        let Some(scene) = self.scene_mut(index) else { return };
        scene.embedded = list
            .iter()
            .filter(|e| e.scene >= 0 && e.scene != index)
            .map(|e| EmbeddedRecall { scene: e.scene, delay_ms: e.delay_ms.min(MAX_EMBEDDED_DELAY_MS) })
            .take(MAX_EMBEDDED)
            .collect();
    }

    /// Every scene's embedded recalls, after scene indices moved: `map` gives an old index's new
    /// one (None: the scene is gone, and so are the recalls of it).
    fn remap_embedded(&mut self, map: impl Fn(i32) -> Option<i32>) {
        for scene in &mut self.scenes {
            scene.embedded =
                scene.embedded.iter().filter_map(|e| map(e.scene).map(|s| EmbeddedRecall { scene: s, ..*e })).collect();
        }
        // The cue lists' cues too.
        cues::remap(&mut self.cue_lists, &map);
    }

    /// The clips of the clip scenes the last recall recalled (linked ones
    /// included), for the host to play on the USB player; taking them clears them.
    pub fn take_pending_clips(&mut self) -> Vec<PathBuf> {
        std::mem::take(&mut self.pending_clips)
    }

    /// The first scene tagged `tag` that isn't skipped, or -1.
    pub fn find_scene_by_tag(&self, tag: i32) -> i32 {
        if clamp_scene_tag(tag) == 0 {
            return -1;
        }
        self.scenes.iter().position(|s| s.tag == tag && !s.skip).map_or(-1, |i| i as i32)
    }

    /// Recalls the first scene tagged `tag` (custom controls / MIDI); nothing if none.
    pub fn recall_by_tag(&mut self, engine: &Engine, bridge: &mut dyn PluginBridge, tag: i32) -> ApplyResult {
        match self.find_scene_by_tag(tag) {
            -1 => ApplyResult::default(),
            index => self.recall_scene(engine, bridge, index),
        }
    }

    fn recall_one(&mut self, engine: &Engine, bridge: &mut dyn PluginBridge, index: i32) -> ApplyResult {
        let mut result = ApplyResult::default();
        if let Some(midi) = self.scene(index).map(|s| s.midi.clone()).filter(|m| !m.trim().is_empty()) {
            self.pending_midi.push(midi);
        }
        if let Some(scene) = self.scene(index) {
            let embedded = scene.embedded.clone();
            self.pending_embedded.extend(embedded);
        }
        let Some(scene) = self.scene(index) else { return result };
        if let Some(item) = scene.item.clone() {
            let fade_seconds = scene.fade_seconds;
            return self.recall_item(engine, bridge, index, &item, fade_seconds);
        }
        let Some(state) = scene.state.as_ref() else { return result };
        // A PRO2's recall scope saved with the scene leaves its sections as they are.
        let mut state = pro2_scope::filter_recall(engine, state, &scene.pro2_scope);
        // An SQ's Recall Filter and Global Filter (Reference Guide 11.1, 11.3).
        if engine.profile() == Profile::AhSq5 {
            state = crate::sq_scenes::filtered(engine, &state, &self.sq.global.union(&scene.sq_filter), self.sq.groups);
        }
        let (scope, fade_seconds) = (scene.recall_scope(), scene.fade_seconds);
        let glide_seconds = if scene.glide { fade_seconds } else { 0.0 };
        let snippets: Vec<Snippet> = scene.snippets.iter().filter(|s| s.fire_with_scene && s.state.is_some()).cloned().collect();

        self.cancel_fade(engine);

        // A fader with a fade time of its own glides even when the scene doesn't.
        let fade = fade_seconds > 0.0 || self.fader_recall.iter().any(|f| !f.safe && f.seconds > 0.0);
        let mut targets = Vec::new();
        let safe = self.global_safe.clone();
        let kept: Vec<(Arc<Strip>, f32)> =
            self.fader_recall.iter().filter(|f| f.safe).map(|f| (f.strip.clone(), f.strip.params.fader_db.load())).collect();
        bridge.begin_recall(glide_seconds);
        result = scope::apply_scoped(engine, &state, &scope, Some(&safe), true, fade.then_some(&mut targets), bridge);
        bridge.begin_recall(0.0);
        // Recall-safe faders keep their level (before the snippets, which ignore safes).
        for (strip, db) in &kept {
            strip.params.fader_db.store(*db);
            targets.retain(|t| !matches!(&t.param, FadeParam::Fader(s) if Arc::ptr_eq(s, strip)));
        }

        // Auto-fire snippets apply on top of the scene (they ignore recall safes, like
        // a manual snippet). Their continuous values override the scene's fade targets.
        for snippet in &snippets {
            let Some(st) = &snippet.state else { continue };
            result.merge(scope::apply_scoped(engine, st, &snippet.scope(), None, false, fade.then_some(&mut targets), bridge));
        }

        if fade {
            self.start_fade(engine, targets, fade_seconds);
        }
        self.current_scene = index;
        result
    }

    /// Loads an item scene's file: the snippet (with the scene's fade), the
    /// FX preset into its slot, the channel preset onto its strip, or the
    /// clip (queued for the host).
    fn recall_item(
        &mut self,
        engine: &Engine,
        bridge: &mut dyn PluginBridge,
        index: i32,
        item: &SceneItem,
        fade_seconds: f64,
    ) -> ApplyResult {
        self.cancel_fade(engine);
        let mut result = ApplyResult::default();
        match item {
            SceneItem::Snippet(sn) => {
                if let Some(state) = &sn.state {
                    let fade = fade_seconds > 0.0;
                    let mut targets = Vec::new();
                    result = scope::apply_scoped(engine, state, &sn.scope(), None, false, fade.then_some(&mut targets), bridge);
                    if fade {
                        self.start_fade(engine, targets, fade_seconds);
                    }
                }
            }
            SceneItem::Clip(path) => self.pending_clips.push(path.clone()),
            SceneItem::Fx { preset, slot } => match presets::apply_fx(engine, bridge, preset, *slot) {
                Ok(warnings) => result.warnings = warnings,
                Err(e) => result.warnings.push(e),
            },
            SceneItem::Channel { preset, strip } => match presets::apply_channel(engine, bridge, preset, strip, None) {
                Ok(r) => result = r,
                Err(e) => result.warnings.push(e),
            },
        }
        self.current_scene = index;
        result
    }

    /// A scene that isn't in the show (a STARTUP scene file): its state with
    /// its recall scope and the GLOBAL safes, then its auto-fire snippets; no
    /// fade. The current scene stays.
    pub fn apply_scene(&mut self, engine: &Engine, bridge: &mut dyn PluginBridge, scene: &Scene) -> ApplyResult {
        self.cancel_fade(engine);
        let Some(state) = &scene.state else { return ApplyResult::default() };
        let state = pro2_scope::filter_recall(engine, state, &scene.pro2_scope);
        let safe = self.global_safe.clone();
        let mut result = scope::apply_scoped(engine, &state, &scene.recall_scope(), Some(&safe), true, None, bridge);
        for sn in scene.snippets.iter().filter(|s| s.fire_with_scene) {
            result.merge(Self::apply_snippet(engine, bridge, sn));
        }
        result
    }

    /// A snippet that isn't in the show (a STARTUP snippet file).
    pub fn apply_snippet(engine: &Engine, bridge: &mut dyn PluginBridge, snippet: &Snippet) -> ApplyResult {
        match &snippet.state {
            Some(state) => scope::apply_scoped(engine, state, &snippet.scope(), None, false, None, bridge),
            None => ApplyResult::default(),
        }
    }

    /// ADD ITEM TO SHOW / SAVE + ADD: a scene for `item`, named `name`,
    /// inserted at `index` (appended if out of range). Returns its index.
    pub fn add_item(&mut self, item: SceneItem, name: &str, index: i32) -> i32 {
        self.insert_scene(Scene::of_item(item, name), index)
    }

    /// PARTIAL LOAD (`scope`; `ignore_safes` = NO GLOB) or RESTORE (`None`:
    /// the whole scene, safes included). Only this scene: no links, no
    /// auto-fire snippets, no fade.
    pub fn recall_scene_with(
        &mut self,
        engine: &Engine,
        bridge: &mut dyn PluginBridge,
        index: i32,
        scope: Option<&Scope>,
        ignore_safes: bool,
    ) -> ApplyResult {
        if let Some(item) = self.scene(index).and_then(|s| s.item.clone()) {
            // RESTORE loads an item scene's file; it has no scope to load part of.
            return match scope {
                None => {
                    self.mark_undo(engine, bridge, UndoPart::of_item(&item).into_iter().collect());
                    self.recall_item(engine, bridge, index, &item, 0.0)
                }
                Some(_) => ApplyResult::default(),
            };
        }
        let Some(state) = self.scene(index).and_then(|s| s.state.clone()) else { return ApplyResult::default() };
        self.cancel_fade(engine);
        let safe = self.global_safe.clone();
        let part = match scope {
            Some(scope) => UndoPart::recalled(engine, scope, (!ignore_safes).then_some(&safe), !ignore_safes),
            None => UndoPart::unsafe_scope(Scope::console(section::ALL)),
        };
        self.mark_undo(engine, bridge, vec![part]);
        let result = match scope {
            Some(scope) => {
                self.partial_scope = scope.clone();
                let safe = (!ignore_safes).then_some(&safe);
                scope::apply_scoped(engine, &state, scope, safe, !ignore_safes, None, bridge)
            }
            None => scope::apply_scoped(engine, &state, &Scope::console(section::ALL), None, false, None, bridge),
        };
        self.current_scene = index;
        result
    }

    /// Whether a recall passes over `scene`: its SKIP, and on a PRO2 only in a rehearsal
    /// (OM p.173: the skipped scenes "are missed out during the show's rehearsal").
    pub fn skipped(&self, engine: &Engine, scene: &Scene) -> bool {
        scene.skip && (self.pro2.rehearsal || engine.profile() != Profile::MidasPro2)
    }

    /// GO NEXT: the next scene that isn't skipped (at the end, the last one again).
    pub fn recall_next(&mut self, engine: &Engine, bridge: &mut dyn PluginBridge) -> ApplyResult {
        let n = self.scenes.len() as i32;
        let playable = |i: &i32| !self.skipped(engine, &self.scenes[*i as usize]);
        let index = ((self.current_scene + 1).max(0)..n).find(playable).or_else(|| (0..n).rev().find(playable));
        index.map_or_else(ApplyResult::default, |i| self.recall_scene(engine, bridge, i))
    }

    /// GO PREV: the previous scene that isn't skipped (at the start, the first one again).
    pub fn recall_previous(&mut self, engine: &Engine, bridge: &mut dyn PluginBridge) -> ApplyResult {
        let n = self.scenes.len() as i32;
        let playable = |i: &i32| !self.skipped(engine, &self.scenes[*i as usize]);
        let index = (0..self.current_scene.min(n)).rev().find(playable).or_else(|| (0..n).find(playable));
        index.map_or_else(ApplyResult::default, |i| self.recall_scene(engine, bridge, i))
    }

    // ---- snippets --------------------------------------------------------------------

    pub fn add_snippet(
        &mut self,
        engine: &Engine,
        bridge: &mut dyn PluginBridge,
        scene: i32,
        name: &str,
        sections: u32,
        strips: Vec<StripRef>,
    ) -> i32 {
        if self.scene(scene).is_none() {
            return -1;
        }
        self.add_snippet_scoped(engine, bridge, scene, name, &Scope::strips(sections, strips))
    }

    /// A new snippet of what `scope` covers (strips, sections, DCAs, mute
    /// groups, FX slots, console-wide settings).
    pub fn add_snippet_scoped(
        &mut self,
        engine: &Engine,
        bridge: &mut dyn PluginBridge,
        scene: i32,
        name: &str,
        scope: &Scope,
    ) -> i32 {
        if self.scene(scene).is_none_or(|s| s.item.is_some()) {
            return -1;
        }
        let sn = Self::capture_snippet(engine, bridge, name, scope);
        let Some(sc) = self.scene_mut(scene) else { return -1 };
        sc.snippets.push(sn);
        sc.snippets.len() as i32 - 1
    }

    /// A new snippet of what `scope` covers.
    fn capture_snippet(engine: &Engine, bridge: &mut dyn PluginBridge, name: &str, scope: &Scope) -> Snippet {
        let scope = Scope { strips: Some(scope.strips.clone().unwrap_or_default()), ..scope.clone() }.sanitised();
        let state = scope::capture_scoped(engine, &scope, bridge);
        let mut sn = Snippet { name: name.into(), state: Some(state), ..Snippet::default() };
        sn.set_scope(&scope);
        sn
    }

    /// SAVE + ADD on the SNIP tab: the snippet (of the recorded parameters
    /// within `scope` after REC / STOP with `recorded`, else of what `scope`
    /// covers) as a scene of its own at `index`. -1 if there is nothing to save.
    pub fn add_snippet_scene(
        &mut self,
        engine: &Engine,
        bridge: &mut dyn PluginBridge,
        name: &str,
        scope: Option<&Scope>,
        recorded: bool,
        index: i32,
    ) -> i32 {
        match self.make_snippet(engine, bridge, name, scope, recorded) {
            Some(sn) => self.add_item(SceneItem::Snippet(sn), name, index),
            None => -1,
        }
    }

    /// A snippet of what REC / STOP recorded within `scope` (`recorded`; the
    /// recording is used up), else of what `scope` covers. None: nothing.
    fn make_snippet(
        &mut self,
        engine: &Engine,
        bridge: &mut dyn PluginBridge,
        name: &str,
        scope: Option<&Scope>,
        recorded: bool,
    ) -> Option<Snippet> {
        if recorded {
            let changes = self.recorded_changes(scope).filter(|c| !c.is_empty())?;
            let mut sn = Snippet {
                name: name.into(),
                state: Some(changes.capture(engine, bridge)),
                recorded_parameters: changes.count,
                ..Snippet::default()
            };
            sn.set_scope(&changes.scope());
            self.recorded = None;
            Some(sn)
        } else {
            Some(Self::capture_snippet(engine, bridge, name, scope?))
        }
    }

    /// SAVE on SNIP at INT or USB (the WING's, issue #31): the snippet as a
    /// snippet file at `path`, no show needed. Ok(false): nothing to save.
    pub fn save_snippet_file(
        &mut self,
        engine: &Engine,
        bridge: &mut dyn PluginBridge,
        path: &Path,
        name: &str,
        scope: Option<&Scope>,
        recorded: bool,
    ) -> Result<bool, String> {
        let Some(sn) = self.make_snippet(engine, bridge, name, scope, recorded) else { return Ok(false) };
        library::write_snippet_file(path, &sn)?;
        Ok(true)
    }

    /// UPDATE: captures the snippet's parameters again (each strip only the
    /// sections it holds).
    pub fn store_snippet(&mut self, engine: &Engine, bridge: &mut dyn PluginBridge, scene: i32, snippet: i32) {
        let Some(sn) = self.snippet(scene, snippet) else { return };
        let held: HashMap<StripRef, u32> = sn
            .state
            .iter()
            .flat_map(|st| st.children_named("Strip"))
            .map(|e| (StripRef::parse(e.str_or("ref", "")), e.int_or("sections", 0) as u32))
            .collect();
        let changes = RecordedChanges {
            strips: sn
                .strips
                .iter()
                .map(|r| (*r, held.get(r).map_or(sn.sections, |m| m & sn.sections)))
                .filter(|(_, m)| *m != 0)
                .collect(),
            dcas: sn.dcas,
            mute_groups: sn.mute_groups,
            fx: sn.fx,
            console: sn.console,
            sections: sn.sections,
            count: 0,
        };
        let state = changes.capture(engine, bridge);
        if let Some(sn) = self.snippet_mut(scene, snippet) {
            sn.state = Some(state);
        }
    }

    /// ADD ITEMS: captures what `items` covers into the snippet (contents
    /// without strips add to every strip it has).
    pub fn add_snippet_items(&mut self, engine: &Engine, bridge: &mut dyn PluginBridge, scene: i32, snippet: i32, items: &Scope) {
        let Some(sn) = self.snippet(scene, snippet) else { return };
        let mut items = items.clone().sanitised();
        if items.strips.as_ref().is_none_or(Vec::is_empty) {
            items.strips = Some(sn.strips.clone());
        }
        let partial = scope::capture_scoped(engine, &items, bridge);
        let Some(sn) = self.snippet_mut(scene, snippet) else { return };
        match &mut sn.state {
            Some(state) => scope::merge_state(state, &partial),
            None => sn.state = Some(partial),
        }
        sn.sections |= items.sections | (scope::global_sections(&items) & !section::NAME);
        for r in items.strips.unwrap_or_default() {
            if !sn.strips.contains(&r) {
                sn.strips.push(r);
            }
        }
        sn.dcas |= items.dcas;
        sn.mute_groups |= items.mute_groups;
        sn.fx |= items.fx;
        sn.console |= items.console;
        sn.recorded_parameters = 0;
    }

    /// REMOVE ITEMS: drops what `items` covers from the snippet (contents
    /// without strips from every strip). A strip left with nothing goes.
    pub fn remove_snippet_items(&mut self, scene: i32, snippet: i32, items: &Scope) {
        let Some(sn) = self.snippet_mut(scene, snippet) else { return };
        let all = items.strips.as_ref().is_none_or(Vec::is_empty);
        let chosen = |r: &StripRef| all || items.strips.as_ref().is_some_and(|s| s.contains(r));
        let mut remaining = 0u32;
        let mut kept = Vec::new();
        if let Some(state) = &mut sn.state {
            state.children.retain_mut(|c| {
                let crate::xml::Node::Element(e) = c else { return true };
                if e.name != "Strip" {
                    return true;
                }
                let r = StripRef::parse(e.str_or("ref", ""));
                let mut mask = e.int_or("sections", 0) as u32;
                if chosen(&r) {
                    mask &= !items.sections;
                    e.set("sections", mask);
                }
                if mask & section::ALL == 0 {
                    return false;
                }
                remaining |= mask;
                kept.push(r);
                true
            });
            sn.strips.retain(|r| kept.contains(r));
            sn.sections &= remaining;
        } else if items.sections & sn.sections == sn.sections {
            sn.strips.retain(|r| !chosen(r));
        }
        sn.dcas &= !items.dcas;
        sn.mute_groups &= !items.mute_groups;
        sn.fx &= !items.fx;
        sn.console &= !items.console;
        sn.recorded_parameters = 0;
    }

    /// Adds a snippet made elsewhere (a snippet file) to the end of a scene's
    /// snippets; -1 if the scene doesn't exist.
    pub fn insert_snippet(&mut self, scene: i32, snippet: Snippet) -> i32 {
        let Some(sc) = self.scene_mut(scene).filter(|s| s.item.is_none()) else { return -1 };
        sc.snippets.push(snippet);
        sc.snippets.len() as i32 - 1
    }

    pub fn remove_snippet(&mut self, scene: i32, snippet: i32) {
        if self.snippet(scene, snippet).is_some() {
            if let Some(sc) = self.scene_mut(scene) {
                sc.snippets.remove(snippet as usize);
            }
        }
    }

    pub fn recall_snippet(&mut self, engine: &Engine, bridge: &mut dyn PluginBridge, scene: i32, snippet: i32) -> ApplyResult {
        self.recall_snippet_with(engine, bridge, scene, snippet, None)
    }

    /// PARTIAL LOAD of a snippet: only what is in both its scope and `limit`.
    pub fn recall_snippet_with(
        &mut self,
        engine: &Engine,
        bridge: &mut dyn PluginBridge,
        scene: i32,
        snippet: i32,
        limit: Option<&Scope>,
    ) -> ApplyResult {
        let Some(sn) = self.snippet(scene, snippet) else { return ApplyResult::default() };
        let Some(state) = sn.state.clone() else { return ApplyResult::default() };
        let mut scope = sn.scope();
        if let Some(l) = limit {
            scope.sections &= l.sections;
            if let (Some(own), Some(only)) = (&mut scope.strips, &l.strips) {
                own.retain(|r| only.contains(r));
            }
            scope.dcas &= l.dcas;
            scope.mute_groups &= l.mute_groups;
            scope.fx &= l.fx;
            scope.console &= l.console;
            self.partial_scope = l.clone();
        }
        scope::apply_scoped(engine, &state, &scope, None, false, None, bridge)
    }

    // ---- snippet recording (REC / STOP) ------------------------------------------------

    /// REC: remembers the console to record the parameters changed from now on.
    pub fn start_recording(&mut self, engine: &Engine) {
        self.recording = Some(Recording::start(engine));
        self.recorded = None;
    }

    pub fn is_recording(&self) -> bool {
        self.recording.is_some()
    }

    /// STOP: keeps what changed for SAVE. Returns the number of changed parameters.
    pub fn stop_recording(&mut self, engine: &Engine) -> usize {
        let Some(rec) = self.recording.take() else { return self.recorded_count(engine) };
        let changes = rec.changes(engine);
        let n = changes.0.count;
        self.recorded = Some(changes);
        n
    }

    /// The parameters changed since REC (while recording), or recorded by the last STOP.
    pub fn recorded_count(&self, engine: &Engine) -> usize {
        match (&self.recording, &self.recorded) {
            (Some(rec), _) => rec.changes(engine).0.count,
            (None, Some((c, _))) => c.count,
            _ => 0,
        }
    }

    /// What the last STOP recorded, limited to `focus` (REC FOCUS) when given.
    pub fn recorded_changes(&self, focus: Option<&Scope>) -> Option<RecordedChanges> {
        let (changes, counts) = self.recorded.as_ref()?;
        Some(match focus {
            Some(f) => changes.limited_to(f, counts),
            None => changes.clone(),
        })
    }

    /// CLEAR ALL during or after a recording: drops it.
    pub fn clear_recording(&mut self) {
        self.recording = None;
        self.recorded = None;
    }

    /// SAVE after STOP: a snippet of the recorded parameters (within `focus`).
    /// -1 if nothing was recorded.
    pub fn add_recorded_snippet(
        &mut self,
        engine: &Engine,
        bridge: &mut dyn PluginBridge,
        scene: i32,
        name: &str,
        focus: Option<&Scope>,
    ) -> i32 {
        let Some(changes) = self.recorded_changes(focus).filter(|c| !c.is_empty()) else { return -1 };
        if self.scene(scene).is_none_or(|s| s.item.is_some()) {
            return -1;
        }
        let state = changes.capture(engine, bridge);
        let Some(sc) = self.scene_mut(scene) else { return -1 };
        let mut sn = Snippet { name: name.into(), state: Some(state), recorded_parameters: changes.count, ..Snippet::default() };
        sn.set_scope(&changes.scope());
        sc.snippets.push(sn);
        let index = sc.snippets.len() as i32 - 1;
        self.recorded = None;
        index
    }

    // ---- fades -----------------------------------------------------------------------

    pub fn is_fading(&self) -> bool {
        !self.fades.is_empty()
    }

    fn start_fade(&mut self, engine: &Engine, targets: Vec<FadeTarget>, seconds: f64) {
        self.fades.clear();
        // An SQ's Crossfade Time moves only send levels and pans (`sq_scenes::crossfade_jumps`).
        let sq_groups = (engine.profile() == Profile::AhSq5).then_some(self.sq.groups);
        for t in targets {
            // A later target for the same parameter (e.g. from a snippet) wins.
            if let Some(existing) = self.fades.iter_mut().find(|f| f.param.same(&t.param)) {
                existing.target = t.target;
            } else if let Some(v) = t.param.value(engine) {
                let start = v.load();
                // A fader's own fade time, else the scene's.
                let own = match &t.param {
                    FadeParam::Fader(s) => self.fader_recall.iter().find(|f| Arc::ptr_eq(&f.strip, s)).map(|f| f.seconds),
                    _ => None,
                };
                let jumps = sq_groups.is_some_and(|g| crate::sq_scenes::crossfade_jumps(&t.param, g));
                let seconds = if jumps { 0.0 } else { own.unwrap_or(seconds).clamp(0.0, MAX_FADE_SECONDS) };
                self.fades.push(Fade { start, param: t.param, target: t.target, written: start, seconds });
            }
        }
        // What has no fade time is there at once.
        self.fades.retain(|f| {
            if f.seconds > 0.0 {
                return true;
            }
            if let Some(v) = f.param.value(engine) {
                v.store(f.target);
            }
            false
        });
        self.fade_start = Instant::now();
    }

    /// When the running (or last) fade started: `tick_at` measures from it.
    pub fn fade_started(&self) -> Instant {
        self.fade_start
    }

    /// Jumps to the end of a running fade so the previous scene is fully applied.
    /// Values moved by hand during the fade stay where they were put.
    pub fn cancel_fade(&mut self, engine: &Engine) {
        for f in self.fades.drain(..) {
            if let Some(v) = f.param.value(engine).filter(|v| !f.moved(v.load())) {
                v.store(f.target);
            }
        }
    }

    /// Advances running fades (call at ~60 Hz). Returns true while fading.
    pub fn tick(&mut self, engine: &Engine) -> bool {
        self.tick_at(engine, Instant::now())
    }

    /// As on a console with moving faders, a value moved while it fades (from
    /// the surface, the UI, MIDI or a remote) is taken out of the fade: the
    /// fade notices that the value is no longer the one it wrote and leaves it.
    pub fn tick_at(&mut self, engine: &Engine, now: Instant) -> bool {
        // A PRO2's events waiting for their time offset, and its crossfades.
        let events = self.pro2.events.is_busy() && crate::pro2_events::tick(self, engine, now);
        if self.fades.is_empty() {
            return events;
        }
        let elapsed = now.saturating_duration_since(self.fade_start).as_secs_f64();
        let spec = engine.profile().spec();
        self.fades.retain_mut(|f| {
            let Some(v) = f.param.value(engine) else { return false };
            if f.moved(v.load()) {
                return false;
            }
            let t = (elapsed / f.seconds.max(0.001)).clamp(0.0, 1.0) as f32;
            f.written = if t >= 1.0 {
                f.target
            } else if f.param.is_level() {
                // Along the fader's travel, as a moving fader goes: a fade up
                // from -oo is heard from the start, not only in its second half.
                // A fader along its own law (the 02R's STEREO has one of its own).
                let law = match &f.param {
                    FadeParam::Fader(s) => spec.fader_for(s.kind()),
                    _ => spec.fader,
                };
                let (from, to) = (law.to_pos(f.start), law.to_pos(f.target));
                law.to_db(from + t * (to - from))
            } else {
                f.start + t * (f.target - f.start)
            };
            v.store(f.written);
            // Each ends at its own time.
            t < 1.0
        });
        !self.fades.is_empty() || events
    }

    /// MIDI data to send as a scene's SEND MIDI is (a PRO2's MIDI events), with the next
    /// [`Show::take_pending_midi`].
    pub(crate) fn push_midi(&mut self, text: String) {
        if !text.trim().is_empty() {
            self.pending_midi.push(text);
        }
    }

    /// No scene is the current one: a PRO2's safe scene (scene 0) was recalled.
    pub(crate) fn clear_current_scene(&mut self) {
        self.current_scene = -1;
    }

    // ---- files -----------------------------------------------------------------------

    pub fn to_xml(&self, engine: &Engine, bridge: &mut dyn PluginBridge) -> Element {
        let mut root = Element::new("LiveDAWShow");
        root.set("version", SHOW_VERSION).set("name", &self.name).set("currentScene", self.current_scene);
        root.add(console::save_console(engine, bridge));
        root.add(self.layers.to_xml());
        root.add(self.custom.to_xml());
        if let Ok(control) = crate::xml::parse(&self.host_control) {
            if control.has_tag("PluginHostControl") {
                root.add(control);
            }
        }
        if !self.global_safe.is_empty() {
            root.add(self.global_safe.to_xml());
        }
        let mut partial = Element::new("PartialScope");
        self.partial_scope.write_attrs(&mut partial, "sections");
        root.add(partial);

        let scenes = root.add_new("Scenes");
        for scene in &self.scenes {
            scenes.add(scene_to_xml(scene));
        }
        if let Some(lists) = cues::lists_to_xml(&self.cue_lists) {
            root.add(lists);
        }
        if let Some(pro2) = self.pro2.to_xml() {
            root.add(pro2);
        }
        if !self.sq.is_default() {
            root.add(self.sq.to_xml());
        }
        root
    }

    /// Loads a show (version 4 or 3, or an older show or version 1 session file,
    /// converted to the WING layout). With `load_plugins` false (safe mode) the
    /// console is restored without instantiating plugins. Ok carries warnings
    /// (e.g. plugins that failed to load); Err means nothing was loaded.
    pub fn load_from_xml(
        &mut self,
        engine: &Engine,
        bridge: &mut dyn PluginBridge,
        xml: &Element,
        load_plugins: bool,
    ) -> Result<Vec<String>, String> {
        self.cancel_fade(engine);

        // Version 1 files were a bare console ("session").
        if xml.has_tag("LiveDAWSession") {
            self.scenes.clear();
            self.recall_undo = None;
            self.layers.reset();
            self.custom = CustomControls::legacy();
            self.current_scene = -1;
            self.name = "Imported session".into();
            let mut converter = Converter::default();
            let console = converter.convert_console(xml);
            let mut warnings = converter.warnings;
            warnings.extend(console::load_console(engine, &console, bridge, load_plugins));
            return Ok(warnings);
        }

        if !xml.has_tag("LiveDAWShow") {
            return Err("Not a Sidecar show file".into());
        }
        if xml.int_or("version", 0) > SHOW_VERSION {
            return Err("This show was saved by a newer version of Sidecar".into());
        }
        let Some(console_xml) = xml.child("Console") else {
            return Err("The show file has no console section".into());
        };

        let mut converter = legacy::is_legacy(console_xml).then(Converter::default);
        let converted_console = converter.as_mut().map(|c| c.convert_console(console_xml));
        let console_xml = converted_console.as_ref().unwrap_or(console_xml);

        self.scenes.clear();
        self.recall_undo = None;
        self.name = xml.str_or("name", "Untitled show").to_owned();
        match xml.child("Layers") {
            Some(l) if converter.is_some() => self.layers.from_xml(&legacy::convert_layers(l)),
            Some(l) => self.layers.from_xml(l),
            None => self.layers.reset(),
        }
        match xml.child("CustomControls") {
            Some(c) => self.custom.from_xml(c),
            None => self.custom = CustomControls::legacy(),
        }
        self.host_control = xml.child("PluginHostControl").map(|c| c.to_compact()).unwrap_or_default();
        self.global_safe = xml.child("GlobalSafe").map(GlobalSafe::from_xml).unwrap_or_default();
        self.partial_scope =
            xml.child("PartialScope").map_or_else(Scope::default, |p| Scope::read_attrs(p, "sections", &Scope::default()));
        self.clear_recording();

        let mut warnings = console::load_console(engine, console_xml, bridge, load_plugins);

        let is_legacy = converter.is_some();
        let mut state_of = |e: &Element| -> Option<Element> {
            let st = e.child("State")?;
            let st = match converter.as_mut() {
                Some(c) if legacy::is_legacy(st) => c.convert_state(st),
                _ => st.clone(),
            };
            // From before the devices' groups: moved to INTERFACE once, now, through the
            // cabling the show loads with (not again at each recall, with whatever device).
            Some(crate::device_ports::migrated(engine, &st).unwrap_or(st))
        };
        let refs_of = |s: &str| if is_legacy { refs_from_string(&legacy::convert_refs(s)) } else { refs_from_string(s) };

        if let Some(scenes) = xml.child("Scenes") {
            for sx in scenes.children_named("Scene") {
                self.scenes.push(read_scene(sx, &mut state_of, &refs_of));
            }
        }

        if let Some(c) = converter {
            let mut all = c.warnings;
            all.append(&mut warnings);
            warnings = all;
        }
        self.current_scene = xml.int_or("currentScene", -1).clamp(-1, self.scenes.len() as i32 - 1);
        self.cue_lists = cues::lists_from_xml(xml.child("CueLists"), self.scenes.len());
        self.sq = SqScenes::from_xml(xml.child("SqScenes"), self.sq.groups);
        self.tracking = None;
        self.pro2 = Pro2Automation::from_xml(xml.child("Pro2Automation"));
        Ok(warnings)
    }

    pub fn load_from_text(
        &mut self,
        engine: &Engine,
        bridge: &mut dyn PluginBridge,
        text: &str,
        load_plugins: bool,
    ) -> Result<Vec<String>, String> {
        let xml = xml::parse(text).map_err(|e| format!("Not a valid show file ({e})"))?;
        self.load_from_xml(engine, bridge, &xml, load_plugins)
    }

    /// Writes atomically (temp file + rename) and keeps the previous version as
    /// `<file>.bak`, so a crash or power cut during a save never leaves a corrupt show.
    pub fn save_to_file(&self, engine: &Engine, bridge: &mut dyn PluginBridge, path: &Path) -> Result<(), String> {
        let text = self.to_xml(engine, bridge).to_document();
        write_atomically(path, &text)
    }

    /// Loads a show file, falling back to the backup made by the previous save.
    pub fn load_from_file(
        &mut self,
        engine: &Engine,
        bridge: &mut dyn PluginBridge,
        path: &Path,
        load_plugins: bool,
    ) -> Result<Vec<String>, String> {
        let parsed = read_show(path).or_else(|_| read_show(&backup_path(path)));
        match parsed {
            Ok(mut xml) => {
                let states = take_scene_states(&mut xml);
                let result = self.load_from_xml(engine, bridge, &xml, load_plugins);
                if result.is_ok() {
                    for (scene, state) in self.scenes.iter_mut().zip(states) {
                        scene.state = state;
                    }
                    self.refresh_linked(None);
                }
                result
            }
            Err(_) => Err(format!("Could not read {}", path.display())),
        }
    }

    /// Clears scenes and resets the console to `num_channels` channels (the WING has 40).
    pub fn clear(&mut self, engine: &Engine, num_channels: usize) {
        self.cancel_fade(engine);
        self.scenes.clear();
        self.recall_undo = None;
        self.current_scene = -1;
        self.name = "Untitled show".into();
        self.layers.reset();
        self.custom.reset();
        self.host_control.clear();
        self.global_safe = GlobalSafe::default();
        self.partial_scope = Scope::default();
        self.clear_recording();
        self.cue_lists.clear();
        self.sq = SqScenes { groups: self.sq.groups, ..SqScenes::default() };
        self.tracking = None;
        self.pro2 = Pro2Automation::default();
        engine.reset();
        engine.set_num_channels(num_channels);
    }
}

/// A scene as a `<Scene>` element with its snippets (in show files and scene files).
pub(crate) fn scene_to_xml(scene: &Scene) -> Element {
    let mut sx = Element::new("Scene");
    sx.set("name", &scene.name).set("notes", &scene.notes);
    scene.recall_scope().write_attrs(&mut sx, "scope");
    sx.set("fade", scene.fade_seconds).set("tag", scene.tag).set_bool("skip", scene.skip).set_bool("link", scene.link_next);
    if scene.glide {
        sx.set_bool("glide", true);
    }
    if !scene.midi.is_empty() {
        sx.set("midi", &scene.midi);
    }
    if !scene.embedded.is_empty() {
        sx.set("embedded", embedded_to_attr(&scene.embedded));
    }
    if !scene.sq_filter.is_empty() {
        sx.set("sqFilter", scene.sq_filter.to_attr());
    }
    if !scene.surface.is_empty() {
        sx.set("surface", &scene.surface);
    }
    if let Some(st) = &scene.state {
        sx.add(st.clone());
    }
    if let Some(item) = &scene.item {
        sx.add(item.to_xml(&scene.origin));
    }
    if let Some(file) = &scene.file {
        sx.set("file", file.display());
    }
    if scene.number != 0 {
        sx.set("number", scene.number);
    }
    if !scene.pro2_scope.is_empty() {
        sx.add(scene.pro2_scope.to_xml("Pro2Scope"));
    }
    if let Some(events) = scene.pro2_events.to_xml() {
        sx.add(events);
    }
    let snippets = sx.add_new("Snippets");
    for sn in &scene.snippets {
        snippets.add(snippet_to_xml(sn));
    }
    sx
}

/// A snippet as a `<Snippet>` element (in show, scene and snippet files).
pub(crate) fn snippet_to_xml(sn: &Snippet) -> Element {
    let mut nx = Element::new("Snippet");
    nx.set("name", &sn.name)
        .set("sections", sn.sections as i32)
        .set("strips", refs_to_string(&sn.strips))
        .set_bool("fireWithScene", sn.fire_with_scene);
    if !sn.dcas.is_empty() || !sn.mute_groups.is_empty() || sn.fx != 0 || sn.console {
        nx.set("scopeDca", sn.dcas.to_attr())
            .set("scopeMgrp", sn.mute_groups.to_attr())
            .set("scopeFx", sn.fx)
            .set_bool("scopeConsole", sn.console);
    }
    if sn.recorded_parameters > 0 {
        nx.set("pars", sn.recorded_parameters);
    }
    if let Some(st) = &sn.state {
        nx.add(st.clone());
    }
    nx
}

/// Reads a `<Scene>` element; `state_of` gives an element's console state,
/// `refs_of` reads a strip list (both convert older files).
pub(crate) fn read_scene(
    sx: &Element,
    state_of: &mut dyn FnMut(&Element) -> Option<Element>,
    refs_of: &dyn Fn(&str) -> Vec<StripRef>,
) -> Scene {
    let defaults = Scene::default();
    let recall = Scope::read_attrs(sx, "scope", &defaults.recall_scope());
    let mut scene = Scene {
        name: sx.str_or("name", "").to_owned(),
        notes: sx.str_or("notes", "").to_owned(),
        scope: recall.sections,
        scope_strips: recall.strips.map(|s| refs_of(&refs_to_string(&s))),
        scope_dcas: recall.dcas,
        scope_mute_groups: recall.mute_groups,
        scope_fx: recall.fx,
        scope_console: recall.console,
        fade_seconds: sx.double_or("fade", 0.0).clamp(0.0, MAX_FADE_SECONDS),
        glide: sx.bool_or("glide", false),
        tag: clamp_scene_tag(sx.int_or("tag", 0)),
        skip: sx.bool_or("skip", false),
        link_next: sx.bool_or("link", false),
        midi: sx.str_or("midi", "").to_owned(),
        embedded: embedded_from_attr(sx.str_or("embedded", "")),
        state: state_of(sx),
        snippets: Vec::new(),
        item: None,
        origin: String::new(),
        file: Some(sx.str_or("file", "")).filter(|f| !f.is_empty()).map(PathBuf::from),
        number: sx.int_or("number", 0).clamp(0, crate::pro2_scenes::MAX_NUMBER),
        pro2_scope: sx.child("Pro2Scope").map(Pro2Scope::from_xml).unwrap_or_default(),
        pro2_events: Pro2SceneEvents::from_xml(sx.child("Pro2Events")),
        sq_filter: SqFilter::from_attr(sx.str_or("sqFilter", "")),
        surface: sx.str_or("surface", "").to_owned(),
    };
    if let Some(x) = sx.child("Item") {
        scene.item = SceneItem::read(x, state_of, refs_of);
        scene.origin = x.str_or("origin", "").to_owned();
    }
    if let Some(snippets) = sx.child("Snippets") {
        for nx in snippets.children_named("Snippet") {
            scene.snippets.push(read_snippet(nx, state_of, refs_of));
        }
    }
    scene
}

/// Reads a `<Snippet>` element (see [`read_scene`]).
pub(crate) fn read_snippet(
    nx: &Element,
    state_of: &mut dyn FnMut(&Element) -> Option<Element>,
    refs_of: &dyn Fn(&str) -> Vec<StripRef>,
) -> Snippet {
    let globals = Scope::read_attrs(nx, "sections", &Scope::strips(0, Vec::new()));
    Snippet {
        name: nx.str_or("name", "").to_owned(),
        sections: nx.int_or("sections", 0) as u32,
        strips: refs_of(nx.str_or("strips", "")),
        dcas: globals.dcas,
        mute_groups: globals.mute_groups,
        fx: globals.fx,
        console: globals.console,
        fire_with_scene: nx.bool_or("fireWithScene", false),
        recorded_parameters: usize::try_from(nx.int_or("pars", 0)).unwrap_or(0),
        state: state_of(nx),
    }
}

/// The console state of each scene of a show, taken out of the tree (None: the scene has none). Reading a scene
/// copies its state, and in a big show every scene holds a whole console, so a file load moves them over instead.
/// Empty for a file that isn't of the current layout: the states of an older show are converted as they are read.
fn take_scene_states(xml: &mut Element) -> Vec<Option<Element>> {
    if !xml.has_tag("LiveDAWShow") || xml.child("Console").is_none_or(legacy::is_legacy) {
        return Vec::new();
    }
    let Some(scenes) = xml.child_mut("Scenes") else {
        return Vec::new();
    };
    scenes
        .children_named_mut("Scene")
        .map(|scene| {
            let at = scene.children.iter().position(|n| matches!(n, Node::Element(e) if e.name == "State"))?;
            match scene.children.remove(at) {
                Node::Element(state) => Some(state),
                Node::Text(_) => None,
            }
        })
        .collect()
}

/// What [`read_show_scenes`] reads of a show file.
pub struct ShowScenes {
    pub name: String,
    /// The console the show is for (its profile's id; None: an older show, a WING's).
    pub profile: Option<String>,
    pub scenes: Vec<Scene>,
}

/// The name, console and scenes (console states included) of the show file at `path` (its
/// backup if the file can't be read), without opening it.
pub fn read_show_scenes(path: &Path) -> Result<ShowScenes, String> {
    let mut xml = read_show(path).or_else(|_| read_show(&backup_path(path)))?;
    if !xml.has_tag("LiveDAWShow") {
        return Err("Not a Sidecar show file".into());
    }
    if xml.int_or("version", 0) > SHOW_VERSION {
        return Err("This show was saved by a newer version of Sidecar".into());
    }
    if xml.child("Console").is_some_and(legacy::is_legacy) {
        return Err("A show from an older version of Sidecar: open it with OPEN SHOW in the menu".into());
    }
    let profile = xml.child("Console").and_then(|c| c.attr("profile")).map(str::to_owned);
    let states = take_scene_states(&mut xml);
    let mut scenes = Vec::new();
    if let Some(list) = xml.child("Scenes") {
        let mut state_of = |e: &Element| e.child("State").cloned();
        for sx in list.children_named("Scene") {
            scenes.push(read_scene(sx, &mut state_of, &|s: &str| refs_from_string(s)));
        }
    }
    for (scene, state) in scenes.iter_mut().zip(states) {
        scene.state = state;
    }
    Ok(ShowScenes { name: xml.str_or("name", "Untitled show").to_owned(), profile, scenes })
}

fn read_show(path: &Path) -> Result<Element, String> {
    let text = fs::read_to_string(path).map_err(|e| e.to_string())?;
    xml::parse(&text).map_err(|e| e.to_string())
}

pub fn backup_path(path: &Path) -> PathBuf {
    let mut name = path.file_name().map(|n| n.to_os_string()).unwrap_or_default();
    name.push(".bak");
    path.with_file_name(name)
}

/// Writes `text` to `path` via a verified temporary file in the same folder.
pub fn write_atomically(path: &Path, text: &str) -> Result<(), String> {
    let dir = path.parent().filter(|p| !p.as_os_str().is_empty()).unwrap_or(Path::new("."));
    let file_name = path.file_name().ok_or_else(|| format!("Invalid file name: {}", path.display()))?;

    // Nothing changed (an idle console's autosave): leave the file, its backup
    // and the disk alone. The old file is still cached, so comparing is cheap.
    if fs::read(path).is_ok_and(|old| old == text.as_bytes()) {
        return Ok(());
    }

    if path.is_file() {
        // Best effort: a failed backup must not prevent saving.
        let _ = fs::copy(path, backup_path(path));
    }

    let mut temp_name = std::ffi::OsString::from(".");
    temp_name.push(file_name);
    temp_name.push(format!(".{}.tmp", std::process::id()));
    let temp = dir.join(temp_name);

    let write = || -> std::io::Result<()> {
        let mut f = fs::File::create(&temp)?;
        f.write_all(text.as_bytes())?;
        f.sync_all()
    };
    if let Err(e) = write() {
        let _ = fs::remove_file(&temp);
        return Err(format!("Could not write {}: {e}", temp.display()));
    }

    // Verify what hit the disk before it replaces the real file.
    if read_show(&temp).is_err() {
        let _ = fs::remove_file(&temp);
        return Err("Verification of the saved show failed".into());
    }

    if let Err(e) = fs::rename(&temp, path) {
        let _ = fs::remove_file(&temp);
        return Err(format!("Could not replace {}: {e}", path.display()));
    }
    Ok(())
}
