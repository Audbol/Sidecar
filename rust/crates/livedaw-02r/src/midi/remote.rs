//! MIDI 5/5's remotes (V2 MAN pp.165-180): up to four, each on its own MIDI
//! channel, turn the 02R's faders, TAPE and EFF encoders and [ON] keys into
//! another device's controls while the page shows (the 02R's own are local
//! off meanwhile).
//!
//! Emulated here: MIDI Machine Control (MIC 1-6 [ON] the transport, TAPE 1-8
//! [ON] locate the automix's capture points), the Programmable Mixer 01 and
//! the 03D (control changes as their maps have them, the ones the 02R itself
//! takes from them), another 02R (parameter changes) and a GM tone
//! generator (part volume and a chosen controller per part). The mixers'
//! messages coming back move the controls. BUS/AUX MASTER is the 02R's own
//! (the surface's); the XG, ProR3, REV500 and DAW pages aren't Sidecar's.

use super::{param_change, CcMap, CcPreset, CcTarget, MODEL, YAMAHA};
use crate::{params, Y2Strip};

/// MIDI 5/5's configurations, in the page's order.
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub enum Config {
    #[default]
    BusAux,
    Mmc,
    ProMix01,
    Y02R,
    Y03D,
    Gm,
    Xg,
    ProR3,
    Rev500,
    Daw,
}

impl Config {
    pub const ALL: [Config; 10] = [
        Config::BusAux,
        Config::Mmc,
        Config::ProMix01,
        Config::Y02R,
        Config::Y03D,
        Config::Gm,
        Config::Xg,
        Config::ProR3,
        Config::Rev500,
        Config::Daw,
    ];

    pub fn of_index(i: usize) -> Config {
        Self::ALL.get(i).copied().unwrap_or_default()
    }

    /// Whether Sidecar sends anything for it (BUS/AUX MASTER is the surface's own).
    pub fn emulated(self) -> bool {
        matches!(self, Config::Mmc | Config::ProMix01 | Config::Y02R | Config::Y03D | Config::Gm)
    }
}

/// A panel control while a remote has the panel.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Control {
    /// Faders 0-20: MIC 1-16, LINE 17/18-23/24, STEREO.
    Fader(usize),
    /// Encoders 0-17: TAPE 1-16, EFF 1-2 RTN.
    Encoder(usize),
    /// The faders' [ON] keys (0-20).
    On(usize),
    /// The encoders' [ON] keys (0-17).
    EncoderOn(usize),
}

impl Control {
    pub fn of(kind: i32, i: usize) -> Option<Control> {
        Some(match kind {
            0 if i < FADERS => Control::Fader(i),
            1 if i < ENCODERS => Control::Encoder(i),
            2 if i < FADERS => Control::On(i),
            3 if i < ENCODERS => Control::EncoderOn(i),
            _ => return None,
        })
    }

    /// Its code in an automix REMOTE event: kind × 32 + number.
    pub fn code(self) -> u16 {
        let (kind, i) = match self {
            Control::Fader(i) => (0, i),
            Control::Encoder(i) => (1, i),
            Control::On(i) => (2, i),
            Control::EncoderOn(i) => (3, i),
        };
        kind * 32 + i as u16
    }

    /// The control with code `code`.
    pub fn of_code(code: u16) -> Option<Control> {
        Control::of(i32::from(code / 32), usize::from(code % 32))
    }
}

pub const FADERS: usize = 21;
pub const ENCODERS: usize = 18;

/// The MMC transport commands MIC 1-6 [ON] send (p.168): REWIND, FAST FORWARD,
/// STOP, PLAY, PAUSE, RECORD (strobe).
const MMC_KEYS: [u8; 6] = [0x05, 0x04, 0x01, 0x02, 0x09, 0x06];

