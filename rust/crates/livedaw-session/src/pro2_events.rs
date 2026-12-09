//! A Midas PRO2's events and crossfades (Owner's Manual DOC02-DL2 Issue A, "OM", pp.85, 165-168,
//! 185-198): each scene's and point scene's events and the GLOBAL scene's (p.197), a scene's lock
//! (p.168), the crossfade groups (pp.195-197) and a crossfade's run with its manual control
//! (p.198).
//!
//! An event is outgoing (the PRO2 triggers it, on a scene's entry, exit or recall, Table 6) or
//! incoming (a MIDI message triggers it, Table 7). After its time offset it sends a MIDI message,
//! sets a GPIO closure, recalls LAST, NEXT or NOW, recalls a scene (Jump), shows its notes or runs
//! a crossfade. The internal events are LAST, NEXT, NOW, Jump and Notes (p.185: "triggered and
//! carried out entirely on the PRO2").
//!
//! A crossfade (pp.191-195) takes a level control of each member of its crossfade group (its
//! fader, mute or pan) from where it is to where the scene recalled puts it, over the fade up time
//! when that is higher, else the fade down time, at two rates (a % of the travel in a % of the
//! time; both 50 %: one rate). A recall that triggers crossfades applies the scene, then puts
//! their controls back where they were for the crossfades to take them there ([`before_recall`],
//! [`after_recall`]), so the safes and the recall scope hold as for any recall. The GLOBAL scene's
//! events trigger with every scene; a scene's own crossfade of a control overrides a global one of
//! it (p.197).
//!
//! Sidecar's readings, where the manual leaves it open:
//! - Entry is a recall of a scene that isn't the current one; Recall, of the current one (NOW on
//!   it: "reloaded, but not jogged to"); Exit, of another scene while this one is current. A
//!   global event triggers at most once a recall.
//! - The lock ("a 'break' in this loop", p.168): a locked scene's events, and the global ones on
//!   its recall, don't trigger; locking it ends its events still waiting and leaves its crossfades
//!   where they are. Events waiting when another scene is recalled go on (the lock stops them).
//! - Disable Event misses the event out in a rehearsal only, as Skip does a scene (p.186).
//! - NOW (the event) recalls the current scene again; Jump the scene numbered so. They run after
//!   the recall that triggered them, from the application's timer ([`take_recalls`]).
//! - Sidecar's MIDI input and output stand for every IO box's MIDI port: an incoming event of any
//!   box hears Sidecar's MIDI input; an outgoing one goes to Sidecar's MIDI output. An incoming
//!   event listens while its scene is the current one (the GLOBAL scene's always); its crossfade
//!   goes to the current scene's levels.
//! - A mute crossfade: a mute going on is a crossfade down and comes on at its end; one going off
//!   is a crossfade up and goes off as it starts (p.193).
//! - GPIO has no hardware here: a GPIO event sets its closure's state, which the screen shows.
//! - The example group holds every channel and VCA ("all possible crossfade sources", p.192)
//!   until it is edited; the groups the panels list are the VCAs (a POPulation group has no
//!   level of its own).
//! - Pausing (CANCEL) holds the crossfades running; those starting meanwhile wait with them.

use crate::console::StripIndex;
use crate::refs::StripRef;
use crate::show::{Scene, Show};
use crate::xml::Element;
use livedaw_engine::pro2::safe;
use livedaw_engine::{Engine, Profile, Strip, StripKind};
use std::collections::BTreeMap;
use std::fmt;
use std::sync::atomic::Ordering::Relaxed;
use std::sync::Arc;
use std::time::{Duration, Instant};

/// What an event is (the ADD MIDI, ADD GPIO, ADD INTERNAL and ADD CROSSFADE buttons, p.85; the
/// cue list's Type column, p.166): from what it does.
pub mod kind {
    pub const MIDI: i32 = 0;
    pub const GPIO: i32 = 1;
    pub const INTERNAL: i32 = 2;
    pub const XFADE: i32 = 3;
}

/// An outgoing event's "When..." (Table 6, p.189).
pub mod when {
    pub const ENTRY: i32 = 0;
    pub const EXIT: i32 = 1;
    pub const RECALL: i32 = 2;
    pub const ENTRY_RECALL: i32 = 3;
    pub const ENTRY_EXIT: i32 = 4;
    pub const ENTRY_EXIT_RECALL: i32 = 5;
    pub const COUNT: i32 = 6;

    pub fn on_entry(w: i32) -> bool {
        matches!(w, ENTRY | ENTRY_RECALL | ENTRY_EXIT | ENTRY_EXIT_RECALL)
    }
    pub fn on_exit(w: i32) -> bool {
        matches!(w, EXIT | ENTRY_EXIT | ENTRY_EXIT_RECALL)
    }
    pub fn on_recall(w: i32) -> bool {
        matches!(w, RECALL | ENTRY_RECALL | ENTRY_EXIT_RECALL)
    }
}

/// "Then do this..." (Tables 6 and 7).
pub mod action {
    pub const MIDI_TX: i32 = 0;
    pub const GPIO_TX: i32 = 1;
    pub const LAST: i32 = 2;
    pub const NEXT: i32 = 3;
    pub const NOW: i32 = 4;
    pub const JUMP: i32 = 5;
    pub const NOTES: i32 = 6;
    pub const XFADE: i32 = 7;
    pub const COUNT: i32 = 8;
}

/// A MIDI message's type (Tables 6-8).
pub mod msg {
    pub const NOTE_OFF: i32 = 0;
    pub const NOTE_ON: i32 = 1;
    /// Polyphonic key pressure.
    pub const AFTERTOUCH: i32 = 2;
    /// Channel pressure.
    pub const PRESSURE: i32 = 3;
    pub const CONTROL: i32 = 4;
    pub const PROGRAM: i32 = 5;
    pub const PITCH: i32 = 6;
    pub const COUNT: i32 = 7;
}

/// The level control a crossfade works on (p.192). The surround ones (divergences, centre and
/// LFE levels) come with surround panning, which Sidecar hasn't got.
pub mod param {
    pub const FADER: i32 = 0;
    pub const MUTE: i32 = 1;
    pub const PAN: i32 = 2;
    pub const COUNT: i32 = 3;
}

/// The longest time offset, ms.
pub const MAX_OFFSET_MS: i32 = 3_600_000;
/// The longest fade up or down time, ms.
pub const MAX_XFADE_MS: i32 = 600_000;
/// The IO boxes an event names (IO ID1 to IO ID 18).
pub const IO_BOXES: i32 = 18;
/// A box's GPIO closures.
pub const CLOSURES: i32 = 8;
/// The crossfade group that can't be deleted (p.197).
pub const EXAMPLE_GROUP: &str = "example group";

/// A MIDI message an event sends (MIDI TX) or waits for (an incoming one's "When...").
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct MidiSpec {
    /// IO ID 1-18; 0 any box (incoming).
    pub io: i32,
    /// 1-16; 0 any channel (incoming).
    pub channel: i32,
    pub msg: i32,
    /// The data bytes (a note A0-C7 is 21-96; a program 0-127).
    pub data: [i32; 2],
    /// Enable MIDI Byte 1 and 2: an incoming message must have those bytes (else any).
    pub enable: [bool; 2],
}

