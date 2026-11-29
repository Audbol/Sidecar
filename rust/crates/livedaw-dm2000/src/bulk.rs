//! The DM2000's bulk dumps (V2 Owner's Manual p.220; Appendix C 13.3,
//! pp.371-379): `F0 43 0n 7E ch cl "LM  8C12" tt mh ml [block info] [data] cs F7`,
//! and the requests `F0 43 2n 7E "LM  8C12" tt mh ml F7`. The header, the data
//! types and numbers, the block info, the seven-in-eight packing, the check sum
//! and the 4096-byte packets are Yamaha's.
//!
//! What a dump holds isn't published (the scenes and the Automix are
//! "compressed data"), so Sidecar's dumps hold Sidecar's own layout: `SIDECAR1`,
//! the length, then the bytes packed by a small LZ77 of Sidecar's (`pack`). A
//! dump from Sidecar comes back into Sidecar, not into a DM2000, and a DM2000's
//! own dump is refused (it doesn't start with `SIDECAR1`).

/// The DM2000's Model ID (p.371).
pub const MODEL_ID: [u8; 8] = *b"LM  8C12";
/// The data number of the current data (the edit buffer, the setup, a table).
pub const CURRENT: u16 = 256;
/// A packet's longest (p.371).
pub const MAX_PACKET: usize = 4096;
/// The 8-bit bytes a block carries: 509 groups of seven, its packet at most 4093 bytes.
pub const BLOCK_BYTES: usize = 509 * 7;
/// What Sidecar's dumps start with.
pub const MAGIC: &[u8; 8] = b"SIDECAR1";
/// The most a dump may unpack to (a scene of Sidecar's is about half a megabyte).
const MAX_DATA: usize = 16 << 20;

/// Whether dump type `kind`'s block info is two 14-bit numbers, the current block
/// then the total (the Automix's, p.378); the others' are a byte each, the total first.
fn wide_blocks(kind: u8) -> bool {
    kind == b'a'
}

/// The most blocks a dump of `kind` can have.
fn max_blocks(kind: u8) -> usize {
    if wide_blocks(kind) {
        1 << 14
    } else {
        128
    }
}

/// Seven bytes of 8-bit data as eight of 7-bit (p.371): their top bits first.
pub fn encode(data: &[u8]) -> Vec<u8> {
    let mut out = Vec::with_capacity(data.len() / 7 * 8 + 8);
    for chunk in data.chunks(7) {
        let mut top = 0u8;
        for (i, &d) in chunk.iter().enumerate() {
            if d & 0x80 != 0 {
                top |= 1 << (6 - i);
            }
        }
        out.push(top);
        out.extend(chunk.iter().map(|d| d & 0x7F));
    }
    out
}

/// `encode` undone.
pub fn decode(bulk: &[u8]) -> Vec<u8> {
    let mut out = Vec::with_capacity(bulk.len() / 8 * 7 + 7);
    for chunk in bulk.chunks(8) {
        let top = chunk[0];
        for (i, &b) in chunk[1..].iter().enumerate() {
            out.push((b & 0x7F) | if top & (1 << (6 - i)) != 0 { 0x80 } else { 0 });
        }
    }
    out
}

fn checksum(body: &[u8]) -> u8 {
    body.iter().fold(0u8, |s, &b| s.wrapping_add(b)).wrapping_neg() & 0x7F
}

fn number_bytes(n: u16) -> [u8; 2] {
    [(n >> 7) as u8 & 0x7F, n as u8 & 0x7F]
}

/// A dump of type `kind`, data number `number`, on MIDI channel `channel`:
/// `data` in as many blocks as it takes, a packet each. None if it is too big
/// for the type's block numbers.
pub fn dump(channel: u8, kind: u8, number: u16, data: &[u8]) -> Option<Vec<Vec<u8>>> {
    let blocks: Vec<&[u8]> = if data.is_empty() { vec![data] } else { data.chunks(BLOCK_BYTES).collect() };
    if blocks.len() > max_blocks(kind) {
        return None;
    }
    let total = blocks.len() - 1;
    let packets = blocks
        .iter()
        .enumerate()
        .map(|(b, chunk)| {
            let mut body = MODEL_ID.to_vec();
            body.push(kind);
            body.extend(number_bytes(number));
            if wide_blocks(kind) {
                body.extend(number_bytes(b as u16));
                body.extend(number_bytes(total as u16));
            } else {
                body.extend([total as u8, b as u8]);
            }
            body.extend(encode(chunk));
            let count = body.len();
            let mut msg = vec![0xF0, 0x43, channel & 0x0F, 0x7E, (count >> 7) as u8 & 0x7F, count as u8 & 0x7F];
            let sum = checksum(&body);
            msg.extend(body);
            msg.push(sum);
            msg.push(0xF7);
            msg
        })
        .collect();
    Some(packets)
}

