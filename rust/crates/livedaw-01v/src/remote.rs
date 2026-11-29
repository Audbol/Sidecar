//! REMOTE's memory and its MIDI (Owner's Manual pp.194-200, 236-238, 287):
//!
//! * page 1, INTERNAL PARAMETER: four banks of what the faders and [ON] keys
//!   work. The surface lists the parameters; here a bank is its 90 bytes (30
//!   controls, three bytes each, as the surface writes them), for the bulk
//!   dump `I`.
//! * page 2, MMC CONTROL: the DEVICE No. (1-127, ALL) and six locate points;
//!   [ON] 1-6 send the transport commands, [SEL] 1-6 the locates (MIDI Machine
//!   Control, the MIDI standard's: `F0 7F <device> 06 <command> F7`).
//! * page 3, USER DEFINE: four banks of a MIDI string (up to 16 words) for
//!   each [SOLO], [ON] and fader of 1-16 and the master: bytes 00-FF, SW (the
//!   key: 7F on, 00 off), FAD (the fader: 00-7F) and END.
//!
//! `internal`, `locate` and `user` go in bulk dumps; the DEVICE No., SOLO/ON MODE
//! and the selected bank don't (Sidecar's reading of the dumps' sizes).
//!
//! All of it is the console's memory, not a scene's: Sidecar keeps it in the
//! app's settings, as [`Remote::text`].

/// The controls of a bank: faders and keys 1-12, 13/14, 15/16, the master.
pub const CONTROLS: usize = 15;
/// A USER DEFINE string's words.
pub const WORDS: usize = 16;
/// INTERNAL PARAMETER's bytes a bank (30 controls, 3 bytes each: p.286).
pub const INTERNAL_BYTES: usize = 90;
/// The MMC dump's bytes: six locate points, hours, minutes, seconds, frames.
pub const MMC_BYTES: usize = 24;
/// A USER DEFINE bank's bytes in its dump: every word as two 7-bit bytes (p.287).
pub const USER_BYTES: usize = CONTROLS * 3 * WORDS * 2;

/// The words of a USER DEFINE string besides a byte.
pub mod word {
    /// The key's state: 7F on, 00 off.
    pub const SW: u16 = 0x100;
    /// The fader: 00-7F.
    pub const FAD: u16 = 0x101;
    /// The string ends.
    pub const END: u16 = 0x102;
}

/// A control's three strings: [SOLO], [ON], the fader.
pub const SOLO: usize = 0;
pub const ON: usize = 1;
pub const FADER: usize = 2;

/// MMC's DEVICE No. ALL (the message's 7F).
pub const ALL_DEVICES: u8 = 127;

/// [ON] 1-6's transport commands (p.236): REWIND, FAST FORWARD, STOP, PLAY, PAUSE, RECORD.
pub const TRANSPORT: [u8; 6] = [0x05, 0x04, 0x01, 0x02, 0x09, 0x06];

pub type UserBank = [[[u16; WORDS]; 3]; CONTROLS];

#[derive(Clone, Debug, PartialEq)]
pub struct Remote {
    /// INTERNAL PARAMETER's banks, as the surface writes them.
    pub internal: [[u8; INTERNAL_BYTES]; 4],
    /// MMC's DEVICE No.: 1-127 (the message's 0-126), or [`ALL_DEVICES`].
    pub device: u8,
    /// Six locate points: hours, minutes, seconds, frames.
    pub locate: [[u8; 4]; 6],
    pub user: [UserBank; 4],
    /// USER DEFINE's selected bank (0-3).
    pub user_bank: u8,
    /// SOLO/ON MODE: LATCH (a press switches) or UNLATCH (on while held).
    pub latch: bool,
}

impl Default for Remote {
    fn default() -> Self {
        Remote {
            internal: [[0; INTERNAL_BYTES]; 4],
            device: ALL_DEVICES,
            locate: [[0; 4]; 6],
            user: std::array::from_fn(|_| initial_bank()),
            user_bank: 0,
            latch: false,
        }
    }
}

