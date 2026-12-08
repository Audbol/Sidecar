//! Stereo delay line for channel and output time alignment (up to 500 ms).

/// Delay units of the console: meters, feet, milliseconds, samples.
pub const DELAY_MODES: [&str; 4] = ["M", "FT", "MS", "SMP"];

/// Speed of sound used for distance-based delays (m/s, ~20 degrees C).
pub const SPEED_OF_SOUND: f32 = 343.0;

/// The speed the WING turns a strip delay's distance into time with: 0.3 m
/// per ms (its DIST range, 0.1 .. 150 m, is 1/3 .. 500 ms, and 0.1 m shows
/// as 0.3 ft, 0.3 ms and 16 samples at 48 kHz).
pub const DELAY_SPEED_OF_SOUND: f32 = 300.0;

/// Meters per foot.
pub const METERS_PER_FOOT: f32 = 0.3048;

/// The strip delay's range in meters (`/ch/n/in/set/dly`: DIST 0.1 .. 150 m).
pub const MIN_DELAY_M: f32 = 0.1;
pub const MAX_DELAY_M: f32 = 150.0;

/// The shortest strip delay, in samples: what the WING shows (and SAMPLES
/// starts at) for its 0.1 m minimum.
pub const MIN_DELAY_SAMPLES: f32 = 16.0;

/// Converts a strip delay `value` in `DELAY_MODES[mode]` units to milliseconds.
pub fn delay_to_ms(value: f32, mode: usize, sample_rate: f64) -> f32 {
    match mode {
        0 => value / DELAY_SPEED_OF_SOUND * 1000.0,
        1 => value * METERS_PER_FOOT / DELAY_SPEED_OF_SOUND * 1000.0,
        2 => value,
        _ => value / sample_rate as f32 * 1000.0,
    }
}

/// Converts `ms` to a strip delay in `DELAY_MODES[mode]` units (samples:
/// whole, from [`MIN_DELAY_SAMPLES`]).
pub fn ms_to_delay(ms: f32, mode: usize, sample_rate: f64) -> f32 {
    match mode {
        0 => ms * DELAY_SPEED_OF_SOUND / 1000.0,
        1 => ms * DELAY_SPEED_OF_SOUND / 1000.0 / METERS_PER_FOOT,
        2 => ms,
        _ => (ms * 0.001 * sample_rate as f32).round().max(MIN_DELAY_SAMPLES),
    }
}

/// The strip delay's range in `DELAY_MODES[mode]` units: 0.1 .. 150 m in
/// any unit; SAMPLES from 16 at every rate.
pub fn delay_range(mode: usize, sample_rate: f64) -> (f32, f32) {
    let unit = |m: f32| ms_to_delay(delay_to_ms(m, 0, sample_rate), mode, sample_rate);
    (unit(MIN_DELAY_M), unit(MAX_DELAY_M))
}

/// The samples a strip delay of `value` (`DELAY_MODES[mode]` units) delays
/// by: the nearest whole sample, at least [`MIN_DELAY_SAMPLES`].
pub fn delay_samples(value: f32, mode: usize, sample_rate: f64) -> usize {
    let ms = delay_to_ms(value, mode, sample_rate);
    let samples = if ms.is_finite() { (ms.max(0.0) * 0.001 * sample_rate as f32).round() } else { 0.0 };
    samples.max(MIN_DELAY_SAMPLES) as usize
}

pub const MAX_DELAY_MS: f32 = 500.0;

#[derive(Default)]
pub struct DelayLine {
    buf: [Vec<f32>; 2],
    pos: usize,
    delay: usize,
    /// Sides written last block: a side joining (mono to stereo) starts from silence,
    /// not from what it held when it last ran.
    channels: usize,
    /// Not run since `pause`: the line starts from silence again.
    paused: bool,
    /// The MIX and feedback the last block of [`Self::process_mix`] ended on.
    last_mix_fb: Option<(f32, f32)>,
}

/// `buf` as `len` zeros. A buffer of another size is replaced by a zeroed allocation, which the
/// system gives as fresh pages, not written until the line is used: most strips never delay, and
/// writing every strip's half-second of zeros dominated the time to build a console.
fn zeroed(buf: &mut Vec<f32>, len: usize) {
    if buf.len() == len {
        buf.fill(0.0);
    } else {
        *buf = vec![0.0; len];
    }
}

