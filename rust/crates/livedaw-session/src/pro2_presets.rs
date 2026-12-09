//! A Midas PRO2's user library (Owner's Manual DOC02-DL2 Issue A, "OM", pp.88, 199-202): presets
//! kept together in a library file that the Preset Manager screen makes, loads, saves, saves as,
//! imports into the loaded one and deletes presets from.
//!
//! A preset is one of: a channel's detail area or the whole channel (as copy takes it,
//! `pro2_copy`; it loads onto a channel of the same type), an output's GEQ (onto any output), an
//! effects unit (its type and settings, not its input patch) or a scope screen's selection (onto
//! either scope screen). Each has a name, notes, an author and the time it was made; a store with a
//! name that the same type of preset already has asks first (p.88).
//!
//! Sidecar's readings: the type is the channel's type with the areas it holds ("Input EQ"); a scope
//! preset is one type for both scope screens; the time is the computer's, as the caller gives it.

use crate::console::PluginBridge;
use crate::presets;
use crate::pro2_copy::{self, apply_to, area, Clip};
use crate::pro2_safes::whole;
use crate::pro2_scope::Pro2Scope;
use crate::refs::StripRef;
use crate::show::write_atomically;
use crate::xml::{self, Element};
use livedaw_engine::{Engine, StripKind};
use std::fs;
use std::path::Path;

pub const EXTENSION: &str = "pro2lib";

/// A preset's type.
pub mod kind {
    /// A channel's detail areas (`pro2_copy::area`), onto a channel of the same type.
    pub const CHANNEL: i32 = 0;
    /// An output's GEQ.
    pub const GEQ: i32 = 1;
    /// An effects unit's type and settings.
    pub const EFFECT: i32 = 2;
    /// A Recall Scope or Store Scope screen's selection.
    pub const SCOPE: i32 = 3;
}

#[derive(Clone, Debug, PartialEq)]
pub struct Preset {
    pub kind: i32,
    /// A channel preset's channel type (`StripKind`); -1 for the others.
    pub strip: i32,
    /// A channel preset's areas.
    pub areas: i32,
    pub name: String,
    pub notes: String,
    pub author: String,
    pub time: String,
    body: Element,
}

impl Preset {
    /// The Type column (Table 10).
    pub fn type_text(&self) -> String {
        match self.kind {
            kind::CHANNEL => {
                let what = match StripKind::from_i32(self.strip) {
                    Some(StripKind::Channel) => "Input",
                    Some(StripKind::Aux) => "Aux Return",
                    Some(StripKind::Bus) => "Aux Send",
                    Some(StripKind::Matrix) => "Matrix",
                    _ => "Master",
                };
                let kind = StripKind::from_i32(self.strip).unwrap_or(StripKind::Main);
                if self.areas == area::of(kind) {
                    return format!("{what} Channel");
                }
                let names = [
                    (area::CONFIG, "Config"),
                    (area::COMP, "Comp"),
                    (area::GATE, "Gate"),
                    (area::EQ, "EQ"),
                    (area::SENDS, "Sends"),
                    (area::MASTER, "Masters"),
                ];
                let parts: Vec<&str> = names.iter().filter(|(b, _)| self.areas & b != 0).map(|(_, n)| *n).collect();
                format!("{what} {}", parts.join(" + "))
            }
            kind::GEQ => "GEQ".to_owned(),
            kind::EFFECT => {
                let model = self.body.child("Slot").map(|x| x.str_or("mdl", "").to_owned()).unwrap_or_default();
                if model.is_empty() {
                    "Effect".to_owned()
                } else {
                    format!("Effect {model}")
                }
            }
            _ => "Scope".to_owned(),
        }
    }

    fn to_xml(&self) -> Element {
        let mut e = Element::new("Preset");
        e.set("kind", self.kind).set("strip", self.strip).set("areas", self.areas);
        e.set("name", &self.name).set("notes", &self.notes).set("author", &self.author).set("time", &self.time);
        e.add(self.body.clone());
        e
    }

