//! The WING-LIVE card's SD 1 as Sidecar's multitrack recorder
//! (`/cards/wlive/1/$ctl/...` and `$stat/...`), for remote apps' recorder
//! pages: the transport, the play position, the sessions (Sidecar's
//! recording projects, newest first, as the recorder screen lists them) and
//! the open session's markers.
//!
//! The recorder lives on the host's message thread: the host publishes what
//! it shows ([`WingState::set_recorder`]) and takes what clients ask for
//! ([`WingState::take_recorder_action`]). The `$ctl` nodes are commands; they
//! read back what a client last wrote, except CONTROL, which reads the
//! transport (or the command a client gave until the host has taken it).
//!
//! Sidecar has one recorder: SD 2 (`/cards/wlive/2/...`), FORMAT SD CARD,
//! the error code and message and the linked position stay stored. Sidecar's
//! readings where the remote protocol document gives only names: GOTOMARKER
//! 0 is the session's start and 101 its end; EDITMARKER moves a marker to the
//! play position (the recorder screen's UPDATE); the lists' numbers count
//! from 1 in list order.

use crate::map::{item, SetError, WingState};
use crate::schema::Def;
use crate::value::{self, Value};

/// The transport as `$stat/state` and `$ctl/control` name it.
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub enum Transport {
    #[default]
    Stop = 0,
    /// Paused (Sidecar's recorder has none: PAUSE stops it, keeping the position).
    Pause = 1,
    Play = 2,
    Record = 3,
}

impl Transport {
    fn from_index(i: usize) -> Option<Self> {
        Some(match i {
            0 => Self::Stop,
            1 => Self::Pause,
            2 => Self::Play,
            3 => Self::Record,
            _ => return None,
        })
    }
}

/// What the host's recorder shows (`$stat`).
#[derive(Clone, Debug, Default, PartialEq)]
pub struct Recorder {
    /// A host has a recorder and takes the actions (else the nodes are stored).
    pub attached: bool,
    pub state: Transport,
    /// The play position, the open session's length and its A->B range, in ms.
    pub position_ms: f64,
    pub length_ms: f64,
    pub start_ms: f64,
    pub stop_ms: f64,
    /// The sessions, newest first: their dates ("2026-12-07 18:33:48") and names.
    pub session_dates: Vec<String>,
    pub session_names: Vec<String>,
    /// The open session (1-based in the list, 0: none or not in the list).
    pub session: i32,
    /// The open session's markers in time order, and the last one at or
    /// before the play position (1-based, 0: none).
    pub markers: Vec<String>,
    pub marker: i32,
    /// The session's sample rate (Hz) and tracks.
    pub rate: i32,
    pub tracks: i32,
    /// Recording time left on the disk (ms) and the disk's size (GB).
    pub free_ms: f64,
    pub size_gb: i32,
}

/// What a client asked the recorder for (`$ctl`).
#[derive(Clone, Debug, PartialEq)]
pub enum RecorderAction {
    Control(Transport),
    /// `stime`: the play position, ms.
    Locate(f64),
    /// Marker n (1-based); 0 the session's start, 101 its end.
    GotoMarker(i32),
    /// A marker at the play position.
    SetMarker,
    /// Marker n moved to the play position.
    EditMarker(i32),
    DeleteMarker(i32),
    /// Session n of the list (1-based).
    OpenSession(i32),
    DeleteSession(i32),
    /// The open session's new name.
    NameSession(String),
}

/// A bridged node of `/cards/wlive/1` (and `/cards/$type`).
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum WliveF {
    /// `/cards/$type`: WLIVE while there is a recorder.
    CardType,
    Control,
    Stime,
    GotoMarker,
    SetMarker,
    EditMarker,
    DeleteMarker,
    OpenSession,
    DeleteSession,
    NameSession,
    State,
    Etime,
    SessionLen,
    Start,
    Stop,
    Sessions,
    SessionPos,
    SessionList,
    NameList,
    Markers,
    MarkerPos,
    MarkerList,
    Rate,
    Tracks,
    SdFree,
    SdSize,
    SdState,
}

