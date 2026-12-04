//! `CD.HED` / `CD.WAD`: THPS1's flat archive. HED entry = NUL-terminated name padded to 4 bytes,
//! `u32` byte offset into the WAD (2048-aligned), `u32` size. A leading `0xFF` byte ends the table.
//! Verified against the retail USA disc (669 entries, names may repeat).

use crate::{fmt_err, u32le, Result};

#[derive(Debug, Clone, PartialEq, Eq)]
pub struct HedEntry {
    pub name: String,
    pub offset: u64,
    pub size: u64,
}

const MAX_ENTRIES: usize = 1 << 16;
const MAX_NAME: usize = 64;

pub fn parse_hed(h: &[u8]) -> Result<Vec<HedEntry>> {
    let mut out = Vec::new();
    let mut i = 0usize;
    loop {
        match h.get(i) {
            None => return fmt_err("hed: missing 0xFF terminator"),
            Some(0xFF) => break,
            Some(_) => {}
        }
        if out.len() >= MAX_ENTRIES {
            return fmt_err("hed: too many entries");
        }
        let nul = match h[i..].iter().take(MAX_NAME + 1).position(|&b| b == 0) {
            Some(p) => i + p,
            None => return fmt_err("hed: unterminated or overlong name"),
        };
        let name_bytes = &h[i..nul];
        if name_bytes.is_empty() || !name_bytes.iter().all(|&b| (0x20..0x7F).contains(&b)) {
            return fmt_err("hed: name is empty or not printable ASCII");
        }
        let name = String::from_utf8_lossy(name_bytes).into_owned();
        i = (nul + 1).div_ceil(4) * 4;
        let (off, size) = match (u32le(h, i), u32le(h, i + 4)) {
            (Some(o), Some(s)) => (o as u64, s as u64),
            _ => return fmt_err("hed: truncated entry"),
        };
        i += 8;
        out.push(HedEntry { name, offset: off, size });
    }
    Ok(out)
}

/// One entry of the hash-keyed `CD.HED` used by THPS2 (verified on the USA disc: 1531 entries).
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub struct HashedEntry {
    pub hash: u32,
    pub offset: u64,
    pub size: u64,
}

/// The name hash of the hash-keyed archives (recovered by black-box analysis of the THPS2
/// executable's file lookup, ADR-022): ASCII upper case is folded to lower case, then each byte
/// is mixed in as follows. State starts at `0xFFFFFFFF`; per byte `a = (byte ^ state) & 0xFF`,
/// then 8 times: `state = rotl(state, 1)`, and if the low bit of `a` is set `state ^= 0xEDB88320`,
/// then `a >>= 1`. There is no final inversion. (This is not a standard CRC: the state is rotated,
/// not shifted.)
pub fn hash_name(name: &str) -> u32 {
    let mut s = u32::MAX;
    for &b in name.as_bytes() {
        let b = b.to_ascii_lowercase();
        let mut a = (b as u32 ^ s) & 0xFF;
        for _ in 0..8 {
            s = s.rotate_left(1);
            if a & 1 != 0 {
                s ^= 0xEDB8_8320;
            }
            a >>= 1;
        }
    }
    s
}

/// Parses a hash-keyed `CD.HED`: `u32 hash, u32 offset, u32 size` per entry, then a zero `u32`.
pub fn parse_hashed_hed(h: &[u8]) -> Result<Vec<HashedEntry>> {
    if h.len() < 4 || !(h.len() - 4).is_multiple_of(12) {
        return fmt_err("hashed hed: length is not 12 * n + 4");
    }
    let n = (h.len() - 4) / 12;
    if n > MAX_ENTRIES {
        return fmt_err("hashed hed: too many entries");
    }
    if u32le(h, n * 12) != Some(0) {
        return fmt_err("hashed hed: missing zero terminator");
    }
    let mut out = Vec::with_capacity(n);
    for i in 0..n {
        let (Some(hash), Some(o), Some(s)) = (u32le(h, i * 12), u32le(h, i * 12 + 4), u32le(h, i * 12 + 8)) else {
            return fmt_err("hashed hed: truncated entry");
        };
        out.push(HashedEntry { hash, offset: o as u64, size: s as u64 });
    }
    Ok(out)
}