    fn from_xml(e: &Element) -> Option<Self> {
        Some(Self {
            kind: e.int_or("kind", -1),
            strip: e.int_or("strip", -1),
            areas: e.int_or("areas", 0),
            name: e.str_or("name", "").to_owned(),
            notes: e.str_or("notes", "").to_owned(),
            author: e.str_or("author", "").to_owned(),
            time: e.str_or("time", "").to_owned(),
            body: e.elements().next()?.clone(),
        })
    }
}

/// Why a store didn't happen.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum StoreError {
    /// Nothing to store (no such channel, unit or area).
    Nothing,
    /// A preset of that type has that name: store again with `overwrite` (p.88).
    Exists,
}

/// The loaded user library.
#[derive(Clone, Debug, Default, PartialEq)]
pub struct Library {
    pub name: String,
    pub author: String,
    pub presets: Vec<Preset>,
    /// Changed since it was last saved: SAVE shows red (p.201).
    pub dirty: bool,
}

/// What a store takes besides the settings.
#[derive(Clone, Copy, Debug)]
pub struct Label<'a> {
    pub name: &'a str,
    pub notes: &'a str,
    pub author: &'a str,
    pub time: &'a str,
}

impl Library {
    pub fn new(name: &str, author: &str) -> Self {
        Self { name: name.to_owned(), author: author.to_owned(), ..Self::default() }
    }

    /// A preset of type `kind` (and channel type `strip`, for a channel preset) named `name`.
    pub fn find(&self, kind: i32, strip: i32, name: &str) -> Option<usize> {
        self.presets.iter().position(|p| p.kind == kind && (kind != kind::CHANNEL || p.strip == strip) && p.name == name)
    }

    fn put(
        &mut self,
        kind: i32,
        strip: i32,
        areas: i32,
        body: Element,
        label: Label,
        overwrite: bool,
    ) -> Result<usize, StoreError> {
        let p = Preset {
            kind,
            strip,
            areas,
            name: label.name.to_owned(),
            notes: label.notes.to_owned(),
            author: label.author.to_owned(),
            time: label.time.to_owned(),
            body,
        };
        let i = match self.find(kind, strip, label.name) {
            Some(_) if !overwrite => return Err(StoreError::Exists),
            Some(i) => {
                self.presets[i] = p;
                i
            }
            None => {
                self.presets.push(p);
                self.presets.len() - 1
            }
        };
        self.dirty = true;
        Ok(i)
    }

    /// STORE PRESET on a channel strip: `areas` of the channel `from` (the detail area, or all).
    pub fn store_channel(
        &mut self,
        engine: &Engine,
        from: &StripRef,
        areas: i32,
        label: Label,
        overwrite: bool,
    ) -> Result<usize, StoreError> {
        let clip = pro2_copy::copy(engine, from, areas).ok_or(StoreError::Nothing)?;
        self.put(kind::CHANNEL, from.kind as i32, clip.areas, clip.strip().clone(), label, overwrite)
    }

    /// STORE PRESET on the GEQ rack: the output's GEQ.
    pub fn store_geq(&mut self, engine: &Engine, from: &StripRef, label: Label, overwrite: bool) -> Result<usize, StoreError> {
        let clip = pro2_copy::copy(engine, from, area::EQ).filter(|_| !from.kind.is_input()).ok_or(StoreError::Nothing)?;
        let eq = clip.strip().child("Eq").ok_or(StoreError::Nothing)?;
        let mut body = Element::new("Strip");
        body.add(eq.clone());
        self.put(kind::GEQ, -1, 0, body, label, overwrite)
    }

    /// STORE PRESET in an effect window: the unit's type and settings.
    pub fn store_effect(
        &mut self,
        engine: &Engine,
        bridge: &mut dyn PluginBridge,
        unit: usize,
        label: Label,
        overwrite: bool,
    ) -> Result<usize, StoreError> {
        if unit >= engine.num_fx() {
            return Err(StoreError::Nothing);
        }
        let mut body = presets::capture_fx(engine, bridge, unit, label.name).ok_or(StoreError::Nothing)?;
        if let Some(slot) = body.child_mut("Slot") {
            // Its input patch is the console's routing, not the unit's.
            slot.attrs.retain(|(k, _)| !matches!(k.as_str(), "srcL" | "srcR"));
        }
        self.put(kind::EFFECT, -1, 0, body, label, overwrite)
    }

