//! What only a Midas PRO2 has (Owner's Manual DOC02-DL2 Issue A, "OM", pages as
//! printed): the aux sends' three mix modes, stereo-linked mixes, MCA groups, the input
//! channels' direct outputs and SIS panning; its two solo buses and monitor outputs with
//! their headphones, SIP and the signal generator. The summing that uses them is in
//! `engine.rs` (`pro2_bus_feed`, `pro2_direct_out`, `sum_main`, `build_monitor_pro2`).
//!
//! Clean-room: from the manual's words only. What it doesn't say, and is Sidecar's
//! reading, is said where it is used.

use crate::atomic::AtomicF32;
use crate::engine::Engine;
use crate::oscillator::{ConsoleOscillator, OSC_BUSES, OSC_MAINS, OSC_MATRICES};
use crate::params::{EngineControls, StripKind, StripParams, MAX_DCAS};
use crate::ports::pro2_ports;
use crate::profile::{pro2, Profile, ProfileSpec};
use crate::strip::Strip;
use crate::talk::TalkParams;
use livedaw_dsp::generator::generator_mode;
use livedaw_dsp::util::{add_with_gain_ramp, db_to_gain};
use std::sync::atomic::{AtomicBool, AtomicI32, AtomicU8, Ordering::Relaxed};

/// An aux send's mix mode (OM pp.77, 260): MODE cycles mix, group, mix minus.
pub mod mix_mode {
    /// A mix: ON, PRE and a level per input.
    pub const MIX: i32 = 0;
    /// A group: ON alone, the level the input's fader (and, stereo, its pan).
    pub const GROUP: i32 = 1;
    /// Mix minus: as a group, but every input is routed until its switch (minus) takes it out.
    pub const MIX_MINUS: i32 = 2;
}

/// The direct output's tap-off point (OM pp.249, 341), in the MODE switch's order.
pub mod direct_mode {
    /// "Post-fade and mute".
    pub const POST_FADE: i32 = 0;
    /// "Pre-mute, pre-processing": after the input's gain, before its filters.
    pub const PRE_PROCESSING: i32 = 1;
    /// "Pre-mute, post-processing": where PFL listens.
    pub const POST_PROCESSING: i32 = 2;
}

/// A strip's channel safes but AUTO (OM pp.174-175, Appendix H pp.385-430), bits of
/// [`Pro2StripParams::safes`]: what of the strip a scene recall leaves as it is. AUTO
/// (everything) is the strip's recall safe (`StripParams::recall_safe`). Which settings
/// each keeps is the session's (`livedaw_session::pro2_safes`).
pub mod safe {
    /// EQ: the EQ, the filters and (inputs) the C/O order.
    pub const EQ: i32 = 1 << 0;
    /// DYN: the gate and the compressor (aux returns have none).
    pub const DYN: i32 = 1 << 1;
    /// MIC: inputs' gain, 48V, trim, phase, delay, insert and direct output; outputs'
    /// insert and direct input.
    pub const MIC: i32 = 1 << 2;
    /// MUTE: the mute (and an input's direct output's).
    pub const MUTE: i32 = 1 << 3;
    /// FADER: the fader, ST and MON, SIS and the pan; outputs' trim, delay and mode too.
    pub const FADER: i32 = 1 << 4;
    /// All five.
    pub const ALL: i32 = EQ | DYN | MIC | MUTE | FADER;
    /// A VCA's: MUTE and FADER (OM p.174), [`Pro2Controls::vca_safes`].
    pub const VCA: i32 = MUTE | FADER;
}

/// A strip's input switches, bits of [`Pro2StripParams::flags`]; part of a scene, kept by
/// the MIC safe (OM Appendix H pp.393, 398, 404).
pub mod flag {
    /// The 30 Hz filter (OM pp.70, 246): a 12 dB/oct high pass at 30 Hz in the stage box's
    /// mic amp, ahead of the rest of the input; input channels and aux returns.
    pub const HP30: u8 = 1 << 0;
    /// The input zone (OM p.219): an aux return or an output's direct input in the System
    /// Input Zone (set) or the Mix Zone. Sidecar's reading: a setting only, as Sidecar's
    /// inputs carry no converter latency for the zones to line up.
    pub const INPUT_ZONE: u8 = 1 << 1;
    pub const ALL: u8 = HP30 | INPUT_ZONE;
}

/// The 30 Hz filter's corner, Hz (12 dB/oct, OM p.70).
pub const HP30_HZ: f64 = 30.0;

/// MCA groups per mix: one for each VCA (OM p.44: they have the VCAs' names and members).
pub const NUM_MCAS: usize = 8;
/// The direct output's level, -oo to +10 dB (OM p.249).
pub const DIRECT_MAX_DB: f32 = 10.0;

/// What a PRO2 has once (`Engine::pro2`): the VCAs' safes, the monitors and solo system.
#[derive(Debug)]
pub struct Pro2Controls {
    /// The VCAs' MUTE and FADER safes ([`safe::VCA`] bits, OM pp.174-175, Appendix H
    /// p.430): what of a VCA a scene recall leaves as it is. Not part of a scene; saved
    /// with the show.
    pub vca_safes: [AtomicI32; MAX_DCAS],
    /// The Monitors screen (OM pp.103-119): solo buses, monitor outputs, headphones, SIP,
    /// the signal generator.
    pub monitor: Pro2MonitorParams,
}

impl Default for Pro2Controls {
    fn default() -> Self {
        Self { vca_safes: std::array::from_fn(|_| AtomicI32::new(0)), monitor: Pro2MonitorParams::default() }
    }
}

impl Pro2Controls {
    /// VCA `vca`'s safes (0: none, or no such VCA).
    pub fn vca_safes(&self, vca: usize) -> i32 {
        self.vca_safes.get(vca).map_or(0, |s| s.load(Relaxed) & safe::VCA)
    }

    /// No VCA safe.
    pub fn reset_vca_safes(&self) {
        for s in &self.vca_safes {
            s.store(0, Relaxed);
        }
    }

    /// No VCA safe, the monitors as new (a new show, another console).
    pub fn reset(&self) {
        self.reset_vca_safes();
        self.monitor.reset();
    }

    /// Audio thread, before the oscillator makes its block: the signal generator (OM p.116) as
    /// the console oscillator (`oscillator.rs`) plays it. OSC (internal) puts it on the
    /// internal talk bus: the outputs whose TALK is on, the first talk path's destinations
    /// (`TalkParams::paths[0]`, as the outputs' TALK keys set them); OSC (external) on the talk
    /// external output (`build_monitor_pro2`).
    pub(crate) fn sync_generator(&self, talk: &TalkParams, osc: &ConsoleOscillator) {
        let m = &self.monitor;
        let (on, mode, freq, dbfs) = m.generator_settings();
        osc.burst.store(false, Relaxed);
        osc.exclusive.store(false, Relaxed);
        osc.set(on, mode, freq, dbfs);
        let internal = m.generator.load(Relaxed) & generator::OSC_INT != 0;
        let to = &talk.paths[0];
        let (buses, mains, matrices) = (to.buses.load(), to.mains.load(), to.matrices.load());
        let gain = |set: &crate::groups::GroupSet, i: usize| if internal && set.contains(i) { 1.0 } else { 0.0 };
        for i in 0..OSC_BUSES {
            osc.assign(StripKind::Bus, i, [gain(&buses, i); 2]);
        }
        for i in 0..OSC_MAINS {
            osc.assign(StripKind::Main, i, [gain(&mains, i); 2]);
        }
        for i in 0..OSC_MATRICES {
            osc.assign(StripKind::Matrix, i, [gain(&matrices, i); 2]);
        }
    }