impl DelayLine {
    /// Allocates (message thread / device stopped).
    pub fn prepare(&mut self, sample_rate: f64) {
        let len = (MAX_DELAY_MS * 0.001 * sample_rate as f32) as usize + 1;
        for b in &mut self.buf {
            zeroed(b, len);
        }
        self.pos = 0;
        self.delay = 0;
    }

    pub fn reset(&mut self) {
        for b in &mut self.buf {
            b.fill(0.0);
        }
    }

    /// The delay was switched off: when it runs again it starts from silence, not from
    /// the audio it held then.
    pub fn pause(&mut self) {
        self.paused = true;
    }

    /// As [`Self::prepare`], with room for at least `samples` (a console whose
    /// longest delay is more than the 500 ms of [`MAX_DELAY_MS`] at some rate).
    pub fn prepare_samples(&mut self, sample_rate: f64, samples: usize) {
        let len = ((MAX_DELAY_MS * 0.001 * sample_rate as f32) as usize).max(samples) + 1;
        for b in &mut self.buf {
            zeroed(b, len);
        }
        self.pos = 0;
        self.delay = 0;
    }

    /// Delays `chans` in place by `samples` (clamped to the maximum).
    pub fn process(&mut self, chans: &mut [&mut [f32]], samples: usize) {
        self.process_sides(chans, [samples; 2]);
    }

    /// As [`Self::process`], each side by its own delay (a 01V's STEREO OUT, its left and
    /// right delayed apart: Owner's Manual p.91).
    pub fn process_sides(&mut self, chans: &mut [&mut [f32]], sides: [usize; 2]) {
        let len = self.buf[0].len();
        if len < 2 {
            return;
        }
        let sides = sides.map(|s| s.min(len - 1));
        self.delay = sides[0];
        let n = chans.iter().map(|c| c.len()).min().unwrap_or(0);
        let nc = chans.len().min(2);
        if self.paused {
            self.reset();
            self.paused = false;
        } else if nc > self.channels {
            for b in &mut self.buf[self.channels..nc] {
                b.fill(0.0);
            }
        }
        self.channels = nc;
        let start = self.pos;
        for (ch, data) in chans.iter_mut().enumerate().take(2) {
            let buf = &mut self.buf[ch];
            let samples = sides[ch];
            let mut w = start;
            let mut r = if start >= samples { start - samples } else { start + len - samples };
            for x in data[..n].iter_mut() {
                buf[w] = *x;
                *x = buf[r];
                w += 1;
                if w == len {
                    w = 0;
                }
                r += 1;
                if r == len {
                    r = 0;
                }
            }
        }
        self.pos = (start + n) % len;
    }

    /// As [`Self::process`], with a MIX and a feedback (a DM2000 Input Channel's delay,
    /// V2 Owner's Manual p.142): `d` the delayed signal, each side gives `(1 - |mix|) x +
    /// mix d` and the line takes `x + fb d`. `mix` (-1 .. 1: minus reverses the delayed
    /// signal) and `fb` (-0.99 .. 0.99) move from the last block's values over this one.
    /// The manual says only that MIX "sets the mix of dry and wet signals" and FB.GAIN "the
    /// amount of feedback": the sums are Sidecar's reading. At no delay there is nothing
    /// to feed back. `mix` 1 and `fb` 0, as on every other console, is [`Self::process`].
    pub fn process_mix(&mut self, chans: &mut [&mut [f32]], samples: usize, mix: f32, fb: f32) {
        self.process_mix_sides(chans, [samples; 2], mix, fb);
    }

