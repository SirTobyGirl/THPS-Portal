//! `.thpkg` v1 packer and loader (ADR-009, ADR-010).
//!
//! Layout: header(32) | payloads (each 8-byte aligned) | TOC (48 B entries, ascending id).
//! A synthetic `NAME` asset (id = FNV-1a 64 of "\0names") holds the newline-separated
//! asset paths so tools can list a package; the engine only needs ids.

use crate::*;
use std::collections::BTreeMap;

pub const NAMES_ID_KEY: &[u8] = b"\0names";
pub const NAMES_TYPE: [u8; 4] = *b"NAME";

/// FNV-1a 64 over raw bytes.
pub fn fnv1a64(bytes: &[u8]) -> u64 {
    let mut h: u64 = 0xcbf2_9ce4_8422_2325;
    for &b in bytes {
        h ^= b as u64;
        h = h.wrapping_mul(0x0000_0100_0000_01b3);
    }
    h
}

/// Normalises a path (ASCII-lowercase, `\` -> `/`) and returns its asset id.
pub fn path_id(path: &str) -> u64 {
    fnv1a64(normalize_path(path).as_bytes())
}

pub fn normalize_path(path: &str) -> String {
    path.replace('\\', "/").to_ascii_lowercase()
}

#[derive(Debug, PartialEq, Eq)]
pub enum PackError {
    DuplicatePath(String),
    IdCollision(String, String),
    EmptyPath,
    PathHasNewline(String),
    TooLarge,
}

impl std::fmt::Display for PackError {
    fn fmt(&self, f: &mut std::fmt::Formatter<'_>) -> std::fmt::Result {
        write!(f, "{self:?}")
    }
}
impl std::error::Error for PackError {}

struct Item {
    path: String,
    asset_type: u32,
    data: Vec<u8>,
}

pub struct PackBuilder {
    game_id: u32,
    items: BTreeMap<u64, Item>,
}

impl PackBuilder {
    pub fn new(game_id: u32) -> Self {
        Self { game_id, items: BTreeMap::new() }
    }

    pub fn len(&self) -> usize {
        self.items.len()
    }
    pub fn is_empty(&self) -> bool {
        self.items.is_empty()
    }
    pub fn contains(&self, path: &str) -> bool {
        self.items.contains_key(&path_id(path))
    }

    pub fn add(&mut self, path: &str, fourcc: [u8; 4], data: Vec<u8>) -> Result<(), PackError> {
        let norm = normalize_path(path);
        if norm.is_empty() {
            return Err(PackError::EmptyPath);
        }
        if norm.contains('\n') {
            return Err(PackError::PathHasNewline(norm));
        }
        let id = fnv1a64(norm.as_bytes());
        if let Some(existing) = self.items.get(&id) {
            return Err(if existing.path == norm {
                PackError::DuplicatePath(norm)
            } else {
                PackError::IdCollision(existing.path.clone(), norm)
            });
        }
        self.items.insert(id, Item { path: norm, asset_type: u32::from_le_bytes(fourcc), data });
        Ok(())
    }

    /// Serialises the package. Payload CRCs are computed here; flags are 0 (no compression in v1.0).
    pub fn finish(mut self) -> Result<Vec<u8>, PackError> {
        let names: String = self.items.values().map(|i| i.path.as_str()).collect::<Vec<_>>().join("\n");
        let names_id = fnv1a64(NAMES_ID_KEY);
        self.items.insert(
            names_id,
            Item { path: String::new(), asset_type: u32::from_le_bytes(NAMES_TYPE), data: names.into_bytes() },
        );

        let mut body: Vec<u8> = Vec::new();
        let mut entries = Vec::with_capacity(self.items.len());
        let align8 = |v: &mut Vec<u8>| {
            while !v.len().is_multiple_of(8) {
                v.push(0);
            }
        };
        for (id, item) in &self.items {
            align8(&mut body);
            let offset = (THPKG_HEADER_SIZE + body.len()) as u64;
            body.extend_from_slice(&item.data);
            entries.push(ThpkgTocEntry {
                id: *id,
                offset,
                size: item.data.len() as u64,
                raw_size: item.data.len() as u64,
                asset_type: item.asset_type,
                flags: 0,
                payload_crc32: crc32(&item.data),
                reserved: 0,
            });
        }
        align8(&mut body);
        let toc_offset = (THPKG_HEADER_SIZE + body.len()) as u64;
        let toc_count = u32::try_from(entries.len()).map_err(|_| PackError::TooLarge)?;
        let hdr = ThpkgHeader {
            magic: THPKG_MAGIC,
            major: 1,
            minor: 0,
            toc_offset,
            flags: 0,
            game_id: self.game_id,
            toc_count,
            header_crc32: 0,
        };
        let mut out = Vec::with_capacity(THPKG_HEADER_SIZE + body.len() + entries.len() * THPKG_TOC_ENTRY_SIZE);
        out.extend_from_slice(&hdr.to_bytes());
        out.extend_from_slice(&body);
        for e in &entries {
            out.extend_from_slice(&e.to_bytes());
        }
        Ok(out)
    }
}

