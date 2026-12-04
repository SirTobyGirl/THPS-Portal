//! THPS 2's trick data (`tricks.bin`, ADR-065/066): the game's skater animation scripts plus, per skater, the list of
//! input bindings that start them. Nothing is embedded: the file is read from the user's package at run time.
//!
//! Layout (read from the loader at `0x80014114` and the interpreter at `0x800211EC` of `SLUS_010.66`):
//! * header: seven little-endian halfword section offsets (`0x00AC` skater lists, `0x3440` script index, ...);
//! * skater lists: 20 halfword offsets (13 skaters, 4 custom, 3 secret), each a list of entries
//!   `n, cond[n], script, flags` (all u16) ended by a zero `n`;
//! * scripts: byte code. Opcode `0x0B` is the trick's name (inline, NUL terminated), `0x0A` its base score (i16),
//!   `0x01` selects an animation (i16), `0x09` sets its speed (i16). A binding's `script` is an entry point inside a
//!   script (not always its first byte).
//!
//! The meaning of the `cond` words is INFERRED from the table for Tony Hawk: the last word is the button (`10` flip,
//! `9` grab, `12` lip/grind, `0xC`...) and the first the direction/state (`1`..`8`); flags group the kind of trick.
use crate::{Error, Result};

pub const SKATER_LISTS: usize = 20;
const SKATER_LIST_OFFSET: usize = 0xAC;

#[derive(Debug, Clone, PartialEq, Eq)]
pub struct Script {
    /// Offset of the name opcode in the file.
    pub offset: usize,
    pub name: String,
    pub score: Option<i32>,
    /// First animation selected after the name.
    pub anim: Option<i32>,
    pub speed: Option<i32>,
}

#[derive(Debug, Clone, PartialEq, Eq)]
pub struct Binding {
    pub cond: Vec<u16>,
    /// Entry point of the trick's script (file offset).
    pub entry: u16,
    pub flags: u16,
    /// Index into `Tricks2::scripts` of the script containing `entry`.
    pub script: Option<usize>,
}

#[derive(Debug, Clone, PartialEq, Eq, Default)]
pub struct Tricks2 {
    pub scripts: Vec<Script>,
    /// One binding list per skater record (`SKATER_LISTS` of them); empty lists share offset `0x350`.
    pub skaters: Vec<Vec<Binding>>,
}

fn u16_at(b: &[u8], o: usize) -> Result<u16> {
    b.get(o..o + 2).map(|s| u16::from_le_bytes([s[0], s[1]])).ok_or_else(|| Error::Format("tricks.bin: read past end".into()))
}

fn i16_at(b: &[u8], o: usize) -> Option<i32> {
    b.get(o..o + 2).map(|s| i16::from_le_bytes([s[0], s[1]]) as i32)
}

/// Finds every name opcode (`0x0B`, printable text, NUL) and reads the score, first animation and speed that follow it
/// before the next name.
fn find_scripts(b: &[u8]) -> Vec<Script> {
    let mut starts = Vec::new();
    let mut i = 0;
    while i + 4 < b.len() {
        if b[i] == 0x0B {
            let mut j = i + 1;
            while j < b.len() && (0x20..0x7F).contains(&b[j]) {
                j += 1;
            }
            if j > i + 3 && j < b.len() && b[j] == 0 && j - i - 1 <= 32 {
                starts.push((i, String::from_utf8_lossy(&b[i + 1..j]).into_owned(), j + 1));
                i = j + 1;
                continue;
            }
        }
        i += 1;
    }
    let mut out = Vec::new();
    for (k, (off, name, body)) in starts.iter().enumerate() {
        let end = starts.get(k + 1).map_or(b.len(), |s| s.0).min(body + 0x180);
        let mut s = Script { offset: *off, name: name.clone(), score: None, anim: None, speed: None };
        let mut p = *body;
        // Only the leading `0x0A score` is guaranteed; animation and speed are the first `0x01` / `0x09` opcodes met when
        // stepping over operands of the common one-word opcodes (a heuristic that stops at the first unknown byte).
        if p + 3 <= end && b[p] == 0x0A {
            s.score = i16_at(b, p + 1);
            p += 3;
        }
        let words = [0x41u8, 0x3F, 0x19, 0x2A, 0x0D, 0x23, 0x15, 0x1D, 0x18, 0x3D, 0x01, 0x09];
        while p < end {
            let op = b[p];
            if !words.contains(&op) && !matches!(op, 0x02 | 0x03 | 0x0C | 0x1A | 0x20) {
                break;
            }
            if words.contains(&op) {
                if op == 0x01 && s.anim.is_none() {
                    s.anim = i16_at(b, p + 1);
                }
                if op == 0x09 && s.speed.is_none() {
                    s.speed = i16_at(b, p + 1);
                }
                p += 3;
            } else {
                p += 1;
            }
        }
        out.push(s);
    }
    out
}

