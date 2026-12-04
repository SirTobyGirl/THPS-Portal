//! 8-bpp Windows `.BMP` (uncompressed, bottom-up or top-down, BGRA palette) as the HUD sprites use it.
//! Palette entry 0 is the PS1 transparency key (magenta on the disc); the decoder makes every entry
//! equal to `(255, 0, 255)` transparent.

use crate::{fmt_err, Result};

#[derive(Debug, Clone, PartialEq, Eq)]
pub struct Bitmap {
    pub width: u32,
    pub height: u32,
    pub rgba: Vec<u8>,
}

fn le16(b: &[u8], o: usize) -> Option<u16> {
    Some(u16::from_le_bytes(b.get(o..o + 2)?.try_into().ok()?))
}
fn le32(b: &[u8], o: usize) -> Option<u32> {
    Some(u32::from_le_bytes(b.get(o..o + 4)?.try_into().ok()?))
}

pub fn decode(b: &[u8]) -> Result<Bitmap> {
    if b.get(0..2) != Some(b"BM") {
        return fmt_err("bmp: missing BM signature");
    }
    let (Some(data_off), Some(hdr), Some(w), Some(h), Some(bpp), Some(comp), Some(used)) =
        (le32(b, 10), le32(b, 14), le32(b, 18), le32(b, 22), le16(b, 28), le32(b, 30), le32(b, 46))
    else {
        return fmt_err("bmp: truncated header");
    };
    let (w, h_signed) = (w as i32, h as i32);
    if hdr < 40 || bpp != 8 || comp != 0 || w <= 0 || h_signed == 0 || w > 4096 || h_signed.unsigned_abs() > 4096 {
        return fmt_err("bmp: only uncompressed 8-bpp bitmaps are supported");
    }
    let colors = if used == 0 { 256 } else { used.min(256) } as usize;
    let pal_off = 14 + hdr as usize;
    let (w, rows) = (w as usize, h_signed.unsigned_abs() as usize);
    let stride = (w + 3) & !3;
    if pal_off + colors * 4 > b.len() || data_off as usize + stride * rows > b.len() {
        return fmt_err("bmp: pixel data overruns file");
    }
    let mut rgba = vec![0u8; w * rows * 4];
    for y in 0..rows {
        let src_row = if h_signed > 0 { rows - 1 - y } else { y };
        for x in 0..w {
            let idx = b[data_off as usize + src_row * stride + x] as usize;
            let (bl, g, r) = if idx < colors {
                let p = pal_off + idx * 4;
                (b[p], b[p + 1], b[p + 2])
            } else {
                (255, 0, 255)
            };
            let a = if (r, g, bl) == (255, 0, 255) { 0 } else { 255 };
            rgba[(y * w + x) * 4..][..4].copy_from_slice(&[r, g, bl, a]);
        }
    }
    Ok(Bitmap { width: w as u32, height: rows as u32, rgba })
}

#[cfg(test)]
mod tests {
    use super::*;

    fn make(w: u32, h: i32, pixels: &[u8], pal: &[[u8; 3]]) -> Vec<u8> {
        let stride = (w as usize + 3) & !3;
        let off = 54 + pal.len() * 4;
        let mut v = vec![0u8; off];
        v[0..2].copy_from_slice(b"BM");
        v[10..14].copy_from_slice(&(off as u32).to_le_bytes());
        v[14..18].copy_from_slice(&40u32.to_le_bytes());
        v[18..22].copy_from_slice(&w.to_le_bytes());
        v[22..26].copy_from_slice(&h.to_le_bytes());
        v[26..28].copy_from_slice(&1u16.to_le_bytes());
        v[28..30].copy_from_slice(&8u16.to_le_bytes());
        v[46..50].copy_from_slice(&(pal.len() as u32).to_le_bytes());
        for (i, p) in pal.iter().enumerate() {
            v[54 + i * 4..54 + i * 4 + 3].copy_from_slice(&[p[2], p[1], p[0]]);
        }
        for row in pixels.chunks(w as usize) {
            v.extend_from_slice(row);
            v.resize(v.len() + stride - row.len(), 0);
        }
        v
    }

    #[test]
    fn decodes_bottom_up_with_transparent_key() {
        let pal = [[255, 0, 255], [10, 20, 30], [200, 100, 50]];
        // 3x2, rows stored bottom first: bottom row [1, 2, 0], top row [0, 1, 2]
        let b = make(3, 2, &[1, 2, 0, 0, 1, 2], &pal);
        let bm = decode(&b).unwrap();
        assert_eq!((bm.width, bm.height), (3, 2));
        assert_eq!(&bm.rgba[0..4], &[255, 0, 255, 0]); // top-left = index 0 -> transparent
        assert_eq!(&bm.rgba[4..8], &[10, 20, 30, 255]);
        assert_eq!(&bm.rgba[12..16], &[10, 20, 30, 255]); // bottom-left = index 1
        assert_eq!(&bm.rgba[20..24], &[255, 0, 255, 0]); // bottom-right = index 0
        let top_down = make(3, -2, &[1, 2, 0, 0, 1, 2], &pal);
        assert_eq!(decode(&top_down).unwrap().rgba[0..4], [10, 20, 30, 255]);
    }

    #[test]
    fn rejects_bad_input() {
        assert!(decode(b"").is_err());
        assert!(decode(b"BMxx").is_err());
        let mut b = make(2, 2, &[0, 0, 0, 0], &[[255, 0, 255]]);
        assert!(decode(&b[..b.len() - 1]).is_err());
        b[28] = 4;
        assert!(decode(&b).is_err());
    }
}