/// A USER DEFINE bank as INITIALIZE leaves it (Sidecar's: the manual shows only
/// SOLO 1's `C0 00`): each [SOLO] a program change (1-16, the master none), each
/// [ON] control change 33-48 (on: 7F), each fader control change 1-16 (the
/// master 17), all on channel 1.
pub fn initial_bank() -> UserBank {
    let mut bank = [[[0; WORDS]; 3]; CONTROLS];
    for (k, control) in bank.iter_mut().enumerate() {
        let k = k as u16;
        if k < 14 {
            set_string(&mut control[SOLO], &[0xc0, k]);
        } else {
            set_string(&mut control[SOLO], &[]);
        }
        set_string(&mut control[ON], &[0xb0, 33 + k, word::SW]);
        set_string(&mut control[FADER], &[0xb0, 1 + k, word::FAD]);
    }
    bank
}

/// A string of `words` then END, the rest 00 (as the page shows an unused word, p.238).
pub fn set_string(string: &mut [u16; WORDS], words: &[u16]) {
    *string = [0; WORDS];
    let n = words.len().min(WORDS - 1);
    string[..n].copy_from_slice(&words[..n]);
    string[n] = word::END;
}

/// An MMC command (p.236) to `device`.
pub fn mmc(device: u8, command: u8) -> Vec<u8> {
    vec![0xf0, 0x7f, mmc_device(device), 0x06, command & 0x7f, 0xf7]
}

/// MMC's LOCATE (TARGET) to a time code.
pub fn mmc_locate(device: u8, time: [u8; 4]) -> Vec<u8> {
    let [h, m, s, f] = time;
    vec![0xf0, 0x7f, mmc_device(device), 0x06, 0x44, 0x06, 0x01, h.min(23), m.min(59), s.min(59), f.min(29), 0x00, 0xf7]
}

/// The message's device byte: DEVICE No. 1-127 is 00-7E, ALL 7F (Sidecar's reading).
fn mmc_device(device: u8) -> u8 {
    if device >= ALL_DEVICES || device == 0 {
        0x7f
    } else {
        device - 1
    }
}

/// The MIDI messages a USER DEFINE string makes, `value` its key's (on/off) or
/// fader's (0-127): its bytes up to END, SW and FAD filled in, split into whole
/// messages (a string may hold several; a broken one is dropped).
pub fn user_messages(words: &[u16; WORDS], value: u8) -> Vec<Vec<u8>> {
    let bytes: Vec<u8> = words
        .iter()
        .take_while(|&&w| w != word::END)
        .map(|&w| match w {
            word::SW => {
                if value != 0 {
                    0x7f
                } else {
                    0x00
                }
            }
            word::FAD => value.min(0x7f),
            w => (w & 0xff) as u8,
        })
        .collect();
    split_messages(&bytes)
}

/// The data bytes a channel message of `status` takes.
fn data_len(status: u8) -> usize {
    match status & 0xf0 {
        0xc0 | 0xd0 => 1,
        0x80..=0xef => 2,
        _ => match status {
            0xf1 | 0xf3 => 1,
            0xf2 => 2,
            _ => 0,
        },
    }
}