impl Default for MidiSpec {
    fn default() -> Self {
        Self { io: 1, channel: 1, msg: msg::PROGRAM, data: [0, 0], enable: [true, false] }
    }
}

impl MidiSpec {
    fn sanitised(self, incoming: bool) -> Self {
        let lo = if incoming { 0 } else { 1 };
        Self {
            io: self.io.clamp(lo, IO_BOXES),
            channel: self.channel.clamp(lo, 16),
            msg: self.msg.clamp(0, msg::COUNT - 1),
            data: [self.data[0].clamp(0, 127), self.data[1].clamp(0, 127)],
            enable: self.enable,
        }
    }

    /// How many data bytes its message has.
    pub fn data_bytes(m: i32) -> usize {
        match m {
            msg::PRESSURE | msg::PROGRAM => 1,
            _ => 2,
        }
    }

    fn status_kind(m: i32) -> u8 {
        match m {
            msg::NOTE_OFF => 0x80,
            msg::NOTE_ON => 0x90,
            msg::AFTERTOUCH => 0xa0,
            msg::CONTROL => 0xb0,
            msg::PROGRAM => 0xc0,
            msg::PRESSURE => 0xd0,
            _ => 0xe0,
        }
    }

    /// The bytes it sends.
    pub fn bytes(&self) -> Vec<u8> {
        let mut v = vec![Self::status_kind(self.msg) | ((self.channel.clamp(1, 16) - 1) as u8)];
        for d in &self.data[..Self::data_bytes(self.msg)] {
            v.push((*d).clamp(0, 127) as u8);
        }
        v
    }

    /// As Sidecar's scene MIDI sends it ("C0 05").
    pub fn text(&self) -> String {
        self.bytes().iter().map(|b| format!("{b:02X}")).collect::<Vec<_>>().join(" ")
    }

    /// Whether a received message is this one: its channel (or any), its type, the bytes enabled.
    /// A note on at velocity 0 is a note off.
    pub fn matches(&self, bytes: &[u8]) -> bool {
        let Some(&status) = bytes.first() else { return false };
        if !(0x80..0xf0).contains(&status) {
            return false;
        }
        let mut kind = status & 0xf0;
        if kind == 0x90 && bytes.get(2) == Some(&0) {
            kind = 0x80;
        }
        let channel = (status & 0x0f) as i32 + 1;
        if (self.channel != 0 && self.channel != channel) || kind != Self::status_kind(self.msg) {
            return false;
        }
        (0..Self::data_bytes(self.msg)).all(|i| !self.enable[i] || bytes.get(i + 1).map(|&b| b as i32) == Some(self.data[i]))
    }

    fn to_attr(self) -> String {
        format!(
            "{},{},{},{},{},{},{}",
            self.io, self.channel, self.msg, self.data[0], self.data[1], self.enable[0] as i32, self.enable[1] as i32
        )
    }

    fn from_attr(s: &str) -> Option<Self> {
        let v: Vec<i32> = s.split(',').map(|x| x.trim().parse().unwrap_or(0)).collect();
        (v.len() == 7).then(|| Self { io: v[0], channel: v[1], msg: v[2], data: [v[3], v[4]], enable: [v[5] != 0, v[6] != 0] })
    }
}

/// A GPIO TX's closure (Table 6: IO ID, Static Low or High, Closure 1-8).
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Gpio {
    pub io: i32,
    pub closure: i32,
    /// Static High (on); Static Low (off).
    pub high: bool,
}

impl Default for Gpio {
    fn default() -> Self {
        Self { io: 1, closure: 1, high: true }
    }
}

/// A crossfade event's settings (pp.191-194).
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Crossfade {
    /// The crossfade group (0: the example group).
    pub group: i32,
    pub param: i32,
    /// Faders Down and Faders Up, ms.
    pub down_ms: i32,
    pub up_ms: i32,
    /// % of Travel and % of Time of the first part, down and up.
    pub down: [i32; 2],
    pub up: [i32; 2],
}

impl Default for Crossfade {
    fn default() -> Self {
        Self { group: 0, param: param::FADER, down_ms: 2000, up_ms: 2000, down: [50, 50], up: [50, 50] }
    }
}

impl Crossfade {
    fn sanitised(self) -> Self {
        let pc = |v: [i32; 2]| [v[0].clamp(0, 100), v[1].clamp(0, 100)];
        Self {
            group: self.group.max(0),
            param: self.param.clamp(0, param::COUNT - 1),
            down_ms: self.down_ms.clamp(0, MAX_XFADE_MS),
            up_ms: self.up_ms.clamp(0, MAX_XFADE_MS),
            down: pc(self.down),
            up: pc(self.up),
        }
    }

    fn to_attr(self) -> String {
        format!(
            "{},{},{},{},{},{},{},{}",
            self.group, self.param, self.down_ms, self.up_ms, self.down[0], self.down[1], self.up[0], self.up[1]
        )
    }

    fn from_attr(s: &str) -> Option<Self> {
        let v: Vec<i32> = s.split(',').map(|x| x.trim().parse().unwrap_or(0)).collect();
        (v.len() == 8).then(|| Self {
            group: v[0],
            param: v[1],
            down_ms: v[2],
            up_ms: v[3],
            down: [v[4], v[5]],
            up: [v[6], v[7]],
        })
    }
}

/// Where a two-rate crossfade is at `x` of its time (0-1): `travel` of the way in `time` of the
/// time, then the rest (p.193).
pub fn curve(x: f32, travel: f32, time: f32) -> f32 {
    let (x, p, q) = (x.clamp(0.0, 1.0), travel.clamp(0.0, 1.0), time.clamp(0.0, 1.0));
    if x >= 1.0 {
        1.0
    } else if x <= q && q > 0.0 {
        p * x / q
    } else if q >= 1.0 {
        p
    } else {
        p + (1.0 - p) * (x - q) / (1.0 - q)
    }
}

/// An event (p.186, the Edit Event window).
#[derive(Clone, Debug, PartialEq)]
pub struct Pro2Event {
    pub name: String,
    /// Disable Event: missed out in a rehearsal.
    pub disabled: bool,
    /// Triggered by an external device (`trigger`), not by the scene (`when`).
    pub incoming: bool,
    pub when: i32,
    /// An incoming event's MIDI message.
    pub trigger: MidiSpec,
    /// Time Offset, ms.
    pub offset_ms: i32,
    pub action: i32,
    /// MIDI TX's message.
    pub midi: MidiSpec,
    pub gpio: Gpio,
    /// Jump's scene number (hundredths, as `Scene::number`).
    pub jump: i32,
    /// A Notes event's notes.
    pub notes: String,
    pub xfade: Crossfade,
}

