//! A Midas PRO2's scene work on its Automation screen (Owner's Manual DOC02-DL2 Issue A, "OM",
//! pp.84-85, 161-173, troubleshooting pp.320-321): scene numbers with point scenes, EXPAND and
//! UNEXPAND, the Store Scene window's four ways to store, COPY, PASTE, DELETE, REORDER SCENES
//! and REHEARSAL, and the scopes the Recall Scope and Store Scope screens choose
//! (`pro2_scope`).
//!
//! Sidecar's show is a list of scenes in order; on a PRO2 each also has a scene number, in
//! hundredths here (`Scene::number`: 200 is scene 2.00, 210 point scene 2.10, 211 point scene
//! 2.11). Ten point scenes come under a scene and ten under each of those (p.165): EXPAND shows
//! a scene's empty ones (p.320: "expanding scene 10.00 will add point scenes 10.10, 10.20 etc.,
//! up to 10.90"). The cue list's rows are the scenes, the empty point scenes of expanded ones
//! and an empty scene after each scene whose next number is free ([`rows`]).
//!
//! Sidecar's readings, where the manual leaves it open: a scene stored by another console (or
//! a show from before) has no number and takes the next whole one after the scene before it
//! ([`numbers`]); "Insert before scene" (and PASTE onto a scene) takes the first free number
//! after the scene before it, coarsest first (2.10, then 2.11); PASTE onto an empty row stores
//! there; REORDER SCENES puts the chosen scenes, in the order chosen, where the first of them
//! was, and the numbers stay with the places; a stored scene becomes the current one, a pasted
//! one doesn't; the expanded scenes are saved with the show, the copied scene and rehearsal
//! mode aren't.

use crate::console::{self, section, ApplyResult, NoPlugins, PluginBridge};
use crate::pro2_events::Pro2Events;
use crate::pro2_scope::{apply_store_scope, Pro2Scope};
use crate::show::{Scene, Show};
use crate::xml::Element;
use livedaw_engine::{Engine, StripKind};
use std::collections::{BTreeMap, BTreeSet};
use std::sync::atomic::Ordering::Relaxed;

/// Scene 1.00.
pub const SCENE_STEP: i32 = 100;
/// Scene 9999.99, the highest number (p.165: four digits, two decimal places).
pub const MAX_NUMBER: i32 = 999_999;

/// What the PRO2's Automation and scope screens keep in a show.
#[derive(Clone, Debug, Default)]
pub struct Pro2Automation {
    /// The Recall Scope screen's selection: what the scenes stored from now on leave out of
    /// their recall.
    pub recall_scope: Pro2Scope,
    /// The Store Scope screen's: what a store leaves out of the scene.
    pub store_scope: Pro2Scope,
    /// The scenes and point scenes EXPAND opened, by number.
    pub expanded: Vec<i32>,
    /// COPY's scene, for PASTE (not saved).
    pub copied: Option<Scene>,
    /// REHEARSAL (p.173): LAST, NOW and NEXT pass over the skipped scenes (not saved).
    pub rehearsal: bool,
    /// The GLOBAL scene's events, the crossfade groups and what the events run (`pro2_events`).
    pub events: Pro2Events,
    /// Scene 0, the safe scene, was the last recalled ([`recall_safe`]; not saved).
    pub safe_scene: bool,
}

impl Pro2Automation {
    /// `<Pro2Automation expanded="210,1000">` with the scopes, or None when there is nothing to keep.
    pub fn to_xml(&self) -> Option<Element> {
        if self.recall_scope.is_empty() && self.store_scope.is_empty() && self.expanded.is_empty() && self.events.is_default() {
            return None;
        }
        let mut e = Element::new("Pro2Automation");
        if !self.expanded.is_empty() {
            e.set("expanded", self.expanded.iter().map(i32::to_string).collect::<Vec<_>>().join(","));
        }
        if !self.recall_scope.is_empty() {
            e.add(self.recall_scope.to_xml("RecallScope"));
        }
        if !self.store_scope.is_empty() {
            e.add(self.store_scope.to_xml("StoreScope"));
        }
        self.events.write_xml(&mut e);
        Some(e)
    }