/// A bulk dump request of type `kind`, number `number`, on `channel`.
pub fn request(channel: u8, kind: u8, number: u16) -> Vec<u8> {
    let mut m = vec![0xF0, 0x43, 0x20 | (channel & 0x0F), 0x7E];
    m.extend(MODEL_ID);
    m.push(kind);
    m.extend(number_bytes(number));
    m.push(0xF7);
    m
}

/// A request's (channel, kind, number), if `msg` is one.
pub fn parse_request(msg: &[u8]) -> Option<(u8, u8, u16)> {
    if msg.len() != 16 || msg[0] != 0xF0 || msg[1] != 0x43 || msg[2] & 0xF0 != 0x20 || msg[3] != 0x7E || msg[15] != 0xF7 {
        return None;
    }
    if msg[4..12] != MODEL_ID {
        return None;
    }
    Some((msg[2] & 0x0F, msg[12], (msg[13] as u16) << 7 | msg[14] as u16))
}

/// One block of a dump, its data unpacked to 8-bit bytes.
#[derive(Clone, Debug, PartialEq, Eq)]
pub struct Packet {
    pub channel: u8,
    pub kind: u8,
    pub number: u16,
    pub block: usize,
    pub total: usize,
    pub data: Vec<u8>,
}

/// A dump's block, if `msg` is a well-formed one (its count and check sum right).
pub fn parse_dump(msg: &[u8]) -> Option<Packet> {
    if msg.len() < 6 + 13 + 2 || msg[0] != 0xF0 || msg[1] != 0x43 || msg[2] & 0xF0 != 0 || msg[3] != 0x7E {
        return None;
    }
    if *msg.last()? != 0xF7 {
        return None;
    }
    let count = (msg[4] as usize) << 7 | msg[5] as usize;
    let body = &msg[6..msg.len() - 2];
    if body.len() != count || body[..8] != MODEL_ID || checksum(body) != msg[msg.len() - 2] {
        return None;
    }
    let kind = body[8];
    let number = (body[9] as u16) << 7 | body[10] as u16;
    let (block, total, at) = if wide_blocks(kind) {
        if body.len() < 15 {
            return None;
        }
        ((body[11] as usize) << 7 | body[12] as usize, (body[13] as usize) << 7 | body[14] as usize, 15)
    } else {
        (body[12] as usize, body[11] as usize, 13)
    };
    if block > total {
        return None;
    }
    Some(Packet { channel: msg[2] & 0x0F, kind, number, block, total, data: decode(&body[at..]) })
}

/// The blocks of a dump coming in, in order: any other block starts again.
#[derive(Clone, Debug, Default)]
pub struct Assembler {
    part: Option<(u8, u16, usize, usize, Vec<u8>)>,
}

impl Assembler {
    /// A block in; the whole dump's (kind, number, data) once its last block is.
    pub fn add(&mut self, p: Packet) -> Option<(u8, u16, Vec<u8>)> {
        if p.block == 0 {
            self.part = Some((p.kind, p.number, p.total, 0, Vec::new()));
        }
        let (kind, number, total, next, data) = self.part.as_mut()?;
        if p.kind != *kind || p.number != *number || p.total != *total || p.block != *next || data.len() + p.data.len() > MAX_DATA
        {
            self.part = None;
            return None;
        }
        data.extend(p.data);
        *next += 1;
        if p.block < p.total {
            return None;
        }
        let (kind, number, _, _, data) = self.part.take()?;
        Some((kind, number, data))
    }
}

/// Sidecar's layout of a dump's data: `MAGIC`, the length (4 bytes, little-endian), then `pack`ed.
pub fn wrap(raw: &[u8]) -> Vec<u8> {
    let mut out = MAGIC.to_vec();
    out.extend((raw.len() as u32).to_le_bytes());
    out.extend(pack(raw));
    out
}

/// A dump's data in Sidecar's layout, unpacked; None for anything else (a DM2000's own).
pub fn unwrap(data: &[u8]) -> Option<Vec<u8>> {
    if data.len() < 12 || &data[..8] != MAGIC {
        return None;
    }
    let len = u32::from_le_bytes([data[8], data[9], data[10], data[11]]) as usize;
    if len > MAX_DATA {
        return None;
    }
    unpack(&data[12..], len)
}