impl Default for Pro2Event {
    fn default() -> Self {
        Self {
            name: String::new(),
            disabled: false,
            incoming: false,
            when: when::ENTRY,
            trigger: MidiSpec { io: 0, channel: 0, ..MidiSpec::default() },
            offset_ms: 0,
            action: action::NOTES,
            midi: MidiSpec::default(),
            gpio: Gpio::default(),
            jump: 0,
            notes: String::new(),
            xfade: Crossfade::default(),
        }
    }
}

impl Pro2Event {
    /// A new event of `kind` (ADD MIDI, ADD GPIO, ADD INTERNAL, ADD CROSSFADE). An internal one
    /// starts as a Notes event (a LAST, NEXT or Jump on entry would move on by itself).
    pub fn new(k: i32) -> Self {
        let (name, action) = match k {
            kind::MIDI => ("MIDI Event", action::MIDI_TX),
            kind::GPIO => ("GPIO Event", action::GPIO_TX),
            kind::XFADE => ("Crossfade", action::XFADE),
            _ => ("Internal Event", action::NOTES),
        };
        Self { name: name.into(), action, ..Self::default() }
    }

    /// Its type, from what it does.
    pub fn kind(&self) -> i32 {
        match self.action {
            action::MIDI_TX => kind::MIDI,
            action::GPIO_TX => kind::GPIO,
            action::XFADE => kind::XFADE,
            _ => kind::INTERNAL,
        }
    }

    pub fn sanitised(mut self) -> Self {
        self.when = self.when.clamp(0, when::COUNT - 1);
        self.trigger = self.trigger.sanitised(true);
        self.offset_ms = self.offset_ms.clamp(0, MAX_OFFSET_MS);
        self.action = self.action.clamp(0, action::COUNT - 1);
        self.midi = self.midi.sanitised(false);
        self.gpio =
            Gpio { io: self.gpio.io.clamp(1, IO_BOXES), closure: self.gpio.closure.clamp(1, CLOSURES), high: self.gpio.high };
        self.jump = self.jump.clamp(0, crate::pro2_scenes::MAX_NUMBER);
        self.xfade = self.xfade.sanitised();
        self
    }

    pub fn to_xml(&self) -> Element {
        let mut e = Element::new("Event");
        e.set("name", &self.name).set("when", self.when).set("act", self.action);
        if self.disabled {
            e.set_bool("off", true);
        }
        if self.incoming {
            e.set_bool("in", true);
        }
        if self.offset_ms != 0 {
            e.set("ofs", self.offset_ms);
        }
        e.set("trig", self.trigger.to_attr()).set("midi", self.midi.to_attr());
        e.set("gpio", format!("{},{},{}", self.gpio.io, self.gpio.closure, self.gpio.high as i32));
        if self.jump != 0 {
            e.set("jump", self.jump);
        }
        if !self.notes.is_empty() {
            e.set("notes", &self.notes);
        }
        e.set("xf", self.xfade.to_attr());
        e
    }

    pub fn from_xml(e: &Element) -> Self {
        let d = Self::default();
        let gpio: Vec<i32> = e.str_or("gpio", "").split(',').map(|x| x.trim().parse().unwrap_or(0)).collect();
        Self {
            name: e.str_or("name", "").to_owned(),
            disabled: e.bool_or("off", false),
            incoming: e.bool_or("in", false),
            when: e.int_or("when", d.when),
            trigger: MidiSpec::from_attr(e.str_or("trig", "")).unwrap_or(d.trigger),
            offset_ms: e.int_or("ofs", 0),
            action: e.int_or("act", d.action),
            midi: MidiSpec::from_attr(e.str_or("midi", "")).unwrap_or(d.midi),
            gpio: if gpio.len() == 3 { Gpio { io: gpio[0], closure: gpio[1], high: gpio[2] != 0 } } else { d.gpio },
            jump: e.int_or("jump", 0),
            notes: e.str_or("notes", "").to_owned(),
            xfade: Crossfade::from_attr(e.str_or("xf", "")).unwrap_or(d.xfade),
        }
        .sanitised()
    }
}

/// A scene's events and its lock (`Scene::pro2_events`, saved with it).
#[derive(Clone, Debug, Default, PartialEq)]
pub struct Pro2SceneEvents {
    pub events: Vec<Pro2Event>,
    /// Lock (p.168): its events and crossfades held.
    pub lock: bool,
}

impl Pro2SceneEvents {
    pub fn is_empty(&self) -> bool {
        self.events.is_empty() && !self.lock
    }

    /// `<Pro2Events lock="1"><Event ../></Pro2Events>`, or None when there is nothing.
    pub fn to_xml(&self) -> Option<Element> {
        if self.is_empty() {
            return None;
        }
        let mut e = Element::new("Pro2Events");
        if self.lock {
            e.set_bool("lock", true);
        }
        for ev in &self.events {
            e.add(ev.to_xml());
        }
        Some(e)
    }

    pub fn from_xml(e: Option<&Element>) -> Self {
        let Some(e) = e else { return Self::default() };
        Self { events: e.children_named("Event").map(Pro2Event::from_xml).collect(), lock: e.bool_or("lock", false) }
    }
}

/// A crossfade group's member (p.196: inputs, auxes, returns, matrices, masters and groups).
#[derive(Clone, Copy, Debug, PartialEq, Eq, Hash)]
pub enum Member {
    Strip(StripRef),
    /// A VCA, 0-based.
    Vca(usize),
}

impl Member {
    fn to_text(self) -> String {
        match self {
            Member::Strip(r) => r.to_string(),
            Member::Vca(i) => format!("vca:{i}"),
        }
    }

    fn parse(s: &str) -> Option<Self> {
        let s = s.trim();
        if s.is_empty() {
            return None;
        }
        Some(match s.strip_prefix("vca:") {
            Some(i) => Member::Vca(i.parse().ok()?),
            None => Member::Strip(StripRef::parse(s)),
        })
    }
}

/// Every crossfade source of the console, in the screen's order: the inputs, aux returns, aux
/// sends, matrices, masters, then the VCAs.
pub fn sources(engine: &Engine) -> Vec<Member> {
    let mut v = Vec::new();
    for k in [StripKind::Channel, StripKind::Aux, StripKind::Bus, StripKind::Matrix, StripKind::Main] {
        v.extend(engine.strips(k).iter().map(|s| Member::Strip(StripRef::of(s))));
    }
    v.extend((0..engine.num_dcas()).map(Member::Vca));
    v
}

/// A crossfade group (pp.195-197).
#[derive(Clone, Debug, PartialEq)]
pub struct XfadeGroup {
    pub name: String,
    /// None: every source (the example group, until edited).
    pub members: Option<Vec<Member>>,
}

impl XfadeGroup {
    pub fn members(&self, engine: &Engine) -> Vec<Member> {
        self.members.clone().unwrap_or_else(|| sources(engine))
    }
}

/// An event waiting for its time offset.
#[derive(Clone)]
struct Pending {
    event: Pro2Event,
    /// Its scene's number (None: the GLOBAL scene's).
    scene: Option<i32>,
    /// Its place in its scene's events.
    index: usize,
    at: Instant,
    due: Instant,
    /// A crossfade's controls and where the recall puts them.
    targets: Vec<(XParam, f32)>,
}

