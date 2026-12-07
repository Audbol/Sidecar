//! What the automix and compact dumps carry (Sidecar's layouts: the guide gives
//! only the frames, V2 MAN pp.275, 285-287).
//!
//! * An automix memory's bytes (`A`): the moves' and the cues' counts (4
//!   bytes each), then each move (its time as a 64-bit float, strip, lane, its
//!   value as a 32-bit float) and each cue (time, kind, number, strip or
//!   0xFFFF), big-endian; in 1024-byte blocks, the last one padded.
//! * Compact (`a`, Compact Automix Bulk, V2 MAN p.202): the same counts, then
//!   each event's time as the microseconds since the one before and its
//!   numbers as variable-length integers (7 bits a byte, the last byte's high
//!   bit clear); a whole-number value as twice itself, else 1 and its float.
//! * A compact scene (`m`, Compact Scene Bulk): its title (16 bytes), then the
//!   scene's bytes as runs: a count byte (1-128: that many bytes follow as
//!   they are; 129-255: the next byte that many minus 127 times).

use livedaw_automix::{Cue, Mix, Move};

/// An automix block's data bytes.
pub const BLOCK: usize = 1024;

/// A cue's strip when it has none.
const NO_STRIP: u16 = 0xffff;

fn push_varint(out: &mut Vec<u8>, mut v: u64) {
    loop {
        let b = (v & 0x7f) as u8;
        v >>= 7;
        if v == 0 {
            out.push(b);
            return;
        }
        out.push(b | 0x80);
    }
}

struct Reader<'a> {
    d: &'a [u8],
    at: usize,
}

impl Reader<'_> {
    fn take<const N: usize>(&mut self) -> Option<[u8; N]> {
        let b = self.d.get(self.at..self.at + N)?.try_into().ok()?;
        self.at += N;
        Some(b)
    }

    fn u8(&mut self) -> Option<u8> {
        self.take::<1>().map(|b| b[0])
    }

    fn varint(&mut self) -> Option<u64> {
        let mut v = 0u64;
        for shift in (0..64).step_by(7) {
            let b = self.u8()?;
            v |= u64::from(b & 0x7f) << shift;
            if b & 0x80 == 0 {
                return Some(v);
            }
        }
        None
    }
}

/// An event's time: its bits, or (compact) the microseconds since `last`, which moves on.
fn put_time(out: &mut Vec<u8>, t: f64, last: &mut f64, compact: bool) {
    if compact {
        // From the event before (the mix keeps them in time order).
        let us = ((t - *last) * 1e6).round().max(0.0);
        push_varint(out, us as u64);
        *last += us / 1e6;
    } else {
        out.extend(t.to_bits().to_be_bytes());
    }
}

/// A mix as an automix memory's bytes; `compact` as Compact Automix Bulk's.
pub fn mix_to_bytes(mix: &Mix, compact: bool) -> Vec<u8> {
    let mut out = Vec::new();
    out.extend((mix.moves.len() as u32).to_be_bytes());
    out.extend((mix.cues.len() as u32).to_be_bytes());
    let mut last = 0.0f64;
    for m in &mix.moves {
        put_time(&mut out, m.t, &mut last, compact);
        if compact {
            push_varint(&mut out, m.strip as u64);
            push_varint(&mut out, m.lane as u64);
            let v = m.value;
            if v.fract() == 0.0 && (0.0..1e6).contains(&v) {
                push_varint(&mut out, v as u64 * 2);
            } else {
                out.push(1);
                out.extend(v.to_bits().to_be_bytes());
            }
        } else {
            out.extend([m.strip.min(255) as u8, m.lane.min(255) as u8]);
            out.extend(m.value.to_bits().to_be_bytes());
        }
    }
    last = 0.0;
    for q in &mix.cues {
        put_time(&mut out, q.t, &mut last, compact);
        let strip = q.strip.map_or(NO_STRIP, |s| s.min(0xfffe) as u16);
        out.push(q.kind);
        if compact {
            push_varint(&mut out, u64::from(q.number));
            push_varint(&mut out, u64::from(strip));
        } else {
            out.extend(q.number.to_be_bytes());
            out.extend(strip.to_be_bytes());
        }
    }
    out
}

/// A mix back from `mix_to_bytes` (padding after it ignored); None if it is cut short.
pub fn mix_of_bytes(d: &[u8], compact: bool) -> Option<Mix> {
    let mut r = Reader { d, at: 0 };
    let moves = u32::from_be_bytes(r.take()?) as usize;
    let cues = u32::from_be_bytes(r.take()?) as usize;
    // Every event takes at least 4 bytes (compact) or 13: a count past the data is a bad dump.
    if moves.saturating_add(cues).saturating_mul(4) > d.len() {
        return None;
    }
    let mut mix = Mix::default();
    let mut last = 0.0f64;
    for _ in 0..moves {
        let (t, strip, lane, value) = if compact {
            last += r.varint()? as f64 / 1e6;
            let (strip, lane) = (r.varint()? as usize, r.varint()? as usize);
            let v = r.varint()?;
            let value = if v == 1 { f32::from_bits(u32::from_be_bytes(r.take()?)) } else { (v / 2) as f32 };
            (last, strip, lane, value)
        } else {
            let t = f64::from_bits(u64::from_be_bytes(r.take()?));
            let [strip, lane] = r.take()?;
            (t, strip as usize, lane as usize, f32::from_bits(u32::from_be_bytes(r.take()?)))
        };
        if !t.is_finite() || !value.is_finite() {
            return None;
        }
        mix.moves.push(Move { t, strip, lane, value });
    }
    last = 0.0;
    for _ in 0..cues {
        let (t, kind, number, strip) = if compact {
            last += r.varint()? as f64 / 1e6;
            let kind = r.u8()?;
            (last, kind, r.varint()?.min(0xffff) as u16, r.varint()?.min(0xffff) as u16)
        } else {
            let t = f64::from_bits(u64::from_be_bytes(r.take()?));
            let kind = r.u8()?;
            (t, kind, u16::from_be_bytes(r.take()?), u16::from_be_bytes(r.take()?))
        };
        if !t.is_finite() {
            return None;
        }
        mix.cues.push(Cue { t, kind, number, strip: (strip != NO_STRIP).then_some(strip as usize) });
    }
    mix.sort();
    Some(mix)
}

