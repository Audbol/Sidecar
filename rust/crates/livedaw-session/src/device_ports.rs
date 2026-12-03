//! Shows, scenes and presets from before the computer's audio devices had
//! routing groups of their own (VIRGIL, INTERFACE: `sources::DEVICE_SOURCE_BASE`).
//!
//! Then a console's own ports were the audio interface's channels: LOCAL IN 3
//! played the interface's input 3 (or what Sidecar's INTERFACE PATCH put there).
//! On a console with the devices' groups (`ProfileSpec::device_ports`) its own
//! ports carry nothing, so such a state moves every patch to port `p` to
//! INTERFACE `p + 1` (through the old patch, `Engine::legacy_cabling`), with the
//! source's settings (gain, name, colour...) and recall safes, and sounds as it
//! did. States saved since say so (`devicePorts="1"`) and load as they are.
//! On a console without the groups nothing changes: its own ports still carry
//! the interface's channels.

use crate::xml::{Element, Node};
use livedaw_engine::fx::{ext_return_input, EXT_RETURN_GROUPS};
use livedaw_engine::sources::{
    DEVICE_SOURCE_INDEX, INTERFACE_SOURCE_BASE, NUM_HW_SOURCES, NUM_INTERFACE_PORTS, NUM_VIRGIL_PORTS,
};
use livedaw_engine::{Engine, LegacyCabling};

/// The attribute that marks a state numbered with the devices' groups.
pub const MARKER: &str = "devicePorts";

/// Marks `e` (a `<State>` or `<Console>`) when the console has the devices' groups.
pub fn mark(engine: &Engine, e: &mut Element) {
    if engine.profile().spec().device_ports {
        e.set(MARKER, 1);
    }
}

/// `e` as the console takes it: a copy with its ports moved to INTERFACE when it
/// is from before the devices' groups and the console has them; None when it
/// loads as it is.
pub fn migrated(engine: &Engine, e: &Element) -> Option<Element> {
    if !engine.profile().spec().device_ports || e.int_or(MARKER, 0) != 0 {
        return None;
    }
    let mut x = e.clone();
    migrate(&mut x, &engine.legacy_cabling());
    x.set(MARKER, 1);
    Some(x)
}

/// Moves the ports of a state from before the devices' groups (see the module).
pub fn migrate(e: &mut Element, cabling: &LegacyCabling) {
    let map = Map { cabling };
    walk(e, "", &map);
}

struct Map<'a> {
    cabling: &'a LegacyCabling,
}

impl Map<'_> {
    /// A source (strip input) that was a console's port: the interface channel
    /// that fed it, as INTERFACE n. Anything else as it was (a port the
    /// interface didn't feed stays: silent then, silent now).
    fn input(&self, v: i32) -> i32 {
        let Some(p) = usize::try_from(v).ok().filter(|&p| p < NUM_HW_SOURCES) else { return v };
        match usize::try_from(self.cabling.input(p)).ok().filter(|&c| c < NUM_INTERFACE_PORTS) {
            Some(c) => INTERFACE_SOURCE_BASE + c as i32,
            None => v,
        }
    }

    /// An output port: the interface output that played it, as INTERFACE n.
    fn output(&self, v: i32) -> i32 {
        let Some(p) = usize::try_from(v).ok().filter(|&p| p < NUM_HW_SOURCES) else { return v };
        match usize::try_from(self.cabling.output(p)).ok().filter(|&c| c < NUM_INTERFACE_PORTS) {
            Some(c) => INTERFACE_SOURCE_BASE + c as i32,
            None => v,
        }
    }

    /// A source table index (`sources::source_index`) that was a console's port.
    fn source_index(&self, i: usize) -> usize {
        if i >= NUM_HW_SOURCES {
            return i;
        }
        match usize::try_from(self.cabling.input(i)).ok().filter(|&c| c < NUM_INTERFACE_PORTS) {
            Some(c) => DEVICE_SOURCE_INDEX + NUM_VIRGIL_PORTS + c,
            None => i,
        }
    }

    /// An output safe's index (a hardware slot, `sources::hw_slot`).
    fn output_slot(&self, i: usize) -> usize {
        if i >= NUM_HW_SOURCES {
            return i;
        }
        match usize::try_from(self.cabling.output(i)).ok().filter(|&c| c < NUM_INTERFACE_PORTS) {
            Some(c) => NUM_HW_SOURCES + NUM_VIRGIL_PORTS + c,
            None => i,
        }
    }
}

fn map_int(e: &mut Element, name: &str, f: impl Fn(i32) -> i32) {
    if e.has_attr(name) {
        let v = e.int_or(name, -1);
        let w = f(v);
        if w != v {
            e.set(name, w);
        }
    }
}

