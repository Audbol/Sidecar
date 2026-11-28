//! Cue lists (a dLive's Scenes > Cue List Editor, Firmware Reference Guide 7.5, laid out as the
//! newer firmware in the owner's photos has it): named lists of the show's scenes in any order, a
//! scene as often as wanted, with spacers between cues and cues indented under the one above. The
//! Scene Manager shows one in place of all the scenes (7.1); Next, Previous and Go then step
//! through it. Each cue can have a number and the Surface's recall ID (MIDI over TCP Protocol V2.0,
//! "Cue List Recall").

use crate::xml::Element;

/// The most cue lists a show holds, and cues a list holds (Sidecar's limits; the guide gives none).
pub const MAX_CUE_LISTS: usize = 64;
pub const MAX_CUES: usize = 2000;
/// The Surface's recall IDs: 0 to 1999 (16 banks of program changes).
pub const MAX_RECALL_ID: i32 = 1999;

/// One line of a cue list: a scene, or a spacer between cues.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Cue {
    /// The scene it recalls (an index into the show's scenes; it follows moves); -1: a spacer.
    pub scene: i32,
    /// Indented under the cue above it.
    pub indent: bool,
    /// Its cue number (Renumber, Auto Number); 0: none.
    pub number: i32,
    /// The Surface's recall ID for it (0 to 1999); -1: none.
    pub recall_id: i32,
}

impl Cue {
    pub fn of_scene(scene: i32) -> Self {
        Self { scene, indent: false, number: 0, recall_id: -1 }
    }

    pub fn spacer() -> Self {
        Self::of_scene(-1)
    }

    pub fn is_spacer(&self) -> bool {
        self.scene < 0
    }
}

/// A named cue list.
#[derive(Clone, Debug, Default, PartialEq, Eq)]
pub struct CueList {
    pub name: String,
    pub cues: Vec<Cue>,
}

impl CueList {
    /// Kept within what a show of `num_scenes` scenes can hold: cues of scenes it doesn't have
    /// drop out, numbers aren't negative, recall IDs are 0 to 1999 or none.
    pub fn sanitised(mut self, num_scenes: usize) -> Self {
        let n = i32::try_from(num_scenes).unwrap_or(i32::MAX);
        self.cues.retain(|c| c.scene < n);
        self.cues.truncate(MAX_CUES);
        for c in &mut self.cues {
            c.scene = c.scene.max(-1);
            c.number = c.number.max(0);
            if !(0..=MAX_RECALL_ID).contains(&c.recall_id) {
                c.recall_id = -1;
            }
        }
        self
    }

    /// The cue `delta` cues on from `from` (spacers passed over), or None past either end.
    pub fn step(&self, from: i32, delta: i32) -> Option<usize> {
        let dir = delta.signum();
        if dir == 0 {
            return usize::try_from(from).ok().filter(|&i| self.cues.get(i).is_some_and(|c| !c.is_spacer()));
        }
        let mut at = from;
        let mut left = delta.abs();
        while left > 0 {
            at += dir;
            let cue = self.cues.get(usize::try_from(at).ok()?)?;
            if !cue.is_spacer() {
                left -= 1;
            }
        }
        usize::try_from(at).ok()
    }

    /// The first cue (not a spacer), if any.
    pub fn first(&self) -> Option<usize> {
        self.step(-1, 1)
    }

    /// Renumber: the cues (not the spacers) numbered 1, 2, 3... in order.
    pub fn renumber(&mut self) {
        let mut number = 0;
        for c in self.cues.iter_mut().filter(|c| !c.is_spacer()) {
            number += 1;
            c.number = number;
        }
    }

    /// The cue with the Surface's recall ID `id`, if one has it.
    pub fn find_recall_id(&self, id: i32) -> Option<usize> {
        self.cues.iter().position(|c| !c.is_spacer() && c.recall_id == id && id >= 0)
    }