    /// A new PRO2's monitors (Sidecar's readings: the manual names no defaults): monitor A on
    /// MONITOR OUT 1-2, B on 3-4, the headphones on PHONES OUT, the talk external output on
    /// TALK OUT; the delays at 0 ms.
    pub(crate) fn factory_monitors(&self, c: &EngineControls) {
        use pro2_ports::{MONITOR_OUT, PHONES_OUT, TALK_OUT};
        for p in &c.monitor.paths {
            p.delay_m.store(0.0);
        }
        c.monitor_output_left.store(MONITOR_OUT, Relaxed);
        c.monitor_output_right.store(MONITOR_OUT + 1, Relaxed);
        c.phones.output_left.store(MONITOR_OUT + 2, Relaxed);
        c.phones.output_right.store(MONITOR_OUT + 3, Relaxed);
        let m = &self.monitor;
        m.phones_out[0].store(PHONES_OUT, Relaxed);
        m.phones_out[1].store(PHONES_OUT + 1, Relaxed);
        m.talk_out.store(TALK_OUT, Relaxed);
    }
}

// ---- monitors, solo and the signal generator (OM pp.103-119) ---------------------------

/// A PRO2's two monitor outputs and solo buses (OM p.109: "To match the two-bus solo system
/// there are two monitor outputs, A and B"), as the engine's monitor paths: A the first
/// (`EngineControls::monitor_level_db`, `monitor_dim_db`, `monitor_output_*`, `monitor_peak`),
/// B the second (`EngineControls::phones`); each path's delay is its `MonitorDspParams`'.
/// A strip's B switch is its `StripParams::monitor_bus` ("B", 1). Sidecar's reading: A is
/// the primary (p.109), so it is the first.
pub const MON_A: usize = 0;
pub const MON_B: usize = 1;
/// Solo buses as bits: A, B.
pub const BUS_A: u32 = 1 << MON_A;
pub const BUS_B: u32 = 1 << MON_B;

/// A monitor output's source switches (OM p.114), bits of [`Pro2MonitorParams::source`].
pub mod source {
    /// ST: the stereo master, after its fader.
    pub const ST: i32 = 1 << 0;
    /// MON: the mono master, after its fader.
    pub const MONO: i32 = 1 << 1;
    /// EXT: the external input (a two-track return), its left and right patches.
    pub const EXT: i32 = 1 << 2;
    /// TALK: the talkback input on both sides at the solo system's talk back level.
    pub const TALK: i32 = 1 << 3;
    /// ST, MONO and EXT are the "primary choice" (p.114): Sidecar's reading, one at a time.
    pub const PRIMARY: i32 = ST | MONO | EXT;
    pub const ALL: i32 = PRIMARY | TALK;
}

/// A monitor output's switches (OM pp.110, 113-114), bits of [`Pro2MonitorParams::output`].
pub mod output {
    /// MON: left and right summed, 3 dB down, on both.
    pub const MON: i32 = 1 << 0;
    /// PHS: the right side's phase reversed.
    pub const PHS: i32 = 1 << 1;
    /// LFT: the left on both sides; RGT: the right on both; both: swapped (Table 5).
    pub const LFT: i32 = 1 << 2;
    pub const RGT: i32 = 1 << 3;
    /// DIM: down by the path's DIM amount (20 dB).
    pub const DIM: i32 = 1 << 4;
    /// The left and right MUTEs.
    pub const MUTE_L: i32 = 1 << 5;
    pub const MUTE_R: i32 = 1 << 6;
    pub const ALL: i32 = 0x7f;
}

/// A solo bus's switches (OM pp.104, 114), bits of [`Pro2MonitorParams::solo`].
pub mod solo_switch {
    /// PFL: solos from before the fader onto the mono PFL bus; off, after it (AFL, stereo).
    pub const PFL: i32 = 1 << 0;
    /// ADD: solos add up; off, a new solo cancels the others (p.114).
    pub const ADD: i32 = 1 << 1;
    pub const ALL: i32 = PFL | ADD;
}

/// The solo mode (OM pp.105, 115), [`Pro2MonitorParams::solo_mode`].
pub mod solo_mode {
    /// A and B one solo system, their ADD, CLEAR and PFL linked (A's).
    pub const NORMAL: i32 = 0;
    /// Every channel solos to B, monitor A plays the stereo masters, the controls unlinked.
    pub const BROADCAST: i32 = 1;
}

/// The signal generator's switches (OM p.116), bits of [`Pro2MonitorParams::generator`].
pub mod generator {
    /// 1K: a fixed 1 kHz tone over the frequency knob.
    pub const K1: i32 = 1 << 0;
    /// PNK: pink noise in place of the sine.
    pub const PINK: i32 = 1 << 1;
    /// OSC (internal): on the internal talk bus, to the outputs whose TALK is on.
    pub const OSC_INT: i32 = 1 << 2;
    /// OSC (external): on the talk external output.
    pub const OSC_EXT: i32 = 1 << 3;
    pub const ALL: i32 = K1 | PINK | OSC_INT | OSC_EXT;
}

/// The talk osc/routing group switches (OM p.117), for [`Engine::pro2_talk_group`].
pub mod talk_group {
    /// ALL: every output (aux sends, matrices, masters).
    pub const ALL: i32 = 0;
    /// INP: the input section. Sidecar's talk and oscillator play on outputs only.
    pub const INP: i32 = 1;
    /// AUX: every aux send.
    pub const AUX: i32 = 2;
    /// MTX: every matrix.
    pub const MTX: i32 = 3;
}

/// The sweep of the generator's frequency knob, Hz (p.116).
pub const GEN_FREQ_HZ: (f32, f32) = (50.0, 5000.0);
/// The top of the knobs that go from off: the solo system's three, the generator's level
/// (pp.115-116); the headphones' too (Sidecar's reading: the manual gives no range).
pub const KNOB_MAX_DB: f32 = 10.0;
/// A knob's off.
pub const OFF_DB: f32 = -144.0;
/// The generator's level is in dB over 0 dBu (Sidecar's reading of "off to +10dB"); full
/// scale is +21 dBu (the outputs' maximum, Appendix C), as on the surface's meters.
pub const DBU_AT_FULL_SCALE: f32 = 21.0;
/// A monitor output's delay, 0 to 500 ms (p.111).
pub const MONITOR_DELAY_MAX_MS: f32 = 500.0;

/// A knob from off to +10 dB as a gain (off and below: 0).
pub fn knob_gain(db: f32) -> f32 {
    if !db.is_finite() || db <= OFF_DB {
        0.0
    } else {
        db_to_gain(db.min(KNOB_MAX_DB))
    }
}

