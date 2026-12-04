//! thpkg-core: `.thpkg` container primitives and the C ABI exposed to the C++ engine.
//!
//! The v1 header and TOC layouts are Accepted (decisions.md ADR-009).
//! All multi-byte fields are little-endian; all offsets are u64 (64-bit clean).

pub mod pack;

pub const THPKG_MAGIC: [u8; 4] = *b"THPK";
pub const THPKG_ABI_VERSION: u32 = 1;
pub const THPKG_HEADER_SIZE: usize = 32;

/// Status codes returned across the FFI boundary.
pub const THPKG_OK: i32 = 0;
pub const THPKG_ERR_NULL: i32 = -1;
pub const THPKG_ERR_TOO_SHORT: i32 = -2;
pub const THPKG_ERR_BAD_MAGIC: i32 = -3;
pub const THPKG_ERR_BAD_CRC: i32 = -4;
pub const THPKG_ERR_UNSUPPORTED: i32 = -5;
pub const THPKG_ERR_RANGE: i32 = -6;
pub const THPKG_ERR_TOC_ORDER: i32 = -7;
pub const THPKG_ERR_RESERVED: i32 = -8;

pub const THPKG_TOC_ENTRY_SIZE: usize = 48;

/// POD header, 32 bytes, no padding.
#[repr(C)]
#[derive(Debug, Clone, Copy, PartialEq, Eq, Default)]
pub struct ThpkgHeader {
    pub magic: [u8; 4],
    pub major: u16,
    pub minor: u16,
    pub toc_offset: u64,
    pub flags: u32,
    pub game_id: u32,
    pub toc_count: u32,
    pub header_crc32: u32,
}

const _: () = assert!(core::mem::size_of::<ThpkgHeader>() == THPKG_HEADER_SIZE);

/// Standard CRC-32 (IEEE, reflected, poly 0xEDB88320).
pub fn crc32(data: &[u8]) -> u32 {
    let mut crc = !0u32;
    for &b in data {
        crc ^= b as u32;
        for _ in 0..8 {
            crc = (crc >> 1) ^ (0xEDB8_8320 & (0u32.wrapping_sub(crc & 1)));
        }
    }
    !crc
}

impl ThpkgHeader {
    pub fn to_bytes(&self) -> [u8; THPKG_HEADER_SIZE] {
        let mut b = [0u8; THPKG_HEADER_SIZE];
        b[0..4].copy_from_slice(&self.magic);
        b[4..6].copy_from_slice(&self.major.to_le_bytes());
        b[6..8].copy_from_slice(&self.minor.to_le_bytes());
        b[8..16].copy_from_slice(&self.toc_offset.to_le_bytes());
        b[16..20].copy_from_slice(&self.flags.to_le_bytes());
        b[20..24].copy_from_slice(&self.game_id.to_le_bytes());
        b[24..28].copy_from_slice(&self.toc_count.to_le_bytes());
        let crc = crc32(&b[0..28]);
        b[28..32].copy_from_slice(&crc.to_le_bytes());
        b
    }

    pub fn parse(buf: &[u8]) -> Result<Self, i32> {
        if buf.len() < THPKG_HEADER_SIZE {
            return Err(THPKG_ERR_TOO_SHORT);
        }
        if buf[0..4] != THPKG_MAGIC {
            return Err(THPKG_ERR_BAD_MAGIC);
        }
        let u16at = |o: usize| u16::from_le_bytes([buf[o], buf[o + 1]]);
        let u32at = |o: usize| u32::from_le_bytes(buf[o..o + 4].try_into().unwrap());
        let h = ThpkgHeader {
            magic: THPKG_MAGIC,
            major: u16at(4),
            minor: u16at(6),
            toc_offset: u64::from_le_bytes(buf[8..16].try_into().unwrap()),
            flags: u32at(16),
            game_id: u32at(20),
            toc_count: u32at(24),
            header_crc32: u32at(28),
        };
        if crc32(&buf[0..28]) != h.header_crc32 {
            return Err(THPKG_ERR_BAD_CRC);
        }
        if h.major != 1 {
            return Err(THPKG_ERR_UNSUPPORTED);
        }
        Ok(h)
    }
}

