//! `.PSX` level/model/animation container (PS1 version 4; Dreamcast version 6 is accepted but
//! only structurally indexed). Layout verified against all 88 retail THPS1 `.psx` files:
//! `u32 version` (low 16 bits = 4|6; retail reads 0x0002_0004), `u32 packets_off`, `u32 num_objects`,
//! `num_objects x 36-byte SPSXItem`, `u32 num_models`, `u32 model_offsets[]` (from file start),
//! model data, then tagged packets `{u32 kind, u32 size, data}` ending with kind `0xFFFF_FFFF`.
//! Texture/palette tables after the terminator are not interpreted in Phase 1.

use crate::{fmt_err, u32le, Result};

pub const ITEM_SIZE: usize = 36;
pub const MODEL_HEADER_SIZE: usize = 28;
pub const PACKET_END: u32 = 0xFFFF_FFFF;
pub const PKT_TEX_WIBBLE: u32 = 0x06;
pub const PKT_COLOUR_PULSE: u32 = 0x07;
pub const PKT_COLLISION_ZONES: u32 = 0x0A;
pub const PKT_ANIM_MATRIX: u32 = 0x2A;
pub const PKT_ANIM_EULER: u32 = 0x2C;
pub const PKT_SPRITE_ANIM: u32 = 0x45;
pub const PKT_HIER: u32 = 0x5245_4948; // 'HIER'
pub const PKT_RGBS: u32 = 0x7342_4752; // 'RGBs'

const MAX_PACKETS: usize = 1 << 20;
const MAX_OBJECTS: u32 = 1 << 20;

#[derive(Debug, Clone, PartialEq, Eq)]
pub struct PsxPacket {
    pub kind: u32,
    /// Payload byte range within the file.
    pub start: u32,
    pub size: u32,
}

#[derive(Debug, Clone, PartialEq, Eq)]
pub struct PsxInfo {
    pub version: u32,
    pub num_objects: u32,
    pub model_offsets: Vec<u32>,
    pub packets_off: u32,
    pub packets: Vec<PsxPacket>,
    /// Offset of the 0xFFFFFFFF packet terminator.
    pub terminator_off: u32,
}

impl PsxInfo {
    pub fn is_dreamcast(&self) -> bool {
        self.version & 0xFFFF == 6
    }
}

pub fn parse(b: &[u8]) -> Result<PsxInfo> {
    let (version, packets_off, num_objects) = match (u32le(b, 0), u32le(b, 4), u32le(b, 8)) {
        (Some(v), Some(p), Some(n)) => (v, p, n),
        _ => return fmt_err("psx: truncated header"),
    };
    if !matches!(version & 0xFFFF, 4 | 6) {
        return fmt_err(format!("psx: unsupported version {version:#x}"));
    }
    if num_objects > MAX_OBJECTS {
        return fmt_err("psx: object count out of range");
    }
    let items_end = 12 + num_objects as usize * ITEM_SIZE;
    let num_models = match u32le(b, items_end) {
        Some(n) if n <= MAX_OBJECTS => n as usize,
        Some(_) => return fmt_err("psx: model count out of range"),
        None => return fmt_err("psx: truncated before model table"),
    };
    let table_end = items_end + 4 + num_models * 4;
    if table_end > b.len() {
        return fmt_err("psx: model offset table overruns file");
    }
    let mut model_offsets = Vec::with_capacity(num_models);
    for i in 0..num_models {
        let o = u32le(b, items_end + 4 + i * 4).unwrap();
        let fits = (o as usize).checked_add(MODEL_HEADER_SIZE).is_some_and(|e| e <= b.len());
        if (o as usize) < table_end || !fits {
            return fmt_err(format!("psx: model {i} offset {o:#x} outside file"));
        }
        model_offsets.push(o);
    }
    if (packets_off as usize) < table_end {
        return fmt_err("psx: packet stream overlaps header tables");
    }
    let mut packets = Vec::new();
    let mut p = packets_off as usize;
    let terminator_off = loop {
        let kind = match u32le(b, p) {
            Some(k) => k,
            None => return fmt_err("psx: packet stream not terminated"),
        };
        if kind == PACKET_END {
            break p as u32;
        }
        let size = match u32le(b, p + 4) {
            Some(s) => s as usize,
            None => return fmt_err("psx: truncated packet header"),
        };
        let start = p + 8;
        match start.checked_add(size) {
            Some(end) if end <= b.len() => {
                if packets.len() >= MAX_PACKETS {
                    return fmt_err("psx: too many packets");
                }
                packets.push(PsxPacket { kind, start: start as u32, size: size as u32 });
                p = end;
            }
            _ => return fmt_err(format!("psx: packet {kind:#x} overruns file")),
        }
    };
    Ok(PsxInfo { version, num_objects, model_offsets, packets_off, packets, terminator_off })
}

