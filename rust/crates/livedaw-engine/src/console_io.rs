//! A console's own I/O beyond its strips and the output patch (the 01V's,
//! Owner's Manual pp.78, 117, 213; the X32's outputs):
//!
//! * delays on hardware outputs (the 01V's OMNI OUTs' own, after their
//!   selection; the X32's output signals'), up to [`OUTPUT_DELAYS`] outputs at
//!   a time, each up to [`OUTPUT_DELAY_MAX_MS`];
//! * hardware outputs turned over (the X32's output signals' INVERT), the
//!   first [`POLARITY_PORTS`], ramped through silence over a block when one
//!   turns;
//! * a stereo input pair summed straight into a main (its STEREO CASCADE IN:
//!   the coaxial input onto the stereo bus), ramped over a block when it
//!   switches;
//! * more sources for the monitor paths than their one SOURCE (its MONITOR
//!   SETUP plays several at once), each at the path's SOURCE level and gated
//!   by a solo as the SOURCE is;
//! * the monitor's own LISTEN (its MONITOR SETUP's PFL): the paths' SOURCE and
//!   extras taken before their faders.
//!
//! The console's crate sets it from its own state (through the console
//! text's hook); a reset clears it. None of it is in a `#[repr(C)]` struct:
//! the host reaches it through the console's own calls.

use crate::atomic::AtomicF32;
use crate::strip::Strip;
use livedaw_dsp::delay::DelayLine;
use livedaw_dsp::util::add_with_gain_ramp;
use std::cell::UnsafeCell;
use std::sync::atomic::{AtomicBool, AtomicI32, AtomicU64, Ordering::Relaxed};

/// How many hardware outputs can be delayed at once (the X32's 16 output
/// signals, some on more than one output).
pub const OUTPUT_DELAYS: usize = 24;
/// The longest output delay (the X32's 500 ms; the 01V keeps to its 300, p.117).
pub const OUTPUT_DELAY_MAX_MS: f32 = 500.0;
/// The hardware outputs that can be turned over (an X32's 176).
pub const POLARITY_PORTS: usize = 256;
const POLARITY_WORDS: usize = POLARITY_PORTS / 64;
/// How many sources the monitor paths take besides their SOURCE.
pub const MONITOR_EXTRAS: usize = 12;
/// The mains a cascade can feed.
pub const CASCADE_MAINS: usize = 4;

struct DelaySlot {
    /// The output it delays (-1: free).
    port: AtomicI32,
    ms: AtomicF32,
}

/// The audio thread's part of an output delay.
#[derive(Default)]
struct DelayAudio {
    line: DelayLine,
    /// The output the line last delayed: a slot moved to another starts silent.
    port: i32,
}

pub struct ConsoleIo {
    delays: [DelaySlot; OUTPUT_DELAYS],
    delay_audio: UnsafeCell<([DelayAudio; OUTPUT_DELAYS], f64)>,
    /// The cascade's first input port (-1: none; it takes this one and the next).
    pub cascade_port: AtomicI32,
    /// The main it feeds (0-based).
    pub cascade_main: AtomicI32,
    pub cascade_on: AtomicBool,
    /// Each main's last cascade gain (owned by its task).
    cascade_last: [UnsafeCell<f32>; CASCADE_MAINS],
    /// The outputs turned over, a bit each.
    inverted: [AtomicU64; POLARITY_WORDS],
    /// Those the audio thread last turned over (its own).
    inverted_last: UnsafeCell<[u64; POLARITY_WORDS]>,
    /// Monitor SOURCE indexes (`params::monitor_source_index`, or a port pair's), -1 none.
    pub monitor_sources: [AtomicI32; MONITOR_EXTRAS],
    /// Per monitor path, each extra's last (index, gain) (the audio thread's).
    monitor_last: UnsafeCell<[[(i32, f32); MONITOR_EXTRAS]; 2]>,
    /// The monitor paths' SOURCE and extras before their faders and mutes (PFL), not
    /// their outputs: a 01V's MONITOR SETUP LISTEN (Owner's Manual p.78).
    pub monitor_pfl: AtomicBool,
    /// Per monitor path, whether it played them pre-fader last block (the audio thread's).
    monitor_pfl_last: UnsafeCell<[bool; 2]>,
}

