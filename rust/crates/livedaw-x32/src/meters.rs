//! The X32's meter replies (`/meters`): linear levels (1.0 is full scale) and
//! gain reductions as gains (1.0 is none), in a blob of a little-endian count
//! and little-endian floats.
//!
//! Requests served: 0 (the METERS page: 32 channels, 8 aux in, 8 FX returns,
//! 16 buses, 6 matrices), 1 (32 channels, their gate and dynamics gain
//! reductions), 2 (16 buses, 6 matrices, L, R, M/C, then their dynamics gain
//! reductions), 6 (one strip: post trim, gate, dynamics, post fader) and 13
//! (32 channels, 8 aux in, 8 FX returns).
//!
//! The client takes a real console's replies to 0, 1 and 2 into the engine's
//! meters ([`apply`]), which nothing else writes while a console is in control.

use crate::map::{Console, Target};
use std::sync::atomic::Ordering::Relaxed;

/// Strips by meter id (0-71: channels, aux in, FX returns, buses, matrices, LR, M/C).
pub const STRIPS: usize = 72;

/// The levels of every strip at one moment.
#[derive(Clone, Debug)]
pub struct Levels {
    /// After trim and polarity (before the processing).
    pub pre: [f32; STRIPS],
    /// The output, left and right (mono strips: both the same).
    pub out: [[f32; 2]; STRIPS],
    /// Gate and dynamics gain reductions as gains.
    pub gate: [f32; STRIPS],
    pub dyn_: [f32; STRIPS],
}

impl Default for Levels {
    fn default() -> Self {
        Self { pre: [0.0; STRIPS], out: [[0.0; 2]; STRIPS], gate: [1.0; STRIPS], dyn_: [1.0; STRIPS] }
    }
}

fn gain(reduction_db: f32) -> f32 {
    if reduction_db.is_finite() {
        10f32.powf(-reduction_db.abs() / 20.0)
    } else {
        1.0
    }
}

impl Levels {
    /// Takes the strips' peaks since the last take (the engine's remote
    /// peaks: one reader).
    pub fn take(c: &Console) -> Levels {
        let mut l = Levels::default();
        for id in 0..STRIPS {
            let Some(s) = Target::of_meter_id(id).and_then(|t| c.strip(t)) else { continue };
            let [_, pre, out] = s.remote_peaks.take();
            l.pre[id] = pre[0].max(pre[1]);
            l.out[id] = out;
            l.gate[id] = gain(s.meters.gate_reduction_db.load());
            l.dyn_[id] = gain(s.meters.dyn_reduction_db.load());
        }
        l
    }

    fn out(&self, id: usize) -> f32 {
        self.out[id][0].max(self.out[id][1])
    }

    /// The values of meter request `id` with its parameters, if served.
    pub fn frame(&self, id: u32, params: &[i32]) -> Option<Vec<f32>> {
        let inputs = |l: &Levels| (0..48).map(|i| l.pre[i]).collect::<Vec<f32>>();
        Some(match id {
            0 => {
                let mut v = inputs(self);
                v.extend((48..70).map(|i| self.out(i)));
                v
            }
            1 => {
                let mut v: Vec<f32> = self.pre[..32].to_vec();
                v.extend_from_slice(&self.gate[..32]);
                v.extend_from_slice(&self.dyn_[..32]);
                v
            }
            2 => {
                let mut v: Vec<f32> = (48..70).map(|i| self.out(i)).collect();
                v.extend_from_slice(&self.out[70]);
                v.push(self.out(71));
                v.extend_from_slice(&self.dyn_[48..72]);
                v
            }
            6 => {
                let id = usize::try_from(*params.first()?).ok().filter(|&i| i < STRIPS)?;
                vec![self.pre[id], self.gate[id], self.dyn_[id], self.out(id)]
            }
            13 => inputs(self),
            _ => return None,
        })
    }
}

