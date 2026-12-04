//! `.PRE` archive: `i32 numFiles`, then per file `{NUL-terminated name padded to 4, i32 size,
//! data[size] padded to 4}`. Verified against all six retail THPS1 `.pre` files.

use crate::{fmt_err, u32le, Result};
use std::ops::Range;

#[derive(Debug, Clone, PartialEq, Eq)]
pub struct PreEntry {
    pub name: String,
    pub range: Range<usize>,
}

const MAX_FILES: u32 = 1 << 16;
const MAX_NAME: usize = 64;

pub fn parse(b: &[u8]) -> Result<Vec<PreEntry>> {
    let n = match u32le(b, 0) {
        Some(n) if n <= MAX_FILES => n,
        Some(_) => return fmt_err("pre: file count out of range"),
        None => return fmt_err("pre: truncated header"),
    };
    let mut i = 4usize;
    let mut out = Vec::with_capacity(n as usize);
    for _ in 0..n {
        let nul = match b.get(i..).and_then(|s| s.iter().take(MAX_NAME + 1).position(|&c| c == 0)) {
            Some(p) => i + p,
            None => return fmt_err("pre: unterminated or overlong name"),
        };
        let nb = &b[i..nul];
        if nb.is_empty() || !nb.iter().all(|&c| (0x20..0x7F).contains(&c)) {
            return fmt_err("pre: bad entry name");
        }
        let name = String::from_utf8_lossy(nb).into_owned();
        i = (nul + 1).div_ceil(4) * 4;
        let size = match u32le(b, i) {
            Some(s) if s <= i32::MAX as u32 => s as usize,
            _ => return fmt_err("pre: bad entry size"),
        };
        i += 4;
        let end = match i.checked_add(size) {
            Some(e) if e <= b.len() => e,
            _ => return fmt_err(format!("pre: entry '{name}' overruns archive")),
        };
        out.push(PreEntry { name, range: i..end });
        i = end.div_ceil(4) * 4;
    }
    Ok(out)
}

pub fn build(files: &[(&str, &[u8])]) -> Vec<u8> {
    let mut v = (files.len() as i32).to_le_bytes().to_vec();
    for (n, d) in files {
        v.extend_from_slice(n.as_bytes());
        v.push(0);
        while !v.len().is_multiple_of(4) {
            v.push(0);
        }
        v.extend_from_slice(&(d.len() as i32).to_le_bytes());
        v.extend_from_slice(d);
        while !v.len().is_multiple_of(4) {
            v.push(0);
        }
    }
    v
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn roundtrip() {
        let a = build(&[("one.bmp", b"12345"), ("two.fnt", b""), ("x", b"abcd")]);
        let e = parse(&a).unwrap();
        assert_eq!(e.len(), 3);
        assert_eq!(&a[e[0].range.clone()], b"12345");
        assert!(e[1].range.is_empty());
        assert_eq!(e[2].name, "x");
    }

    #[test]
    fn rejects_malformed() {
        assert!(parse(&[]).is_err());
        assert!(parse(&[0xFF, 0xFF, 0xFF, 0xFF]).is_err());
        let a = build(&[("one.bmp", b"12345")]);
        assert!(parse(&a[..a.len() - 6]).is_err()); // payload truncated
        let mut b = a.clone();
        let off = 4 + 8; // size field of first entry ("one.bmp\0" = 8 bytes)
        b[off..off + 4].copy_from_slice(&0x7FFF_FFF0u32.to_le_bytes());
        assert!(parse(&b).is_err());
    }
}