// ---- Sidecar's LZ77 -----------------------------------------------------------------------
// Groups of a flag byte and up to eight items, its bit k (from the lowest) item k's kind:
// 0 a byte as it is, 1 a copy of `length` bytes from `distance` back (3 bytes: the distance,
// 1-65535, little-endian; the length less 4, so 4-259).

const MIN_MATCH: usize = 4;
const MAX_MATCH: usize = 259;
const WINDOW: usize = 65535;
const CHAIN: usize = 48;
const HASH_BITS: u32 = 16;

fn hash(data: &[u8], i: usize) -> usize {
    let v = u32::from_le_bytes([data[i], data[i + 1], data[i + 2], data[i + 3]]);
    (v.wrapping_mul(2_654_435_761) >> (32 - HASH_BITS)) as usize
}

/// `data` packed (Sidecar's LZ77).
pub fn pack(data: &[u8]) -> Vec<u8> {
    let mut out = Vec::with_capacity(data.len() / 4 + 16);
    let mut head = vec![usize::MAX; 1 << HASH_BITS];
    let mut prev = vec![usize::MAX; data.len()];
    let insert = |head: &mut Vec<usize>, prev: &mut Vec<usize>, k: usize| {
        if k + MIN_MATCH <= data.len() {
            let h = hash(data, k);
            prev[k] = head[h];
            head[h] = k;
        }
    };
    let (mut i, mut flag_at, mut bit) = (0, 0, 8);
    while i < data.len() {
        if bit == 8 {
            flag_at = out.len();
            out.push(0);
            bit = 0;
        }
        let (mut best, mut distance) = (0, 0);
        if i + MIN_MATCH <= data.len() {
            let longest = MAX_MATCH.min(data.len() - i);
            let mut cand = head[hash(data, i)];
            let mut tries = 0;
            while cand != usize::MAX && i - cand <= WINDOW && tries < CHAIN {
                let l = data[cand..].iter().zip(&data[i..i + longest]).take_while(|(a, b)| a == b).count();
                if l > best {
                    best = l;
                    distance = i - cand;
                    if l == longest {
                        break;
                    }
                }
                cand = prev[cand];
                tries += 1;
            }
        }
        if best >= MIN_MATCH {
            out[flag_at] |= 1 << bit;
            out.extend((distance as u16).to_le_bytes());
            out.push((best - MIN_MATCH) as u8);
            for k in i..i + best {
                insert(&mut head, &mut prev, k);
            }
            i += best;
        } else {
            out.push(data[i]);
            insert(&mut head, &mut prev, i);
            i += 1;
        }
        bit += 1;
    }
    out
}