/// Read-only view over a whole `.thpkg` buffer.
pub struct PackReader<'a> {
    buf: &'a [u8],
    pub header: ThpkgHeader,
}

impl<'a> PackReader<'a> {
    /// Parses the header and validates the whole TOC (ranges + ordering).
    pub fn open(buf: &'a [u8]) -> Result<Self, i32> {
        let header = ThpkgHeader::parse(buf)?;
        toc_validate(buf, &header)?;
        Ok(Self { buf, header })
    }

    pub fn len(&self) -> u32 {
        self.header.toc_count
    }
    pub fn is_empty(&self) -> bool {
        self.header.toc_count == 0
    }

    pub fn entry(&self, index: u32) -> Result<ThpkgTocEntry, i32> {
        toc_entry(self.buf, &self.header, index)
    }

    /// Binary search by id.
    pub fn find(&self, id: u64) -> Option<ThpkgTocEntry> {
        let (mut lo, mut hi) = (0u32, self.header.toc_count);
        while lo < hi {
            let mid = lo + (hi - lo) / 2;
            let e = self.entry(mid).ok()?;
            match e.id.cmp(&id) {
                std::cmp::Ordering::Equal => return Some(e),
                std::cmp::Ordering::Less => lo = mid + 1,
                std::cmp::Ordering::Greater => hi = mid,
            }
        }
        None
    }

    pub fn payload(&self, e: &ThpkgTocEntry) -> &'a [u8] {
        // Ranges were validated in `open`.
        &self.buf[e.offset as usize..(e.offset + e.size) as usize]
    }

    /// Looks up by path and verifies the payload CRC.
    pub fn get(&self, path: &str) -> Result<Option<(ThpkgTocEntry, &'a [u8])>, i32> {
        self.get_by_id(path_id(path))
    }

    pub fn get_by_id(&self, id: u64) -> Result<Option<(ThpkgTocEntry, &'a [u8])>, i32> {
        match self.find(id) {
            None => Ok(None),
            Some(e) => {
                let p = self.payload(&e);
                if crc32(p) != e.payload_crc32 {
                    return Err(THPKG_ERR_BAD_CRC);
                }
                Ok(Some((e, p)))
            }
        }
    }

    /// Asset paths from the NAME asset (empty if absent).
    pub fn names(&self) -> Vec<String> {
        match self.get_by_id(fnv1a64(NAMES_ID_KEY)) {
            Ok(Some((_, p))) => String::from_utf8_lossy(p).lines().map(str::to_owned).collect(),
            _ => Vec::new(),
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn fnv_known_vector() {
        assert_eq!(fnv1a64(b""), 0xcbf2_9ce4_8422_2325);
        assert_eq!(fnv1a64(b"a"), 0xaf63_dc4c_8601_ec8c);
    }

    #[test]
    fn crc32_known_vector() {
        assert_eq!(crc32(b"123456789"), 0xCBF4_3926);
    }

    #[test]
    fn pack_roundtrip() {
        let mut b = PackBuilder::new(1);
        b.add("Levels\\Hawk.PSX", *b"PSX4", vec![1, 2, 3]).unwrap();
        b.add("sprites.pre/bar1.bmp", *b"BMP8", vec![9; 100]).unwrap();
        let bytes = b.finish().unwrap();
        let r = PackReader::open(&bytes).unwrap();
        assert_eq!(r.header.game_id, 1);
        assert_eq!(r.len(), 3); // 2 assets + NAME
        let (e, p) = r.get("levels/hawk.psx").unwrap().unwrap();
        assert_eq!(p, &[1, 2, 3]);
        assert_eq!(&e.asset_type.to_le_bytes(), b"PSX4");
        assert_eq!(e.offset % 8, 0);
        assert!(r.get("nope").unwrap().is_none());
        let mut names = r.names();
        names.sort();
        assert_eq!(names, vec!["levels/hawk.psx", "sprites.pre/bar1.bmp"]);
    }

    #[test]
    fn duplicates_rejected_and_corruption_detected() {
        let mut b = PackBuilder::new(0);
        b.add("a", *b"BLOB", vec![1]).unwrap();
        assert_eq!(b.add("A", *b"BLOB", vec![2]), Err(PackError::DuplicatePath("a".into())));
        assert_eq!(b.add("", *b"BLOB", vec![]), Err(PackError::EmptyPath));
        let mut bytes = b.finish().unwrap();
        let off = {
            let r = PackReader::open(&bytes).unwrap();
            r.find(path_id("a")).unwrap().offset as usize
        };
        bytes[off] ^= 0xFF; // corrupt a's payload
        let r = PackReader::open(&bytes).unwrap();
        assert_eq!(r.get("a"), Err(THPKG_ERR_BAD_CRC));
    }

    #[test]
    fn truncated_package_rejected() {
        let mut b = PackBuilder::new(0);
        b.add("a", *b"BLOB", vec![1; 50]).unwrap();
        let bytes = b.finish().unwrap();
        assert!(PackReader::open(&bytes[..bytes.len() - 10]).is_err());
        assert!(PackReader::open(&bytes[..10]).is_err());
    }
}