// SAFETY: `delay_audio`, `inverted_last`, `monitor_last` and `monitor_pfl_last` are the audio thread's single-threaded
// part's (prepare runs while it doesn't); each `cascade_last` cell is its main's task's;
// the rest is atomics.
unsafe impl Sync for ConsoleIo {}

impl Default for ConsoleIo {
    fn default() -> Self {
        ConsoleIo {
            delays: std::array::from_fn(|_| DelaySlot { port: AtomicI32::new(-1), ms: AtomicF32::new(0.0) }),
            delay_audio: UnsafeCell::new((std::array::from_fn(|_| DelayAudio { line: DelayLine::default(), port: -1 }), 48000.0)),
            cascade_port: AtomicI32::new(-1),
            cascade_main: AtomicI32::new(0),
            cascade_on: AtomicBool::new(false),
            cascade_last: std::array::from_fn(|_| UnsafeCell::new(0.0)),
            inverted: std::array::from_fn(|_| AtomicU64::new(0)),
            inverted_last: UnsafeCell::new([0; POLARITY_WORDS]),
            monitor_sources: std::array::from_fn(|_| AtomicI32::new(-1)),
            monitor_last: UnsafeCell::new([[(-1, 0.0); MONITOR_EXTRAS]; 2]),
            monitor_pfl: AtomicBool::new(false),
            monitor_pfl_last: UnsafeCell::new([false; 2]),
        }
    }
}

impl ConsoleIo {
    /// No output delays or outputs turned over, no cascade, no extra monitor
    /// sources (a reset).
    pub fn clear(&self) {
        for d in &self.delays {
            d.port.store(-1, Relaxed);
            d.ms.store(0.0);
        }
        for w in &self.inverted {
            w.store(0, Relaxed);
        }
        self.cascade_on.store(false, Relaxed);
        self.cascade_port.store(-1, Relaxed);
        self.cascade_main.store(0, Relaxed);
        self.set_monitor_sources(&[]);
        self.monitor_pfl.store(false, Relaxed);
    }

    /// Delays hardware output `port` by `ms` (clamped to [`OUTPUT_DELAY_MAX_MS`]);
    /// 0 or less takes its delay off. False if every slot is taken.
    pub fn set_output_delay(&self, port: i32, ms: f32) -> bool {
        if port < 0 {
            return false;
        }
        let ms = if ms.is_finite() { ms.min(OUTPUT_DELAY_MAX_MS) } else { 0.0 };
        if let Some(d) = self.delays.iter().find(|d| d.port.load(Relaxed) == port) {
            if ms > 0.0 {
                d.ms.store(ms);
            } else {
                d.port.store(-1, Relaxed);
                d.ms.store(0.0);
            }
            return true;
        }
        if ms <= 0.0 {
            return true;
        }
        let Some(d) = self.delays.iter().find(|d| d.port.load(Relaxed) < 0) else { return false };
        d.ms.store(ms);
        d.port.store(port, Relaxed);
        true
    }

    /// Output `port`'s delay in ms (0: none).
    pub fn output_delay(&self, port: i32) -> f32 {
        self.delays.iter().find(|d| port >= 0 && d.port.load(Relaxed) == port).map_or(0.0, |d| d.ms.load())
    }

    /// Turns hardware output `port` over, or back (ports past [`POLARITY_PORTS`]: neither).
    pub fn set_output_inverted(&self, port: i32, on: bool) {
        let Some(w) = usize::try_from(port).ok().and_then(|p| self.inverted.get(p / 64)) else { return };
        let bit = 1u64 << (port as usize % 64);
        if on {
            w.fetch_or(bit, Relaxed);
        } else {
            w.fetch_and(!bit, Relaxed);
        }
    }

    /// Output `port` is turned over.
    pub fn output_inverted(&self, port: i32) -> bool {
        usize::try_from(port)
            .ok()
            .and_then(|p| self.inverted.get(p / 64))
            .is_some_and(|w| w.load(Relaxed) >> (port as usize % 64) & 1 == 1)
    }

    /// The cascade: input ports `port` and `port + 1` (-1: none) into main `main`, on or off.
    pub fn set_cascade(&self, port: i32, main: usize, on: bool) {
        self.cascade_port.store(port.max(-1), Relaxed);
        self.cascade_main.store(main.min(CASCADE_MAINS - 1) as i32, Relaxed);
        self.cascade_on.store(on, Relaxed);
    }