/// The monitors, the solo system, the headphones and the signal generator (OM pp.103-119),
/// [`Pro2Controls::monitor`]. Not part of a scene (p.109: "not affected by automation");
/// show files keep it but SIP and the OSC switches. `#[repr(C)]`, mirrored by
/// `ld::Pro2MonitorParams`.
#[repr(C)]
#[derive(Debug)]
pub struct Pro2MonitorParams {
    /// Each monitor output's (A, B) [`source`] bits.
    pub source: [AtomicI32; 2],
    /// Each monitor output's [`output`] bits.
    pub output: [AtomicI32; 2],
    /// Each solo bus's [`solo_switch`] bits; in normal mode B follows A's ([`Self::solo_bits`]).
    pub solo: [AtomicI32; 2],
    /// [`solo_mode`].
    pub solo_mode: AtomicI32,
    /// The solo system's pfl level, afl level and talk back knobs, dB (off to +10, p.115).
    pub pfl_db: AtomicF32,
    pub afl_db: AtomicF32,
    pub talkback_db: AtomicF32,
    /// The headphones: monitor A before its fader, at the phones (solo a) knob (p.113).
    pub phones_db: AtomicF32,
    /// The headphones' outputs and the talk external output (-1: none).
    pub phones_out: [AtomicI32; 2],
    pub talk_out: AtomicI32,
    /// The patches (input ports, -1 none; the Mon. tab, pp.55-56): the talkback input, the
    /// external input's left and right, the PFL direct input, the AFL direct input's left and right.
    pub talkback_in: AtomicI32,
    pub ext_in: [AtomicI32; 2],
    pub pfl_in: AtomicI32,
    pub afl_in: [AtomicI32; 2],
    /// The signal generator's [`generator`] bits, its frequency (Hz, 50 to 5000) and level
    /// (dB over 0 dBu, off to +10).
    pub generator: AtomicI32,
    pub gen_freq_hz: AtomicF32,
    pub gen_level_db: AtomicF32,
    /// Meter: the headphones' peaks since the last read (L, R; linear).
    pub phones_peak: [AtomicF32; 2],
    /// SIP, solo in place (pp.104-105, 112-113): the input channels not soloed to A muted.
    pub sip: AtomicBool,
}

/// The values a PRO2 starts with (Sidecar's readings: the manual names no defaults). Both
/// monitors play the stereo master (p.319: "Make sure the appropriate ST buttons in the source
/// a/b panels ... are on"); the solos PFL and self-cancelling (p.263: "The solo system is
/// auto-cancelling"); the knobs at 0 dB; the generator a 1 kHz sine at 0 dBu, both OSC off.
impl Default for Pro2MonitorParams {
    fn default() -> Self {
        let i = AtomicI32::new;
        Self {
            source: [i(source::ST), i(source::ST)],
            output: [i(0), i(0)],
            solo: [i(solo_switch::PFL), i(solo_switch::PFL)],
            solo_mode: i(solo_mode::NORMAL),
            pfl_db: AtomicF32::new(0.0),
            afl_db: AtomicF32::new(0.0),
            talkback_db: AtomicF32::new(0.0),
            phones_db: AtomicF32::new(0.0),
            phones_out: [i(-1), i(-1)],
            talk_out: i(-1),
            talkback_in: i(-1),
            ext_in: [i(-1), i(-1)],
            pfl_in: i(-1),
            afl_in: [i(-1), i(-1)],
            generator: i(0),
            gen_freq_hz: AtomicF32::new(1000.0),
            gen_level_db: AtomicF32::new(0.0),
            phones_peak: Default::default(),
            sip: AtomicBool::new(false),
        }
    }
}

impl Pro2MonitorParams {
    /// Its integer settings, for a reset and a copy.
    fn ints(&self) -> [&AtomicI32; 17] {
        [
            &self.source[0],
            &self.source[1],
            &self.output[0],
            &self.output[1],
            &self.solo[0],
            &self.solo[1],
            &self.solo_mode,
            &self.phones_out[0],
            &self.phones_out[1],
            &self.talk_out,
            &self.talkback_in,
            &self.ext_in[0],
            &self.ext_in[1],
            &self.pfl_in,
            &self.afl_in[0],
            &self.afl_in[1],
            &self.generator,
        ]
    }

    fn floats(&self) -> [&AtomicF32; 6] {
        [&self.pfl_db, &self.afl_db, &self.talkback_db, &self.phones_db, &self.gen_freq_hz, &self.gen_level_db]
    }

    /// Back to [`Default`] (not the meter).
    pub fn reset(&self) {
        let d = Self::default();
        for (a, b) in self.ints().into_iter().zip(d.ints()) {
            a.store(b.load(Relaxed), Relaxed);
        }
        for (a, b) in self.floats().into_iter().zip(d.floats()) {
            a.store(b.load());
        }
        self.sip.store(false, Relaxed);
    }

    /// Broadcast mode.
    pub fn broadcast(&self) -> bool {
        self.solo_mode.load(Relaxed) == solo_mode::BROADCAST
    }

    /// The solo switches bus `bus` follows: its own in broadcast, else A's (linked, p.105).
    pub fn solo_bits(&self, bus: usize) -> i32 {
        let bus = if self.broadcast() { bus.min(MON_B) } else { MON_A };
        self.solo[bus].load(Relaxed) & solo_switch::ALL
    }

    pub fn is_pfl(&self, bus: usize) -> bool {
        self.solo_bits(bus) & solo_switch::PFL != 0
    }

    pub fn is_add(&self, bus: usize) -> bool {
        self.solo_bits(bus) & solo_switch::ADD != 0
    }

    /// The buses that act as one with `buses`: in normal mode A and B are "a single 4-channel
    /// solo bus" (p.105), so any is both.
    pub fn system(&self, buses: u32) -> u32 {
        if self.broadcast() || buses == 0 {
            buses
        } else {
            BUS_A | BUS_B
        }
    }

    /// What monitor `m` plays without a solo: [`source::ST`], `MONO`, `EXT` or 0. In
    /// broadcast A plays the stereo masters (p.115).
    pub fn primary(&self, m: usize) -> i32 {
        if m == MON_A && self.broadcast() {
            return source::ST;
        }
        let bits = self.source.get(m).map_or(0, |s| s.load(Relaxed)) & source::PRIMARY;
        bits & bits.wrapping_neg() // the lowest, should more than one be set
    }

    /// A press of a source switch of monitor `m`: ST, MONO or EXT takes the others' place (or,
    /// lit, goes off); TALK switches on its own.
    pub fn press_source(&self, m: usize, bit: i32) {
        let Some(s) = self.source.get(m) else { return };
        let now = s.load(Relaxed);
        let next = if bit & source::PRIMARY != 0 {
            let bit = bit & bit.wrapping_neg() & source::PRIMARY;
            (now & !source::PRIMARY) | if now & bit != 0 { 0 } else { bit }
        } else {
            now ^ (bit & source::TALK)
        };
        s.store(next, Relaxed);
    }

    /// The generator as the console oscillator plays it: on (an OSC switch on and the level
    /// above off), `generator_mode`, the frequency and the sine's peak in dBFS.
    pub fn generator_settings(&self) -> (bool, i32, f32, f32) {
        let g = self.generator.load(Relaxed);
        let level = self.gen_level_db.load();
        let on = g & (generator::OSC_INT | generator::OSC_EXT) != 0 && knob_gain(level) > 0.0;
        let mode = if g & generator::PINK != 0 { generator_mode::PINK } else { generator_mode::SINE };
        let f = self.gen_freq_hz.load();
        let freq = if g & generator::K1 != 0 {
            1000.0
        } else if f.is_finite() {
            f.clamp(GEN_FREQ_HZ.0, GEN_FREQ_HZ.1)
        } else {
            1000.0
        };
        let level = if level.is_finite() { level.clamp(OFF_DB, KNOB_MAX_DB) } else { OFF_DB };
        (on, mode, freq, level - DBU_AT_FULL_SCALE)
    }
}