/// Whole MIDI messages of `bytes` (running status kept; SysEx from F0 to F7).
pub fn split_messages(bytes: &[u8]) -> Vec<Vec<u8>> {
    let mut out = Vec::new();
    let mut status = 0u8;
    let mut i = 0;
    while i < bytes.len() {
        let b = bytes[i];
        if b == 0xf0 {
            match bytes[i..].iter().position(|&x| x == 0xf7) {
                Some(end) if bytes[i + 1..i + end].iter().all(|&x| x < 0x80) => {
                    out.push(bytes[i..=i + end].to_vec());
                    i += end + 1;
                }
                _ => break,
            }
            status = 0;
            continue;
        }
        if b >= 0x80 {
            status = b;
            i += 1;
            if b >= 0xf4 {
                out.push(vec![b]); // a real-time or tune request byte, alone
                continue;
            }
        } else if status == 0 || status >= 0xf0 {
            i += 1; // a data byte with no status: dropped
            continue;
        }
        let n = data_len(status);
        let data = &bytes[i..(i + n).min(bytes.len())];
        if data.len() < n || data.iter().any(|&x| x >= 0x80) {
            break;
        }
        let mut msg = vec![status];
        msg.extend_from_slice(data);
        out.push(msg);
        i += n;
        if status >= 0xf0 {
            status = 0;
        }
    }
    out
}

impl Remote {
    /// The MMC dump's bytes (p.287): the six locate points (Sidecar's order: hours,
    /// minutes, seconds, frames).
    pub fn mmc_bytes(&self) -> Vec<u8> {
        self.locate.iter().flatten().map(|&b| b & 0x7f).collect()
    }

    pub fn take_mmc_bytes(&mut self, data: &[u8]) {
        for (point, b) in self.locate.iter_mut().zip(data.chunks_exact(4)) {
            *point = [b[0].min(23), b[1].min(59), b[2].min(59), b[3].min(29)];
        }
    }

    /// A USER DEFINE bank's dump bytes: each word high 7 bits then low 7 bits.
    pub fn user_bytes(&self, bank: usize) -> Vec<u8> {
        let Some(b) = self.user.get(bank) else { return Vec::new() };
        b.iter().flatten().flatten().flat_map(|&w| [(w >> 7) as u8 & 0x7f, w as u8 & 0x7f]).collect()
    }

    pub fn take_user_bytes(&mut self, bank: usize, data: &[u8]) {
        let Some(b) = self.user.get_mut(bank) else { return };
        let words = b.iter_mut().flatten().flatten();
        for (w, pair) in words.zip(data.chunks_exact(2)) {
            *w = (((pair[0] as u16) << 7 | pair[1] as u16) & 0x1ff).min(word::END);
        }
    }

    /// As text (the app's settings): `device=`, `latch=`, `locate=` (24 numbers),
    /// `internal<b>=` (90 numbers) and `user<b>=` (720 words), comma lists.
    pub fn text(&self) -> String {
        let list = |v: &mut dyn Iterator<Item = String>| v.collect::<Vec<_>>().join(",");
        let mut out = vec![
            format!("device={}", self.device),
            format!("latch={}", self.latch as u8),
            format!("bank={}", self.user_bank),
            format!("locate={}", list(&mut self.locate.iter().flatten().map(|b| b.to_string()))),
        ];
        for (k, bank) in self.internal.iter().enumerate() {
            out.push(format!("internal{k}={}", list(&mut bank.iter().map(|b| b.to_string()))));
        }
        for (k, bank) in self.user.iter().enumerate() {
            out.push(format!("user{k}={}", list(&mut bank.iter().flatten().flatten().map(|w| w.to_string()))));
        }
        out.join("\n")
    }