/// What a mixer remote's control is on the console it drives, in the 02R's
/// control change terms (the consoles' maps are their own controls'). The
/// remote 02R's own strips: MIC 1-16, LINE 17-24, TAPE 1-16, EFF, STEREO.
fn target(config: Config, c: Control) -> Option<CcTarget> {
    use CcTarget::*;
    let mixer = matches!(config, Config::ProMix01 | Config::Y03D);
    Some(match (c, config) {
        (Control::Fader(i @ 0..=15), _) => Fader(Y2Strip::Mic(i)),
        (Control::Fader(16), _) if mixer => Fader(Y2Strip::Line(0)),
        (Control::Fader(i @ 16..=19), Config::Y02R) => Fader(Y2Strip::Line(i - 16)),
        (Control::Fader(20), _) => Fader(Y2Strip::Stereo),
        (Control::Encoder(i @ 0..=15), Config::Y02R) => Fader(Y2Strip::Tape(i)),
        (Control::Encoder(i @ 0..=15), _) => Pan(Y2Strip::Mic(i), 0),
        (Control::Encoder(i @ 16..=17), _) => Fader(Y2Strip::Eff(i - 16)),
        (Control::On(i @ 0..=15), _) => On(Y2Strip::Mic(i)),
        (Control::On(16), _) if mixer => On(Y2Strip::Line(0)),
        (Control::On(i @ 16..=19), Config::Y02R) => On(Y2Strip::Line(i - 16)),
        (Control::On(20), _) => On(Y2Strip::Stereo),
        (Control::EncoderOn(i @ 16..=17), _) => On(Y2Strip::Eff(i - 16)),
        _ => return None,
    })
}

/// One of MIDI 5/5's four remotes: its settings and the values its controls show.
#[derive(Clone, Debug, PartialEq, Eq)]
pub struct Remote {
    pub on: bool,
    pub config: Config,
    /// Its MIDI channel (0-15).
    pub channel: u8,
    /// MMC's DEVICE NO (0-127; 127 all).
    pub device: u8,
    /// GM's CONTROLLER ASSIGN: what TAPE 1-16 send (pan, 10, at first).
    pub gm_cc: u8,
    pub faders: [u8; FADERS],
    pub encoders: [u8; ENCODERS],
    pub ons: [bool; FADERS],
    pub encoder_ons: [bool; ENCODERS],
    /// The control change map the remote mixer's controls send (Programmable Mixer 01's, 03D's).
    map: Option<Box<CcMap>>,
}

impl Default for Remote {
    fn default() -> Self {
        Remote {
            on: false,
            config: Config::BusAux,
            channel: 1,
            device: 127,
            gm_cc: 10,
            faders: [100; FADERS],
            encoders: [64; ENCODERS],
            ons: [true; FADERS],
            encoder_ons: [true; ENCODERS],
            map: None,
        }
    }
}

impl Remote {
    /// Its settings changed: a new configuration starts from its controls' first values.
    pub fn configure(&mut self, on: bool, config: Config, channel: u8, device: u8, gm_cc: u8) {
        if config != self.config {
            *self = Remote { config, ..Remote::default() };
            self.map = match config {
                Config::ProMix01 => Some(Box::new(CcMap::preset(CcPreset::ProMix01))),
                Config::Y03D => Some(Box::new(CcMap::preset(CcPreset::Y03D))),
                _ => None,
            };
        }
        self.on = on;
        self.channel = channel & 0xf;
        self.device = device & 0x7f;
        self.gm_cc = gm_cc & 0x7f;
    }

    /// Whether the remote takes control `c` (the others do nothing while it has the panel).
    pub fn handles(&self, c: Control) -> bool {
        match self.config {
            Config::Mmc => matches!(c, Control::On(0..=5) | Control::EncoderOn(0..=7)),
            Config::Gm => matches!(c, Control::Fader(0..=15) | Control::Encoder(0..=15) | Control::On(0..=15)),
            Config::ProMix01 | Config::Y03D => target(self.config, c).is_some_and(|t| self.cc_of(t).is_some()),
            Config::Y02R => target(self.config, c).is_some(),
            _ => false,
        }
    }

    /// What control `c` shows (-1 none): a fader's or encoder's value, an [ON]'s 1 or 0.
    pub fn value(&self, c: Control) -> i32 {
        if !self.handles(c) {
            return -1;
        }
        match c {
            Control::Fader(i) => i32::from(self.faders[i]),
            Control::Encoder(i) => i32::from(self.encoders[i]),
            Control::On(i) => i32::from(self.ons[i] && self.config != Config::Mmc),
            Control::EncoderOn(i) => i32::from(self.encoder_ons[i] && self.config != Config::Mmc),
        }
    }

    fn cc_of(&self, t: CcTarget) -> Option<u8> {
        self.map.as_ref()?.map.iter().position(|&m| m == Some(t)).map(|cc| cc as u8)
    }