/// The solo buses ([`BUS_A`], [`BUS_B`]) strip `p`'s solo goes to: its B switch (p.104:
/// "With solo B on, solo goes to the B bus and with solo B off, solo goes to the A bus"), or B
/// for every channel in broadcast (p.105). A WING show's A+B (2) goes to both.
pub fn solo_buses(p: &StripParams, broadcast: bool) -> u32 {
    if broadcast {
        return BUS_B;
    }
    match p.monitor_bus.load(Relaxed) {
        0 => BUS_A,
        1 => BUS_B,
        _ => BUS_A | BUS_B,
    }
}

/// A VCA's solo bus (Sidecar's reading: the manual gives a VCA no B switch): A, B in broadcast.
/// Its members' solos go to their own buses.
pub fn vca_solo_buses(broadcast: bool) -> u32 {
    if broadcast {
        BUS_B
    } else {
        BUS_A
    }
}

/// A monitor output's 2x2 matrix (out_l = m0 L + m1 R, out_r = m2 L + m3 R) for its
/// [`output`] bits: MON (both sides' sum 3 dB down on each, p.113: one side at 0 dB gives
/// -3 dB on both, both at 0 dB give +3 dB), else LFT and RGT (Table 5); then PHS on the right
/// and the mutes. DIM is a level.
pub fn output_matrix(bits: i32) -> [f32; 4] {
    let mut m = if bits & output::MON != 0 {
        [std::f32::consts::FRAC_1_SQRT_2; 4]
    } else {
        match (bits & output::LFT != 0, bits & output::RGT != 0) {
            (false, false) => [1.0, 0.0, 0.0, 1.0],
            (true, false) => [1.0, 0.0, 1.0, 0.0],
            (false, true) => [0.0, 1.0, 0.0, 1.0],
            (true, true) => [0.0, 1.0, 1.0, 0.0],
        }
    };
    if bits & output::PHS != 0 {
        m[2] = -m[2];
        m[3] = -m[3];
    }
    if bits & output::MUTE_L != 0 {
        m[0] = 0.0;
        m[1] = 0.0;
    }
    if bits & output::MUTE_R != 0 {
        m[2] = 0.0;
        m[3] = 0.0;
    }
    m
}

/// An input port fed somewhere at a ramped gain, crossfaded when it is repatched.
#[derive(Clone, Copy, Debug)]
pub(crate) struct PortRamp {
    port: i32,
    gain: f32,
}

impl Default for PortRamp {
    fn default() -> Self {
        Self { port: -1, gain: 0.0 }
    }
}

impl PortRamp {
    /// Adds input `port` (-1: none) of `hw` to each of `outs` at `target`, ramped from the
    /// last block's; a new port fades the old one out and itself in.
    ///
    /// # Safety
    /// `hw`'s pointers are this block's, `n` samples long.
    pub(crate) unsafe fn add(&mut self, hw: &[*const f32], outs: &mut [&mut [f32]], port: i32, target: f32, n: usize) {
        if port != self.port {
            Self::feed(hw, outs, self.port, self.gain, 0.0, n);
            self.port = port;
            self.gain = 0.0;
        }
        Self::feed(hw, outs, port, self.gain, target, n);
        self.gain = target;
    }

    unsafe fn feed(hw: &[*const f32], outs: &mut [&mut [f32]], port: i32, from: f32, to: f32, n: usize) {
        if from == 0.0 && to == 0.0 {
            return;
        }
        let Some(&p) = usize::try_from(port).ok().and_then(|i| hw.get(i)).filter(|p| !p.is_null()) else { return };
        let x = std::slice::from_raw_parts(p, n);
        for out in outs.iter_mut() {
            add_with_gain_ramp(&mut out[..n], x, from, to);
        }
    }
}

/// The audio thread's state of a PRO2's monitors (`build_monitor_pro2`).
pub(crate) struct Pro2MonitorDsp {
    /// Each monitor's ST and MON gains of the last block.
    pub masters: [[f32; 2]; 2],
    /// Each monitor's EXT (left, right) and TALK.
    pub ext: [[PortRamp; 2]; 2],
    pub talkback: [PortRamp; 2],
    /// The direct inputs into solo A: PFL (mono), AFL left and right.
    pub pfl_in: PortRamp,
    pub afl_in: [PortRamp; 2],
    /// The headphones, and their gain of the last block.
    pub phones: [Vec<f32>; 2],
    pub phones_gain: f32,
    /// The talk external output, the generator's and the talk mic's gains on it.
    pub talk_out: Vec<f32>,
    pub osc_gain: f32,
    pub talk_gain: f32,
}

impl Pro2MonitorDsp {
    pub fn new(block: usize) -> Self {
        Self {
            masters: [[0.0; 2]; 2],
            ext: Default::default(),
            talkback: Default::default(),
            pfl_in: PortRamp::default(),
            afl_in: Default::default(),
            phones: [vec![0.0; block], vec![0.0; block]],
            phones_gain: 0.0,
            talk_out: vec![0.0; block],
            osc_gain: 0.0,
            talk_gain: 0.0,
        }
    }
}

/// A strip's PRO2 settings. `#[repr(C)]`, mirrored by `ld::Pro2StripParams`.
#[repr(C)]
#[derive(Debug)]
pub struct Pro2StripParams {
    /// Aux sends (buses): [`mix_mode`]. A linked pair takes the odd one's (OM p.78).
    pub mix_mode: AtomicI32,
    /// Aux sends and matrices: one of a stereo pair, odd with even (OM p.78); set on both.
    pub linked: AtomicBool,
    /// Input channels: SIS on, the LCR master bus enable (OM p.261).
    pub sis: AtomicBool,
    /// Input channels: the direct output's MUTE (OM p.248).
    pub direct_mute: AtomicBool,
    /// Inputs' and outputs' input switches, [`flag`] bits: the 30 Hz filter, the input
    /// zone. In the byte that was padding: nothing else moved.
    pub flags: AtomicU8,
    /// Input channels: the direct output's tap-off point, [`direct_mode`].
    pub direct_mode: AtomicI32,
    /// Input channels: the direct output's level, dB.
    pub direct_db: AtomicF32,
    /// Input channels: the SIS image, 0 (stereo) to 100 (full LCR) % (OM p.98).
    pub sis_image: AtomicF32,
    /// Aux sends and matrices: the MCA levels, one for each VCA's members, dB (OM p.44).
    pub mca_db: [AtomicF32; NUM_MCAS],
    /// The channel safes but AUTO, [`safe`] bits. Not part of a scene (a recall, a reset
    /// and a copy leave them); saved with the show.
    pub safes: AtomicI32,
    /// Input channels: the direct output's SOLO and SOLO B, [`direct_solo`] bits (OM p.105).
    /// Not part of a scene, like the strips' own solos and B (the session saves B).
    pub direct_solo: AtomicI32,
}

/// An input channel's direct output solo (OM p.105, Appendix H), bits of
/// [`Pro2StripParams::direct_solo`]: SOLO on, and B (to solo bus B, as a strip's B).
pub mod direct_solo {
    pub const ON: i32 = 1;
    pub const B: i32 = 2;
}

/// The solo buses a direct output's solo goes to: its own B switch, or B in broadcast.
pub fn direct_solo_buses(p: &Pro2StripParams, broadcast: bool) -> u32 {
    if broadcast || p.direct_solo.load(Relaxed) & direct_solo::B != 0 {
        BUS_B
    } else {
        BUS_A
    }
}

