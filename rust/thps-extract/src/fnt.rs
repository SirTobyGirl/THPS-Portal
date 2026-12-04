//! `.FNT` bitmap font: `i32 num_chars`, `num_chars x 16-byte glyph headers`, `u16 clut[16]`,
//! then 4-byte-aligned 4bpp glyph bitmaps.
//!
//! Glyph header (verified on the HUD fonts of all four discs, ADR-043): four `i32`: row stride in
//! 16-bit words (4 pixels each, so the pixel width is `4 * stride`), height in rows, a vertical
//! parameter, and the pen advance in pixels. Pixels are 4bpp, low nibble first; each glyph's bitmap is
//! `stride * 2 * height` bytes rounded up to a multiple of 4, and the glyphs tile the bitmap area
//! exactly. CLUT entries are PS1 15-bit colours; a zero entry is transparent.

use crate::{fmt_err, u32le, Result};

pub const GLYPH_HEADER_SIZE: usize = 16;
pub const CLUT_SIZE: usize = 32;
const MAX_CHARS: u32 = 1 << 16;

#[derive(Debug, Clone, PartialEq, Eq)]
pub struct FntInfo {
    pub num_chars: u32,
    /// Byte offset of the CLUT.
    pub clut_off: usize,
    /// Byte offset where bitmap data begins.
    pub bitmap_off: usize,
}

pub fn parse(b: &[u8]) -> Result<FntInfo> {
    let n = match u32le(b, 0) {
        Some(n) if (1..=MAX_CHARS).contains(&n) => n,
        Some(_) => return fmt_err("fnt: character count out of range"),
        None => return fmt_err("fnt: truncated header"),
    };
    let clut_off = 4 + n as usize * GLYPH_HEADER_SIZE;
    let bitmap_off = clut_off + CLUT_SIZE;
    if bitmap_off > b.len() {
        return fmt_err("fnt: glyph/CLUT tables overrun file");
    }
    Ok(FntInfo { num_chars: n, clut_off, bitmap_off })
}

/// One decoded glyph: RGBA pixels (`width * height * 4`), the header's vertical parameter and the advance.
#[derive(Debug, Clone, PartialEq, Eq)]
pub struct Glyph {
    pub width: u32,
    pub height: u32,
    pub param: i32,
    pub advance: i32,
    pub rgba: Vec<u8>,
}

/// PS1 15-bit colour to RGBA8; the value 0 is transparent (the STP bit does not matter here).
pub fn clut_rgba(c: u16) -> [u8; 4] {
    let e = |v: u16| {
        let v = (v & 31) as u8;
        (v << 3) | (v >> 2)
    };
    [e(c), e(c >> 5), e(c >> 10), if c == 0 { 0 } else { 255 }]
}

/// Decodes every glyph to RGBA. Fails when the glyph bitmaps do not fit in the file.
pub fn decode(b: &[u8]) -> Result<Vec<Glyph>> {
    let info = parse(b)?;
    let clut: Vec<[u8; 4]> = (0..16)
        .map(|i| clut_rgba(u16::from_le_bytes([b[info.clut_off + 2 * i], b[info.clut_off + 2 * i + 1]])))
        .collect();
    let mut off = info.bitmap_off;
    let mut out = Vec::with_capacity(info.num_chars as usize);
    for g in 0..info.num_chars as usize {
        let h = 4 + g * GLYPH_HEADER_SIZE;
        let f = |k: usize| u32le(b, h + 4 * k).map(|v| v as i32);
        let (Some(stride), Some(height), Some(param), Some(advance)) = (f(0), f(1), f(2), f(3)) else {
            return fmt_err("fnt: truncated glyph header");
        };
        if !(1..=64).contains(&stride) || !(1..=256).contains(&height) {
            return fmt_err("fnt: glyph size out of range");
        }
        let (stride, height) = (stride as usize, height as usize);
        let bytes = stride * 2 * height;
        if off + bytes > b.len() {
            return fmt_err("fnt: glyph bitmap overruns file");
        }
        let width = stride * 4;
        let mut rgba = Vec::with_capacity(width * height * 4);
        for y in 0..height {
            for x in 0..width {
                let byte = b[off + y * stride * 2 + x / 2];
                let idx = if x % 2 == 0 { byte & 15 } else { byte >> 4 };
                rgba.extend_from_slice(&clut[idx as usize]);
            }
        }
        off += (bytes + 3) & !3;
        out.push(Glyph { width: width as u32, height: height as u32, param, advance, rgba });
    }
    Ok(out)
}

pub fn build(num_chars: u32, bitmap_bytes: usize) -> Vec<u8> {
    let mut v = (num_chars as i32).to_le_bytes().to_vec();
    v.resize(4 + num_chars as usize * GLYPH_HEADER_SIZE + CLUT_SIZE + bitmap_bytes, 0);
    v
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn decodes_glyphs_with_nibble_order_and_alignment() {
        // two glyphs: 1 word x 2 rows (4 bytes, no padding) and 1 word x 1 row (2 bytes, padded to 4)
        let mut v = 2i32.to_le_bytes().to_vec();
        for (stride, h, p, adv) in [(1i32, 2i32, 7i32, 5i32), (1, 1, 3, 4)] {
            for x in [stride, h, p, adv] {
                v.extend_from_slice(&x.to_le_bytes());
            }
        }
        let mut clut = [0u16; 16];
        clut[1] = 0x7FFF;
        clut[2] = 0x001F;
        for c in clut {
            v.extend_from_slice(&c.to_le_bytes());
        }
        v.extend_from_slice(&[0x21, 0x00, 0x12, 0x00]); // glyph 0: rows "1 2 0 0" and "2 1 0 0" (low nibble first)
        v.extend_from_slice(&[0x01, 0x00, 0, 0]); // glyph 1 plus two padding bytes
        let g = decode(&v).unwrap();
        assert_eq!(g.len(), 2);
        assert_eq!((g[0].width, g[0].height, g[0].param, g[0].advance), (4, 2, 7, 5));
        assert_eq!(&g[0].rgba[0..4], &[255, 255, 255, 255]); // pixel 0 = index 1
        assert_eq!(&g[0].rgba[4..8], &[255, 0, 0, 255]); // pixel 1 = index 2 = red
        assert_eq!(g[0].rgba[8 + 3], 0); // index 0 transparent
        assert_eq!(&g[0].rgba[16..20], &[255, 0, 0, 255]); // row 2 pixel 0 = index 2
        assert_eq!(&g[1].rgba[0..4], &[255, 255, 255, 255]);
        assert!(decode(&v[..v.len() - 5]).is_err());
    }

    #[test]
    fn parses_and_rejects() {
        let b = build(28, 100);
        let i = parse(&b).unwrap();
        assert_eq!((i.num_chars, i.clut_off, i.bitmap_off), (28, 452, 484));
        assert!(parse(&b[..483]).is_err());
        assert!(parse(&[0, 0, 0, 0, 1, 2]).is_err());
        assert!(parse(&[0xFF; 8]).is_err());
        assert!(parse(&[]).is_err());
    }
}