    /// STORE PRESET on a scope screen: its selection.
    pub fn store_scope(&mut self, scope: &Pro2Scope, label: Label, overwrite: bool) -> Result<usize, StoreError> {
        self.put(kind::SCOPE, -1, 0, scope.to_xml("Scope"), label, overwrite)
    }

    /// LOAD PRESET of a channel preset onto the channel `to`, of the same type.
    pub fn load_channel(&self, i: usize, engine: &Engine, to: &StripRef) -> bool {
        let Some(p) = self.presets.get(i).filter(|p| p.kind == kind::CHANNEL && p.strip == to.kind as i32) else { return false };
        pro2_copy::paste(engine, &Clip::new(to.kind, p.areas, p.body.clone()), to)
    }

    /// LOAD PRESET of a GEQ preset onto an output.
    pub fn load_geq(&self, i: usize, engine: &Engine, to: &StripRef) -> bool {
        let Some(p) = self.presets.get(i).filter(|p| p.kind == kind::GEQ && !to.kind.is_input()) else { return false };
        apply_to(engine, to, |e| whole(e, &p.body, "Eq"))
    }

    /// LOAD PRESET of an effect preset into an effects unit. Ok carries warnings.
    pub fn load_effect(
        &self,
        i: usize,
        engine: &Engine,
        bridge: &mut dyn PluginBridge,
        unit: usize,
    ) -> Result<Vec<String>, String> {
        let p = self.presets.get(i).filter(|p| p.kind == kind::EFFECT).ok_or("Not an effect preset")?;
        if unit >= engine.num_fx() {
            return Err(format!("FX {} doesn't exist", unit + 1));
        }
        presets::apply_fx(engine, bridge, &p.body, unit)
    }

    /// LOAD PRESET of a scope preset: the selection it holds.
    pub fn load_scope(&self, i: usize) -> Option<Pro2Scope> {
        self.presets.get(i).filter(|p| p.kind == kind::SCOPE).map(|p| Pro2Scope::from_xml(&p.body))
    }

    /// Delete (p.202).
    pub fn delete(&mut self, i: usize) -> bool {
        if i >= self.presets.len() {
            return false;
        }
        self.presets.remove(i);
        self.dirty = true;
        true
    }

    /// Import (p.202): every preset of `other` into this one; one of the same type and name is
    /// replaced. How many came.
    pub fn import(&mut self, other: &Library) -> usize {
        for p in &other.presets {
            match self.find(p.kind, p.strip, &p.name) {
                Some(i) => self.presets[i] = p.clone(),
                None => self.presets.push(p.clone()),
            }
        }
        self.dirty |= !other.presets.is_empty();
        other.presets.len()
    }

    pub fn to_xml(&self) -> Element {
        let mut e = Element::new("Pro2Library");
        e.set("version", 1).set("name", &self.name).set("author", &self.author);
        for p in &self.presets {
            e.add(p.to_xml());
        }
        e
    }

    pub fn from_xml(e: &Element) -> Option<Self> {
        if !e.has_tag("Pro2Library") {
            return None;
        }
        Some(Self {
            name: e.str_or("name", "").to_owned(),
            author: e.str_or("author", "").to_owned(),
            presets: e.children_named("Preset").filter_map(Preset::from_xml).collect(),
            dirty: false,
        })
    }

    /// SAVE or Save As: to `path`; no longer dirty.
    pub fn save(&mut self, path: &Path) -> Result<(), String> {
        if let Some(dir) = path.parent().filter(|d| !d.as_os_str().is_empty()) {
            fs::create_dir_all(dir).map_err(|e| format!("Could not create {}: {e}", dir.display()))?;
        }
        write_atomically(path, &self.to_xml().to_document())?;
        self.dirty = false;
        Ok(())
    }

    pub fn load(path: &Path) -> Result<Self, String> {
        let text = fs::read_to_string(path).map_err(|e| format!("Could not read {}: {e}", path.display()))?;
        let e = xml::parse(&text).map_err(|e| format!("Not a preset library ({e})"))?;
        Self::from_xml(&e).ok_or_else(|| "Not a PRO2 preset library".to_owned())
    }
}