/// Strip `s`'s direct output solo is on: the buses it reaches, else 0.
pub fn direct_soloed_on(s: &Strip, broadcast: bool) -> u32 {
    if s.kind() == StripKind::Channel && s.pro2.direct_solo.load(Relaxed) & direct_solo::ON != 0 {
        direct_solo_buses(&s.pro2, broadcast)
    } else {
        0
    }
}

/// The values a strip starts with: see [`Pro2StripParams::factory`].
#[derive(Clone, Copy, Debug, PartialEq)]
struct Values {
    mix_mode: i32,
    linked: bool,
    sis: bool,
    direct_mute: bool,
    flags: u8,
    direct_mode: i32,
    direct_db: f32,
    sis_image: f32,
    mca_db: [f32; NUM_MCAS],
}

impl Values {
    /// Any console's: a mono mix, the direct output after the processing at 0 dB (the
    /// mode is Sidecar's reading: the manual names no default; 0 dB is what "Set All
    /// Dir Out Gains to 0dB" sets, OM p.207), SIS off with the image half way (equal
    /// power on all three at centre pan, OM p.99), MCAs at 0 dB. The 30 Hz filter is off
    /// and an input in the Mix Zone (Sidecar's reading: the manual names no default; off
    /// leaves the input as it was).
    const DEFAULT: Self = Self {
        mix_mode: mix_mode::MIX,
        linked: false,
        sis: false,
        direct_mute: false,
        flags: 0,
        direct_mode: direct_mode::POST_PROCESSING,
        direct_db: 0.0,
        sis_image: 50.0,
        mca_db: [0.0; NUM_MCAS],
    };

    /// A PRO2's strip of `kind` in `slot`: Normal (FOH) mode's aux sends 9-16 are stereo
    /// groups (OM p.211); everything else as [`Self::DEFAULT`].
    fn factory(spec: &ProfileSpec, kind: StripKind, slot: usize) -> Self {
        let group = spec.profile == Profile::MidasPro2 && kind == StripKind::Bus && (pro2::GROUPS..16).contains(&slot);
        Self { mix_mode: if group { mix_mode::GROUP } else { mix_mode::MIX }, linked: group, ..Self::DEFAULT }
    }
}

impl Default for Pro2StripParams {
    fn default() -> Self {
        Self::from_values(&Values::DEFAULT)
    }
}

impl Pro2StripParams {
    fn from_values(v: &Values) -> Self {
        Self {
            mix_mode: AtomicI32::new(v.mix_mode),
            linked: AtomicBool::new(v.linked),
            sis: AtomicBool::new(v.sis),
            direct_mute: AtomicBool::new(v.direct_mute),
            flags: AtomicU8::new(v.flags),
            direct_mode: AtomicI32::new(v.direct_mode),
            direct_db: AtomicF32::new(v.direct_db),
            sis_image: AtomicF32::new(v.sis_image),
            mca_db: std::array::from_fn(|i| AtomicF32::new(v.mca_db[i])),
            safes: AtomicI32::new(0),
            direct_solo: AtomicI32::new(0),
        }
    }

    fn values(&self) -> Values {
        Values {
            mix_mode: self.mix_mode.load(Relaxed),
            linked: self.linked.load(Relaxed),
            sis: self.sis.load(Relaxed),
            direct_mute: self.direct_mute.load(Relaxed),
            flags: self.flags.load(Relaxed) & flag::ALL,
            direct_mode: self.direct_mode.load(Relaxed),
            direct_db: self.direct_db.load(),
            sis_image: self.sis_image.load(),
            mca_db: std::array::from_fn(|i| self.mca_db[i].load()),
        }
    }

    fn store(&self, v: &Values) {
        self.mix_mode.store(v.mix_mode, Relaxed);
        self.linked.store(v.linked, Relaxed);
        self.sis.store(v.sis, Relaxed);
        self.direct_mute.store(v.direct_mute, Relaxed);
        self.flags.store(v.flags, Relaxed);
        self.direct_mode.store(v.direct_mode, Relaxed);
        self.direct_db.store(v.direct_db);
        self.sis_image.store(v.sis_image);
        for (m, db) in self.mca_db.iter().zip(v.mca_db) {
            m.store(db);
        }
    }

    /// What a strip of `kind` in `slot` on a console of `spec` starts with.
    pub fn factory(spec: &ProfileSpec, kind: StripKind, slot: usize) -> Self {
        Self::from_values(&Values::factory(spec, kind, slot))
    }

    /// Everything is as such a new strip's.
    pub fn is_factory(&self, spec: &ProfileSpec, kind: StripKind, slot: usize) -> bool {
        self.values() == Values::factory(spec, kind, slot)
    }

    /// Back to such a new strip's.
    pub fn reset(&self, spec: &ProfileSpec, kind: StripKind, slot: usize) {
        self.store(&Values::factory(spec, kind, slot));
    }

    /// Copies `other`'s settings.
    pub fn copy_from(&self, other: &Self) {
        self.store(&other.values());
    }

    /// The MCA levels of this mix that reach an input with `p`'s VCAs: the sum of its
    /// VCAs', as a VCA's level adds to its members' (OM p.44: "on top of the local mix
    /// level controls of the group members").
    pub fn mca_offset_db(&self, p: &StripParams) -> f32 {
        (0..NUM_MCAS).filter(|&v| p.dca_mask.contains(v)).map(|v| self.mca_db[v].load()).sum()
    }
}

/// The slot whose send settings a mix in `slot` uses: the odd one (0-based even) of a
/// linked pair, else its own.
pub fn leader_slot(slot: usize, linked: bool) -> usize {
    if linked {
        slot & !1
    } else {
        slot
    }
}

/// SIS (OM pp.98-99): a mono channel's gains to the left, centre (mono master) and right
/// at `pan` (-1..1), the SIS image `image` 0 (stereo) to 1 (full LCR). Stereo is `law`
/// (the profile's mono pan law: C silent); LCR is the three-way law (centre pan all in C,
/// `dlive::lcr_gains`). Between them each output's power is blended by the knob, so the
/// ends are the two laws as they are. Sidecar's reading: the manual describes the ends and
/// that half way, at centre pan, all three are equal, which this gives with a pan law at
/// unity in its centre (the profile's).
pub fn sis_gains(law: fn(f32) -> (f32, f32), pan: f32, image: f32) -> (f32, f32, f32) {
    let w = image.clamp(0.0, 1.0);
    let (sl, sr) = law(pan);
    let (ll, lc, lr) = crate::dlive::lcr_gains(pan);
    let blend = |s: f32, l: f32| ((1.0 - w) * s * s + w * l * l).sqrt();
    (blend(sl, ll), w.sqrt() * lc, blend(sr, lr))
}

impl Engine {
    /// The strip of `kind` whose id is `id`.
    fn pro2_strip(&self, kind: StripKind, id: i32) -> Option<std::sync::Arc<Strip>> {
        self.strips(kind).into_iter().find(|s| s.id() == id)
    }

