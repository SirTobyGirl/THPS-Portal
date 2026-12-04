//! `.TRG` trigger/node file: `"_TRG"`, `u32 version` (2), `u16 num_nodes`, `u16 aux` (0 in retail),
//! `u32 node_offsets[num_nodes]` (from file start, non-decreasing, first = end of table in retail).
//! [`parse`] validates the header only; [`crate::trgnode::decode`] (spec the clean-room format spec sections 1-5) decodes every node, trigger command list and object script summary.

use crate::{fmt_err, u16le, u32le, Result};

pub const MAGIC: &[u8; 4] = b"_TRG";

#[derive(Debug, Clone, PartialEq, Eq)]
pub struct TrgInfo {
    pub version: u32,
    pub aux: u16,
    pub node_offsets: Vec<u32>,
}

pub fn parse(b: &[u8]) -> Result<TrgInfo> {
    if b.len() < 12 || &b[0..4] != MAGIC {
        return fmt_err("trg: bad magic or truncated header");
    }
    let version = u32le(b, 4).unwrap();
    if version != 2 {
        return fmt_err(format!("trg: unsupported version {version}"));
    }
    let n = u16le(b, 8).unwrap() as usize;
    let aux = u16le(b, 10).unwrap();
    let table_end = 12 + n * 4;
    if table_end > b.len() {
        return fmt_err("trg: node offset table overruns file");
    }
    let mut offs = Vec::with_capacity(n);
    let mut prev = table_end as u32;
    for i in 0..n {
        let o = u32le(b, 12 + i * 4).unwrap();
        if o < prev || o as usize >= b.len() {
            return fmt_err(format!("trg: node {i} offset {o:#x} out of order or outside file"));
        }
        prev = o;
        offs.push(o);
    }
    Ok(TrgInfo { version, aux, node_offsets: offs })
}

pub fn build(node_bodies: &[&[u8]]) -> Vec<u8> {
    let table_end = 12 + node_bodies.len() * 4;
    let mut v = b"_TRG".to_vec();
    v.extend_from_slice(&2u32.to_le_bytes());
    v.extend_from_slice(&(node_bodies.len() as u16).to_le_bytes());
    v.extend_from_slice(&0u16.to_le_bytes());
    let mut off = table_end;
    for b in node_bodies {
        v.extend_from_slice(&(off as u32).to_le_bytes());
        off += b.len();
    }
    for b in node_bodies {
        v.extend_from_slice(b);
    }
    v
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn roundtrip() {
        let b = build(&[&[1, 2, 3], &[4, 5], &[6]]);
        let i = parse(&b).unwrap();
        assert_eq!(i.node_offsets, vec![24, 27, 29]);
    }

    #[test]
    fn rejects_bad() {
        let b = build(&[&[1, 2, 3], &[4, 5]]);
        for n in 0..b.len() - 1 {
            assert!(parse(&b[..n]).is_err(), "prefix {n}");
        }
        let mut c = b.clone();
        c[0] = b'X';
        assert!(parse(&c).is_err());
        let mut c = b.clone();
        c[4] = 3;
        assert!(parse(&c).is_err());
        let mut c = b.clone();
        c[12..16].copy_from_slice(&0xFFFFu32.to_le_bytes()); // out of file
        assert!(parse(&c).is_err());
        let mut c = b.clone();
        c[16..20].copy_from_slice(&13u32.to_le_bytes()); // goes backwards
        assert!(parse(&c).is_err());
    }
}