/// Checks every hashed entry lies inside a WAD of `wad_len` bytes.
pub fn validate_hashed(entries: &[HashedEntry], wad_len: u64) -> Result<()> {
    for e in entries {
        match e.offset.checked_add(e.size) {
            Some(end) if end <= wad_len => {}
            _ => return fmt_err(format!("hashed hed: {:08x} ({}+{}) exceeds WAD length {wad_len}", e.hash, e.offset, e.size)),
        }
    }
    Ok(())
}

/// Checks every entry lies inside a WAD of `wad_len` bytes.
pub fn validate(entries: &[HedEntry], wad_len: u64) -> Result<()> {
    for e in entries {
        match e.offset.checked_add(e.size) {
            Some(end) if end <= wad_len => {}
            _ => return fmt_err(format!("hed: '{}' ({}+{}) exceeds WAD length {wad_len}", e.name, e.offset, e.size)),
        }
    }
    Ok(())
}

pub fn build_hed(entries: &[(&str, u32, u32)]) -> Vec<u8> {
    let mut v = Vec::new();
    for (n, o, s) in entries {
        v.extend_from_slice(n.as_bytes());
        v.push(0);
        while v.len() % 4 != 0 {
            v.push(0);
        }
        v.extend_from_slice(&o.to_le_bytes());
        v.extend_from_slice(&s.to_le_bytes());
    }
    v.push(0xFF);
    v
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn name_hash_pinned_values_and_case_folding() {
        // Pinned against entries of the retail THPS2 (USA) CD.HED (see ADR-022).
        assert_eq!(hash_name("sk2def.psx"), 0x5237_64bc);
        assert_eq!(hash_name("SkB1_T.trg"), 0x6b33_06c1);
        assert_eq!(hash_name("DemoA.rec"), 0xbd8e_f3dd);
        assert_eq!(hash_name("player.pre"), 0xe594_a7e0);
        assert_eq!(hash_name("SK2DEF.PSX"), hash_name("sk2def.psx"));
        assert_eq!(hash_name(""), u32::MAX);
        assert_eq!(hash_name("A"), 0x7d3b_fbf0);
    }

    #[test]
    fn hashed_hed_layout() {
        let mut h = Vec::new();
        for (a, b, c) in [(1u32, 0u32, 10u32), (2, 2048, 20)] {
            h.extend_from_slice(&a.to_le_bytes());
            h.extend_from_slice(&b.to_le_bytes());
            h.extend_from_slice(&c.to_le_bytes());
        }
        h.extend_from_slice(&0u32.to_le_bytes());
        let e = parse_hashed_hed(&h).unwrap();
        assert_eq!(e, vec![HashedEntry { hash: 1, offset: 0, size: 10 }, HashedEntry { hash: 2, offset: 2048, size: 20 }]);
        assert!(validate_hashed(&e, 2068).is_ok() && validate_hashed(&e, 2067).is_err());
        h.pop();
        assert!(parse_hashed_hed(&h).is_err());
        assert!(parse_hashed_hed(&[1, 2]).is_err());
        let mut nz = vec![0u8; 16];
        nz[12] = 1;
        assert!(parse_hashed_hed(&nz).is_err());
    }


    #[test]
    fn roundtrip_and_padding() {
        let h = build_hed(&[("a.psx", 0, 10), ("sprites.pre", 2048, 14356), ("abc", 4096, 1)]);
        let e = parse_hed(&h).unwrap();
        assert_eq!(e.len(), 3);
        assert_eq!(e[1], HedEntry { name: "sprites.pre".into(), offset: 2048, size: 14356 });
        assert_eq!(e[2].offset, 4096);
        validate(&e, 20000).unwrap();
        assert!(validate(&e, 16000).is_err());
    }

    #[test]
    fn rejects_malformed() {
        assert!(parse_hed(&[]).is_err());
        assert!(parse_hed(b"abc\0").is_err()); // no size fields, no terminator
        let mut h = build_hed(&[("a", 0, 1)]);
        h.pop();
        assert!(parse_hed(&h).is_err()); // terminator removed
        assert!(parse_hed(&[b'x'; 200]).is_err()); // overlong name
        assert!(parse_hed(b"a\x01b\0\0\0\0\0\0\0\0\0\xff").is_err()); // control byte in name
    }

    #[test]
    fn offset_overflow_is_rejected_not_panicking() {
        let e = vec![HedEntry { name: "x".into(), offset: u64::MAX, size: 2 }];
        assert!(validate(&e, 100).is_err());
    }
}