/// The parameters a request takes before its time factor.
pub fn param_count(id: u32) -> usize {
    match id {
        5 => 2,
        6 => 1,
        _ => 0,
    }
}

/// The meter requests the client keeps running on a real console: the METERS
/// page (every input, the buses and matrices), the channels' gate and dynamics
/// gain reductions, the mix bus page (LR, M/C and the outputs' reductions).
pub const CLIENT_REQUESTS: [u32; 3] = [0, 1, 2];

/// A reply blob's values: its count, then little-endian floats (as many as it holds).
pub fn unblob(b: &[u8]) -> Vec<f32> {
    let Some(count) = b.get(..4).map(|c| i32::from_le_bytes([c[0], c[1], c[2], c[3]])) else { return Vec::new() };
    let n = usize::try_from(count).unwrap_or(0).min((b.len() - 4) / 4);
    (0..n).map(|k| f32::from_le_bytes([b[4 + 4 * k], b[5 + 4 * k], b[6 + 4 * k], b[7 + 4 * k]])).collect()
}

/// A gain reduction sent as a gain (1.0 none) as the engine keeps it: dB, positive.
fn reduction_db(g: f32) -> f32 {
    if g.is_finite() && g > 1e-6 {
        (-20.0 * g.min(1.0).log10()).max(0.0)
    } else {
        0.0
    }
}

/// A level from the console: finite, 0 to +18 dBFS (8.0), as it allows.
fn level(x: f32) -> f32 {
    if x.is_finite() {
        x.clamp(0.0, 8.0)
    } else {
        0.0
    }
}

/// Meter request `id`'s values from a real console into the engine's meters
/// (peaks merged, "max since the last read"; reductions as the latest).
///
/// The console sends one level per strip: an input's (after trim, before the
/// fader) is its input, trim and pre-fader peak, and its output peak follows
/// the fader and mute; a bus's, matrix's or main's (its master, after the
/// fader) is all of them. The remote servers' peaks get the same.
pub fn apply(c: &Console, id: u32, v: &[f32]) {
    let strip = |m: usize| Target::of_meter_id(m).and_then(|t| c.strip(t));
    let put = |m: usize, l: f32, r: f32| {
        let Some(s) = strip(m) else { return };
        let (l, r) = (level(l), level(r));
        let out = if m < 48 {
            // Inputs: after the fader (the engine's, which mirrors the console's), unless muted.
            let g = if s.params.mute.load(Relaxed) { 0.0 } else { 10f32.powf(s.params.fader_db.load().min(10.0) / 20.0) };
            [l * g, r * g]
        } else {
            [l, r]
        };
        let m = &s.meters;
        for (ch, x) in [l, r].into_iter().enumerate() {
            m.input_peak[ch].fetch_max(x);
            m.trim_peak[ch].fetch_max(x);
            m.pfl_peak[ch].fetch_max(x);
            m.output_peak[ch].fetch_max(out[ch]);
            s.remote_peaks.input[ch].fetch_max(x);
            s.remote_peaks.pre[ch].fetch_max(x);
            s.remote_peaks.output[ch].fetch_max(out[ch]);
        }
    };
    let gate = |m: usize, g: f32| {
        if let Some(s) = strip(m) {
            let db = reduction_db(g);
            s.meters.gate_reduction_db.store(db);
            s.meters.gate_active.store(db > 3.0, Relaxed);
        }
    };
    let dynamics = |m: usize, g: f32| {
        if let Some(s) = strip(m) {
            let db = reduction_db(g);
            s.meters.dyn_reduction_db.store(db);
            s.meters.dyn_active.store(db > 0.5, Relaxed);
        }
    };
    match id {
        // 32 channels, 8 aux in, 8 FX returns, 16 buses, 6 matrices: meter ids 0-69.
        0 => v.iter().take(70).enumerate().for_each(|(m, &x)| put(m, x, x)),
        // 32 channels, their gate and dynamics reductions.
        1 => {
            for (k, &x) in v.iter().take(32).enumerate() {
                put(k, x, x);
            }
            v.iter().skip(32).take(32).enumerate().for_each(|(k, &g)| gate(k, g));
            v.iter().skip(64).take(32).enumerate().for_each(|(k, &g)| dynamics(k, g));
        }
        // 16 buses, 6 matrices, L, R, M/C; the 24 outputs' dynamics reductions.
        2 => {
            for (k, &x) in v.iter().take(22).enumerate() {
                put(48 + k, x, x);
            }
            if let (Some(&l), Some(&r)) = (v.get(22), v.get(23)) {
                put(70, l, r);
            }
            if let Some(&x) = v.get(24) {
                put(71, x, x);
            }
            v.iter().skip(25).take(24).enumerate().for_each(|(k, &g)| dynamics(48 + k, g));
        }
        _ => {}
    }
}