/// A control a crossfade takes.
#[derive(Clone)]
pub enum XParam {
    Fader(Arc<Strip>),
    Mute(Arc<Strip>),
    Pan(Arc<Strip>),
    VcaLevel(usize),
    VcaMute(usize),
}

impl XParam {
    fn of(engine: &Engine, index: &StripIndex, m: Member, p: i32) -> Option<Self> {
        match m {
            Member::Strip(r) => {
                let s = index.find(&r)?.clone();
                Some(match p {
                    param::MUTE => XParam::Mute(s),
                    param::PAN => XParam::Pan(s),
                    _ => XParam::Fader(s),
                })
            }
            Member::Vca(i) if i < engine.num_dcas() => match p {
                param::MUTE => Some(XParam::VcaMute(i)),
                param::PAN => None,
                _ => Some(XParam::VcaLevel(i)),
            },
            Member::Vca(_) => None,
        }
    }

    /// Its value: a level or pan, a mute 1 (on) or 0.
    pub fn get(&self, engine: &Engine) -> Option<f32> {
        let b = |v: bool| if v { 1.0 } else { 0.0 };
        Some(match self {
            XParam::Fader(s) => s.params.fader_db.load(),
            XParam::Mute(s) => b(s.params.mute.load(Relaxed)),
            XParam::Pan(s) => s.params.pan.load(),
            XParam::VcaLevel(i) => engine.controls.dcas.get(*i)?.fader_db.load(),
            XParam::VcaMute(i) => b(engine.controls.dcas.get(*i)?.mute.load(Relaxed)),
        })
    }

    pub fn set(&self, engine: &Engine, v: f32) {
        match self {
            XParam::Fader(s) => s.params.fader_db.store(v),
            XParam::Mute(s) => s.params.mute.store(v >= 0.5, Relaxed),
            XParam::Pan(s) => s.params.pan.store(v),
            XParam::VcaLevel(i) => {
                if let Some(d) = engine.controls.dcas.get(*i) {
                    d.fader_db.store(v);
                }
            }
            XParam::VcaMute(i) => {
                if let Some(d) = engine.controls.dcas.get(*i) {
                    d.mute.store(v >= 0.5, Relaxed);
                }
            }
        }
    }

    pub fn same(&self, o: &XParam) -> bool {
        match (self, o) {
            (XParam::Fader(a), XParam::Fader(b)) | (XParam::Mute(a), XParam::Mute(b)) | (XParam::Pan(a), XParam::Pan(b)) => {
                Arc::ptr_eq(a, b)
            }
            (XParam::VcaLevel(a), XParam::VcaLevel(b)) | (XParam::VcaMute(a), XParam::VcaMute(b)) => a == b,
            _ => false,
        }
    }

    fn is_switch(&self) -> bool {
        matches!(self, XParam::Mute(_) | XParam::VcaMute(_))
    }

    /// The level's fader law (None: a pan or a mute, which move straight).
    fn law(&self, engine: &Engine) -> Option<livedaw_dsp::fader::FaderLaw> {
        let spec = engine.profile().spec();
        match self {
            XParam::Fader(s) => Some(spec.fader_for(s.kind())),
            XParam::VcaLevel(_) => Some(spec.fader),
            _ => None,
        }
    }
}

/// How near a control has to stay to what a crossfade wrote, before it counts as moved by hand
/// (dB, or pan units) and leaves the crossfade, as a scene fade does (`show::FADE_TAKEOVER`).
const TAKEOVER: f32 = 0.01;
/// Below this a crossfade has nothing to do.
const SAME: f32 = 1e-4;

/// A crossfade under way.
#[derive(Clone)]
struct Running {
    param: XParam,
    from: f32,
    to: f32,
    ms: f32,
    /// % of travel and of time, as fractions.
    travel: f32,
    time: f32,
    up: bool,
    start: Instant,
    written: f32,
    /// The scene whose event it is (None: global, or incoming on the GLOBAL scene).
    scene: Option<i32>,
}

impl Running {
    fn at(&self, engine: &Engine, now: Instant) -> (f32, bool) {
        let x = (now.saturating_duration_since(self.start).as_secs_f32() * 1000.0 / self.ms.max(1.0)).clamp(0.0, 1.0);
        if x >= 1.0 {
            return (self.to, true);
        }
        if self.param.is_switch() {
            return (self.from, false); // a mute comes on at the end
        }
        let c = curve(x, self.travel, self.time);
        let v = match self.param.law(engine) {
            Some(law) => {
                let (a, b) = (law.to_pos(self.from), law.to_pos(self.to));
                law.to_db(a + c * (b - a))
            }
            None => self.from + c * (self.to - self.from),
        };
        (v, false)
    }
}

/// The crossfade the Automation screen's graph shows (p.194): the longest under way.
#[derive(Clone, Copy, Debug, PartialEq)]
pub struct Progress {
    /// How far through its time, 0-1.
    pub elapsed: f32,
    pub travel: f32,
    pub time: f32,
    pub up: bool,
    pub ms: f32,
}

/// What the events keep in a show (`Pro2Automation::events`): the GLOBAL scene's events and the
/// crossfade groups (saved), and what runs.
#[derive(Clone)]
pub struct Pro2Events {
    /// The GLOBAL CROSSFADE AND EVENTS scene's events.
    pub global: Vec<Pro2Event>,
    /// The crossfade groups, the example group first.
    pub groups: Vec<XfadeGroup>,
    /// What the events' COPY took (not saved).
    pub copied: Option<Pro2Event>,
    /// The last Notes event that came: its name and notes (not saved).
    pub notes: Option<(String, String)>,
    /// The GPIO closures the events set: (IO box, closure) to high (not saved).
    pub gpio: BTreeMap<(i32, i32), bool>,
    pending: Vec<Pending>,
    running: Vec<Running>,
    paused: Option<Instant>,
    /// LAST, NEXT, NOW and Jump due (`action`, the scene's index for Jump), for the application.
    recalls: Vec<(i32, i32)>,
}

impl Default for Pro2Events {
    fn default() -> Self {
        Self {
            global: Vec::new(),
            groups: vec![XfadeGroup { name: EXAMPLE_GROUP.into(), members: None }],
            copied: None,
            notes: None,
            gpio: BTreeMap::new(),
            pending: Vec::new(),
            running: Vec::new(),
            paused: None,
            recalls: Vec::new(),
        }
    }
}

impl fmt::Debug for Pro2Events {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        f.debug_struct("Pro2Events")
            .field("global", &self.global)
            .field("groups", &self.groups)
            .field("pending", &self.pending.len())
            .field("running", &self.running.len())
            .finish_non_exhaustive()
    }
}

impl Pro2Events {
    /// Whether anything is saved beyond a new show's.
    pub fn is_default(&self) -> bool {
        self.global.is_empty() && self.groups == Self::default().groups
    }

