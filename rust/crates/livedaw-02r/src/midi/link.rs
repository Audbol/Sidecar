//! Linking several 02Rs (V2 MAN pp.270-272): a parameter change of type 27
//! (`F0 43 1n 3D 1B`) carries one command from the console it was done on
//! (SETUP 4/4's Tx 02R Link Message) to the others (Rx 02R Link Message):
//! scene recall and store, the automix memories' recall and store, NEW and
//! UNDO, the automix transport. The setup memory changes the format also
//! names (`mm` 4) aren't Sidecar's: their addresses aren't in the guide.

use crate::automix::Key;

/// One link command.
#[derive(Clone, Debug, PartialEq, Eq)]
pub enum Link {
    /// Scene memory 0-96 recalled; `UNDO_SCENE` the scene UNDO.
    SceneRecall(u8),
    /// The console stored into scene memory 1-96, titled.
    SceneStore(u8, String),
    /// Automix memory 0-15 recalled.
    AutomixRecall(u8),
    /// The current automix stored into memory 0-15, titled.
    AutomixStore(u8, String),
    /// NEW (a new mix).
    AutomixNew,
    /// AUTOMIX's UNDO.
    AutomixUndo,
    /// A transport icon: AUTO-REC, REC, PLAY, STOP or ABORT.
    Transport(Key),
}

/// The scene UNDO's number in a link message.
pub const UNDO_SCENE: u8 = 0x7e;

/// The transport icons in the order of their commands (0x18-0x1C).
const TRANSPORT: [Key; 5] = [Key::AutoRec, Key::Rec, Key::Play, Key::Stop, Key::Abort];

/// Sixteen printable characters.
fn title16(t: &str) -> Vec<u8> {
    let mut v: Vec<u8> = t.bytes().map(|b| if (0x20..0x7f).contains(&b) { b } else { b' ' }).take(16).collect();
    v.resize(16, b' ');
    v
}

/// The message for `l` on MIDI channel `channel`.
pub fn link_message(channel: u8, l: &Link) -> Vec<u8> {
    let mut out = vec![0xf0, 0x43, 0x10 | (channel & 0xf), 0x3d, 0x1b];
    match l {
        Link::SceneRecall(m) => out.extend([0x00, *m & 0x7f]),
        Link::SceneStore(m, title) => {
            out.extend([0x01, *m & 0x7f]);
            out.extend(title16(title));
        }
        Link::AutomixRecall(m) => out.extend([0x10, *m & 0x0f]),
        Link::AutomixStore(m, title) => {
            // The title as nibble pairs, high first (p.271).
            out.extend([0x11, *m & 0x0f]);
            for b in title16(title) {
                out.extend([b >> 4, b & 0xf]);
            }
        }
        Link::AutomixNew => out.push(0x14),
        Link::AutomixUndo => out.push(0x15),
        Link::Transport(k) => out.push(0x18 + TRANSPORT.iter().position(|t| t == k).unwrap_or(3) as u8),
    }
    out.push(0xf7);
    out
}

/// A link command from a message's bytes after its type (`1B`), `F7` gone.
pub fn parse_link(d: &[u8]) -> Option<Link> {
    let (&mf, rest) = d.split_first()?;
    if mf & 0x60 != 0 {
        return None; // a setup memory change (mm 4): not Sidecar's
    }
    let text = |b: &[u8]| String::from_utf8_lossy(b).trim_end().to_string();
    Some(match mf & 0x1f {
        0x00 => Link::SceneRecall(*rest.first().filter(|&&m| m <= 96 || m == UNDO_SCENE)?),
        0x01 => Link::SceneStore(*rest.first().filter(|&&m| (1..=96).contains(&m))?, text(rest.get(1..).unwrap_or(&[]))),
        0x10 => Link::AutomixRecall(*rest.first().filter(|&&m| m < 16)?),
        0x11 => {
            let m = *rest.first().filter(|&&m| m < 16)?;
            let title: Vec<u8> = rest.get(1..).unwrap_or(&[]).chunks_exact(2).map(|p| (p[0] & 0xf) << 4 | (p[1] & 0xf)).collect();
            Link::AutomixStore(m, text(&title))
        }
        0x14 => Link::AutomixNew,
        0x15 => Link::AutomixUndo,
        k @ 0x18..=0x1c => Link::Transport(TRANSPORT[(k - 0x18) as usize]),
        _ => return None,
    })
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn link_messages_round_trip() {
        let all = [
            Link::SceneRecall(0),
            Link::SceneRecall(96),
            Link::SceneRecall(UNDO_SCENE),
            Link::SceneStore(12, "VERSE".into()),
            Link::AutomixRecall(15),
            Link::AutomixStore(3, "Take 2".into()),
            Link::AutomixNew,
            Link::AutomixUndo,
            Link::Transport(Key::AutoRec),
            Link::Transport(Key::Abort),
        ];
        for l in all {
            let msg = link_message(4, &l);
            assert_eq!(&msg[..5], &[0xf0, 0x43, 0x14, 0x3d, 0x1b]);
            assert_eq!(parse_link(&msg[5..msg.len() - 1]), Some(l.clone()), "{l:?}");
        }
        // PLAY is 1A; a store carries 16 title characters; an automix store 32 nibbles.
        assert_eq!(link_message(0, &Link::Transport(Key::Play)), vec![0xf0, 0x43, 0x10, 0x3d, 0x1b, 0x1a, 0xf7]);
        assert_eq!(link_message(0, &Link::SceneStore(1, "A".into())).len(), 7 + 1 + 16);
        assert_eq!(link_message(0, &Link::AutomixStore(1, "A".into())).len(), 7 + 1 + 32);
        // A setup memory change, an unknown command, a scene past 96: nothing.
        assert_eq!(parse_link(&[0x40, 0, 0, 1, 2]), None);
        assert_eq!(parse_link(&[0x1d]), None);
        assert_eq!(parse_link(&[0x00, 97]), None);
    }
}