/// The client's end (or a lost console): the reductions it set back to none.
pub fn clear(c: &Console) {
    for m in 0..STRIPS {
        if let Some(s) = Target::of_meter_id(m).and_then(|t| c.strip(t)) {
            s.meters.gate_reduction_db.store(0.0);
            s.meters.dyn_reduction_db.store(0.0);
            s.meters.gate_active.store(false, Relaxed);
            s.meters.dyn_active.store(false, Relaxed);
        }
    }
}

/// The reply blob: the count, then the values (little-endian).
pub fn blob(values: &[f32]) -> Vec<u8> {
    let mut b = Vec::with_capacity(4 + 4 * values.len());
    b.extend_from_slice(&(values.len() as i32).to_le_bytes());
    for v in values {
        b.extend_from_slice(&v.to_le_bytes());
    }
    b
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn meter_sizes() {
        let l = Levels::default();
        for (id, n) in [(0, 70), (1, 96), (2, 49), (13, 48)] {
            assert_eq!(l.frame(id, &[]).unwrap().len(), n, "/meters/{id}");
        }
        assert_eq!(l.frame(6, &[71]).unwrap(), [0.0, 1.0, 1.0, 0.0], "no reduction is a gain of 1");
        assert!(l.frame(6, &[72]).is_none() && l.frame(6, &[]).is_none() && l.frame(3, &[]).is_none());
        assert_eq!(blob(&[1.0]), [1, 0, 0, 0, 0, 0, 0x80, 0x3f]);
        assert!((gain(-6.0) - 0.501).abs() < 1e-3);
    }

    #[test]
    fn blobs_and_reductions_back() {
        let v = [0.5, 0.25, 1.0];
        assert_eq!(unblob(&blob(&v)), v);
        // The document's /meters/6 reply (after its OSC blob size).
        let doc = [0x04, 0, 0, 0, 0xfd, 0x1d, 0x21, 0x37, 0xfd, 0xff, 0x7f, 0x3f, 0, 0, 0x80, 0x3f, 0x6e, 0xbb, 0xd5, 0x34];
        let got = unblob(&doc);
        assert_eq!(got.len(), 4);
        assert!(got[0] > 0.0 && got[0] < 1e-4 && (got[1] - 1.0).abs() < 1e-5 && got[2] == 1.0);
        assert!(unblob(&[9, 0, 0, 0, 0, 0, 0x80, 0x3f]).len() == 1, "a count past the end: what is there");
        assert!(unblob(&[1, 0]).is_empty() && unblob(&[0xff, 0xff, 0xff, 0xff, 0, 0, 0, 0]).is_empty());
        assert_eq!(reduction_db(1.0), 0.0);
        assert!((reduction_db(0.5) - 6.02).abs() < 0.01);
        assert_eq!(reduction_db(f32::NAN), 0.0);
        assert_eq!(reduction_db(0.0), 0.0, "nothing sent is no reduction");
        assert_eq!(level(f32::INFINITY), 0.0);
        assert_eq!(level(20.0), 8.0);
    }
}