    /// The extra monitor sources (the first [`MONITOR_EXTRAS`]; the rest none).
    pub fn set_monitor_sources(&self, sources: &[i32]) {
        for (i, s) in self.monitor_sources.iter().enumerate() {
            s.store(sources.get(i).copied().unwrap_or(-1).max(-1), Relaxed);
        }
    }

    /// # Safety
    /// Not while the audio thread runs.
    pub(crate) unsafe fn prepare(&self, sample_rate: f64) {
        let (lines, rate) = &mut *self.delay_audio.get();
        for d in lines.iter_mut() {
            d.line.prepare_samples(sample_rate, (OUTPUT_DELAY_MAX_MS as f64 * 0.001 * sample_rate).ceil() as usize);
            d.port = -1;
        }
        *rate = sample_rate;
        *self.inverted_last.get() = std::array::from_fn(|w| self.inverted[w].load(Relaxed));
        *self.monitor_last.get() = [[(-1, 0.0); MONITOR_EXTRAS]; 2];
        *self.monitor_pfl_last.get() = [self.monitor_pfl.load(Relaxed); 2];
        for c in &self.cascade_last {
            *c.get() = 0.0;
        }
    }

    /// Delays the hardware outputs that have a delay and turns over those
    /// turned over, in place.
    ///
    /// # Safety
    /// The audio thread's single-threaded part, after every output is written;
    /// `outs` are this block's output buffers (`n` samples each, or null).
    pub(crate) unsafe fn delay_outputs(&self, outs: &[*mut f32], n: usize) {
        self.invert_outputs(outs, n);
        let (lines, rate) = &mut *self.delay_audio.get();
        for (slot, audio) in self.delays.iter().zip(lines.iter_mut()) {
            let port = slot.port.load(Relaxed);
            if port != audio.port {
                audio.line.reset();
                audio.port = port;
            }
            let Some(&out) = usize::try_from(port).ok().and_then(|p| outs.get(p)) else { continue };
            if out.is_null() {
                continue;
            }
            let samples = (slot.ms.load() as f64 * 0.001 * *rate).round().max(0.0) as usize;
            let out = std::slice::from_raw_parts_mut(out, n);
            audio.line.process(&mut [out], samples);
        }
    }

    /// Turns over the outputs turned over; one that turns this block ramps
    /// from its old sign to its new one (through silence, not a click).
    ///
    /// # Safety
    /// As [`Self::delay_outputs`].
    unsafe fn invert_outputs(&self, outs: &[*mut f32], n: usize) {
        let last = &mut *self.inverted_last.get();
        for (w, word) in self.inverted.iter().enumerate() {
            let now = word.load(Relaxed);
            let mut any = now | last[w];
            while any != 0 {
                let b = any.trailing_zeros() as usize;
                any &= any - 1;
                let Some(&out) = outs.get(w * 64 + b) else { continue };
                if out.is_null() || n == 0 {
                    continue;
                }
                let out = std::slice::from_raw_parts_mut(out, n);
                let sign = |bits: u64| if bits >> b & 1 == 1 { -1.0f32 } else { 1.0 };
                let (from, to) = (sign(last[w]), sign(now));
                if from == to {
                    out.iter_mut().for_each(|x| *x = -*x);
                } else {
                    let step = (to - from) / n as f32;
                    for (k, x) in out.iter_mut().enumerate() {
                        *x *= from + step * (k + 1) as f32;
                    }
                }
            }
            last[w] = now;
        }
    }

    /// Adds the cascade to main `i`'s sum (`dst`), from the hardware inputs `hw`.
    ///
    /// # Safety
    /// `dst`'s task, after its sum and before it processes.
    pub(crate) unsafe fn add_cascade(&self, dst: &Strip, i: usize, hw: &[*const f32], n: usize) {
        let Some(last) = self.cascade_last.get(i) else { return };
        let last = &mut *last.get();
        let port = self.cascade_port.load(Relaxed);
        let on = self.cascade_on.load(Relaxed) && port >= 0 && self.cascade_main.load(Relaxed) == i as i32;
        let target = if on { 1.0 } else { 0.0 };
        if target == 0.0 && *last == 0.0 {
            return;
        }
        let d = dst.dsp_mut();
        for side in 0..2 {
            let p = usize::try_from(port).ok().and_then(|p| hw.get(p + side)).copied().unwrap_or(std::ptr::null());
            if !p.is_null() {
                add_with_gain_ramp(d.work_mut(side, n), std::slice::from_raw_parts(p, n), *last, target);
            }
        }
        *last = target;
    }