/// Returns the FFI ABI version. Bump on any breaking change to exported symbols/structs.
#[no_mangle]
pub extern "C" fn thpkg_abi_version() -> u32 {
    THPKG_ABI_VERSION
}

/// Serialises `hdr` into `out` (capacity `out_len` bytes, must be >= 32).
/// Returns THPKG_OK or a negative error code.
///
/// # Safety
/// `hdr` must point to a valid `ThpkgHeader`; `out` must be valid for `out_len` writable bytes.
#[no_mangle]
pub unsafe extern "C" fn thpkg_header_write(
    hdr: *const ThpkgHeader,
    out: *mut u8,
    out_len: usize,
) -> i32 {
    if hdr.is_null() || out.is_null() {
        return THPKG_ERR_NULL;
    }
    if out_len < THPKG_HEADER_SIZE {
        return THPKG_ERR_TOO_SHORT;
    }
    let bytes = (*hdr).to_bytes();
    core::ptr::copy_nonoverlapping(bytes.as_ptr(), out, THPKG_HEADER_SIZE);
    THPKG_OK
}

/// Parses and validates a header from `buf` (`buf_len` bytes) into `out`.
/// Returns THPKG_OK or a negative error code; `out` is untouched on error.
///
/// # Safety
/// `buf` must be valid for `buf_len` readable bytes; `out` must be valid for one `ThpkgHeader`.
#[no_mangle]
pub unsafe extern "C" fn thpkg_header_parse(
    buf: *const u8,
    buf_len: usize,
    out: *mut ThpkgHeader,
) -> i32 {
    if buf.is_null() || out.is_null() {
        return THPKG_ERR_NULL;
    }
    let slice = core::slice::from_raw_parts(buf, buf_len);
    match ThpkgHeader::parse(slice) {
        Ok(h) => {
            *out = h;
            THPKG_OK
        }
        Err(e) => e,
    }
}

/// One TOC entry, 48 bytes, little-endian on disk, no padding.
/// Entries are sorted strictly ascending by `id` (binary-searchable, unique).
/// `id` = FNV-1a 64 of the lowercase '/'-separated asset path.
#[repr(C)]
#[derive(Debug, Clone, Copy, PartialEq, Eq, Default)]
pub struct ThpkgTocEntry {
    pub id: u64,
    /// Absolute byte offset of the payload from the start of the file.
    pub offset: u64,
    /// Stored (possibly compressed) payload size in bytes.
    pub size: u64,
    /// Uncompressed size; equals `size` when not compressed.
    pub raw_size: u64,
    /// Asset type FourCC (little-endian ASCII), e.g. "TEX ", "MESH", "LEVL", "AUDI".
    pub asset_type: u32,
    /// Bit 0: payload is compressed. Other bits reserved (must be 0 in v1.0).
    pub flags: u32,
    /// CRC32 of the stored payload bytes.
    pub payload_crc32: u32,
    /// Must be zero in v1.
    pub reserved: u32,
}

const _: () = assert!(core::mem::size_of::<ThpkgTocEntry>() == THPKG_TOC_ENTRY_SIZE);

impl ThpkgTocEntry {
    pub fn to_bytes(&self) -> [u8; THPKG_TOC_ENTRY_SIZE] {
        let mut b = [0u8; THPKG_TOC_ENTRY_SIZE];
        b[0..8].copy_from_slice(&self.id.to_le_bytes());
        b[8..16].copy_from_slice(&self.offset.to_le_bytes());
        b[16..24].copy_from_slice(&self.size.to_le_bytes());
        b[24..32].copy_from_slice(&self.raw_size.to_le_bytes());
        b[32..36].copy_from_slice(&self.asset_type.to_le_bytes());
        b[36..40].copy_from_slice(&self.flags.to_le_bytes());
        b[40..44].copy_from_slice(&self.payload_crc32.to_le_bytes());
        b[44..48].copy_from_slice(&self.reserved.to_le_bytes());
        b
    }

