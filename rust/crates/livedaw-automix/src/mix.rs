//! An automix's data: its moves (a lane's value at a time) and its cues (a
//! recall at a time), each in time order, and what the event editors do to
//! them (erase, copy, move, merge, trim).

/// One recorded move: strip `strip`'s lane `lane` set to `value` at `t` seconds.
#[derive(Clone, Copy, PartialEq, Debug)]
pub struct Move {
    pub t: f64,
    pub strip: usize,
    pub lane: usize,
    pub value: f32,
}

/// One recorded cue: a recall the host does at `t` seconds (a scene, a library
/// program onto `strip`); `kind` and `number` are the console's.
#[derive(Clone, Copy, PartialEq, Debug)]
pub struct Cue {
    pub t: f64,
    pub kind: u8,
    pub number: u16,
    pub strip: Option<usize>,
}

/// What an edit works on: the moves of a strip's lane, and the cues, it picks.
pub struct Which<'a> {
    pub moves: &'a dyn Fn(usize, usize) -> bool,
    pub cues: &'a dyn Fn(&Cue) -> bool,
}

/// An automix: its moves and its cues, each in time order.
#[derive(Clone, Debug, Default, PartialEq)]
pub struct Mix {
    pub moves: Vec<Move>,
    pub cues: Vec<Cue>,
}

/// Within `from` to `to`, both included (a frame's rounding aside).
fn within(t: f64, from: f64, to: f64) -> bool {
    t >= from - 1e-9 && t <= to + 1e-9
}

impl Mix {
    /// Its events, moves and cues.
    pub fn len(&self) -> usize {
        self.moves.len() + self.cues.len()
    }

    pub fn is_empty(&self) -> bool {
        self.moves.is_empty() && self.cues.is_empty()
    }

    /// Both lists in time order; events at one time keep their order.
    pub fn sort(&mut self) {
        self.moves.sort_by(|a, b| a.t.total_cmp(&b.t));
        self.cues.sort_by(|a, b| a.t.total_cmp(&b.t));
    }

    /// The value `strip`'s lane `lane` has at `t`: its last move at or before it.
    pub fn value_at(&self, strip: usize, lane: usize, t: f64) -> Option<f32> {
        self.moves.iter().take_while(|m| m.t <= t + 1e-9).filter(|m| m.strip == strip && m.lane == lane).last().map(|m| m.value)
    }

    /// The time of its last event (0 when empty).
    pub fn end(&self) -> f64 {
        let m = self.moves.last().map_or(0.0, |m| m.t);
        let c = self.cues.last().map_or(0.0, |c| c.t);
        m.max(c)
    }

    /// ERASE: the events `which` picks between `from` and `to` deleted.
    pub fn erase(&mut self, from: f64, to: f64, which: &Which) {
        self.moves.retain(|m| !(within(m.t, from, to) && (which.moves)(m.strip, m.lane)));
        self.cues.retain(|c| !(within(c.t, from, to) && (which.cues)(c)));
    }