/// Parses `tricks.bin`.
pub fn parse(b: &[u8]) -> Result<Tricks2> {
    if b.len() < SKATER_LIST_OFFSET + SKATER_LISTS * 2 + 0x20 {
        return Err(Error::Format("tricks.bin: too short".into()));
    }
    if u16_at(b, 0)? as usize != SKATER_LIST_OFFSET {
        return Err(Error::Format("tricks.bin: unexpected header".into()));
    }
    let scripts = find_scripts(b);
    let mut skaters = Vec::new();
    for k in 0..SKATER_LISTS {
        let mut o = u16_at(b, SKATER_LIST_OFFSET + 2 * k)? as usize;
        let mut list = Vec::new();
        loop {
            let n = u16_at(b, o)? as usize;
            if n == 0 {
                break;
            }
            if n > 8 || list.len() > 200 {
                return Err(Error::Format(format!("tricks.bin: skater {k} list is malformed at {o:#x}")));
            }
            let mut cond = Vec::new();
            for i in 0..n {
                cond.push(u16_at(b, o + 2 + 2 * i)?);
            }
            let entry = u16_at(b, o + 2 + 2 * n)?;
            let flags = u16_at(b, o + 4 + 2 * n)?;
            // The containing script: the last name opcode at or before the entry that is not followed by a later name
            // before the entry (entries may point into the middle of a script).
            let script = scripts.iter().rposition(|s| s.offset <= entry as usize);
            list.push(Binding { cond, entry, flags, script });
            o += 6 + 2 * n;
        }
        skaters.push(list);
    }
    Ok(Tricks2 { scripts, skaters })
}

/// A text form for the FFI (ADR-066): `B<TAB>skater<TAB>cond,cond<TAB>flags<TAB>score|-<TAB>name` per binding and
/// `S<TAB>score|-<TAB>name` per named script, one per line.
pub fn to_text(t: &Tricks2) -> String {
    let mut out = String::new();
    let score = |s: Option<i32>| s.map_or("-".to_string(), |v| v.to_string());
    for (k, list) in t.skaters.iter().enumerate() {
        for b in list {
            let sc = b.script.map(|i| &t.scripts[i]);
            let cond: Vec<String> = b.cond.iter().map(|c| c.to_string()).collect();
            out.push_str(&format!(
                "B\t{k}\t{}\t{}\t{}\t{}\t{}\t{}\n",
                cond.join(","),
                b.flags,
                score(sc.and_then(|s| s.score)),
                sc.map_or("?", |s| s.name.as_str()),
                score(sc.and_then(|s| s.anim)),
                score(sc.and_then(|s| s.speed))
            ));
        }
    }
    for s in &t.scripts {
        out.push_str(&format!("S\t{}\t{}\t{}\t{}\n", score(s.score), s.name, score(s.anim), score(s.speed)));
    }
    out
}

#[cfg(test)]
mod tests {
    use super::*;

    /// A synthetic file: one skater list entry (cond 4,10 -> script at the name) and one script `Kickflip`, score 100, anim 77.
    fn synthetic() -> Vec<u8> {
        let mut b = vec![0u8; 0x400];
        b[0..2].copy_from_slice(&0x00ACu16.to_le_bytes());
        // 20 skater offsets all pointing at the list at 0xD4
        for k in 0..SKATER_LISTS {
            b[SKATER_LIST_OFFSET + 2 * k..][..2].copy_from_slice(&0x00D4u16.to_le_bytes());
        }
        let list: [u16; 6] = [2, 4, 10, 0x0200, 0x0014, 0];
        for (i, w) in list.iter().enumerate() {
            b[0xD4 + 2 * i..][..2].copy_from_slice(&w.to_le_bytes());
        }
        let mut s = vec![0x1D, 0x19, 0x00, 0x0B];
        s.extend_from_slice(b"Kickflip\0");
        s.extend_from_slice(&[0x0A, 100, 0, 0x01, 77, 0, 0x09, 6, 0, 0x1E]);
        b[0x1FC..0x1FC + s.len()].copy_from_slice(&s);
        b
    }

    #[test]
    fn parses_names_scores_and_bindings() {
        let t = parse(&synthetic()).unwrap();
        assert_eq!(t.scripts.len(), 1);
        assert_eq!(t.scripts[0].name, "Kickflip");
        assert_eq!(t.scripts[0].score, Some(100));
        assert_eq!(t.scripts[0].anim, Some(77));
        assert_eq!(t.scripts[0].speed, Some(6));
        assert_eq!(t.skaters.len(), SKATER_LISTS);
        assert_eq!(t.skaters[3], vec![Binding { cond: vec![4, 10], entry: 0x0200, flags: 0x14, script: Some(0) }]);
    }

    #[test]
    fn text_form_lists_bindings_then_scripts() {
        let t = parse(&synthetic()).unwrap();
        let txt = to_text(&t);
        assert!(txt.contains("B\t3\t4,10\t20\t100\tKickflip\t77\t6\n"));
        assert!(txt.ends_with("S\t100\tKickflip\t77\t6\n"));
    }

    #[test]
    fn rejects_short_or_foreign_files() {
        assert!(parse(&[0u8; 16]).is_err());
        let mut b = synthetic();
        b[0] = 0x10;
        assert!(parse(&b).is_err());
    }

    #[test]
    fn rejects_a_runaway_list() {
        let mut b = synthetic();
        b[0xD4..][..2].copy_from_slice(&9u16.to_le_bytes()); // n > 8
        assert!(parse(&b).is_err());
    }
}