    pub fn to_xml(&self) -> Element {
        let mut e = Element::new("CueList");
        e.set("name", &self.name);
        for c in &self.cues {
            let x = e.add_new("Cue");
            if c.is_spacer() {
                x.set_bool("spacer", true);
                continue;
            }
            x.set("scene", c.scene);
            if c.indent {
                x.set_bool("indent", true);
            }
            if c.number > 0 {
                x.set("number", c.number);
            }
            if c.recall_id >= 0 {
                x.set("id", c.recall_id);
            }
        }
        e
    }

    pub fn from_xml(e: &Element, num_scenes: usize) -> Self {
        let cues = e
            .children_named("Cue")
            .map(|x| Cue {
                scene: if x.bool_or("spacer", false) { -1 } else { x.int_or("scene", -1) },
                indent: x.bool_or("indent", false),
                number: x.int_or("number", 0),
                recall_id: x.int_or("id", -1),
            })
            .collect();
        CueList { name: e.str_or("name", "Cue List").to_owned(), cues }.sanitised(num_scenes)
    }
}

/// After the show's scenes changed: each cue's scene through `map` (None: that scene is gone, and
/// its cues with it). Spacers stay.
pub fn remap(lists: &mut [CueList], map: impl Fn(i32) -> Option<i32>) {
    for list in lists {
        list.cues = list
            .cues
            .iter()
            .filter_map(|c| if c.is_spacer() { Some(*c) } else { map(c.scene).map(|scene| Cue { scene, ..*c }) })
            .collect();
    }
}

/// The show's cue lists as a `<CueLists>` element (None: it has none).
pub fn lists_to_xml(lists: &[CueList]) -> Option<Element> {
    if lists.is_empty() {
        return None;
    }
    let mut e = Element::new("CueLists");
    for l in lists {
        e.add(l.to_xml());
    }
    Some(e)
}

pub fn lists_from_xml(e: Option<&Element>, num_scenes: usize) -> Vec<CueList> {
    e.map_or_else(Vec::new, |e| {
        e.children_named("CueList").take(MAX_CUE_LISTS).map(|l| CueList::from_xml(l, num_scenes)).collect()
    })
}

#[cfg(test)]
mod tests {
    use super::*;

    fn list(scenes: &[i32]) -> CueList {
        CueList { name: "Show".into(), cues: scenes.iter().map(|&s| Cue::of_scene(s)).collect() }
    }

    #[test]
    fn steps_pass_over_spacers_and_stop_at_the_ends() {
        let l = list(&[4, -1, 2, 4, -1]);
        assert_eq!(l.first(), Some(0));
        assert_eq!(l.step(0, 1), Some(2));
        assert_eq!(l.step(2, 1), Some(3));
        assert_eq!(l.step(3, 1), None);
        assert_eq!(l.step(3, -2), Some(0));
        assert_eq!(l.step(1, 0), None, "a spacer is no cue");
        assert_eq!(list(&[-1, -1]).first(), None);
    }

    #[test]
    fn renumbering_skips_spacers_and_xml_round_trips() {
        let mut l = list(&[1, -1, 0, 1]);
        l.renumber();
        assert_eq!(l.cues.iter().map(|c| c.number).collect::<Vec<_>>(), vec![1, 0, 2, 3]);
        l.cues[2].indent = true;
        l.cues[3].recall_id = 1999;
        let back = CueList::from_xml(&l.to_xml(), 2);
        assert_eq!(back, l);
        assert_eq!(back.find_recall_id(1999), Some(3));
        // A show with fewer scenes: the cues of scenes it lacks drop out.
        assert_eq!(CueList::from_xml(&l.to_xml(), 1).cues.len(), 2);
    }

    #[test]
    fn cues_follow_their_scenes() {
        let mut lists = vec![list(&[0, 2, -1, 2, 3])];
        // Scene 2 removed: its cues go, the later scenes close up.
        remap(&mut lists, |s| match s {
            2 => None,
            s if s > 2 => Some(s - 1),
            s => Some(s),
        });
        assert_eq!(lists[0].cues.iter().map(|c| c.scene).collect::<Vec<_>>(), vec![0, -1, 2]);
    }
}