    /// Message thread: links mix `mix` (an aux send or a matrix) with its neighbour, odd
    /// with even, or unlinks the pair (OM p.78: "Pairs can only be created from adjacent mix
    /// buses"). Linking gives the even one the odd one's mode and MCA levels (p.78: "the mode
    /// of the odd channel is used on both"). A linked pair of aux sends reaches the stereo
    /// master as its two sides (`engine::pro2_master_sides`). False: not a mix, or no
    /// neighbour.
    pub fn pro2_set_linked(&self, mix: &Strip, on: bool) -> bool {
        if !matches!(mix.kind(), StripKind::Bus | StripKind::Matrix) || mix.id() < 0 {
            return false;
        }
        let odd = mix.id() & !1;
        let (Some(a), Some(b)) = (self.pro2_strip(mix.kind(), odd), self.pro2_strip(mix.kind(), odd + 1)) else {
            return false;
        };
        a.pro2.linked.store(on, Relaxed);
        b.pro2.linked.store(on, Relaxed);
        if on {
            b.pro2.mix_mode.store(a.pro2.mix_mode.load(Relaxed), Relaxed);
            for (to, from) in b.pro2.mca_db.iter().zip(&a.pro2.mca_db) {
                to.store(from.load());
            }
        }
        true
    }

    /// Message thread: an aux send's mix mode (`mix_mode`), on both of a linked pair. Into
    /// mix minus, every input is routed (OM p.77: "In mix minus mode all buses are initially
    /// routed"): its send's switch, which takes it out, goes off.
    pub fn pro2_set_mix_mode(&self, bus: &Strip, mode: i32) {
        if bus.kind() != StripKind::Bus || !(mix_mode::MIX..=mix_mode::MIX_MINUS).contains(&mode) {
            return;
        }
        let slot = bus.id().max(0);
        let slots = if bus.pro2.linked.load(Relaxed) { vec![slot & !1, (slot & !1) + 1] } else { vec![slot] };
        let into_minus = mode == mix_mode::MIX_MINUS && bus.pro2.mix_mode.load(Relaxed) != mode;
        bus.pro2.mix_mode.store(mode, Relaxed);
        for b in slots.iter().filter_map(|&id| self.pro2_strip(StripKind::Bus, id)) {
            b.pro2.mix_mode.store(mode, Relaxed);
        }
        if !into_minus {
            return;
        }
        for kind in [StripKind::Channel, StripKind::Aux] {
            for s in self.strips(kind) {
                for &id in &slots {
                    if let Some(send) = s.sends.get_or_create(id as usize) {
                        send.enabled.store(false, Relaxed);
                    }
                }
            }
        }
    }

    /// Every strip, for the solo keys (message thread).
    fn pro2_all_strips(&self) -> Vec<std::sync::Arc<Strip>> {
        StripKind::ALL.iter().flat_map(|&k| self.strips(k)).collect()
    }

    /// The solo buses a strip's own solo or a soloed VCA of it reaches (message thread; 0: not soloed).
    fn pro2_soloed_on(&self, s: &Strip) -> u32 {
        let broadcast = self.pro2.monitor.broadcast();
        let own = if s.is_soloed(&self.controls.dcas[..self.num_dcas().min(MAX_DCAS)]) {
            solo_buses(&s.params, broadcast)
        } else {
            0
        };
        own | direct_soloed_on(s, broadcast)
    }

    /// Message thread: the solos on solo bus `bus` (both in normal mode, where A and B are one
    /// system, p.105) are on: its CLEAR lights (p.114).
    pub fn pro2_bus_soloed(&self, bus: usize) -> bool {
        let m = &self.pro2.monitor;
        let system = m.system(1 << bus.min(MON_B));
        let vcas = (0..self.num_dcas().min(MAX_DCAS)).any(|i| self.controls.dcas[i].solo.load(Relaxed));
        (vcas && vca_solo_buses(m.broadcast()) & system != 0)
            || self.pro2_all_strips().iter().any(|s| self.pro2_soloed_on(s) & system != 0)
    }

    /// Message thread: CLEAR of solo bus `bus` (p.114): the solos on it go off (in normal mode,
    /// every solo: the CLEARs are linked).
    pub fn pro2_clear_solos(&self, bus: usize) {
        let m = &self.pro2.monitor;
        let broadcast = m.broadcast();
        let system = m.system(1 << bus.min(MON_B));
        for s in self.pro2_all_strips() {
            if solo_buses(&s.params, broadcast) & system != 0 {
                s.params.solo.store(false, Relaxed);
            }
            if direct_solo_buses(&s.pro2, broadcast) & system != 0 {
                s.pro2.direct_solo.fetch_and(!direct_solo::ON, Relaxed);
            }
        }
        if vca_solo_buses(broadcast) & system != 0 {
            for d in self.controls.dcas.iter().take(self.num_dcas()) {
                d.solo.store(false, Relaxed);
            }
        }
    }

    /// Message thread: a solo went on, strip `strip`'s or (`strip` None) VCA `vca`'s (OM
    /// pp.103-105, 114). The hierarchy first: an output's solo can't go on while an input solos
    /// to its bus ("With any inputs active, outputs can't be soloed"), so it goes off again.
    /// Then, with the bus's ADD off, it cancels the solos before it on its bus ("the solo
    /// activation that occurred last ... cancels all earlier solos to the same bus"); in normal
    /// mode A and B are one bus. Returns whether it stays on.
    pub fn pro2_solo_added(&self, strip: Option<&Strip>, vca: usize) -> bool {
        let m = &self.pro2.monitor;
        let broadcast = m.broadcast();
        let strips = self.pro2_all_strips();
        let buses = m.system(strip.map_or(vca_solo_buses(broadcast), |s| solo_buses(&s.params, broadcast)));
        let is_added = |s: &Strip| strip.is_some_and(|a| std::ptr::eq(a, s));
        if let Some(s) = strip.filter(|s| !s.kind().is_input()) {
            let inputs =
                strips.iter().filter(|o| o.kind().is_input() && !is_added(o)).any(|o| self.pro2_soloed_on(o) & buses != 0);
            if inputs {
                s.params.solo.store(false, Relaxed);
                return false;
            }
        }
        // One source a channel (p.105: "only one source can be active on any channel").
        if let Some(s) = strip {
            s.pro2.direct_solo.fetch_and(!direct_solo::ON, Relaxed);
        }
        let cancel = self.pro2_cancel_bits(buses);
        if cancel == 0 {
            return true;
        }
        for s in strips.iter() {
            if !is_added(s) && solo_buses(&s.params, broadcast) & cancel != 0 {
                s.params.solo.store(false, Relaxed);
            }
            if direct_solo_buses(&s.pro2, broadcast) & cancel != 0 {
                s.pro2.direct_solo.fetch_and(!direct_solo::ON, Relaxed);
            }
        }
        if vca_solo_buses(broadcast) & cancel != 0 {
            for (i, d) in self.controls.dcas.iter().take(self.num_dcas()).enumerate() {
                if strip.is_some() || i != vca {
                    d.solo.store(false, Relaxed);
                }
            }
        }
        true
    }

    /// The buses of `buses` whose ADD is off: a new solo there cancels the others (p.114).
    fn pro2_cancel_bits(&self, buses: u32) -> u32 {
        let m = &self.pro2.monitor;
        (0..2).filter(|&b| buses & (1 << b) != 0 && !m.is_add(b)).fold(0, |c, b| c | 1 << b)
    }