    /// COPY, MOVE and MERGE: the events `which` picks between `from` and `to`
    /// (in `source`, or in this mix when None) put at `dest` on, a strip's moved
    /// to another with `strip_to` (from, to). `remove_source` deletes them where
    /// they were (MOVE); `overwrite` deletes what the destination had of the
    /// same lanes and cues over the same length (COPY, MOVE; not MERGE).
    #[allow(clippy::too_many_arguments)]
    pub fn copy(
        &mut self,
        source: Option<&Mix>,
        from: f64,
        to: f64,
        which: &Which,
        dest: f64,
        strip_to: Option<(usize, usize)>,
        remove_source: bool,
        overwrite: bool,
    ) {
        let (from, to) = (from.min(to), from.max(to));
        let shift = dest - from;
        let map = |s: usize| match strip_to {
            Some((a, b)) if s == a => b,
            _ => s,
        };
        // Which strip the destination's events came from (none: not one the copy writes).
        let back = |s: usize| match strip_to {
            Some((a, b)) if s == b => Some(a),
            Some((a, _)) if s == a => None,
            _ => Some(s),
        };
        let src = source.unwrap_or(self);
        let moves: Vec<Move> = src
            .moves
            .iter()
            .filter(|m| within(m.t, from, to) && (which.moves)(m.strip, m.lane))
            .map(|m| Move { t: m.t + shift, strip: map(m.strip), ..*m })
            .collect();
        let cues: Vec<Cue> = src
            .cues
            .iter()
            .filter(|c| within(c.t, from, to) && (which.cues)(c))
            .map(|c| Cue { t: c.t + shift, strip: c.strip.map(map), ..*c })
            .collect();
        if source.is_none() && remove_source {
            self.erase(from, to, which);
        }
        if overwrite {
            let (d0, d1) = (dest, dest + (to - from));
            self.moves.retain(|m| !(within(m.t, d0, d1) && back(m.strip).is_some_and(|s| (which.moves)(s, m.lane))));
            self.cues.retain(|c| {
                let mapped = match c.strip {
                    Some(s) => back(s).map(|s| Cue { strip: Some(s), ..*c }),
                    None => Some(*c),
                };
                !(within(c.t, d0, d1) && mapped.is_some_and(|c| (which.cues)(&c)))
            });
        }
        self.moves.extend(moves);
        self.cues.extend(cues);
        self.moves.retain(|m| m.t >= 0.0);
        self.cues.retain(|c| c.t >= 0.0);
        self.sort();
    }

    /// TRIM: the levels `which` picks moved by `adjust(lane, value, k)` between
    /// `from` and `to`, `k` rising from 0 to 1 over `fade_in` seconds after
    /// `from` and back to 0 over `fade_out` seconds before `to` (at `to` the
    /// level is its own again). Moves are added along the fades, every tenth of
    /// a second, so that they are heard; a lane with no move by `to` is left.
    pub fn trim(
        &mut self,
        from: f64,
        to: f64,
        which: &Which,
        fade_in: f64,
        fade_out: f64,
        adjust: &dyn Fn(usize, f32, f32) -> f32,
    ) {
        let (from, to) = (from.min(to), from.max(to));
        let mut lanes: Vec<(usize, usize)> =
            self.moves.iter().filter(|m| (which.moves)(m.strip, m.lane)).map(|m| (m.strip, m.lane)).collect();
        lanes.sort_unstable();
        lanes.dedup();
        let k_at = |t: f64| {
            let up = if fade_in > 0.0 { ((t - from) / fade_in).clamp(0.0, 1.0) } else { 1.0 };
            let down = if fade_out > 0.0 {
                ((to - t) / fade_out).clamp(0.0, 1.0)
            } else if t < to - 1e-9 {
                1.0
            } else {
                0.0
            };
            up.min(down) as f32
        };
        for (strip, lane) in lanes {
            let own: Vec<Move> = self.moves.iter().filter(|m| m.strip == strip && m.lane == lane).copied().collect();
            let value_at = |t: f64| own.iter().take_while(|m| m.t <= t + 1e-9).last().map(|m| m.value);
            if value_at(to).is_none() {
                continue;
            }
            let mut times = vec![from, to, (from + fade_in).min(to), (to - fade_out).max(from)];
            times.extend(own.iter().filter(|m| within(m.t, from, to)).map(|m| m.t));
            for (a, b) in [(from, (from + fade_in).min(to)), ((to - fade_out).max(from), to)] {
                let mut t = a;
                while t < b - 1e-9 {
                    times.push(t);
                    t += 0.1;
                }
            }
            times.sort_by(f64::total_cmp);
            times.dedup_by(|a, b| (*a - *b).abs() < 1e-6);
            let trimmed: Vec<Move> = times
                .iter()
                .filter_map(|&t| value_at(t).map(|v| Move { t, strip, lane, value: adjust(lane, v, k_at(t)) }))
                .collect();
            self.moves.retain(|m| !(m.strip == strip && m.lane == lane && within(m.t, from, to)));
            self.moves.extend(trimmed);
        }
        self.sort();
    }
}