    /// Monitor path `path`'s extras' last (index, gain), to ramp from.
    ///
    /// # Safety
    /// The audio thread's single-threaded part (the monitor's).
    #[allow(clippy::mut_from_ref)]
    pub(crate) unsafe fn monitor_ramps(&self, path: usize) -> &mut [(i32, f32); MONITOR_EXTRAS] {
        &mut (*self.monitor_last.get())[path.min(1)]
    }

    /// Monitor path `path`'s LISTEN last block (true: pre-fader).
    ///
    /// # Safety
    /// As [`Self::monitor_ramps`].
    #[allow(clippy::mut_from_ref)]
    pub(crate) unsafe fn monitor_pfl_last(&self, path: usize) -> &mut bool {
        &mut (*self.monitor_pfl_last.get())[path.min(1)]
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn output_delays_take_free_slots_and_let_them_go() {
        let io = ConsoleIo::default();
        assert!(io.set_output_delay(2, 12.5));
        assert!(io.set_output_delay(3, 600.0));
        assert_eq!((io.output_delay(2), io.output_delay(3)), (12.5, OUTPUT_DELAY_MAX_MS));
        assert!(io.set_output_delay(2, 0.0));
        assert_eq!(io.output_delay(2), 0.0);
        for port in 10..10 + OUTPUT_DELAYS as i32 - 1 {
            assert!(io.set_output_delay(port, 1.0));
        }
        assert!(!io.set_output_delay(40, 1.0), "every slot taken");
        assert!(io.set_output_delay(40, 0.0), "nothing to take off");
        io.clear();
        assert_eq!(io.output_delay(3), 0.0);
        assert!(io.set_output_delay(40, 1.0));
    }

    #[test]
    fn a_delay_holds_an_output_back() {
        let io = ConsoleIo::default();
        unsafe { io.prepare(1000.0) }; // 1 ms a sample
        io.set_output_delay(1, 3.0);
        let mut a = vec![0.0f32; 8];
        let mut b = vec![0.0f32; 8];
        a[0] = 1.0;
        b[0] = 1.0;
        let outs = [a.as_mut_ptr(), b.as_mut_ptr()];
        unsafe { io.delay_outputs(&outs, 8) };
        assert_eq!(a[0], 1.0, "output 0 isn't delayed");
        assert_eq!(b.iter().position(|&x| x == 1.0), Some(3));
    }

    #[test]
    fn an_output_turns_over_through_silence_and_stays_over() {
        let io = ConsoleIo::default();
        unsafe { io.prepare(48000.0) };
        io.set_output_inverted(1, true);
        io.set_output_inverted(200, true);
        io.set_output_inverted(-1, true);
        io.set_output_inverted(POLARITY_PORTS as i32, true);
        assert!(io.output_inverted(1) && io.output_inverted(200) && !io.output_inverted(0));
        assert!(!io.output_inverted(-1) && !io.output_inverted(POLARITY_PORTS as i32));
        let run = |n: usize| {
            let (mut a, mut b) = (vec![0.5f32; n], vec![0.5f32; n]);
            let outs = [a.as_mut_ptr(), b.as_mut_ptr()];
            unsafe { io.delay_outputs(&outs, n) };
            (a, b)
        };
        // The block it turns in ramps from +0.5 to -0.5; the next is turned over.
        let (a, b) = run(4);
        assert_eq!(a, vec![0.5; 4], "output 0 isn't turned over");
        assert_eq!(b, vec![0.25, 0.0, -0.25, -0.5]);
        assert_eq!(run(3).1, vec![-0.5; 3]);
        io.set_output_inverted(1, false);
        assert_eq!(run(2).1, vec![0.0, 0.5]);
        assert_eq!(run(2).1, vec![0.5; 2]);
        // Ports past this block's outputs are left alone; a reset turns everything back.
        io.set_output_inverted(1, true);
        io.clear();
        assert!(!io.output_inverted(1) && !io.output_inverted(200));
        assert_eq!(run(2).1, vec![0.5; 2], "set and cleared between blocks: never turned");
    }
}