    /// Message thread: SOLO of input channel `s`'s direct output (OM p.105, Appendix H), on or
    /// off. On, the channel's own solo goes off (one source a channel), then, with the bus's
    /// ADD off, the other solos on its bus. It is an input's solo: the outputs' wait for it.
    pub fn pro2_press_direct_solo(&self, s: &Strip) {
        let p = &s.pro2;
        if p.direct_solo.fetch_xor(direct_solo::ON, Relaxed) & direct_solo::ON != 0 || s.kind() != StripKind::Channel {
            p.direct_solo.fetch_and(!direct_solo::ON, Relaxed);
            return;
        }
        let m = &self.pro2.monitor;
        let broadcast = m.broadcast();
        s.params.solo.store(false, Relaxed);
        let cancel = self.pro2_cancel_bits(m.system(direct_solo_buses(p, broadcast)));
        if cancel == 0 {
            return;
        }
        for o in self.pro2_all_strips() {
            if solo_buses(&o.params, broadcast) & cancel != 0 {
                o.params.solo.store(false, Relaxed);
            }
            if !std::ptr::eq(o.as_ref(), s) && direct_solo_buses(&o.pro2, broadcast) & cancel != 0 {
                o.pro2.direct_solo.fetch_and(!direct_solo::ON, Relaxed);
            }
        }
        if vca_solo_buses(broadcast) & cancel != 0 {
            for d in self.controls.dcas.iter().take(self.num_dcas()) {
                d.solo.store(false, Relaxed);
            }
        }
    }

    /// The outputs a talk osc/routing group switch (OM p.117, [`talk_group`]) holds: aux send
    /// slots, matrices, masters (0-based). INP holds none: Sidecar's talk and oscillator play on
    /// outputs only.
    fn pro2_group_members(&self, group: i32) -> (Vec<usize>, Vec<usize>, Vec<usize>) {
        let buses: Vec<usize> = self.strips(StripKind::Bus).iter().map(|b| b.id().max(0) as usize).collect();
        let matrices: Vec<usize> = (0..self.num_strips(StripKind::Matrix)).collect();
        let mains: Vec<usize> = (0..self.num_strips(StripKind::Main)).collect();
        match group {
            talk_group::ALL => (buses, matrices, mains),
            talk_group::AUX => (buses, vec![], vec![]),
            talk_group::MTX => (vec![], matrices, vec![]),
            _ => (vec![], vec![], vec![]),
        }
    }

    /// A talk osc/routing group switch is lit: every output it holds talks.
    pub fn pro2_talk_group_on(&self, group: i32) -> bool {
        let (buses, matrices, mains) = self.pro2_group_members(group);
        let p = &self.controls.talk.paths[0];
        let any = !(buses.is_empty() && matrices.is_empty() && mains.is_empty());
        any && buses.iter().all(|&i| p.buses.contains(i))
            && matrices.iter().all(|&i| p.matrices.contains(i))
            && mains.iter().all(|&i| p.mains.contains(i))
    }

    /// Message thread: a press of a talk osc/routing group switch (OM p.117): its outputs' TALK
    /// on, or, lit, off. Only while TALK (internal) or OSC (internal) is on ("Before you can
    /// select a talk group, the TALK/internal and/or OSC/internal buttons must be switched
    /// on"). False when it did nothing.
    pub fn pro2_talk_group(&self, group: i32) -> bool {
        let p = &self.controls.talk.paths[0];
        let internal = p.on.load(Relaxed) || self.pro2.monitor.generator.load(Relaxed) & generator::OSC_INT != 0;
        let (buses, matrices, mains) = self.pro2_group_members(group);
        if !internal || (buses.is_empty() && matrices.is_empty() && mains.is_empty()) {
            return false;
        }
        let on = !self.pro2_talk_group_on(group);
        buses.iter().for_each(|&i| p.buses.set(i, on));
        matrices.iter().for_each(|&i| p.matrices.set(i, on));
        mains.iter().for_each(|&i| p.mains.set(i, on));
        true
    }