    /// Into the show's `<Pro2Automation>`.
    pub fn write_xml(&self, parent: &mut Element) {
        if !self.global.is_empty() {
            let g = parent.add_new("GlobalEvents");
            for ev in &self.global {
                g.add(ev.to_xml());
            }
        }
        if self.groups != Self::default().groups {
            let x = parent.add_new("XfadeGroups");
            for grp in &self.groups {
                let e = x.add_new("G");
                e.set("name", &grp.name);
                match &grp.members {
                    None => {
                        e.set_bool("all", true);
                    }
                    Some(m) => {
                        e.set("members", m.iter().map(|m| m.to_text()).collect::<Vec<_>>().join(","));
                    }
                }
            }
        }
    }

    pub fn read_xml(parent: Option<&Element>) -> Self {
        let mut ev = Self::default();
        let Some(p) = parent else { return ev };
        if let Some(g) = p.child("GlobalEvents") {
            ev.global = g.children_named("Event").map(Pro2Event::from_xml).collect();
        }
        if let Some(x) = p.child("XfadeGroups") {
            let groups: Vec<XfadeGroup> = x
                .children_named("G")
                .map(|e| XfadeGroup {
                    name: e.str_or("name", "").to_owned(),
                    members: (!e.bool_or("all", false))
                        .then(|| e.str_or("members", "").split(',').filter_map(Member::parse).collect()),
                })
                .collect();
            if !groups.is_empty() {
                ev.groups = groups;
            }
        }
        ev
    }

    /// Whether events wait or crossfades run: the application's timer keeps going.
    pub fn is_busy(&self) -> bool {
        !self.pending.is_empty() || !self.running.is_empty() || !self.recalls.is_empty()
    }

    /// 0 no crossfade under way, 1 running, 2 paused (p.198).
    pub fn xfade_state(&self) -> i32 {
        match (self.running.is_empty(), self.paused.is_some()) {
            (true, _) => 0,
            (false, false) => 1,
            (false, true) => 2,
        }
    }

    /// The crossfade the graph shows.
    pub fn progress(&self, now: Instant) -> Option<Progress> {
        let at = self.paused.unwrap_or(now);
        let r = self.running.iter().max_by(|a, b| a.ms.total_cmp(&b.ms))?;
        let elapsed = (at.saturating_duration_since(r.start).as_secs_f32() * 1000.0 / r.ms.max(1.0)).clamp(0.0, 1.0);
        Some(Progress { elapsed, travel: r.travel, time: r.time, up: r.up, ms: r.ms })
    }

    /// The events waiting: their scene's number (None: GLOBAL), place, ms to go and of the offset.
    pub fn waiting(&self, now: Instant) -> Vec<(Option<i32>, usize, u32, u32)> {
        self.pending
            .iter()
            .map(|p| {
                let left = p.due.saturating_duration_since(now).as_millis() as u32;
                let total = p.due.saturating_duration_since(p.at).as_millis() as u32;
                (p.scene, p.index, left, total)
            })
            .collect()
    }

    /// The LAST, NEXT, NOW and Jump events due, in order: what to recall (`action`, the scene's
    /// index for Jump). Taking them clears them.
    pub fn take_recalls(&mut self) -> Vec<(i32, i32)> {
        std::mem::take(&mut self.recalls)
    }

    /// The first of them, taken.
    pub fn next_recall(&mut self) -> Option<(i32, i32)> {
        (!self.recalls.is_empty()).then(|| self.recalls.remove(0))
    }

    /// CANCEL during a crossfade: it pauses; again while paused, it ends where it is. False: no
    /// crossfade under way.
    pub fn press_cancel(&mut self, now: Instant) -> bool {
        if self.running.is_empty() {
            return false;
        }
        if self.paused.is_some() {
            self.running.clear();
            self.paused = None;
        } else {
            self.paused = Some(now);
        }
        true
    }

    /// NOW while paused: the crossfade goes on. False: none is paused.
    pub fn press_now(&mut self, now: Instant) -> bool {
        let Some(at) = self.paused.take() else { return false };
        let held = now.saturating_duration_since(at);
        for r in &mut self.running {
            r.start += held;
        }
        true
    }

    /// OK during a crossfade: to its end at once. False: none under way.
    pub fn press_ok(&mut self, engine: &Engine) -> bool {
        if self.running.is_empty() {
            return false;
        }
        for r in self.running.drain(..) {
            let moved = r.param.get(engine).is_none_or(|v| (v - r.written).abs() > TAKEOVER);
            if !moved {
                r.param.set(engine, r.to);
            }
        }
        self.paused = None;
        true
    }

    /// Everything that waits or runs stops where it is (a show loaded, another console).
    pub fn stop(&mut self) {
        self.pending.clear();
        self.running.clear();
        self.recalls.clear();
        self.paused = None;
    }

    fn group(&self, g: i32) -> Option<&XfadeGroup> {
        usize::try_from(g).ok().and_then(|g| self.groups.get(g))
    }

    /// New: a crossfade group named `name`, at the end. Its index.
    pub fn add_group(&mut self, name: &str) -> usize {
        let name = if name.trim().is_empty() { format!("Group {}", self.groups.len()) } else { name.trim().to_owned() };
        self.groups.push(XfadeGroup { name, members: Some(Vec::new()) });
        self.groups.len() - 1
    }

    pub fn rename_group(&mut self, g: usize, name: &str) -> bool {
        match self.groups.get_mut(g) {
            Some(grp) if !name.trim().is_empty() => {
                grp.name = name.trim().to_owned();
                true
            }
            _ => false,
        }
    }

    /// ADD or REMOVE of `m` in group `g` (an example group of every source is listed first).
    pub fn set_member(&mut self, engine: &Engine, g: usize, m: Member, on: bool) -> bool {
        let Some(grp) = self.groups.get_mut(g) else { return false };
        let mut list = grp.members(engine);
        let has = list.contains(&m);
        if on == has {
            return false;
        }
        if on {
            // In the sources' order.
            let order = sources(engine);
            let at = order.iter().position(|x| *x == m);
            let pos = list.iter().position(|x| order.iter().position(|y| y == x) > at).unwrap_or(list.len());
            list.insert(pos, m);
        } else {
            list.retain(|x| *x != m);
        }
        grp.members = Some(list);
        true
    }
}

// ---- editing ---------------------------------------------------------------------------------

/// Scene `scene`'s events, or the GLOBAL scene's (`scene` < 0). None: no such scene, or a scene
/// that is a file added to the show.
pub fn events(show: &Show, scene: i32) -> Option<&Vec<Pro2Event>> {
    if scene < 0 {
        return Some(&show.pro2.events.global);
    }
    show.scene(scene).filter(|s| s.item.is_none()).map(|s| &s.pro2_events.events)
}

fn events_mut(show: &mut Show, scene: i32) -> Option<&mut Vec<Pro2Event>> {
    if scene < 0 {
        return Some(&mut show.pro2.events.global);
    }
    show.scene_mut(scene).filter(|s| s.item.is_none()).map(|s| &mut s.pro2_events.events)
}

pub fn event(show: &Show, scene: i32, i: usize) -> Option<&Pro2Event> {
    events(show, scene)?.get(i)
}