    pub fn parse(b: &[u8]) -> Result<Self, i32> {
        if b.len() < THPKG_TOC_ENTRY_SIZE {
            return Err(THPKG_ERR_TOO_SHORT);
        }
        let u64at = |o: usize| u64::from_le_bytes(b[o..o + 8].try_into().unwrap());
        let u32at = |o: usize| u32::from_le_bytes(b[o..o + 4].try_into().unwrap());
        let e = ThpkgTocEntry {
            id: u64at(0),
            offset: u64at(8),
            size: u64at(16),
            raw_size: u64at(24),
            asset_type: u32at(32),
            flags: u32at(36),
            payload_crc32: u32at(40),
            reserved: u32at(44),
        };
        if e.reserved != 0 || (e.flags & !1) != 0 {
            return Err(THPKG_ERR_RESERVED);
        }
        Ok(e)
    }
}

/// Reads TOC entry `index` from a whole-file buffer, bounds-checking everything with
/// checked arithmetic, and validates the payload range lies inside the file.
pub fn toc_entry(file: &[u8], hdr: &ThpkgHeader, index: u32) -> Result<ThpkgTocEntry, i32> {
    if index >= hdr.toc_count {
        return Err(THPKG_ERR_RANGE);
    }
    let start = (index as u64)
        .checked_mul(THPKG_TOC_ENTRY_SIZE as u64)
        .and_then(|o| o.checked_add(hdr.toc_offset))
        .ok_or(THPKG_ERR_RANGE)?;
    let end = start.checked_add(THPKG_TOC_ENTRY_SIZE as u64).ok_or(THPKG_ERR_RANGE)?;
    if end > file.len() as u64 {
        return Err(THPKG_ERR_RANGE);
    }
    let e = ThpkgTocEntry::parse(&file[start as usize..end as usize])?;
    let pend = e.offset.checked_add(e.size).ok_or(THPKG_ERR_RANGE)?;
    if pend > file.len() as u64 {
        return Err(THPKG_ERR_RANGE);
    }
    Ok(e)
}

/// Validates every TOC entry (ranges, reserved bits) and strict ascending `id` order.
pub fn toc_validate(file: &[u8], hdr: &ThpkgHeader) -> Result<(), i32> {
    let mut prev: Option<u64> = None;
    for i in 0..hdr.toc_count {
        let e = toc_entry(file, hdr, i)?;
        if let Some(p) = prev {
            if e.id <= p {
                return Err(THPKG_ERR_TOC_ORDER);
            }
        }
        prev = Some(e.id);
    }
    Ok(())
}

/// Reads TOC entry `index` from the file buffer into `out`.
///
/// # Safety
/// `file` must be valid for `file_len` readable bytes; `hdr` and `out` must point to valid structs.
#[no_mangle]
pub unsafe extern "C" fn thpkg_toc_entry_read(
    file: *const u8,
    file_len: usize,
    hdr: *const ThpkgHeader,
    index: u32,
    out: *mut ThpkgTocEntry,
) -> i32 {
    if file.is_null() || hdr.is_null() || out.is_null() {
        return THPKG_ERR_NULL;
    }
    match toc_entry(core::slice::from_raw_parts(file, file_len), &*hdr, index) {
        Ok(e) => {
            *out = e;
            THPKG_OK
        }
        Err(c) => c,
    }
}