/// "0-3,7" (a `FlagSet`'s ranges), each index through `f`.
fn map_ranges(text: &str, f: impl Fn(usize) -> usize) -> String {
    let mut set: Vec<usize> = Vec::new();
    for part in text.split(',').map(str::trim).filter(|p| !p.is_empty()) {
        let (a, b) = part.split_once('-').unwrap_or((part, part));
        let (Ok(a), Ok(b)) = (a.trim().parse::<usize>(), b.trim().parse::<usize>()) else { continue };
        set.extend((a..=b.min(a + 0x10000)).map(&f));
    }
    set.sort_unstable();
    set.dedup();
    let mut out: Vec<String> = Vec::new();
    let mut k = 0;
    while k < set.len() {
        let start = set[k];
        while k + 1 < set.len() && set[k + 1] == set[k] + 1 {
            k += 1;
        }
        out.push(if set[k] > start { format!("{start}-{}", set[k]) } else { start.to_string() });
        k += 1;
    }
    out.join(",")
}

/// An outboard insert's RETURN (EXT's `egrp` and `ein`, model parameters) on a
/// console's port: the interface input that fed it, as USB n (`ein` reaches 64).
fn map_ext_return(slot: &mut Element, map: &Map) {
    let value = |id: &str| {
        let p = slot.children_named("P").find(|p| p.str_or("n", "") == id)?;
        Some(crate::xml::parse_double_prefix(p.attr("v")?).round() as i32)
    };
    let (Some(group), Some(n)) = (value("egrp"), value("ein")) else { return };
    let Some(port) = usize::try_from(group).ok().and_then(|g| EXT_RETURN_GROUPS.get(g)).and_then(|g| ext_return_input(g, n))
    else {
        return;
    };
    if usize::try_from(port).map_or(true, |p| p >= NUM_HW_SOURCES) {
        return; // USB, MOD, CRD, PLAY: not a console's port
    }
    let Some(channel) = map.input(port).checked_sub(INTERFACE_SOURCE_BASE).filter(|c| (0..64).contains(c)) else { return };
    let Some(usb) = EXT_RETURN_GROUPS.iter().position(|&g| g == "USB") else { return };
    for child in &mut slot.children {
        if let Node::Element(p) = child {
            match p.str_or("n", "") {
                "egrp" => {
                    p.set("v", usb);
                }
                "ein" => {
                    p.set("v", channel + 1);
                }
                _ => {}
            }
        }
    }
}