/// ADD MIDI, ADD GPIO, ADD INTERNAL, ADD CROSSFADE: a new event at the end of the scene's. Its
/// place.
pub fn add(show: &mut Show, scene: i32, k: i32) -> Option<usize> {
    let list = events_mut(show, scene)?;
    list.push(Pro2Event::new(k));
    Some(list.len() - 1)
}

/// The Edit Event window's changes, which are live (p.85).
pub fn set(show: &mut Show, scene: i32, i: usize, e: Pro2Event) -> bool {
    match events_mut(show, scene).and_then(|l| l.get_mut(i)) {
        Some(x) => {
            *x = e.sanitised();
            true
        }
        None => false,
    }
}

pub fn remove(show: &mut Show, scene: i32, i: usize) -> bool {
    match events_mut(show, scene) {
        Some(l) if i < l.len() => {
            l.remove(i);
            true
        }
        _ => false,
    }
}

/// Copy (the right-click menu, p.85).
pub fn copy(show: &mut Show, scene: i32, i: usize) -> bool {
    let Some(e) = event(show, scene, i).cloned() else { return false };
    show.pro2.events.copied = Some(e);
    true
}

/// Paste: the copied event at the end of the scene's. Its place.
pub fn paste(show: &mut Show, scene: i32) -> Option<usize> {
    let e = show.pro2.events.copied.clone()?;
    let list = events_mut(show, scene)?;
    list.push(e);
    Some(list.len() - 1)
}

/// TEST EVENT (p.186): the outgoing MIDI or GPIO event sent now. False: it isn't one.
pub fn test_event(show: &mut Show, scene: i32, i: usize) -> bool {
    let Some(e) = event(show, scene, i).cloned() else { return false };
    match e.action {
        action::MIDI_TX => show.push_midi(e.midi.text()),
        action::GPIO_TX => {
            show.pro2.events.gpio.insert((e.gpio.io, e.gpio.closure), e.gpio.high);
        }
        _ => return false,
    }
    true
}

/// The Crossfade Groups screen's Delete: not the example group (p.197). The crossfades of it go to
/// the example group; those of the groups after it keep to theirs.
pub fn remove_group(show: &mut Show, g: usize) -> bool {
    if g == 0 || g >= show.pro2.events.groups.len() {
        return false;
    }
    show.pro2.events.groups.remove(g);
    let fix = |e: &mut Pro2Event| {
        if e.xfade.group as usize == g {
            e.xfade.group = 0;
        } else if e.xfade.group as usize > g {
            e.xfade.group -= 1;
        }
    };
    show.pro2.events.global.iter_mut().for_each(fix);
    for i in 0..show.scenes().len() as i32 {
        if let Some(s) = show.scene_mut(i) {
            s.pro2_events.events.iter_mut().for_each(fix);
        }
    }
    true
}

/// A scene's lock (p.168). Locking it ends its events still waiting and its crossfades where they
/// are.
pub fn set_lock(show: &mut Show, scene: i32, on: bool) -> bool {
    let number = crate::pro2_scenes::numbers(show.scenes()).get(scene.max(0) as usize).copied();
    let Some(s) = show.scene_mut(scene).filter(|s| s.item.is_none()) else { return false };
    s.pro2_events.lock = on;
    if on {
        let ev = &mut show.pro2.events;
        ev.pending.retain(|p| p.scene.is_none() || p.scene != number);
        ev.running.retain(|r| r.scene.is_none() || r.scene != number);
        if ev.running.is_empty() {
            ev.paused = None;
        }
    }
    true
}

// ---- triggering ------------------------------------------------------------------------------

/// An event a recall or a MIDI message triggered.
struct Fired {
    event: Pro2Event,
    scene: Option<i32>,
    index: usize,
}

/// What a recall of a scene triggers, and the controls its crossfades take as they were before it
/// (`Show::recall_scene`, [`after_recall`]).
pub struct Triggered {
    index: i32,
    fired: Vec<Fired>,
    before: Vec<(XParam, f32)>,
}

/// The controls of `x`'s group members.
fn xparams(ev: &Pro2Events, engine: &Engine, index: &StripIndex, x: &Crossfade) -> Vec<XParam> {
    let Some(g) = ev.group(x.group).or_else(|| ev.groups.first()) else { return Vec::new() };
    g.members(engine).into_iter().filter_map(|m| XParam::of(engine, index, m, x.param)).collect()
}

/// Before a recall of scene `index` on a PRO2: the events it triggers (the scene left's exit
/// events, its own entry or recall events, the GLOBAL scene's), and their crossfades' controls as
/// they are now.
pub fn before_recall(show: &Show, engine: &Engine, index: i32) -> Option<Triggered> {
    if engine.profile() != Profile::MidasPro2 || show.scene(index).is_none() {
        return None;
    }
    let prev = show.current_scene();
    let numbers = crate::pro2_scenes::numbers(show.scenes());
    let number = |i: i32| usize::try_from(i).ok().and_then(|i| numbers.get(i).copied());
    let rehearsal = show.pro2.rehearsal;
    let live = |e: &Pro2Event| !e.incoming && !(e.disabled && rehearsal);
    let locked = |i: i32| show.scene(i).is_some_and(|s| s.pro2_events.lock);
    let entering = prev != index;
    let mut fired = Vec::new();
    if !locked(index) && !(entering && locked(prev)) {
        for (k, e) in show.pro2.events.global.iter().enumerate().filter(|(_, e)| live(e)) {
            let w = e.when;
            let hit = if entering { when::on_entry(w) || (prev >= 0 && when::on_exit(w)) } else { when::on_recall(w) };
            if hit {
                fired.push(Fired { event: e.clone(), scene: None, index: k });
            }
        }
    }
    if entering && !locked(prev) {
        if let Some(s) = show.scene(prev) {
            for (k, e) in s.pro2_events.events.iter().enumerate().filter(|(_, e)| live(e) && when::on_exit(e.when)) {
                fired.push(Fired { event: e.clone(), scene: number(prev), index: k });
            }
        }
    }
    if !locked(index) {
        if let Some(s) = show.scene(index) {
            for (k, e) in s.pro2_events.events.iter().enumerate().filter(|(_, e)| live(e)) {
                if (entering && when::on_entry(e.when)) || (!entering && when::on_recall(e.when)) {
                    fired.push(Fired { event: e.clone(), scene: number(index), index: k });
                }
            }
        }
    }
    let strips = StripIndex::new(engine);
    let mut before: Vec<(XParam, f32)> = Vec::new();
    for f in fired.iter().filter(|f| f.event.action == action::XFADE) {
        for p in xparams(&show.pro2.events, engine, &strips, &f.event.xfade) {
            if !before.iter().any(|(q, _)| q.same(&p)) {
                if let Some(v) = p.get(engine) {
                    before.push((p, v));
                }
            }
        }
    }
    Some(Triggered { index, fired, before })
}