/// Validates the whole TOC (ranges + strictly ascending ids).
///
/// # Safety
/// `file` must be valid for `file_len` readable bytes; `hdr` must point to a valid struct.
#[no_mangle]
pub unsafe extern "C" fn thpkg_toc_validate(
    file: *const u8,
    file_len: usize,
    hdr: *const ThpkgHeader,
) -> i32 {
    if file.is_null() || hdr.is_null() {
        return THPKG_ERR_NULL;
    }
    match toc_validate(core::slice::from_raw_parts(file, file_len), &*hdr) {
        Ok(()) => THPKG_OK,
        Err(c) => c,
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn sample() -> ThpkgHeader {
        ThpkgHeader { magic: THPKG_MAGIC, major: 1, minor: 0, toc_offset: 0x1_0000_0000, flags: 0, game_id: 1, toc_count: 7, header_crc32: 0 }
    }

    #[test]
    fn roundtrip() {
        let b = sample().to_bytes();
        let h = ThpkgHeader::parse(&b).unwrap();
        assert_eq!(h.toc_offset, 0x1_0000_0000);
        assert_eq!(h.toc_count, 7);
    }

    #[test]
    fn rejects_bad_input() {
        let mut b = sample().to_bytes();
        assert_eq!(ThpkgHeader::parse(&b[..10]), Err(THPKG_ERR_TOO_SHORT));
        b[8] ^= 1;
        assert_eq!(ThpkgHeader::parse(&b), Err(THPKG_ERR_BAD_CRC));
        b[0] = b'X';
        assert_eq!(ThpkgHeader::parse(&b), Err(THPKG_ERR_BAD_MAGIC));
    }

    #[test]
    fn rejects_future_major() {
        let mut h = sample();
        h.major = 2;
        assert_eq!(ThpkgHeader::parse(&h.to_bytes()), Err(THPKG_ERR_UNSUPPORTED));
    }

    #[test]
    fn ffi_null_handling() {
        unsafe {
            let mut out = ThpkgHeader::default();
            assert_eq!(thpkg_header_parse(core::ptr::null(), 0, &mut out), THPKG_ERR_NULL);
            assert_eq!(thpkg_header_write(core::ptr::null(), core::ptr::null_mut(), 0), THPKG_ERR_NULL);
        }
    }

    fn build_file(ids: &[u64]) -> (Vec<u8>, ThpkgHeader) {
        let toc_offset = THPKG_HEADER_SIZE as u64;
        let payload_off = toc_offset + ids.len() as u64 * THPKG_TOC_ENTRY_SIZE as u64;
        let mut h = sample();
        h.toc_offset = toc_offset;
        h.toc_count = ids.len() as u32;
        let mut f = h.to_bytes().to_vec();
        for (i, id) in ids.iter().enumerate() {
            let e = ThpkgTocEntry { id: *id, offset: payload_off + i as u64 * 4, size: 4, raw_size: 4, asset_type: u32::from_le_bytes(*b"TEX "), ..Default::default() };
            f.extend_from_slice(&e.to_bytes());
        }
        f.extend(std::iter::repeat_n(0xAB, ids.len() * 4));
        (f, h)
    }

    #[test]
    fn toc_roundtrip_and_validate() {
        let (f, h) = build_file(&[1, 5, 9]);
        assert_eq!(toc_validate(&f, &h), Ok(()));
        let e = toc_entry(&f, &h, 1).unwrap();
        assert_eq!(e.id, 5);
        assert_eq!(ThpkgTocEntry::parse(&e.to_bytes()).unwrap(), e);
    }

    #[test]
    fn toc_rejects_bad() {
        let (f, h) = build_file(&[5, 5]);
        assert_eq!(toc_validate(&f, &h), Err(THPKG_ERR_TOC_ORDER));
        let (f, h) = build_file(&[1, 2]);
        assert_eq!(toc_entry(&f, &h, 2), Err(THPKG_ERR_RANGE));
        assert_eq!(toc_entry(&f[..f.len() - 1], &h, 1), Err(THPKG_ERR_RANGE));
        let mut h2 = h;
        h2.toc_offset = u64::MAX - 10; // overflow must not panic
        assert_eq!(toc_entry(&f, &h2, 0), Err(THPKG_ERR_RANGE));
        let mut bad = f.clone();
        bad[THPKG_HEADER_SIZE + 44] = 1; // reserved
        assert_eq!(toc_entry(&bad, &h, 0), Err(THPKG_ERR_RESERVED));
    }
}