    /// Reads [`Pro2Automation::to_xml`]'s element (None: a show without one).
    pub fn from_xml(e: Option<&Element>) -> Self {
        let Some(e) = e else { return Self::default() };
        let expanded = e
            .str_or("expanded", "")
            .split(',')
            .filter_map(|n| n.trim().parse().ok())
            .filter(|&n| (0..=MAX_NUMBER).contains(&n) && level(n) < 2)
            .collect();
        Self {
            recall_scope: e.child("RecallScope").map(Pro2Scope::from_xml).unwrap_or_default(),
            store_scope: e.child("StoreScope").map(Pro2Scope::from_xml).unwrap_or_default(),
            expanded,
            copied: None,
            rehearsal: false,
            events: Pro2Events::read_xml(Some(e)),
            safe_scene: false,
        }
    }
}

// ---- numbers -----------------------------------------------------------------------------

/// 0: a scene (2.00), 1: a point scene (2.10), 2: a point scene of a point scene (2.11).
pub fn level(number: i32) -> u32 {
    if number % 100 == 0 {
        0
    } else if number % 10 == 0 {
        1
    } else {
        2
    }
}

/// The point scenes under `number`: 2.10 to 2.90 under 2.00, 2.11 to 2.19 under 2.10, none
/// under 2.11.
pub fn children(number: i32) -> Vec<i32> {
    match level(number) {
        0 => (1..10).map(|k| number + 10 * k).collect(),
        1 => (1..10).map(|k| number + k).collect(),
        _ => Vec::new(),
    }
}

/// The scene or point scene `number` is under (None: a scene).
pub fn parent(number: i32) -> Option<i32> {
    match level(number) {
        0 => None,
        1 => Some(number / 100 * 100),
        _ => Some(number / 10 * 10),
    }
}

/// "2.10".
pub fn format(number: i32) -> String {
    format!("{}.{:02}", number / 100, number % 100)
}

/// The first free number after `after` and before `before`, the coarsest there is: a scene,
/// else a point scene, else one under a point scene.
pub fn free_between(after: i32, before: i32) -> Option<i32> {
    [100, 10, 1].into_iter().map(|step| (after.max(0) / step + 1) * step).find(|&n| n > after && n < before && n <= MAX_NUMBER)
}

/// Each scene's number: its own when it is above the one before's, else the next whole number
/// after it (a scene stored elsewhere, a show from before numbers). Scene 0 is the safe scene.
pub fn numbers(scenes: &[Scene]) -> Vec<i32> {
    let mut before = 0;
    scenes
        .iter()
        .map(|s| {
            let n = if s.number > before && s.number <= MAX_NUMBER { s.number } else { (before / SCENE_STEP + 1) * SCENE_STEP };
            before = n;
            n
        })
        .collect()
}

/// Writes each scene's number (see [`numbers`]), before a change that needs them.
fn fix_numbers(show: &mut Show) {
    for (i, n) in numbers(show.scenes()).into_iter().enumerate() {
        if let Some(s) = show.scene_mut(i as i32) {
            s.number = n;
        }
    }
}

/// A row of the cue list: a scene (its index) or an empty scene or point scene.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Row {
    pub number: i32,
    pub scene: Option<usize>,
}

/// The cue list's rows, in number order: the scenes, the empty point scenes of the expanded
/// ones (a scene with point scenes stored is expanded), and an empty scene after each scene
/// whose next number is free (1.00 in a show without scenes).
pub fn rows(show: &Show) -> Vec<Row> {
    let stored: BTreeMap<i32, usize> = numbers(show.scenes()).into_iter().enumerate().map(|(i, n)| (n, i)).collect();
    let mut shown: BTreeSet<i32> = stored.keys().copied().collect();
    for &n in stored.keys().filter(|&&n| level(n) == 0) {
        shown.insert(n + SCENE_STEP);
    }
    shown.insert(stored.keys().next_back().map_or(SCENE_STEP, |&n| (n / SCENE_STEP + 1) * SCENE_STEP));
    let mut expanded: BTreeSet<i32> = show.pro2.expanded.iter().copied().collect();
    for &n in stored.keys() {
        let mut p = parent(n);
        while let Some(x) = p {
            expanded.insert(x);
            p = parent(x);
        }
    }
    for lvl in 0..2 {
        for &e in expanded.iter().filter(|&&e| level(e) == lvl) {
            if shown.contains(&e) {
                shown.extend(children(e));
            }
        }
    }
    shown.into_iter().filter(|&n| n <= MAX_NUMBER).map(|n| Row { number: n, scene: stored.get(&n).copied() }).collect()
}

/// The number "Insert before scene" (and PASTE onto a scene) gives a scene put before row
/// `row`: free after the scene before it (None: there is none).
fn insert_number(show: &Show, rows: &[Row], row: usize) -> Option<i32> {
    let n = rows.get(row)?.number;
    let before = numbers(show.scenes()).into_iter().filter(|&m| m < n).max().unwrap_or(0);
    free_between(before, n)
}