fn walk(e: &mut Element, parent: &str, map: &Map) {
    match e.name.as_str() {
        // A strip's patch: its inputs (and ALT inputs), its own output.
        "Route" => {
            for a in ["inL", "inR", "altL", "altR"] {
                map_int(e, a, |v| map.input(v));
            }
            for a in ["outL", "outR"] {
                map_int(e, a, |v| map.output(v));
            }
        }
        // A bus, main or matrix's external input.
        "MixInput" => map_int(e, "source", |v| map.input(v)),
        // The monitor paths' outputs.
        "Monitor" | "Phones" => {
            for a in ["outL", "outR"] {
                map_int(e, a, |v| map.output(v));
            }
        }
        // An FX slot: FX SEND (the outboard insert's outputs). A send effect's
        // sources are strip signals and its key a strip (`KeySource::code`, CH.4
        // is 3): not ports, so they stay.
        "Slot" if parent == "Fx" => {
            for a in ["sendL", "sendR"] {
                map_int(e, a, |v| map.output(v));
            }
            map_ext_return(e, map);
        }
        // ROUTING > OUTPUTS: a source on an output port; a user patch's source.
        "Out" if parent == "Patch" => {
            map_int(e, "port", |v| map.output(v));
            map_int(e, "src", |v| map.input(v));
        }
        "UPatch" => map_int(e, "src", |v| map.input(v)),
        // A source's settings (by table index).
        "Source" if parent == "Sources" => {
            map_int(e, "i", |v| usize::try_from(v).map_or(v, |i| map.source_index(i) as i32));
        }
        "IoSafes" => {
            if let Some(t) = e.attr("sources").map(str::to_owned) {
                e.set("sources", map_ranges(&t, |i| map.source_index(i)));
            }
            if let Some(t) = e.attr("outputs").map(str::to_owned) {
                e.set("outputs", map_ranges(&t, |i| map.output_slot(i)));
            }
        }
        _ => {}
    }
    let name = e.name.clone();
    for child in &mut e.children {
        if let Node::Element(c) = child {
            walk(c, &name, map);
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use livedaw_engine::sources::source_index;

    fn el(text: &str) -> Element {
        crate::xml::parse(text).unwrap()
    }

    #[test]
    fn ports_move_to_the_interface_and_the_rest_stays() {
        let mut e = el(concat!(
            r#"<State version="4"><Strip><Route inL="2" inR="3" outL="0" outR="1" altL="-1" mon="4"/></Strip>"#,
            r#"<Strip><Route inL="262144" outL="-1"/><MixInput source="5"/></Strip>"#,
            r#"<Monitor outL="6" outR="7"><Phones outL="8" outR="9"/></Monitor>"#,
            r#"<Fx><Slot i="0" sendL="10" sendR="11" srcL="262144" key="3"/><Slot i="1"><P n="egrp" v="1"/><P n="ein" v="5"/></Slot><Slot i="2"><P n="egrp" v="7"/><P n="ein" v="2"/></Slot></Fx>"#,
            r#"<Patch><Out port="12" src="13"/><Out port="14" src="327680"/><UPatch i="0" src="15"/></Patch>"#,
            r#"<Sources><Source i="2" name="Kick"/><Source i="640" name="Play 1"/></Sources>"#,
            r#"<DLive><Selector i="0"><Source i="1" kind="0"/></Selector></DLive>"#,
            r#"<IoSafes sources="2-3,640" outputs="0"/></State>"#
        ));
        migrate(&mut e, &LegacyCabling::default());
        let iface = |n: i32| INTERFACE_SOURCE_BASE + n;
        let route = e.child("Strip").unwrap().child("Route").unwrap();
        assert_eq!(
            ["inL", "inR", "outL", "outR", "altL", "mon"].map(|a| route.int_or(a, 0)),
            [iface(2), iface(3), iface(0), iface(1), -1, 4],
            "the monitor bus isn't a port"
        );
        let s2 = e.children_named("Strip").nth(1).unwrap();
        assert_eq!(s2.child("Route").unwrap().int_or("inL", 0), 262144, "a bus as a source stays");
        assert_eq!(s2.child("MixInput").unwrap().int_or("source", 0), iface(5));
        let m = e.child("Monitor").unwrap();
        assert_eq!((m.int_or("outL", 0), m.child("Phones").unwrap().int_or("outR", 0)), (iface(6), iface(9)));
        let slot = e.child("Fx").unwrap().child("Slot").unwrap();
        assert_eq!(
            ["sendL", "sendR", "srcL", "key"].map(|a| slot.int_or(a, 0)),
            [iface(10), iface(11), 262144, 3],
            "a key on CH.4 stays"
        );
        let ext = |i: usize| {
            let slot = e.child("Fx").unwrap().children_named("Slot").nth(i).unwrap();
            ["egrp", "ein"].map(|n| slot.children_named("P").find(|p| p.str_or("n", "") == n).unwrap().int_or("v", -1))
        };
        assert_eq!(ext(1), [7, 5], "an outboard RETURN on LCL 5 comes from USB 5");
        assert_eq!(ext(2), [7, 2], "one on USB stays");
        let patch = e.child("Patch").unwrap();
        let outs: Vec<(i32, i32)> = patch.children_named("Out").map(|o| (o.int_or("port", 0), o.int_or("src", 0))).collect();
        assert_eq!(outs, vec![(iface(12), iface(13)), (iface(14), 327680)]);
        assert_eq!(patch.child("UPatch").unwrap().int_or("src", 0), iface(15));
        let sources: Vec<i32> = e.child("Sources").unwrap().children_named("Source").map(|s| s.int_or("i", 0)).collect();
        assert_eq!(sources, vec![source_index(iface(2)).unwrap() as i32, 640], "playback sources keep their index");
        let selector = e.child("DLive").unwrap().child("Selector").unwrap().child("Source").unwrap();
        assert_eq!(selector.int_or("i", 0), 1, "a dLive selector's source isn't a port");
        let safes = e.child("IoSafes").unwrap();
        let (a, b) = (source_index(iface(2)).unwrap(), NUM_HW_SOURCES + NUM_VIRGIL_PORTS);
        assert_eq!(safes.attr("sources"), Some(format!("640,{a}-{}", a + 1).as_str()));
        assert_eq!(safes.attr("outputs"), Some(b.to_string().as_str()));
    }

    #[test]
    fn the_old_interface_patch_decides_which_channel() {
        // Input port 0 was the interface's input 4, port 1 nothing; output port 0 played output 6.
        let cabling = LegacyCabling { inputs: vec![3, -1], outputs: vec![5] };
        let mut e = el(r#"<State><Strip><Route inL="0" inR="1" outL="0" outR="1"/></Strip></State>"#);
        migrate(&mut e, &cabling);
        let r = e.child("Strip").unwrap().child("Route").unwrap();
        let iface = |n: i32| INTERFACE_SOURCE_BASE + n;
        assert_eq!(["inL", "inR", "outL", "outR"].map(|a| r.int_or(a, 0)), [iface(3), 1, iface(5), iface(1)]);
    }
}