    /// As [`Self::process_mix`], each side by its own delay (see [`Self::process_sides`]).
    pub fn process_mix_sides(&mut self, chans: &mut [&mut [f32]], sides: [usize; 2], mix: f32, fb: f32) {
        let mix = if mix.is_finite() { mix.clamp(-1.0, 1.0) } else { 1.0 };
        let fb = if fb.is_finite() { fb.clamp(-0.99, 0.99) } else { 0.0 };
        let (mix0, fb0) = self.last_mix_fb.unwrap_or((mix, fb));
        self.last_mix_fb = Some((mix, fb));
        if mix0 == 1.0 && mix == 1.0 && fb0 == 0.0 && fb == 0.0 {
            self.process_sides(chans, sides);
            return;
        }
        let len = self.buf[0].len();
        if len < 2 {
            return;
        }
        let sides = sides.map(|s| s.min(len - 1));
        self.delay = sides[0];
        let n = chans.iter().map(|c| c.len()).min().unwrap_or(0);
        let nc = chans.len().min(2);
        if self.paused {
            self.reset();
            self.paused = false;
        } else if nc > self.channels {
            for b in &mut self.buf[self.channels..nc] {
                b.fill(0.0);
            }
        }
        self.channels = nc;
        let start = self.pos;
        let step = 1.0 / n.max(1) as f32;
        for (ch, data) in chans.iter_mut().enumerate().take(2) {
            let buf = &mut self.buf[ch];
            let samples = sides[ch];
            let mut w = start;
            let mut r = if start >= samples { start - samples } else { start + len - samples };
            for (i, x) in data[..n].iter_mut().enumerate() {
                let t = (i + 1) as f32 * step;
                let (m, f) = (mix0 + (mix - mix0) * t, fb0 + (fb - fb0) * t);
                let dry = *x;
                let wet = if samples == 0 { dry } else { buf[r] };
                buf[w] = if samples == 0 { dry } else { dry + f * wet };
                *x = (1.0 - m.abs()) * dry + m * wet;
                w += 1;
                if w == len {
                    w = 0;
                }
                r += 1;
                if r == len {
                    r = 0;
                }
            }
        }
        self.pos = (start + n) % len;
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn delays_by_whole_samples() {
        let mut d = DelayLine::default();
        d.prepare(48000.0);
        let mut a: Vec<f32> = (0..100).map(|i| i as f32).collect();
        d.process(&mut [&mut a[..]], 10);
        assert_eq!(a[10], 0.0);
        assert_eq!(a[11], 1.0);
        assert_eq!(a[..10], [0.0; 10]);
        assert!((delay_to_ms(3.0, 0, 48000.0) - 10.0).abs() < 1e-3);
        assert!((delay_to_ms(480.0, 3, 48000.0) - 10.0).abs() < 1e-3);
    }

    #[test]
    fn a_side_joining_or_a_delay_switched_back_on_starts_from_silence() {
        let mut d = DelayLine::default();
        d.prepare(48000.0);
        let block = |v: f32| vec![v; 64];
        // Stereo, then mono for a while: the right side keeps its last audio.
        let (mut l, mut r) = (block(1.0), block(1.0));
        d.process(&mut [&mut l[..], &mut r[..]], 100);
        d.process(&mut [&mut block(1.0)[..], &mut block(1.0)[..]], 100);
        for _ in 0..10 {
            d.process(&mut [&mut block(2.0)[..]], 100);
        }
        let (mut l, mut r) = (block(3.0), block(3.0));
        d.process(&mut [&mut l[..], &mut r[..]], 100);
        assert_eq!(l[0], 2.0, "the left side runs on");
        assert_eq!(r[0], 0.0, "the right side doesn't play its old audio");

        // Switched off and on again: nothing from before.
        d.pause();
        let mut x = block(4.0);
        d.process(&mut [&mut x[..]], 10);
        assert_eq!(x[..10], [0.0; 10]);
        assert_eq!(x[10], 4.0);
    }

    /// Each side by its own delay: the left by 10 samples, the right by 25, with and
    /// without a MIX; a side past the line's length holds at its longest.
    #[test]
    fn the_sides_delay_apart() {
        for mix in [1.0, 0.5] {
            let mut d = DelayLine::default();
            d.prepare(48000.0);
            let (mut l, mut r) = (vec![0.0f32; 64], vec![0.0f32; 64]);
            l[0] = 1.0;
            r[0] = 1.0;
            d.process_mix_sides(&mut [&mut l[..], &mut r[..]], [10, 25], mix, 0.0);
            assert_eq!((l[10], l[25], r[10], r[25]), (mix, 0.0, 0.0, mix), "MIX {mix}");
        }
        let mut d = DelayLine::default();
        d.prepare(1000.0);
        let (mut l, mut r) = (vec![1.0f32; 4], vec![1.0f32; 4]);
        d.process_sides(&mut [&mut l[..], &mut r[..]], [0, 100_000]);
        assert_eq!((l[0], r[0]), (1.0, 0.0));
    }

    /// MIX and FB.GAIN: 100 % and 0 % is the plain delay; 0 % MIX the dry signal; a
    /// negative MIX reverses the delayed signal; feedback repeats it, each time by FB.
    #[test]
    fn mix_and_feedback() {
        let impulse = |mix: f32, fb: f32, samples: usize| {
            let mut d = DelayLine::default();
            d.prepare(48000.0);
            let mut x = vec![0.0f32; 64];
            x[0] = 1.0;
            d.process_mix(&mut [&mut x[..]], samples, mix, fb);
            x
        };
        let plain = impulse(1.0, 0.0, 10);
        assert_eq!((plain[0], plain[10]), (0.0, 1.0));
        let dry = impulse(0.0, 0.0, 10);
        assert_eq!((dry[0], dry[10]), (1.0, 0.0));
        let half = impulse(0.5, 0.0, 10);
        assert_eq!((half[0], half[10]), (0.5, 0.5));
        let reversed = impulse(-1.0, 0.0, 10);
        assert_eq!((reversed[0], reversed[10]), (0.0, -1.0));
        // Feedback: the repeats every 10 samples, each FB times the last.
        let echo = impulse(1.0, 0.5, 10);
        assert_eq!((echo[10], echo[20], echo[30], echo[15]), (1.0, 0.5, 0.25, 0.0));
        let inverted = impulse(1.0, -0.5, 10);
        assert_eq!((inverted[20], inverted[30]), (-0.5, 0.25));
        // Clamped to the ranges; no delay, nothing fed back.
        let held = impulse(1.0, 5.0, 10);
        assert!((held[20] - 0.99).abs() < 1e-6);
        let none = impulse(1.0, 0.5, 0);
        assert_eq!((none[0], none[1]), (1.0, 0.0));
    }

    /// A change of MIX moves over a block, not in a step; back at 100 % and 0 % the line
    /// runs as a plain delay again.
    #[test]
    fn mix_changes_ramp() {
        let mut d = DelayLine::default();
        d.prepare(48000.0);
        let mut x = vec![1.0f32; 100];
        d.process_mix(&mut [&mut x[..]], 0, 1.0, 0.0);
        let mut x = vec![1.0f32; 100];
        d.process_mix(&mut [&mut x[..]], 0, -1.0, 0.0);
        assert!(x[0] > 0.9 && x[99] < -0.99, "{} .. {}", x[0], x[99]);
        assert!(x.windows(2).all(|w| w[1] <= w[0]));
        let mut x = vec![1.0f32; 100];
        d.process_mix(&mut [&mut x[..]], 0, 1.0, 0.0);
        let mut y = vec![1.0f32; 100];
        d.process_mix(&mut [&mut y[..]], 0, 1.0, 0.0);
        assert_eq!(y, vec![1.0f32; 100]);
    }

    /// As the WING's DELAY panel: 0.1 m reads 0.3 ft, 0.3 ms and 16 samples
    /// at 48 kHz, and delays by 16 samples; 150 m is 500 ms.
    #[test]
    fn units_convert_as_on_the_wing() {
        let sr = 48000.0;
        let ms = delay_to_ms(0.1, 0, sr);
        assert!((ms_to_delay(ms, 1, sr) - 0.328).abs() < 1e-3, "feet");
        assert!((ms - 0.3333).abs() < 1e-3, "ms");
        assert_eq!(ms_to_delay(ms, 3, sr), 16.0, "samples");
        assert_eq!(delay_samples(0.1, 0, sr), 16);
        assert!((delay_to_ms(150.0, 0, sr) - 500.0).abs() < 1e-3);
        assert_eq!(delay_samples(150.0, 0, sr), 24000);
        assert_eq!(delay_samples(10.0, 2, sr), 480);
        assert_eq!(delay_samples(1.0, 1, sr), 49); // 1 ft = 1.016 ms
                                                   // Twice the rate, twice the samples; the 16-sample minimum at every rate.
        assert_eq!(delay_samples(0.1, 0, 96000.0), 32);
        assert_eq!(delay_samples(0.1, 0, 44100.0), 16);
        assert_eq!(ms_to_delay(delay_to_ms(0.1, 0, 44100.0), 3, 44100.0), 16.0);
        assert_eq!(delay_samples(3.0, 3, sr), 16, "SAMPLES starts at 16");
        assert_eq!(delay_samples(f32::NAN, 0, sr), 16);
        // The range in every unit.
        let (lo, hi) = delay_range(3, sr);
        assert_eq!((lo, hi), (16.0, 24000.0));
        let (lo, hi) = delay_range(2, sr);
        assert!((lo - 0.3333).abs() < 1e-3 && (hi - 500.0).abs() < 1e-3);
        let (lo, hi) = delay_range(0, sr);
        assert!((lo - 0.1).abs() < 1e-5 && (hi - 150.0).abs() < 1e-3);
    }
}