/// `/cards/$type` and `/cards/wlive/1/<$ctl|$stat>/<name>` (card 2 and the rest: None).
pub(crate) fn bind(parts: &[&str]) -> Option<WliveF> {
    if parts == ["cards", "$type"] {
        return Some(WliveF::CardType);
    }
    let ["cards", "wlive", "1", group, name] = parts else { return None };
    Some(match (*group, *name) {
        ("$ctl", "control") => WliveF::Control,
        ("$ctl", "stime") => WliveF::Stime,
        ("$ctl", "gotomarker") => WliveF::GotoMarker,
        ("$ctl", "setmarker") => WliveF::SetMarker,
        ("$ctl", "editmarker") => WliveF::EditMarker,
        ("$ctl", "deletemarker") => WliveF::DeleteMarker,
        ("$ctl", "opensession") => WliveF::OpenSession,
        ("$ctl", "deletesession") => WliveF::DeleteSession,
        ("$ctl", "namesession") => WliveF::NameSession,
        ("$stat", "state") => WliveF::State,
        ("$stat", "etime") => WliveF::Etime,
        ("$stat", "sessionlen") => WliveF::SessionLen,
        ("$stat", "start") => WliveF::Start,
        ("$stat", "stop") => WliveF::Stop,
        ("$stat", "sessions") => WliveF::Sessions,
        ("$stat", "sessionpos") => WliveF::SessionPos,
        ("$stat", "sessionlist") => WliveF::SessionList,
        ("$stat", "snamelist") => WliveF::NameList,
        ("$stat", "markers") => WliveF::Markers,
        ("$stat", "markerpos") => WliveF::MarkerPos,
        ("$stat", "markerlist") => WliveF::MarkerList,
        ("$stat", "rate") => WliveF::Rate,
        ("$stat", "tracks") => WliveF::Tracks,
        ("$stat", "sdfree") => WliveF::SdFree,
        ("$stat", "sdsize") => WliveF::SdSize,
        ("$stat", "sdstate") => WliveF::SdState,
        _ => return None,
    })
}

/// The items a list node lists (sessions by date or name, markers), None for
/// the other nodes.
pub(crate) fn list_items(state: &WingState, wf: WliveF) -> Option<Vec<String>> {
    let r = state.recorder();
    if !r.attached {
        return None;
    }
    Some(match wf {
        WliveF::SessionList => r.session_dates,
        WliveF::NameList => r.session_names,
        WliveF::MarkerList => r.markers,
        _ => return None,
    })
}

fn at(list: &[String], n: i32) -> String {
    usize::try_from(n - 1).ok().and_then(|i| list.get(i)).cloned().unwrap_or_default()
}

/// The node's value (None: the shadow store's, as a command node reads back
/// what was written, or there is no recorder).
pub(crate) fn get(state: &WingState, def: &Def, wf: WliveF) -> Option<Value> {
    let r = state.recorder();
    if !r.attached {
        return None;
    }
    let named = |text: &str| value::coerce(def, &Value::str(text));
    Some(match wf {
        WliveF::CardType => named("WLIVE")?,
        WliveF::Control => item(def, state.pending_control().unwrap_or(r.state) as i32),
        WliveF::State => item(def, r.state as i32),
        // To the tenth of a second, so that a poll doesn't push every block.
        WliveF::Etime => Value::Float(((r.position_ms / 100.0).floor() * 100.0) as f32),
        WliveF::SessionLen => Value::Float(r.length_ms as f32),
        WliveF::Start => Value::Float(r.start_ms as f32),
        WliveF::Stop => Value::Float(r.stop_ms as f32),
        WliveF::Sessions => Value::Int(r.session_names.len() as i32),
        WliveF::SessionPos => Value::Int(r.session),
        // A list reads its item for the open session or marker.
        WliveF::SessionList => Value::Str(at(&r.session_dates, r.session)),
        WliveF::NameList => Value::Str(at(&r.session_names, r.session)),
        WliveF::Markers => Value::Int(r.markers.len() as i32),
        WliveF::MarkerPos => Value::Int(r.marker),
        WliveF::MarkerList => Value::Str(at(&r.markers, r.marker)),
        WliveF::Rate => named(if r.rate == 44100 { "44.1" } else { "48" })?,
        // The card records 8, 16 or 32 tracks: the fewest that hold the session's.
        WliveF::Tracks => named(if r.tracks <= 8 {
            "8"
        } else if r.tracks <= 16 {
            "16"
        } else {
            "32"
        })?,
        WliveF::SdFree => Value::Float(r.free_ms as f32),
        WliveF::SdSize => Value::Int(r.size_gb.clamp(0, 1024)),
        WliveF::SdState => named("READY")?,
        WliveF::Stime
        | WliveF::GotoMarker
        | WliveF::SetMarker
        | WliveF::EditMarker
        | WliveF::DeleteMarker
        | WliveF::OpenSession
        | WliveF::DeleteSession
        | WliveF::NameSession => return None,
    })
}