    /// Takes [`Self::text`] (what it lacks keeps its initial value).
    pub fn set_text(&mut self, text: &str) {
        *self = Remote::default();
        for line in text.lines() {
            let Some((key, value)) = line.trim().split_once('=') else { continue };
            let numbers: Vec<u16> = value.split(',').filter_map(|v| v.trim().parse().ok()).collect();
            match key {
                "device" => self.device = numbers.first().map_or(ALL_DEVICES, |&d| (d as u8).clamp(1, ALL_DEVICES)),
                "latch" => self.latch = numbers.first() == Some(&1),
                "bank" => self.user_bank = numbers.first().map_or(0, |&b| b.min(3) as u8),
                "locate" if numbers.len() == MMC_BYTES => {
                    let bytes: Vec<u8> = numbers.iter().map(|&n| n.min(127) as u8).collect();
                    self.take_mmc_bytes(&bytes);
                }
                _ => {
                    if let Some(k) = key.strip_prefix("internal").and_then(|k| k.parse::<usize>().ok()) {
                        if let (Some(bank), true) = (self.internal.get_mut(k), numbers.len() == INTERNAL_BYTES) {
                            for (b, &n) in bank.iter_mut().zip(&numbers) {
                                *b = n.min(127) as u8;
                            }
                        }
                    } else if let Some(k) = key.strip_prefix("user").and_then(|k| k.parse::<usize>().ok()) {
                        if let (Some(bank), true) = (self.user.get_mut(k), numbers.len() == CONTROLS * 3 * WORDS) {
                            for (w, &n) in bank.iter_mut().flatten().flatten().zip(&numbers) {
                                *w = n.min(word::END);
                            }
                        }
                    }
                }
            }
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn mmc_is_the_standards() {
        assert_eq!(mmc(ALL_DEVICES, TRANSPORT[3]), vec![0xf0, 0x7f, 0x7f, 0x06, 0x02, 0xf7], "PLAY to all");
        assert_eq!(mmc(1, TRANSPORT[0])[2], 0x00, "DEVICE No. 1");
        assert_eq!(mmc_locate(5, [1, 2, 3, 4]), vec![0xf0, 0x7f, 0x04, 0x06, 0x44, 0x06, 0x01, 1, 2, 3, 4, 0x00, 0xf7]);
    }

    #[test]
    fn user_strings_fill_in_the_key_and_the_fader() {
        let bank = initial_bank();
        assert_eq!(user_messages(&bank[0][SOLO], 1), vec![vec![0xc0, 0x00]], "SOLO 1: C0 00, as p.238 shows");
        assert_eq!(user_messages(&bank[2][ON], 1), vec![vec![0xb0, 35, 0x7f]]);
        assert_eq!(user_messages(&bank[2][ON], 0), vec![vec![0xb0, 35, 0x00]]);
        assert_eq!(user_messages(&bank[14][FADER], 200), vec![vec![0xb0, 15, 0x7f]], "the master, clamped");
        assert!(user_messages(&bank[14][SOLO], 1).is_empty(), "the master has no [SOLO]");
        // Two messages, running status, a SysEx.
        let mut w = [word::END; WORDS];
        w[..8].copy_from_slice(&[0x90, 60, word::FAD, 62, 0x40, 0xf0, 0x01, 0xf7]);
        assert_eq!(user_messages(&w, 100), vec![vec![0x90, 60, 100], vec![0x90, 62, 0x40], vec![0xf0, 0x01, 0xf7]]);
        // A string cut short makes nothing of its last message.
        w[..3].copy_from_slice(&[0xb0, 7, word::END]);
        assert!(user_messages(&w, 1).is_empty());
    }

    #[test]
    fn the_memory_round_trips_through_text_and_dumps() {
        let mut r = Remote { device: 12, latch: true, user_bank: 2, ..Default::default() };
        r.locate[2] = [1, 30, 0, 12];
        r.internal[1][5] = 77;
        r.user[3][4][FADER][..3].copy_from_slice(&[0xb3, 9, word::FAD]);
        let mut back = Remote::default();
        back.set_text(&r.text());
        assert_eq!(back, r);

        let bytes = r.user_bytes(3);
        assert_eq!(bytes.len(), USER_BYTES);
        assert_eq!(USER_BYTES, 1440, "p.287's count");
        let mut other = Remote::default();
        other.take_user_bytes(3, &bytes);
        assert_eq!(other.user[3], r.user[3]);
        assert_eq!(r.mmc_bytes().len(), MMC_BYTES);
        other.take_mmc_bytes(&r.mmc_bytes());
        assert_eq!(other.locate, r.locate);
    }
}