/// A compact scene's data: the title, then the bytes as runs.
pub fn compact_scene(title: &str, data: &[u8]) -> Vec<u8> {
    let mut out: Vec<u8> = title.bytes().map(|b| if (0x20..0x7f).contains(&b) { b } else { b' ' }).take(16).collect();
    out.resize(16, b' ');
    let mut i = 0;
    let mut literal: Vec<u8> = Vec::new();
    let flush = |out: &mut Vec<u8>, literal: &mut Vec<u8>| {
        for chunk in literal.chunks(128) {
            out.push(chunk.len() as u8);
            out.extend_from_slice(chunk);
        }
        literal.clear();
    };
    while i < data.len() {
        let run = data[i..].iter().take(128).take_while(|&&b| b == data[i]).count();
        if run >= 3 {
            flush(&mut out, &mut literal);
            out.extend([127 + run as u8, data[i]]);
        } else {
            literal.extend_from_slice(&data[i..i + run]);
        }
        i += run;
    }
    flush(&mut out, &mut literal);
    out
}

/// A compact scene's title and bytes; None if the runs don't make `size` bytes.
pub fn expand_scene(d: &[u8], size: usize) -> Option<(String, Vec<u8>)> {
    let title = String::from_utf8_lossy(d.get(..16)?).trim_end().to_string();
    let mut out = Vec::with_capacity(size);
    let mut i = 16;
    while i < d.len() {
        let n = d[i] as usize;
        match n {
            1..=128 => out.extend_from_slice(d.get(i + 1..i + 1 + n)?),
            129..=255 => out.extend(std::iter::repeat(*d.get(i + 1)?).take(n - 127)),
            _ => return None,
        }
        i += if n <= 128 { 1 + n } else { 2 };
    }
    (out.len() == size).then_some((title, out))
}

#[cfg(test)]
mod tests {
    use super::*;

    fn mix() -> Mix {
        let mut m = Mix::default();
        for k in 0..200 {
            m.moves.push(Move { t: 1.5 + k as f64 * 0.033, strip: k % 39, lane: k % 29, value: (k % 128) as f32 });
        }
        m.moves.push(Move { t: 9.0, strip: 3, lane: 2, value: 16.5 });
        m.cues.push(Cue { t: 0.0, kind: 0, number: 12, strip: None });
        m.cues.push(Cue { t: 4.25, kind: 4, number: 63, strip: Some(5) });
        m.cues.push(Cue { t: 5.0, kind: 5, number: 0x1234, strip: Some(1003) });
        m.sort();
        m
    }

    #[test]
    fn a_mix_round_trips_both_ways() {
        let m = mix();
        let full = mix_to_bytes(&m, false);
        assert_eq!(mix_of_bytes(&full, false), Some(m.clone()), "exact");
        let mut padded = full.clone();
        padded.resize(full.len().div_ceil(BLOCK) * BLOCK, 0);
        assert_eq!(mix_of_bytes(&padded, false), Some(m.clone()), "the last block's padding");
        let compact = mix_to_bytes(&m, true);
        assert!(compact.len() * 2 < full.len(), "{} {}", compact.len(), full.len());
        let back = mix_of_bytes(&compact, true).unwrap();
        assert_eq!((back.moves.len(), back.cues.len()), (m.moves.len(), m.cues.len()));
        for (a, b) in back.moves.iter().zip(&m.moves) {
            assert!((a.t - b.t).abs() < 1e-5 && (a.strip, a.lane, a.value) == (b.strip, b.lane, b.value));
        }
        for (a, b) in back.cues.iter().zip(&m.cues) {
            assert!((a.t - b.t).abs() < 1e-5 && (a.kind, a.number, a.strip) == (b.kind, b.number, b.strip));
        }
        assert_eq!(mix_of_bytes(&full[..full.len() - 1], false), None, "cut short");
        assert_eq!(mix_of_bytes(&[0, 0, 0, 0, 0, 0, 0, 0], true), Some(Mix::default()));
    }

    #[test]
    fn a_compact_scene_round_trips() {
        let mut data = vec![0u8; 2016];
        for (i, b) in data.iter_mut().enumerate().step_by(7) {
            *b = (i % 251) as u8;
        }
        data[100..400].fill(9);
        let c = compact_scene("SONG", &data);
        assert!(c.len() < data.len());
        assert_eq!(expand_scene(&c, 2016), Some(("SONG".into(), data.clone())));
        assert_eq!(expand_scene(&c, 2015), None);
        let plain: Vec<u8> = (0..=255).collect();
        assert_eq!(expand_scene(&compact_scene("", &plain), 256).unwrap().1, plain);
    }
}