/// Where a scene numbered `number` goes in the list.
fn index_for(show: &Show, number: i32) -> i32 {
    numbers(show.scenes()).into_iter().filter(|&m| m < number).count() as i32
}

// ---- the Store Scene window ----------------------------------------------------------------

/// The Store Scene window's options (pp.84-85), in its order.
pub mod store {
    /// "Insert before scene": between the highlighted row and the scene before it.
    pub const INSERT_BEFORE: i32 = 0;
    /// "Store to empty scene": into the highlighted row, if it is empty.
    pub const TO_EMPTY: i32 = 1;
    /// "Store to next scene": into the row after it, if that is empty.
    pub const TO_NEXT: i32 = 2;
    /// "Overwrite scene": over the highlighted scene.
    pub const OVERWRITE: i32 = 3;
}

/// The options the window offers for row `row`, bit `1 << option` each (p.85: "The options are
/// context-sensitive").
pub fn store_options(show: &Show, row: usize) -> i32 {
    let rows = rows(show);
    let Some(r) = rows.get(row) else { return 0 };
    let mut options = 0;
    if insert_number(show, &rows, row).is_some() {
        options |= 1 << store::INSERT_BEFORE;
    }
    if r.scene.is_none() {
        options |= 1 << store::TO_EMPTY;
    }
    if rows.get(row + 1).is_some_and(|n| n.scene.is_none()) {
        options |= 1 << store::TO_NEXT;
    }
    if r.scene.is_some_and(|i| show.scene(i as i32).is_some_and(|s| s.item.is_none())) {
        options |= 1 << store::OVERWRITE;
    }
    options
}

/// The console as a scene's state, with the Store Scope left out (`whole`: "Overwrite Safe
/// parameters?", p.170, takes everything) and the recall scope the scene gets: the Recall
/// Scope screen's, and what the store left out and the scene doesn't hold.
fn capture(
    show: &Show,
    engine: &Engine,
    bridge: &mut dyn PluginBridge,
    old: Option<&Scene>,
    whole: bool,
) -> (Element, Pro2Scope) {
    let mut state = console::capture(engine, section::ALL, None, bridge);
    let store_scope = if whole { Pro2Scope::default() } else { show.pro2.store_scope.clone() };
    let old = old.and_then(|s| Some((s.state.as_ref()?, &s.pro2_scope)));
    let unstored = apply_store_scope(&mut state, old, &store_scope);
    let mut scope = show.pro2.recall_scope.clone();
    scope.add(&unstored);
    (state, scope)
}

/// The Store Scene window's OK: the console stored by `option` ([`store`]) at row `row`, named
/// `name` with `notes`; it becomes the current scene. Its index, or why it couldn't.
#[allow(clippy::too_many_arguments)]
pub fn store(
    show: &mut Show,
    engine: &Engine,
    bridge: &mut dyn PluginBridge,
    row: usize,
    option: i32,
    name: &str,
    notes: &str,
    whole: bool,
) -> Result<i32, String> {
    let rows = rows(show);
    let r = *rows.get(row).ok_or("There is no such scene")?;
    let number = match option {
        store::INSERT_BEFORE => insert_number(show, &rows, row).ok_or("No scene number is free before this one")?,
        store::TO_EMPTY if r.scene.is_none() => r.number,
        store::TO_EMPTY => return Err("The scene isn't empty".into()),
        store::TO_NEXT => match rows.get(row + 1) {
            Some(next) if next.scene.is_none() => next.number,
            _ => return Err("The next scene isn't empty".into()),
        },
        store::OVERWRITE => {
            let index = r.scene.ok_or("The scene is empty")? as i32;
            let old = show.scene(index).filter(|s| s.item.is_none()).ok_or("The scene isn't a snapshot")?.clone();
            let (state, scope) = capture(show, engine, bridge, Some(&old), whole);
            fix_numbers(show);
            if let Some(scene) = show.scene_mut(index) {
                scene.state = Some(state);
                scene.pro2_scope = scope;
                scene.name = name.into();
                scene.notes = notes.into();
            }
            show.set_current_scene(index);
            show.share_linked(index);
            return Ok(index);
        }
        _ => return Err("No way to store chosen".into()),
    };
    let (state, scope) = capture(show, engine, bridge, None, whole);
    fix_numbers(show);
    let scene =
        Scene { name: name.into(), notes: notes.into(), number, state: Some(state), pro2_scope: scope, ..Scene::default() };
    let index = index_for(show, number);
    Ok(show.insert_current(scene, index))
}