/// A client's write: the action for the host. Ok(false): the value is kept
/// as written (the command nodes read it back; without a recorder every node
/// is kept, as a stored one).
pub(crate) fn set(state: &WingState, def: &Def, wf: WliveF, v: &Value) -> Result<bool, SetError> {
    if !state.recorder().attached {
        return Ok(false);
    }
    let n = || v.as_i32().unwrap_or(0);
    let action = match wf {
        WliveF::Control => {
            let i = value::enum_index(def, v).ok_or(SetError::BadValue)?;
            let t = Transport::from_index(i).ok_or(SetError::BadValue)?;
            state.push_recorder_action(RecorderAction::Control(t));
            state.set_pending_control(t);
            return Ok(true);
        }
        WliveF::Stime => RecorderAction::Locate(f64::from(v.as_f32().unwrap_or(0.0)).max(0.0)),
        WliveF::GotoMarker => RecorderAction::GotoMarker(n()),
        // 1 sets a marker (0: nothing to do).
        WliveF::SetMarker if n() == 0 => return Ok(false),
        WliveF::SetMarker => RecorderAction::SetMarker,
        WliveF::EditMarker | WliveF::DeleteMarker | WliveF::OpenSession | WliveF::DeleteSession if n() <= 0 => return Ok(false),
        WliveF::EditMarker => RecorderAction::EditMarker(n()),
        WliveF::DeleteMarker => RecorderAction::DeleteMarker(n()),
        WliveF::OpenSession => RecorderAction::OpenSession(n()),
        WliveF::DeleteSession => RecorderAction::DeleteSession(n()),
        WliveF::NameSession => {
            let name = match v {
                Value::Str(s) => s.trim().to_owned(),
                _ => return Err(SetError::BadValue),
            };
            if name.is_empty() {
                return Err(SetError::BadValue);
            }
            RecorderAction::NameSession(name)
        }
        _ => return Err(SetError::ReadOnly),
    };
    state.push_recorder_action(action);
    Ok(false)
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::map::{Binding, Console};
    use crate::schema::{schema, NoModels, Node};
    use livedaw_engine::Engine;

    fn node(path: &str) -> Node {
        schema().resolve(path, &NoModels).unwrap_or_else(|| panic!("{path}"))
    }

    fn text(c: &Console, path: &str) -> String {
        let n = node(path);
        value::display(c.def(n).unwrap(), &c.get(n).unwrap())
    }

    fn recorder() -> Recorder {
        Recorder {
            attached: true,
            state: Transport::Play,
            position_ms: 65_250.0,
            length_ms: 600_000.0,
            start_ms: 0.0,
            stop_ms: 600_000.0,
            session_dates: vec!["2026-12-07 18:00:00".into(), "2026-12-06 20:00:00".into()],
            session_names: vec!["Sunday".into(), "Saturday".into()],
            session: 1,
            markers: vec!["Intro".into(), "Verse".into(), "Chorus".into()],
            marker: 2,
            rate: 48000,
            tracks: 12,
            free_ms: 3_600_000.0,
            size_gb: 512,
        }
    }

    #[test]
    fn sd_1_is_the_multitrack_recorder() {
        let e = Engine::new(0);
        let st = WingState::default();
        let c = Console::new(&e, &st);
        // Without a host: kept as written, as a stored node.
        assert_eq!(c.set(node("/cards/wlive/1/$ctl/control"), &Value::str("PLAY")), Ok(Value::str("PLAY")));
        assert_eq!(st.take_recorder_action(), None);
        assert!(matches!(c.binding(node("/cards/wlive/1/$stat/state")), Binding::Wlive(WliveF::State)));
        assert_eq!(c.binding(node("/cards/wlive/2/$stat/state")), Binding::Stored, "one recorder: SD 1");

        st.set_recorder(recorder());
        assert_eq!(text(&c, "/cards/wlive/1/$stat/state"), "PLAY");
        assert_eq!(text(&c, "/cards/wlive/1/$ctl/control"), "PLAY");
        assert_eq!(c.get(node("/cards/wlive/1/$stat/etime")), Some(Value::Float(65_200.0)));
        assert_eq!(text(&c, "/cards/wlive/1/$stat/etime"), "1:05:20");
        assert_eq!(c.get(node("/cards/wlive/1/$stat/sessions")), Some(Value::Int(2)));
        assert_eq!(c.get(node("/cards/wlive/1/$stat/sessionpos")), Some(Value::Int(1)));
        assert_eq!(c.get(node("/cards/wlive/1/$stat/snamelist")), Some(Value::str("Sunday")));
        assert_eq!(c.get(node("/cards/wlive/1/$stat/markerlist")), Some(Value::str("Verse")));
        assert_eq!(c.get(node("/cards/wlive/1/$stat/markers")), Some(Value::Int(3)));
        assert_eq!(text(&c, "/cards/wlive/1/$stat/rate"), "48");
        assert_eq!(text(&c, "/cards/wlive/1/$stat/tracks"), "16");
        assert_eq!(text(&c, "/cards/wlive/1/$stat/sdstate"), "READY");
        assert_eq!(text(&c, "/cards/$type"), "WLIVE");
        assert_eq!(c.list_items(node("/cards/wlive/1/$stat/snamelist")), Some(vec!["Sunday".to_owned(), "Saturday".to_owned()]));
        assert_eq!(c.list_items(node("/cards/wlive/1/$stat/markerlist")).map(|m| m.len()), Some(3));

        // The commands reach the host in order.
        assert_eq!(c.set(node("/cards/wlive/1/$ctl/control"), &Value::str("STOP")), Ok(Value::str("STOP")));
        assert_eq!(text(&c, "/cards/wlive/1/$ctl/control"), "STOP", "the command until the host takes it");
        assert_eq!(text(&c, "/cards/wlive/1/$stat/state"), "PLAY");
        c.set(node("/cards/wlive/1/$ctl/stime"), &Value::Float(12_000.0)).unwrap();
        c.set(node("/cards/wlive/1/$ctl/gotomarker"), &Value::Int(3)).unwrap();
        c.set(node("/cards/wlive/1/$ctl/setmarker"), &Value::Int(1)).unwrap();
        c.set(node("/cards/wlive/1/$ctl/setmarker"), &Value::Int(0)).unwrap();
        c.set(node("/cards/wlive/1/$ctl/editmarker"), &Value::Int(2)).unwrap();
        c.set(node("/cards/wlive/1/$ctl/deletemarker"), &Value::Int(1)).unwrap();
        c.set(node("/cards/wlive/1/$ctl/opensession"), &Value::Int(2)).unwrap();
        c.set(node("/cards/wlive/1/$ctl/deletesession"), &Value::Int(0)).unwrap();
        c.set(node("/cards/wlive/1/$ctl/namesession"), &Value::str(" Matinee ")).unwrap();
        assert!(c.set(node("/cards/wlive/1/$ctl/namesession"), &Value::str("  ")).is_err());
        let mut taken = Vec::new();
        while let Some(a) = st.take_recorder_action() {
            taken.push(a);
        }
        assert_eq!(
            taken,
            [
                RecorderAction::Control(Transport::Stop),
                RecorderAction::Locate(12_000.0),
                RecorderAction::GotoMarker(3),
                RecorderAction::SetMarker,
                RecorderAction::EditMarker(2),
                RecorderAction::DeleteMarker(1),
                RecorderAction::OpenSession(2),
                RecorderAction::NameSession("Matinee".into()),
            ]
        );
        // The command nodes read back what was written.
        assert_eq!(c.get(node("/cards/wlive/1/$ctl/gotomarker")), Some(Value::Int(3)));
        // The host publishes again: CONTROL reads the transport.
        st.set_recorder(Recorder { state: Transport::Stop, ..recorder() });
        assert_eq!(text(&c, "/cards/wlive/1/$ctl/control"), "STOP");
        st.set_recorder(Recorder { state: Transport::Record, ..recorder() });
        assert_eq!(text(&c, "/cards/wlive/1/$ctl/control"), "REC");
        // The status is the host's.
        assert!(c.set(node("/cards/wlive/1/$stat/sessions"), &Value::Int(5)).is_err());

        // A host that goes: kept as written again.
        st.set_recorder(Recorder::default());
        c.set(node("/cards/wlive/1/$ctl/control"), &Value::str("PLAY")).unwrap();
        assert_eq!(st.take_recorder_action(), None);
    }
}