/// After the recall: the crossfades' controls back where they were, for the crossfades to take
/// them where the recall put them; each event now, or after its time offset.
pub fn after_recall(show: &mut Show, engine: &Engine, t: Triggered, now: Instant) {
    if show.current_scene() != t.index {
        return; // nothing was recalled (a skipped scene)
    }
    // Crossfades still running from before end where the recall set their controls; those of
    // controls it left (safes, scope) go on.
    if let Some(scene) = show.scene(t.index) {
        let set: Vec<bool> = show.pro2.events.running.iter().map(|r| scene_value(scene, engine, &r.param).is_some()).collect();
        let mut i = 0;
        show.pro2.events.running.retain(|_| {
            i += 1;
            !set[i - 1]
        });
        if show.pro2.events.running.is_empty() {
            show.pro2.events.paused = None;
        }
    }
    let strips = StripIndex::new(engine);
    // Global ones first, so that a scene's crossfade of a control wins (p.197).
    let mut order: Vec<usize> = (0..t.fired.len()).filter(|&i| t.fired[i].scene.is_none()).collect();
    order.extend((0..t.fired.len()).filter(|&i| t.fired[i].scene.is_some()));
    let mut taken: Vec<(XParam, f32, f32, usize)> = Vec::new(); // control, before, target, fired
    for &fi in &order {
        let f = &t.fired[fi];
        if f.event.action != action::XFADE {
            continue;
        }
        for p in xparams(&show.pro2.events, engine, &strips, &f.event.xfade) {
            let (Some(target), Some(was)) = (p.get(engine), t.before.iter().find(|(q, _)| q.same(&p)).map(|(_, v)| *v)) else {
                continue;
            };
            if (target - was).abs() <= SAME {
                continue;
            }
            taken.retain(|(q, ..)| !q.same(&p));
            taken.push((p, was, target, fi));
        }
    }
    for (p, was, ..) in &taken {
        p.set(engine, *was);
        show.pro2.events.running.retain(|r| !r.param.same(p));
    }
    for (fi, f) in t.fired.into_iter().enumerate() {
        let targets: Vec<(XParam, f32)> = taken.iter().filter(|x| x.3 == fi).map(|x| (x.0.clone(), x.2)).collect();
        if f.event.action == action::XFADE && targets.is_empty() {
            continue; // nothing of its group moves
        }
        let due = now + Duration::from_millis(f.event.offset_ms.max(0) as u64);
        let p = Pending { event: f.event, scene: f.scene, index: f.index, at: now, due, targets };
        if p.due <= now {
            fire(show, engine, p, now);
        } else {
            show.pro2.events.pending.push(p);
        }
    }
}

/// A MIDI message received: the incoming events that wait for it (the current scene's, unless it
/// is locked, and the GLOBAL scene's) trigger. How many did.
pub fn midi_in(show: &mut Show, engine: &Engine, bytes: &[u8], now: Instant) -> usize {
    if engine.profile() != Profile::MidasPro2 {
        return 0;
    }
    let current = show.current_scene();
    if show.scene(current).is_some_and(|s| s.pro2_events.lock) {
        return 0;
    }
    let rehearsal = show.pro2.rehearsal;
    let hears = |e: &Pro2Event| e.incoming && !(e.disabled && rehearsal) && e.trigger.matches(bytes);
    let number = usize::try_from(current).ok().and_then(|i| crate::pro2_scenes::numbers(show.scenes()).get(i).copied());
    let mut fired: Vec<Fired> = Vec::new();
    for (k, e) in show.pro2.events.global.iter().enumerate().filter(|(_, e)| hears(e)) {
        fired.push(Fired { event: e.clone(), scene: None, index: k });
    }
    if let Some(s) = show.scene(current) {
        for (k, e) in s.pro2_events.events.iter().enumerate().filter(|(_, e)| hears(e)) {
            fired.push(Fired { event: e.clone(), scene: number, index: k });
        }
    }
    let n = fired.len();
    for f in fired {
        let due = now + Duration::from_millis(f.event.offset_ms.max(0) as u64);
        let p = Pending { event: f.event, scene: f.scene, index: f.index, at: now, due, targets: Vec::new() };
        if p.due <= now {
            fire(show, engine, p, now);
        } else {
            show.pro2.events.pending.push(p);
        }
    }
    n
}

/// Where scene `scene`'s recall puts control `p`. None: the scene leaves it (its safes, its recall
/// scope, or a scene without it).
fn scene_value(scene: &Scene, engine: &Engine, p: &XParam) -> Option<f32> {
    use crate::pro2_scope::part;
    let state = scene.state.as_ref()?;
    let keep = if p.is_switch() { safe::MUTE } else { safe::FADER };
    let value = match p {
        XParam::Fader(s) | XParam::Mute(s) | XParam::Pan(s) => {
            let r = StripRef::of(s);
            let scoped = scene.pro2_scope.strip(&r);
            if s.params.recall_safe.load(Relaxed) || s.pro2.safes.load(Relaxed) & keep != 0 || scoped & (keep | part::ALL) != 0 {
                return None;
            }
            let f = state.children_named("Strip").find(|e| StripRef::parse(e.str_or("ref", "")) == r)?.child("Fdr")?;
            match p {
                XParam::Mute(_) if f.attr("mute").is_some() => f.bool_or("mute", false) as i32 as f32,
                XParam::Pan(_) if f.attr("pan").is_some() => f.double_or("pan", 0.0) as f32,
                XParam::Fader(_) if f.attr("lvl").is_some() => f.double_or("lvl", 0.0) as f32,
                _ => return None,
            }
        }
        XParam::VcaLevel(i) | XParam::VcaMute(i) => {
            if engine.pro2.vca_safes(*i) & keep != 0 || scene.pro2_scope.vca(*i) & (keep | part::ALL) != 0 {
                return None;
            }
            let d = state.child("Dcas")?.children_named("Dca").find(|x| x.int_or("i", -1) == *i as i32)?;
            match p {
                XParam::VcaMute(_) if d.attr("mute").is_some() => d.bool_or("mute", false) as i32 as f32,
                XParam::VcaLevel(_) if d.attr("lvl").is_some() => d.double_or("lvl", 0.0) as f32,
                _ => return None,
            }
        }
    };
    value.is_finite().then_some(value)
}

/// Where the current scene puts a crossfade's controls (an incoming crossfade's targets): the
/// scene's levels, but those its safes or recall scope keep.
fn scene_targets(show: &Show, engine: &Engine, x: &Crossfade) -> Vec<(XParam, f32)> {
    let Some(scene) = show.scene(show.current_scene()) else { return Vec::new() };
    let strips = StripIndex::new(engine);
    xparams(&show.pro2.events, engine, &strips, x)
        .into_iter()
        .filter_map(|p| scene_value(scene, engine, &p).map(|v| (p, v)))
        .collect()
}