    /// Control `c` operated: a fader or encoder to `value` (0-127), an [ON]
    /// pressed. `locate`: MMC's LOCATE of TAPE `k`'s point, the automix's
    /// capture `k` as (hours, minutes, seconds, frames, rate code 0 24, 1 25,
    /// 2 30 drop, 3 30). The messages it sends.
    pub fn operate(&mut self, c: Control, value: i32, locate: impl Fn(usize) -> Option<[u8; 5]>) -> Vec<Vec<u8>> {
        if !self.handles(c) {
            return Vec::new();
        }
        let v = value.clamp(0, 127) as u8;
        match c {
            Control::Fader(i) => self.faders[i] = v,
            Control::Encoder(i) => self.encoders[i] = v,
            Control::On(i) => self.ons[i] = !self.ons[i],
            Control::EncoderOn(i) => self.encoder_ons[i] = !self.encoder_ons[i],
        }
        let ch = self.channel;
        match self.config {
            Config::Mmc => match c {
                Control::On(k) => vec![vec![0xf0, 0x7f, self.device, 0x06, MMC_KEYS[k], 0xf7]],
                Control::EncoderOn(k) => match locate(k) {
                    Some([h, m, s, f, rate]) => {
                        vec![vec![
                            0xf0,
                            0x7f,
                            self.device,
                            0x06,
                            0x44,
                            0x06,
                            0x01,
                            (rate & 3) << 5 | (h & 0x1f),
                            m,
                            s,
                            f,
                            0,
                            0xf7,
                        ]]
                    }
                    None => Vec::new(),
                },
                _ => Vec::new(),
            },
            Config::Gm => match c {
                Control::Fader(i) | Control::On(i) => {
                    let level = if self.ons[i] { self.faders[i] } else { 0 };
                    vec![vec![0xb0 | i as u8, 7, level]]
                }
                Control::Encoder(i) => vec![vec![0xb0 | i as u8, self.gm_cc, v]],
                Control::EncoderOn(_) => Vec::new(),
            },
            Config::ProMix01 | Config::Y03D => {
                let Some(t) = target(self.config, c) else { return Vec::new() };
                let Some(cc) = self.cc_of(t) else { return Vec::new() };
                let value = match c {
                    Control::On(i) => 127 * u8::from(self.ons[i]),
                    Control::EncoderOn(i) => 127 * u8::from(self.encoder_ons[i]),
                    _ => v,
                };
                vec![vec![0xb0 | ch, cc, value]]
            }
            Config::Y02R => {
                let Some(t) = target(self.config, c) else { return Vec::new() };
                let (s, item, value) = match (t, c) {
                    (CcTarget::Fader(s), _) => (s, 0, v),
                    (CcTarget::On(s), Control::On(i)) => (s, 1, u8::from(self.ons[i])),
                    (CcTarget::On(s), Control::EncoderOn(i)) => (s, 1, u8::from(self.encoder_ons[i])),
                    _ => return Vec::new(),
                };
                vec![param_change(ch, params::index_of(s) * params::PER_STRIP + item, value)]
            }
            _ => Vec::new(),
        }
    }

    /// What the automix keeps of control `c` just operated: the value it went
    /// to, an [ON]'s new state, 1 for MMC's keys.
    pub fn recorded(&self, c: Control) -> u8 {
        match c {
            _ if self.config == Config::Mmc => 1,
            Control::On(i) => u8::from(self.ons[i]),
            Control::EncoderOn(i) => u8::from(self.encoder_ons[i]),
            Control::Fader(i) => self.faders[i],
            Control::Encoder(i) => self.encoders[i],
        }
    }

    /// An automix REMOTE event played back: control `code` to `value`; an [ON]
    /// only pressed if it shows otherwise (MMC's keys always). Nothing while
    /// the remote is off or the control isn't its configuration's.
    pub fn replay(&mut self, code: u16, value: u8, locate: impl Fn(usize) -> Option<[u8; 5]>) -> Vec<Vec<u8>> {
        let Some(c) = Control::of_code(code).filter(|&c| self.on && self.handles(c)) else { return Vec::new() };
        if matches!(c, Control::On(_) | Control::EncoderOn(_))
            && self.config != Config::Mmc
            && self.value(c) == i32::from(value != 0)
        {
            return Vec::new();
        }
        self.operate(c, i32::from(value), locate)
    }

    /// The panel's control showing target `t` of the remote console, if any.
    fn control_of(&self, t: CcTarget) -> Option<Control> {
        let all = (0..FADERS)
            .map(Control::Fader)
            .chain((0..ENCODERS).map(Control::Encoder))
            .chain((0..FADERS).map(Control::On))
            .chain((0..ENCODERS).map(Control::EncoderOn));
        all.into_iter().find(|&c| target(self.config, c) == Some(t))
    }

    fn show(&mut self, c: Control, v: u8) {
        match c {
            Control::Fader(i) => self.faders[i] = v,
            Control::Encoder(i) => self.encoders[i] = v,
            Control::On(i) => self.ons[i] = v != 0,
            Control::EncoderOn(i) => self.encoder_ons[i] = v != 0,
        }
    }