    /// Message thread: TALK (internal, `osc` false) or OSC (internal) on or off. With both off,
    /// the internal routing is cancelled (OM p.117: "if any internal talk or osc generator
    /// routing is active when the TALK/internal and/or OSC/internal buttons are both switched
    /// off, this routing is cancelled").
    pub fn pro2_set_internal(&self, osc: bool, on: bool) {
        let p = &self.controls.talk.paths[0];
        let m = &self.pro2.monitor;
        if osc {
            let g = m.generator.load(Relaxed);
            m.generator.store(if on { g | generator::OSC_INT } else { g & !generator::OSC_INT }, Relaxed);
        } else {
            p.on.store(on, Relaxed);
        }
        if !p.on.load(Relaxed) && m.generator.load(Relaxed) & generator::OSC_INT == 0 {
            p.buses.clear();
            p.matrices.clear();
            p.mains.clear();
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use livedaw_dsp::util::wing_mono_pan;

    #[test]
    fn sis_ends_are_stereo_and_lcr_and_half_way_is_equal() {
        // Fully anti-clockwise: the stereo pan, C silent.
        let (l, c, r) = sis_gains(wing_mono_pan, 0.0, 0.0);
        assert!((l - 1.0).abs() < 1e-6 && c == 0.0 && (r - 1.0).abs() < 1e-6);
        // Fully clockwise: centre pan is C alone (OM p.98).
        let (l, c, r) = sis_gains(wing_mono_pan, 0.0, 1.0);
        assert!(l.abs() < 1e-6 && (c - 1.0).abs() < 1e-6 && r.abs() < 1e-6);
        // Both centred: the same power to all three (OM p.99).
        let (l, c, r) = sis_gains(wing_mono_pan, 0.0, 0.5);
        assert!((l - c).abs() < 1e-6 && (r - c).abs() < 1e-6);
        // Hard left in LCR: left alone.
        let (l, c, r) = sis_gains(wing_mono_pan, -1.0, 1.0);
        assert!((l - 1.0).abs() < 1e-6 && c.abs() < 1e-6 && r.abs() < 1e-6);
    }

    #[test]
    fn mca_levels_add_for_each_vca_an_input_is_in() {
        let mix = Pro2StripParams::default();
        mix.mca_db[0].store(-6.0);
        mix.mca_db[2].store(-4.0);
        let p = StripParams::new_in_slot(StripKind::Channel, 0);
        assert_eq!(mix.mca_offset_db(&p), 0.0);
        p.dca_mask.set(0, true);
        assert_eq!(mix.mca_offset_db(&p), -6.0);
        p.dca_mask.set(2, true);
        p.dca_mask.set(9, true); // past the eight: no MCA
        assert_eq!(mix.mca_offset_db(&p), -10.0);
    }

    #[test]
    fn a_pro2_starts_with_aux_sends_9_to_16_as_stereo_groups() {
        let spec = Profile::MidasPro2.spec();
        for slot in 0..16 {
            let p = Pro2StripParams::factory(spec, StripKind::Bus, slot);
            let group = slot >= 8;
            assert_eq!(p.linked.load(Relaxed), group, "aux {}", slot + 1);
            assert_eq!(p.mix_mode.load(Relaxed), if group { mix_mode::GROUP } else { mix_mode::MIX });
            assert!(p.is_factory(spec, StripKind::Bus, slot));
        }
        // Another console's buses are mono mixes.
        assert!(!Pro2StripParams::factory(Profile::Wing.spec(), StripKind::Bus, 9).linked.load(Relaxed));
        let p = Pro2StripParams::factory(spec, StripKind::Bus, 9);
        p.mca_db[3].store(-3.0);
        assert!(!p.is_factory(spec, StripKind::Bus, 9));
        p.reset(spec, StripKind::Bus, 9);
        assert!(p.is_factory(spec, StripKind::Bus, 9));
        // The input switches are a scene's settings, off on a new strip.
        p.flags.store(flag::INPUT_ZONE, Relaxed);
        assert!(!p.is_factory(spec, StripKind::Bus, 9));
        p.reset(spec, StripKind::Bus, 9);
        assert_eq!(p.flags.load(Relaxed), 0);
        // The safes are no setting of a scene: a reset and a copy leave them.
        p.safes.store(safe::EQ | safe::FADER, Relaxed);
        p.reset(spec, StripKind::Bus, 9);
        p.copy_from(&Pro2StripParams::factory(spec, StripKind::Bus, 9));
        assert!(p.is_factory(spec, StripKind::Bus, 9));
        assert_eq!(p.safes.load(Relaxed), safe::EQ | safe::FADER);
    }

    #[test]
    fn the_layout_is_the_headers() {
        // `ld::Pro2StripParams` asserts the same.
        assert_eq!(std::mem::size_of::<Pro2StripParams>(), 60);
        assert_eq!(std::mem::offset_of!(Pro2StripParams, flags), 7);
        assert_eq!(std::mem::offset_of!(Pro2StripParams, direct_mode), 8);
        assert_eq!(std::mem::offset_of!(Pro2StripParams, safes), 52);
        assert_eq!(std::mem::offset_of!(Pro2StripParams, direct_solo), 56);
    }

    #[test]
    fn the_monitor_layout_is_the_headers() {
        // `ld::Pro2MonitorParams` asserts the same.
        assert_eq!(std::mem::size_of::<Pro2MonitorParams>(), 104);
        assert_eq!(std::mem::offset_of!(Pro2MonitorParams, solo_mode), 24);
        assert_eq!(std::mem::offset_of!(Pro2MonitorParams, phones_out), 44);
        assert_eq!(std::mem::offset_of!(Pro2MonitorParams, generator), 80);
        assert_eq!(std::mem::offset_of!(Pro2MonitorParams, sip), 100);
    }

    #[test]
    fn the_output_switches_are_one_matrix() {
        let k = std::f32::consts::FRAC_1_SQRT_2;
        assert_eq!(output_matrix(0), [1.0, 0.0, 0.0, 1.0]);
        // Table 5: LFT the left to both, RGT the right to both, both swapped.
        assert_eq!(output_matrix(output::LFT), [1.0, 0.0, 1.0, 0.0]);
        assert_eq!(output_matrix(output::RGT), [0.0, 1.0, 0.0, 1.0]);
        assert_eq!(output_matrix(output::LFT | output::RGT), [0.0, 1.0, 1.0, 0.0]);
        // MON: 0 dB on the left alone gives -3 dB on both; on both sides, +3 dB (p.113).
        let m = output_matrix(output::MON);
        let (l, r) = (m[0] * 1.0 + m[1] * 0.0, m[2] * 1.0 + m[3] * 0.0);
        assert!((20.0 * l.log10() + 3.01).abs() < 0.01 && (l - r).abs() < 1e-6);
        assert!((20.0 * (m[0] + m[1]).log10() - 3.01).abs() < 0.01);
        assert_eq!(output_matrix(output::MON | output::LFT), [k; 4], "MON over the routing");
        // PHS reverses the right; the mutes take a side out.
        assert_eq!(output_matrix(output::PHS), [1.0, 0.0, -0.0, -1.0]);
        assert_eq!(output_matrix(output::MUTE_L | output::RGT), [0.0, 0.0, 0.0, 1.0]);
        assert_eq!(output_matrix(output::MUTE_R | output::MUTE_L), [0.0; 4]);
        assert_eq!(output_matrix(output::DIM), [1.0, 0.0, 0.0, 1.0], "DIM is a level");
    }

    #[test]
    fn a_monitors_primary_source_is_one_at_a_time() {
        let m = Pro2MonitorParams::default();
        assert_eq!((m.primary(MON_A), m.primary(MON_B)), (source::ST, source::ST));
        m.press_source(MON_B, source::EXT);
        assert_eq!(m.primary(MON_B), source::EXT);
        m.press_source(MON_B, source::TALK);
        assert_eq!(m.source[MON_B].load(Relaxed), source::EXT | source::TALK, "TALK on its own");
        m.press_source(MON_B, source::EXT);
        assert_eq!(m.primary(MON_B), 0, "lit: off");
        m.press_source(MON_B, source::MONO);
        assert_eq!(m.source[MON_B].load(Relaxed), source::MONO | source::TALK);
        // Broadcast: A plays the stereo masters whatever its switches.
        m.press_source(MON_A, source::ST);
        assert_eq!(m.primary(MON_A), 0);
        m.solo_mode.store(solo_mode::BROADCAST, Relaxed);
        assert_eq!(m.primary(MON_A), source::ST);
        m.reset();
        assert_eq!(m.source[MON_A].load(Relaxed), source::ST);
        assert!(!m.broadcast());
    }

    #[test]
    fn b_follows_as_solo_switches_in_normal_mode() {
        let m = Pro2MonitorParams::default();
        assert!(m.is_pfl(MON_A) && m.is_pfl(MON_B) && !m.is_add(MON_A));
        m.solo[MON_B].store(solo_switch::ADD, Relaxed);
        assert!(m.is_pfl(MON_B) && !m.is_add(MON_B), "normal: A's");
        assert_eq!(m.system(BUS_B), BUS_A | BUS_B, "one 4-channel solo bus");
        m.solo_mode.store(solo_mode::BROADCAST, Relaxed);
        assert!(!m.is_pfl(MON_B) && m.is_add(MON_B) && m.is_pfl(MON_A));
        assert_eq!(m.system(BUS_B), BUS_B);
        assert_eq!(m.system(0), 0);
        // A strip's B switch, and broadcast's every channel on B.
        let p = StripParams::new_in_slot(StripKind::Channel, 0);
        assert_eq!(solo_buses(&p, false), BUS_A);
        p.monitor_bus.store(1, Relaxed);
        assert_eq!(solo_buses(&p, false), BUS_B);
        p.monitor_bus.store(0, Relaxed);
        assert_eq!(solo_buses(&p, true), BUS_B);
    }

    #[test]
    fn the_generator_is_a_sine_or_pink_noise_over_0_dbu() {
        let m = Pro2MonitorParams::default();
        let (on, mode, freq, dbfs) = m.generator_settings();
        assert!(!on && mode == generator_mode::SINE && freq == 1000.0);
        assert_eq!(dbfs, -DBU_AT_FULL_SCALE, "0 dB is 0 dBu");
        m.generator.store(generator::OSC_EXT, Relaxed);
        m.gen_freq_hz.store(20.0);
        m.gen_level_db.store(30.0);
        let (on, _, freq, dbfs) = m.generator_settings();
        assert!(on && freq == GEN_FREQ_HZ.0 && dbfs == KNOB_MAX_DB - DBU_AT_FULL_SCALE, "50 Hz to 5 kHz, up to +10 dB");
        m.generator.store(generator::OSC_INT | generator::K1 | generator::PINK, Relaxed);
        let (on, mode, freq, _) = m.generator_settings();
        assert!(on && mode == generator_mode::PINK && freq == 1000.0);
        m.gen_level_db.store(OFF_DB);
        assert!(!m.generator_settings().0, "the level off");
        assert_eq!(knob_gain(OFF_DB), 0.0);
        assert!((knob_gain(20.0) - db_to_gain(10.0)).abs() < 1e-6);
    }

    #[test]
    fn leaders_are_the_odd_ones_of_linked_pairs() {
        assert_eq!(leader_slot(9, true), 8);
        assert_eq!(leader_slot(8, true), 8);
        assert_eq!(leader_slot(9, false), 9);
    }
}
