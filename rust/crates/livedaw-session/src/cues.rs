//! Cue lists (a dLive's Scenes > Cue List Editor, Firmware Reference Guide 7.5, laid out as the
//! newer firmware in the owner's photos has it): named lists of the show's scenes in any order, a
//! scene as often as wanted, with spacers between cues and cues indented under the one above. The
//! Scene Manager shows one in place of all the scenes (7.1); Next, Previous and Go then step
//! through it. Each cue can have a number and the Surface's recall ID (MIDI over TCP Protocol V2.0,
//! "Cue List Recall").
//!
//! An SQ's Cue List (Reference Guide V1.6.0, 11.1-11.2) is the show's first list: no spacers or
//! indents, its cues numbered to two decimal places and kept in their numbers' order. `number`
//! holds hundredths there (1.00 is 100): see the `sq_` functions.

use crate::xml::Element;

/// The most cue lists a show holds, and cues a list holds (Sidecar's limits; the guide gives none).
pub const MAX_CUE_LISTS: usize = 64;
pub const MAX_CUES: usize = 2000;
/// The Surface's recall IDs: 0 to 1999 (16 banks of program changes).
pub const MAX_RECALL_ID: i32 = 1999;
/// An SQ's cue numbers, in hundredths: 0.01 to 999.99 (Sidecar's range; the guide gives none).
pub const SQ_MIN_NUMBER: i32 = 1;
pub const SQ_MAX_NUMBER: i32 = 99_999;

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

    // ---- an SQ's Cue List (Reference Guide 11.1-11.2) ------------------------------------

    /// The number an SQ gives a cue added after cue `after` (-1: before the first), between its
    /// neighbours' without changing theirs (11.2): the next whole number if it fits, else the next
    /// tenth, else the next hundredth (Sidecar's reading: the guide doesn't say which). After the
    /// last cue, the next whole number (1.00 in an empty list). None: no number fits between.
    pub fn sq_number_after(&self, after: i32) -> Option<i32> {
        let n = self.cues.len() as i32;
        let after = after.clamp(-1, n - 1);
        let below = usize::try_from(after).ok().map_or(0, |i| self.cues[i].number);
        let above = usize::try_from(after + 1).ok().and_then(|i| self.cues.get(i)).map_or(SQ_MAX_NUMBER + 1, |c| c.number);
        [100, 10, 1].into_iter().map(|step| (below / step + 1) * step).find(|&v| v < above && v <= SQ_MAX_NUMBER)
    }

    /// Add (11.1's Add New, 11.2's Add): a cue of `scene` after cue `after` (-1, or any number
    /// in an empty list: the first), numbered by [`CueList::sq_number_after`]. Its index, or None
    /// when no number fits there or the list is full.
    pub fn sq_add(&mut self, after: i32, scene: i32) -> Option<usize> {
        if scene < 0 || self.cues.len() >= MAX_CUES {
            return None;
        }
        let after = if self.cues.is_empty() { -1 } else { after.clamp(-1, self.cues.len() as i32 - 1) };
        let number = self.sq_number_after(after)?;
        let at = (after + 1) as usize;
        self.cues.insert(at, Cue { number, ..Cue::of_scene(scene) });
        Some(at)
    }

    /// The numbers Renumber would give cues `first` to `last` (either order): `start`, then
    /// `increment` more each, all in hundredths. None when it can't (11.2: Apply greys out): a
    /// number past the range, an increment below 0.01 for more than one cue, or a clash or an
    /// overlap with a cue outside the range.
    fn sq_renumbered(&self, first: usize, last: usize, start: i32, increment: i32) -> Option<(usize, usize, Vec<i32>)> {
        let (first, last) = (first.min(last), first.max(last));
        if last >= self.cues.len() {
            return None;
        }
        let count = last - first + 1;
        if count > 1 && increment < 1 {
            return None;
        }
        let numbers: Vec<i32> = (0..count as i64)
            .map(|i| i64::from(start) + i * i64::from(increment.max(0)))
            .map(|v| v.min(i64::from(i32::MAX)) as i32)
            .collect();
        let (lo, hi) = (numbers[0], numbers[count - 1]);
        if lo < SQ_MIN_NUMBER || hi > SQ_MAX_NUMBER {
            return None;
        }
        let outside = self.cues.iter().enumerate().filter(|(i, _)| *i < first || *i > last);
        if outside.clone().any(|(_, c)| (lo..=hi).contains(&c.number)) {
            return None;
        }
        Some((first, last, numbers))
    }

    pub fn sq_can_renumber(&self, first: usize, last: usize, start: i32, increment: i32) -> bool {
        self.sq_renumbered(first, last, start, increment).is_some()
    }

    /// Renumber's Apply (11.2): cues `first` to `last` take `start`, `start + increment`...; the
    /// range moves to where its numbers put it (past the last cue, or between two others), so the
    /// list stays in order. False (nothing changes) when it can't.
    pub fn sq_renumber(&mut self, first: usize, last: usize, start: i32, increment: i32) -> bool {
        let Some((first, last, numbers)) = self.sq_renumbered(first, last, start, increment) else { return false };
        let mut range: Vec<Cue> = self.cues.drain(first..=last).collect();
        for (c, n) in range.iter_mut().zip(numbers) {
            c.number = n;
        }
        let lo = range[0].number;
        let at = self.cues.iter().position(|c| c.number > lo).unwrap_or(self.cues.len());
        self.cues.splice(at..at, range);
        true
    }

    /// An SQ cue number as its screens print it: "12.50".
    pub fn sq_number_text(number: i32) -> String {
        format!("{}.{:02}", number / 100, number % 100)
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

    fn numbers(l: &CueList) -> Vec<i32> {
        l.cues.iter().map(|c| c.number).collect()
    }

    #[test]
    fn an_sqs_cues_are_numbered_between_their_neighbours() {
        let mut l = CueList::default();
        assert_eq!(l.sq_add(5, 3), Some(0), "an empty list's first cue");
        assert_eq!(l.sq_add(0, 1), Some(1));
        assert_eq!(numbers(&l), vec![100, 200]);
        // Between 1.00 and 2.00: the next tenth, then the next hundredth.
        assert_eq!(l.sq_add(0, 2), Some(1));
        assert_eq!(l.sq_add(0, 2), Some(1));
        assert_eq!(numbers(&l), vec![100, 101, 110, 200]);
        // Before the first, after the last (the next whole number).
        assert_eq!(l.sq_add(-1, 0), Some(0));
        assert_eq!(l.cues[0].number, 10);
        l.cues[4].number = 250;
        assert_eq!(l.sq_add(4, 0), Some(5));
        assert_eq!(l.cues[5].number, 300);
        // No room between 1.00 and 1.01: nothing is added.
        assert_eq!(l.sq_add(1, 0), None);
        assert_eq!(l.cues.len(), 6);
        assert_eq!(CueList::sq_number_text(1250), "12.50");
        assert_eq!(CueList::sq_number_text(7), "0.07");
        assert_eq!(l.sq_add(0, -1), None, "a cue needs a scene");
    }

    #[test]
    fn an_sqs_renumber_keeps_the_list_in_order() {
        let mut l = CueList::default();
        for s in 0..5 {
            l.sq_add(s - 1, s);
        }
        assert_eq!(numbers(&l), vec![100, 200, 300, 400, 500]);
        // 2-3 as 1.10, 1.20: they fit between 1.00 and 4.00.
        assert!(l.sq_renumber(1, 2, 110, 10));
        assert_eq!(numbers(&l), vec![100, 110, 120, 400, 500]);
        // A clash or an overlap with a cue outside the range: Apply is greyed out.
        assert!(!l.sq_can_renumber(1, 2, 400, 100));
        assert!(!l.sq_can_renumber(1, 2, 90, 50), "1.00 lies inside 0.90 to 1.40");
        assert!(!l.sq_can_renumber(1, 2, 110, 0), "two cues can't share a number");
        assert!(!l.sq_can_renumber(0, 4, 99_990, 10), "past 999.99");
        assert!(!l.sq_renumber(1, 2, 400, 100));
        assert_eq!(numbers(&l), vec![100, 110, 120, 400, 500]);
        // Past the last cue: the range moves to the end (the last cue touched first works too).
        let scenes: Vec<i32> = l.cues.iter().map(|c| c.scene).collect();
        assert!(l.sq_renumber(2, 1, 1000, 100));
        assert_eq!(numbers(&l), vec![100, 400, 500, 1000, 1100]);
        assert_eq!(
            l.cues.iter().map(|c| c.scene).collect::<Vec<_>>(),
            vec![scenes[0], scenes[3], scenes[4], scenes[1], scenes[2]]
        );
        // Back between two others; the whole list renumbered.
        assert!(l.sq_renumber(3, 4, 200, 100));
        assert_eq!(numbers(&l), vec![100, 200, 300, 400, 500]);
        assert!(l.sq_renumber(0, 4, 10, 10));
        assert_eq!(numbers(&l), vec![10, 20, 30, 40, 50]);
        assert!(!l.sq_can_renumber(0, 9, 10, 10), "past the list");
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