    /// A message from the remote console on its channel: the control showing
    /// what it changed moves (the mixers' control changes, a remote 02R's
    /// parameter changes). False when it isn't the remote's.
    pub fn receive(&mut self, msg: &[u8]) -> bool {
        if !self.on {
            return false;
        }
        match self.config {
            Config::ProMix01 | Config::Y03D if msg.len() >= 3 && msg[0] == 0xb0 | self.channel => {
                let t = self.map.as_ref().and_then(|m| m.map[(msg[1] & 0x7f) as usize]);
                if let Some((t, c)) = t.and_then(|t| Some(t).zip(self.control_of(t))) {
                    let v = msg[2] & 0x7f;
                    self.show(c, if matches!(t, CcTarget::On(_)) { u8::from(v >= 64) } else { v });
                }
                true
            }
            Config::Y02R if msg.len() == 10 && msg[..4] == [0xf0, YAMAHA, 0x10 | self.channel, MODEL] && msg[4] == 0 => {
                let a = (msg[5] as usize) << 7 | msg[6] as usize;
                let v = (msg[7] & 0xf) << 4 | (msg[8] & 0xf);
                if let Some(s) = params::strip(a / params::PER_STRIP) {
                    let t = match a % params::PER_STRIP {
                        0 => Some(CcTarget::Fader(s)),
                        1 => Some(CcTarget::On(s)),
                        _ => None,
                    };
                    if let Some(c) = t.and_then(|t| self.control_of(t)) {
                        self.show(c, v.min(127));
                    }
                }
                true
            }
            _ => false,
        }
    }

    /// The RCL icon: program change `pgm` (0-127) on the remote's channel
    /// (the mixers' scenes); nothing for the others.
    pub fn recall(&self, pgm: u8) -> Vec<Vec<u8>> {
        match self.config {
            Config::ProMix01 | Config::Y02R | Config::Y03D => vec![vec![0xc0 | self.channel, pgm & 0x7f]],
            _ => Vec::new(),
        }
    }