// ---- copy, paste, delete, reorder, expand ---------------------------------------------------

/// COPY (p.169): the highlighted scene, for PASTE. False: the row is empty.
pub fn copy(show: &mut Show, row: usize) -> bool {
    let Some(i) = rows(show).get(row).and_then(|r| r.scene) else { return false };
    let Some(scene) = show.scene(i as i32) else { return false };
    show.pro2.copied = Some(Scene { file: None, ..scene.clone() });
    true
}

/// PASTE (p.169): the copied scene before the highlighted scene, or into the highlighted empty
/// row. The pasted scene's index, or why it couldn't.
pub fn paste(show: &mut Show, row: usize) -> Result<i32, String> {
    let copied = show.pro2.copied.clone().ok_or("No scene has been copied")?;
    let rows = rows(show);
    let r = *rows.get(row).ok_or("There is no such scene")?;
    let number = match r.scene {
        None => r.number,
        Some(_) => insert_number(show, &rows, row).ok_or("No scene number is free before this one")?,
    };
    fix_numbers(show);
    let index = index_for(show, number);
    Ok(show.insert_scene(Scene { number, ..copied }, index))
}

/// DELETE (p.169): not the scene last recalled (p.324: "you cannot delete the scene last
/// recalled to the control surface"). A deleted point scene's place stays open.
pub fn delete(show: &mut Show, index: i32) -> Result<(), String> {
    if show.scene(index).is_none() {
        return Err("There is no such scene".into());
    }
    if index == show.current_scene() {
        return Err("The scene last recalled can't be deleted".into());
    }
    fix_numbers(show);
    if let Some(p) = show.scene(index).and_then(|s| parent(s.number)) {
        if !show.pro2.expanded.contains(&p) {
            show.pro2.expanded.push(p);
        }
    }
    show.remove_scene(index);
    Ok(())
}

/// REORDER SCENES (p.170): the scenes `order` (indices, in the order they were picked) go, in
/// that order, where the first of them is; the others keep their order around them. The
/// numbers stay with the places. False: nothing to do.
pub fn reorder(show: &mut Show, order: &[usize]) -> bool {
    let n = show.num_scenes();
    let mut picked: Vec<usize> = Vec::new();
    for &i in order {
        if i < n && !picked.contains(&i) {
            picked.push(i);
        }
    }
    let Some(&first) = picked.first() else { return false };
    let places = numbers(show.scenes());
    let rest: Vec<usize> = (0..n).filter(|i| !picked.contains(i)).collect();
    let at = rest.iter().position(|&i| i > first).unwrap_or(rest.len());
    let mut wanted = rest[..at].to_vec();
    wanted.extend(&picked);
    wanted.extend(&rest[at..]);
    let mut now: Vec<usize> = (0..n).collect();
    for (to, scene) in wanted.into_iter().enumerate() {
        let Some(from) = now.iter().position(|&x| x == scene) else { continue };
        if from != to {
            show.move_scene(from as i32, to as i32);
            let x = now.remove(from);
            now.insert(to, x);
        }
    }
    for (i, number) in places.into_iter().enumerate() {
        if let Some(s) = show.scene_mut(i as i32) {
            s.number = number;
        }
    }
    true
}

/// EXPAND (p.167): the point scenes under row `row`'s scene shown. False: it can have none
/// (a point scene of a point scene).
pub fn expand(show: &mut Show, row: usize) -> bool {
    let Some(r) = rows(show).get(row).copied() else { return false };
    if level(r.number) >= 2 {
        return false;
    }
    if !show.pro2.expanded.contains(&r.number) {
        show.pro2.expanded.push(r.number);
    }
    true
}

/// UNEXPAND (p.167): the point scenes under row `row`'s scene closed, or, on a point scene with
/// none open, those of the scene it is under. Only when they are all empty (p.321).
pub fn unexpand(show: &mut Show, row: usize) -> Result<(), String> {
    let r = *rows(show).get(row).ok_or("There is no such scene")?;
    let open = |n: i32| show.pro2.expanded.contains(&n) || numbers(show.scenes()).into_iter().any(|m| parent(m) == Some(n));
    let target = match (open(r.number), parent(r.number)) {
        (true, _) => r.number,
        (false, Some(p)) => p,
        (false, None) => return Ok(()),
    };
    let under = |m: i32| {
        let mut p = parent(m);
        while let Some(x) = p {
            if x == target {
                return true;
            }
            p = parent(x);
        }
        false
    };
    if numbers(show.scenes()).into_iter().any(under) {
        return Err("Its point scenes aren't empty".into());
    }
    show.pro2.expanded.retain(|&e| e != target && !under(e));
    Ok(())
}