/// An event's action, now.
fn fire(show: &mut Show, engine: &Engine, p: Pending, now: Instant) {
    let e = &p.event;
    match e.action {
        action::MIDI_TX => show.push_midi(e.midi.text()),
        action::GPIO_TX => {
            show.pro2.events.gpio.insert((e.gpio.io, e.gpio.closure), e.gpio.high);
        }
        action::NOTES => show.pro2.events.notes = Some((e.name.clone(), e.notes.clone())),
        action::LAST | action::NEXT | action::NOW => show.pro2.events.recalls.push((e.action, -1)),
        action::JUMP => {
            let numbers = crate::pro2_scenes::numbers(show.scenes());
            if let Some(i) = numbers.iter().position(|&n| n == e.jump) {
                show.pro2.events.recalls.push((action::JUMP, i as i32));
            }
        }
        _ => {
            let targets = if p.targets.is_empty() { scene_targets(show, engine, &e.xfade) } else { p.targets.clone() };
            start(show, engine, &e.xfade, targets, p.scene, now);
        }
    }
}

/// Crossfades start: each control from where it is now to its target.
fn start(show: &mut Show, engine: &Engine, x: &Crossfade, targets: Vec<(XParam, f32)>, scene: Option<i32>, now: Instant) {
    let ev = &mut show.pro2.events;
    for (p, to) in targets {
        ev.running.retain(|r| !r.param.same(&p));
        let Some(from) = p.get(engine) else { continue };
        if (to - from).abs() <= SAME {
            continue;
        }
        let up = if p.is_switch() { to < 0.5 } else { to > from };
        if p.is_switch() && up {
            p.set(engine, to); // a mute goes off as a crossfade up starts
            continue;
        }
        let (ms, shape) = if up { (x.up_ms, x.up) } else { (x.down_ms, x.down) };
        if ms <= 0 {
            p.set(engine, to);
            continue;
        }
        ev.running.push(Running {
            param: p,
            from,
            to,
            ms: ms as f32,
            travel: shape[0] as f32 / 100.0,
            time: shape[1] as f32 / 100.0,
            up,
            start: now,
            written: from,
            scene,
        });
    }
}

/// The events whose time offset has passed fire, and the crossfades move on (the application
/// calls it from its timer, through `Show::tick`). True while anything waits or runs.
pub fn tick(show: &mut Show, engine: &Engine, now: Instant) -> bool {
    if engine.profile() != Profile::MidasPro2 {
        show.pro2.events.stop();
        return false;
    }
    let ev = &mut show.pro2.events;
    if !ev.pending.is_empty() {
        let mut due: Vec<Pending> = Vec::new();
        let mut i = 0;
        while i < ev.pending.len() {
            if ev.pending[i].due <= now {
                due.push(ev.pending.remove(i));
            } else {
                i += 1;
            }
        }
        due.sort_by_key(|p| p.due);
        for p in due {
            fire(show, engine, p, now);
        }
    }
    let ev = &mut show.pro2.events;
    if ev.paused.is_none() && !ev.running.is_empty() {
        ev.running.retain_mut(|r| {
            let Some(v) = r.param.get(engine) else { return false };
            if (v - r.written).abs() > TAKEOVER {
                return false; // moved by hand: it leaves the crossfade
            }
            let (value, done) = r.at(engine, now);
            r.param.set(engine, value);
            r.written = r.param.get(engine).unwrap_or(value);
            !done
        });
    }
    ev.is_busy()
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn the_curve_has_two_rates() {
        assert_eq!(curve(0.5, 0.5, 0.5), 0.5, "50/50: one rate");
        assert!((curve(0.25, 0.5, 0.5) - 0.25).abs() < 1e-6);
        assert!((curve(0.2, 0.8, 0.2) - 0.8).abs() < 1e-6, "80 % of the travel in 20 % of the time");
        assert!((curve(0.6, 0.8, 0.2) - 0.9).abs() < 1e-6);
        assert_eq!(curve(1.0, 0.1, 0.9), 1.0);
        assert_eq!(curve(0.5, 0.3, 0.0), 0.3 + 0.7 * 0.5, "no first part");
    }

    #[test]
    fn midi_specs_send_and_match() {
        let pc = MidiSpec { io: 1, channel: 3, msg: msg::PROGRAM, data: [5, 0], enable: [true, false] };
        assert_eq!(pc.text(), "C2 05");
        let note = MidiSpec { io: 0, channel: 0, msg: msg::NOTE_ON, data: [60, 100], enable: [true, false] };
        assert!(note.matches(&[0x91, 60, 64]), "any channel, any velocity");
        assert!(!note.matches(&[0x91, 61, 64]));
        assert!(!note.matches(&[0x91, 60, 0]), "a note on at velocity 0 is a note off");
        let off = MidiSpec { msg: msg::NOTE_OFF, ..note };
        assert!(off.matches(&[0x90, 60, 0]));
        assert!(!pc.matches(&[0xc0, 5]), "channel 3 only");
        assert!(pc.matches(&[0xc2, 5]));
        assert_eq!(MidiSpec::from_attr(&pc.to_attr()), Some(pc));
    }

    #[test]
    fn events_save_and_load() {
        let mut e = Pro2Event::new(kind::XFADE);
        e.offset_ms = 1500;
        e.when = when::ENTRY_EXIT;
        e.xfade = Crossfade { group: 2, param: param::MUTE, down_ms: 3000, up_ms: 1000, down: [80, 20], up: [50, 50] };
        e.disabled = true;
        let scene = Pro2SceneEvents { events: vec![e.clone(), Pro2Event::new(kind::MIDI)], lock: true };
        let back = Pro2SceneEvents::from_xml(scene.to_xml().as_ref());
        assert_eq!(back, scene);
        assert!(Pro2SceneEvents::default().to_xml().is_none());
        let wild = Pro2Event { offset_ms: -5, when: 99, action: 42, ..e }.sanitised();
        assert_eq!((wild.offset_ms, wild.when, wild.action), (0, when::COUNT - 1, action::COUNT - 1));
        assert_eq!(Pro2Event::new(kind::INTERNAL).kind(), kind::INTERNAL);
        assert_eq!(Pro2Event::new(kind::GPIO).kind(), kind::GPIO);
    }

    #[test]
    fn the_example_group_stays() {
        let mut show = Show::new();
        let ev = &mut show.pro2.events;
        assert!(ev.is_default());
        let g = ev.add_group("Band");
        assert_eq!(g, 1);
        assert!(ev.rename_group(0, "All"));
        let mut parent = Element::new("Pro2Automation");
        ev.write_xml(&mut parent);
        let back = Pro2Events::read_xml(Some(&parent));
        assert_eq!(back.groups, ev.groups);
        let mut e = Pro2Event::new(kind::XFADE);
        e.xfade.group = 1;
        show.pro2.events.global.push(e);
        assert!(!remove_group(&mut show, 0), "not the example group");
        assert!(remove_group(&mut show, 1));
        assert_eq!(show.pro2.events.global[0].xfade.group, 0, "to the example group");
        assert_eq!(Member::parse("vca:3"), Some(Member::Vca(3)));
        assert_eq!(
            Member::parse(&Member::Strip(StripRef::new(StripKind::Matrix, 2)).to_text()),
            Some(Member::Strip(StripRef::new(StripKind::Matrix, 2)))
        );
    }
}