    /// CONNECT: GM's controls sent as the page shows them; a remote 02R asked
    /// for its faders and [ON]s (its answers move the controls). The other
    /// consoles' requests aren't in the manual: nothing.
    pub fn connect(&self) -> Vec<Vec<u8>> {
        match self.config {
            Config::Gm => (0..16)
                .flat_map(|i| {
                    let level = if self.ons[i] { self.faders[i] } else { 0 };
                    [vec![0xb0 | i as u8, 7, level], vec![0xb0 | i as u8, self.gm_cc, self.encoders[i]]]
                })
                .collect(),
            Config::Y02R => {
                let strips = (0..16)
                    .map(Y2Strip::Mic)
                    .chain((0..4).map(Y2Strip::Line))
                    .chain((0..16).map(Y2Strip::Tape))
                    .chain((0..2).map(Y2Strip::Eff))
                    .chain([Y2Strip::Stereo]);
                strips
                    .map(|s| {
                        let a = params::index_of(s) * params::PER_STRIP;
                        vec![0xf0, YAMAHA, 0x30 | self.channel, MODEL, 0x00, (a >> 7) as u8 & 0x7f, a as u8 & 0x7f, 2, 0xf7]
                    })
                    .collect()
            }
            _ => Vec::new(),
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn remote(config: Config) -> Remote {
        let mut r = Remote::default();
        r.configure(true, config, 4, 127, 10);
        r
    }

    #[test]
    fn mmc_runs_the_transport_and_locates() {
        let mut r = remote(Config::Mmc);
        let none = |_| None;
        assert_eq!(r.operate(Control::On(3), 0, none), vec![vec![0xf0, 0x7f, 0x7f, 0x06, 0x02, 0xf7]], "MIC 4: PLAY");
        assert_eq!(r.operate(Control::On(5), 0, none)[0][4], 0x06, "MIC 6: RECORD");
        assert!(r.operate(Control::Fader(0), 50, none).is_empty() && !r.handles(Control::On(6)));
        // TAPE 3: capture 3, 01:02:03.04 at 25 frames.
        let at = |k| (k == 2).then_some([1, 2, 3, 4, 1]);
        assert_eq!(
            r.operate(Control::EncoderOn(2), 0, at),
            vec![vec![0xf0, 0x7f, 0x7f, 0x06, 0x44, 0x06, 0x01, 0x21, 2, 3, 4, 0, 0xf7]]
        );
        assert_eq!(r.value(Control::On(0)), 0, "its keys stay dark");
    }

    #[test]
    fn mixers_by_their_maps() {
        let none = |_| None;
        // The Programmable Mixer 01: MIC 1's fader is its controller 0; its ON
        // controller 22; TAPE 1 its pan (44); EFF 2's encoder its return (18).
        let mut pm = remote(Config::ProMix01);
        assert_eq!(pm.operate(Control::Fader(0), 90, none), vec![vec![0xb4, 0, 90]]);
        assert_eq!(pm.operate(Control::On(0), 0, none), vec![vec![0xb4, 22, 0]]);
        assert_eq!(pm.operate(Control::Encoder(0), 20, none), vec![vec![0xb4, 44, 20]]);
        assert_eq!(pm.operate(Control::Encoder(17), 70, none), vec![vec![0xb4, 18, 70]]);
        assert!(!pm.handles(Control::Fader(17)), "LINE 19/20: nothing on it");
        // Its own messages move the controls.
        assert!(pm.receive(&[0xb4, 5, 33]));
        assert!(pm.receive(&[0xb4, 22, 127]));
        assert_eq!((pm.value(Control::Fader(5)), pm.value(Control::On(0))), (33, 1));
        assert!(!pm.receive(&[0xb3, 5, 33]), "another channel");
        // The 03D: MIC 1's fader 1, STEREO's ON 95; LINE 17/18's ON isn't in its map.
        let mut d3 = remote(Config::Y03D);
        assert_eq!(d3.operate(Control::Fader(0), 90, none), vec![vec![0xb4, 1, 90]]);
        assert_eq!(d3.operate(Control::On(20), 0, none), vec![vec![0xb4, 95, 0]]);
        assert!(!d3.handles(Control::On(16)));
    }

    #[test]
    fn another_02r_by_parameter_changes() {
        let mut r = remote(Config::Y02R);
        let none = |_| None;
        // TAPE 2's encoder: the remote's TAPE 2 fader; LINE 19/20 ON off.
        let tape = params::index_of(Y2Strip::Tape(1)) * params::PER_STRIP;
        assert_eq!(r.operate(Control::Encoder(1), 99, none), vec![param_change(4, tape, 99)]);
        let line = params::index_of(Y2Strip::Line(1)) * params::PER_STRIP + 1;
        assert_eq!(r.operate(Control::On(17), 0, none), vec![param_change(4, line, 0)]);
        // Its answers move the controls; CONNECT asks for 39 strips.
        assert!(r.receive(&param_change(4, tape, 12)));
        assert_eq!(r.value(Control::Encoder(1)), 12);
        assert_eq!(r.connect().len(), 39);
        assert_eq!(r.recall(9), vec![vec![0xc4, 9]]);
    }

    #[test]
    fn a_gm_tone_generator() {
        let mut r = remote(Config::Gm);
        let none = |_| None;
        // Part 3: its volume on channel 3; off sends 0, on its fader again.
        assert_eq!(r.operate(Control::Fader(2), 80, none), vec![vec![0xb2, 7, 80]]);
        assert_eq!(r.operate(Control::On(2), 0, none), vec![vec![0xb2, 7, 0]]);
        assert_eq!(r.operate(Control::On(2), 0, none), vec![vec![0xb2, 7, 80]]);
        r.configure(true, Config::Gm, 4, 127, 91);
        assert_eq!(r.operate(Control::Encoder(2), 30, none), vec![vec![0xb2, 91, 30]], "TAPE 3: reverb, as assigned");
        assert_eq!(r.connect().len(), 32);
        assert!(r.recall(1).is_empty() && !r.handles(Control::Fader(16)));
    }

    #[test]
    fn automix_codes_and_replays() {
        let all = (0..FADERS).map(Control::Fader).chain((0..ENCODERS).map(Control::Encoder));
        for c in all.chain((0..FADERS).map(Control::On)).chain((0..ENCODERS).map(Control::EncoderOn)) {
            assert_eq!(Control::of_code(c.code()), Some(c));
        }
        let mut r = Remote::default();
        r.configure(true, Config::Mmc, 0, 127, 10);
        let play = Control::On(3);
        assert_eq!(r.recorded(play), 1);
        assert_eq!(r.replay(play.code(), 1, |_| None).len(), 1);
        assert_eq!(r.replay(play.code(), 1, |_| None).len(), 1, "MMC's keys every time");
        r.on = false;
        assert!(r.replay(play.code(), 1, |_| None).is_empty(), "nothing while the remote is off");
    }
}