// ---- scene 0 ---------------------------------------------------------------------------------

/// Scene 0, the safe scene (p.165): "a safe state in which it is not passing any audio", whatever
/// the scopes, but not what the hardware safes keep. Every mute off, the gains (the stage box's
/// and the digital trims) at 0 dB, every level (the sends, the direct outputs) and fader at -oo
/// but the VCAs', at 0 dB. It can't be stored to, edited or deleted (p.324). Events, waiting or
/// running, stop. No scene is the current one after it.
///
/// Sidecar's readings: the rest of the console stays as it is (the manual lists only these); the
/// Normal (FOH) mode's patching and POPulation groups (p.210) aren't set, Sidecar's ports and
/// POPulation groups being its own; the step back (UNDO, where a console has one) is taken.
pub fn recall_safe(show: &mut Show, engine: &Engine, bridge: &mut dyn PluginBridge) -> ApplyResult {
    use livedaw_engine::pro2::OFF_DB;
    show.mark_recall_undo(engine, bridge);
    show.pro2.events.stop();
    let sections = section::PREAMP | section::SENDS | section::FADER;
    let mut state = console::capture(engine, sections, None, &mut NoPlugins);
    let off = crate::xml::fmt_f32(OFF_DB);
    for strip in state.children_named_mut("Strip") {
        if let Some(i) = strip.child_mut("In") {
            if i.has_attr("trim") {
                i.set("trim", 0);
            }
        }
        if let Some(f) = strip.child_mut("Fdr") {
            f.set("lvl", &off).set_bool("mute", false);
        }
        for list in ["Sends", "Mtx"] {
            if let Some(l) = strip.child_mut(list) {
                for x in l.children_named_mut("S").filter(|x| x.has_attr("lvl")) {
                    x.set("lvl", &off);
                }
            }
        }
        if let Some(p) = strip.child_mut("Pro2") {
            if p.has_attr("dir") {
                p.set("dir", &off).set_bool("dirMute", false);
            }
        }
    }
    if let Some(dcas) = state.child_mut("Dcas") {
        for x in dcas.children_named_mut("Dca") {
            x.set("lvl", 0).set_bool("mute", false);
        }
    }
    // The stage box's gains: those of the sources the inputs hear, but a MIC or AUTO safe one's.
    let kept = crate::pro2_safes::mic_sources(engine);
    let table = engine.sources();
    for kind in [StripKind::Channel, StripKind::Aux] {
        for s in engine.strips(kind).iter().filter(|s| !s.params.recall_safe.load(Relaxed)) {
            for port in [s.params.input_left.load(Relaxed), s.params.input_right.load(Relaxed)] {
                let Some(i) = livedaw_engine::sources::source_index(port).filter(|i| !kept.contains(i)) else { continue };
                if let Some(p) = table.params().get(i) {
                    p.gain_db.store(0.0);
                }
            }
        }
    }
    let result = console::apply(engine, &state, sections, None, true, None, &mut NoPlugins);
    show.clear_current_scene();
    show.pro2.safe_scene = true;
    result
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn numbers_have_two_levels_of_point_scenes() {
        assert_eq!((level(200), level(210), level(211)), (0, 1, 2));
        assert_eq!(children(1000), vec![1010, 1020, 1030, 1040, 1050, 1060, 1070, 1080, 1090]);
        assert_eq!(children(210)[0], 211);
        assert!(children(211).is_empty());
        assert_eq!((parent(211), parent(210), parent(200)), (Some(210), Some(200), None));
        assert_eq!(format(1010), "10.10");
        assert_eq!(format(5), "0.05");
        assert_eq!(free_between(200, 300), Some(210));
        assert_eq!(free_between(210, 300), Some(220));
        assert_eq!(free_between(210, 220), Some(211));
        assert_eq!(free_between(211, 212), None);
        assert_eq!(free_between(0, 100), Some(10));
        assert_eq!(free_between(300, 900), Some(400));
    }

    #[test]
    fn scenes_without_numbers_take_the_next_whole_one() {
        let scene = |number| Scene { number, ..Scene::default() };
        let scenes = [scene(0), scene(500), scene(510), scene(0), scene(300), scene(700)];
        assert_eq!(numbers(&scenes), vec![100, 500, 510, 600, 700, 800]);
    }
}