/// `pack` undone: `len` bytes, or None if `packed` isn't that.
pub fn unpack(packed: &[u8], len: usize) -> Option<Vec<u8>> {
    let mut out = Vec::with_capacity(len);
    let mut i = 0;
    while out.len() < len {
        let flag = *packed.get(i)?;
        i += 1;
        for bit in 0..8 {
            if out.len() >= len {
                break;
            }
            if flag & (1 << bit) == 0 {
                out.push(*packed.get(i)?);
                i += 1;
                continue;
            }
            let distance = u16::from_le_bytes([*packed.get(i)?, *packed.get(i + 1)?]) as usize;
            let l = *packed.get(i + 2)? as usize + MIN_MATCH;
            i += 3;
            if distance == 0 || distance > out.len() || out.len() + l > len {
                return None;
            }
            let start = out.len() - distance;
            for k in 0..l {
                let b = out[start + k];
                out.push(b);
            }
        }
    }
    (i == packed.len()).then_some(out)
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn seven_in_eight_as_the_manual_packs_it() {
        // d[0] 0x80 and d[6] 0xFF: the top bits 6 and 0 of the first byte (p.371).
        let d = [0x80, 1, 2, 3, 4, 5, 0xFF, 0x7F];
        let b = encode(&d);
        assert_eq!(b, vec![0b100_0001, 0, 1, 2, 3, 4, 5, 0x7F, 0, 0x7F]);
        assert!(b.iter().all(|&x| x < 0x80));
        assert_eq!(decode(&b), d);
    }

    #[test]
    fn a_dump_frames_as_the_manual_says() {
        let p = dump(3, b'S', CURRENT, &[1, 2, 3]).unwrap();
        assert_eq!(p.len(), 1);
        let m = &p[0];
        assert_eq!(&m[..4], &[0xF0, 0x43, 0x03, 0x7E]);
        assert_eq!(&m[6..14], b"LM  8C12");
        assert_eq!(&m[14..19], &[b'S', 0x02, 0x00, 0, 0], "No.256, block 0 of 0");
        let count = (m[4] as usize) << 7 | m[5] as usize;
        assert_eq!(count, m.len() - 8, "the bytes after the count, before the check sum");
        let sum: u32 = m[6..m.len() - 1].iter().map(|&b| b as u32).sum();
        assert_eq!(sum % 128, 0, "the check sum makes the sum a multiple of 128");
        assert_eq!(*m.last().unwrap(), 0xF7);
        let back = parse_dump(m).unwrap();
        assert_eq!((back.channel, back.kind, back.number, back.block, back.total), (3, b'S', CURRENT, 0, 0));
        assert_eq!(back.data, vec![1, 2, 3]);
        let mut bad = m.clone();
        bad[20] ^= 1;
        assert_eq!(parse_dump(&bad), None, "the check sum");
        // A request.
        let r = request(5, b'm', 12);
        assert_eq!(r.len(), 16);
        assert_eq!(&r[..4], &[0xF0, 0x43, 0x25, 0x7E]);
        assert_eq!(parse_request(&r), Some((5, b'm', 12)));
        assert_eq!(parse_request(&m[..]), None);
    }

    #[test]
    fn big_dumps_take_blocks_and_come_back_whole() {
        let data: Vec<u8> = (0..BLOCK_BYTES * 2 + 100).map(|i| (i * 7 % 256) as u8).collect();
        let p = dump(0, b'm', 5, &data).unwrap();
        assert_eq!(p.len(), 3);
        assert!(p.iter().all(|m| m.len() <= MAX_PACKET), "{:?}", p.iter().map(Vec::len).collect::<Vec<_>>());
        let mut a = Assembler::default();
        assert_eq!(a.add(parse_dump(&p[0]).unwrap()), None);
        assert_eq!(a.add(parse_dump(&p[1]).unwrap()), None);
        assert_eq!(a.add(parse_dump(&p[2]).unwrap()), Some((b'm', 5, data.clone())));
        // Out of order: starts again.
        let mut a = Assembler::default();
        assert_eq!(a.add(parse_dump(&p[0]).unwrap()), None);
        assert_eq!(a.add(parse_dump(&p[2]).unwrap()), None);
        assert_eq!(a.add(parse_dump(&p[1]).unwrap()), None);
        // The Automix's block info: 14-bit, the current block first (p.378).
        let am = dump(0, b'a', CURRENT, &data).unwrap();
        assert_eq!(&am[1][14..21], &[b'a', 0x02, 0x00, 0, 1, 0, 2]);
        let mut a = Assembler::default();
        let whole = am.iter().filter_map(|m| a.add(parse_dump(m).unwrap())).next();
        assert_eq!(whole, Some((b'a', CURRENT, data)));
        // A scene's dump can't have more than 128 blocks.
        assert!(dump(0, b'm', 1, &vec![0; BLOCK_BYTES * 128 + 1]).is_none());
    }

    #[test]
    fn the_packing_comes_back_as_it_was() {
        let text = "<Strip ref=\"ch:1\"><P n=\"lq\" v=\"42\"/></Strip>\n".repeat(2000);
        let noise: Vec<u8> = (0..20_000u32).map(|i| (i.wrapping_mul(2_654_435_761) >> 13) as u8).collect();
        for data in [Vec::new(), vec![7], b"abcabcabcabcabc".to_vec(), text.into_bytes(), noise, vec![0; 100_000]] {
            let w = wrap(&data);
            assert_eq!(unwrap(&w), Some(data.clone()));
        }
        let x = "<P n=\"lq\" v=\"42\"/>".repeat(5000);
        assert!(pack(x.as_bytes()).len() < x.len() / 20, "repeats pack small");
        // Not Sidecar's, or broken: refused.
        assert_eq!(unwrap(b"YAMAHA DATA 1234"), None);
        let mut w = wrap(b"hello hello hello");
        w.truncate(w.len() - 1);
        assert_eq!(unwrap(&w), None);
        assert_eq!(unpack(&[1, 9, 0, 0], 4), None, "a copy from before the start");
    }
}