/// Synthetic fixture builder: header, zeroed items, models, packets, terminator, then `tail` bytes.
pub fn build(num_objects: u32, models: &[Vec<u8>], packets: &[(u32, Vec<u8>)], tail: &[u8]) -> Vec<u8> {
    let items_end = 12 + num_objects as usize * ITEM_SIZE;
    let table_end = items_end + 4 + models.len() * 4;
    let models_len: usize = models.iter().map(|m| m.len()).sum();
    let packets_off = table_end + models_len;
    let mut v = Vec::new();
    v.extend_from_slice(&0x0002_0004u32.to_le_bytes());
    v.extend_from_slice(&(packets_off as u32).to_le_bytes());
    v.extend_from_slice(&num_objects.to_le_bytes());
    v.resize(items_end, 0);
    v.extend_from_slice(&(models.len() as u32).to_le_bytes());
    let mut off = table_end;
    for m in models {
        v.extend_from_slice(&(off as u32).to_le_bytes());
        off += m.len();
    }
    for m in models {
        v.extend_from_slice(m);
    }
    for (k, d) in packets {
        v.extend_from_slice(&k.to_le_bytes());
        v.extend_from_slice(&(d.len() as u32).to_le_bytes());
        v.extend_from_slice(d);
    }
    v.extend_from_slice(&PACKET_END.to_le_bytes());
    v.extend_from_slice(tail);
    v
}

#[cfg(test)]
mod tests {
    use super::*;

    fn sample() -> Vec<u8> {
        build(2, &[vec![0u8; 40], vec![1u8; 28]], &[(PKT_HIER, vec![0; 6]), (PKT_RGBS, vec![7; 12])], &[0xAA; 20])
    }

    #[test]
    fn parses_synthetic() {
        let b = sample();
        let i = parse(&b).unwrap();
        assert_eq!(i.version, 0x0002_0004);
        assert_eq!(i.num_objects, 2);
        assert_eq!(i.model_offsets.len(), 2);
        assert_eq!(i.packets.len(), 2);
        assert_eq!(i.packets[0].kind, PKT_HIER);
        assert_eq!(i.packets[1].size, 12);
        assert_eq!(u32le(&b, i.terminator_off as usize), Some(PACKET_END));
        assert!(!i.is_dreamcast());
    }

    #[test]
    fn empty_texture_only_file() {
        let b = build(0, &[], &[], &[0; 100]);
        let i = parse(&b).unwrap();
        assert!(i.packets.is_empty());
        assert_eq!(i.packets_off, 16);
    }

    #[test]
    fn rejects_every_truncation_without_panicking() {
        let b = sample();
        let end = i_end(&b);
        for n in 0..end {
            assert!(parse(&b[..n]).is_err(), "prefix {n} should fail");
        }
        assert!(parse(&b[..end]).is_ok());
    }

    fn i_end(b: &[u8]) -> usize {
        parse(b).unwrap().terminator_off as usize + 4
    }

    #[test]
    fn rejects_bad_fields() {
        let mut b = sample();
        b[0] = 9; // version
        assert!(parse(&b).is_err());
        let mut b = sample();
        b[8..12].copy_from_slice(&0xFFFF_FFFFu32.to_le_bytes()); // absurd object count
        assert!(parse(&b).is_err());
        let mut b = sample();
        let items_end = 12 + 2 * ITEM_SIZE;
        b[items_end + 4..items_end + 8].copy_from_slice(&0x7FFF_FFFFu32.to_le_bytes()); // model offset
        assert!(parse(&b).is_err());
        let mut b = sample();
        let po = u32le(&b, 4).unwrap() as usize;
        b[po + 4..po + 8].copy_from_slice(&0xFFFF_FF00u32.to_le_bytes()); // packet size
        assert!(parse(&b).is_err());
    }
}
