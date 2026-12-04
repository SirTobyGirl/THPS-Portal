//! Attract-mode `.REC` replay decoder (clean-room, from the clean-room format spec).
//!
//! A replay stores **output poses, not controller inputs**: one variable-length bit-packed record per
//! 30 Hz tick (position by second-order prediction, Euler angles by wrapped first-order deltas, plus
//! state/animation/stance/flip, frame pacing, and optional sound/world events). The 512-byte
//! memory-card header region is zero on disc; the stream starts at byte `0x240`.

use crate::{fmt_err, u16le, u32le, Result};

pub const FILE_SIZE: usize = 0x6000;
pub const STREAM_OFFSET: usize = 0x240;
pub const STREAM_WORDS: usize = 6000;
pub const CHECKSUM_START: usize = 0x280;
pub const MAX_FRAMES: u32 = 3600;

/// Prefix-code payload widths (spec 3.2). Cross-checked against the executable (`exe::rec_bit_tables`).
pub const POS_BITS: [i32; 7] = [3, 4, 5, 7, 8, 16, 20];
pub const EULER_BITS: [i32; 7] = [2, 4, 5, 6, 7, 9, 12];
pub const FLIP_BITS: [i32; 7] = [0, 6, 7, 8, 12, -1, -1];

#[derive(Debug, Clone, Copy, PartialEq, Eq, Default)]
pub struct Highlight {
    pub from_frame: i16,
    pub to_frame: i16,
    pub score: i32,
}

#[derive(Debug, Clone, PartialEq, Eq)]
pub struct RecHeader {
    pub frame_count: u32,
    pub highlights: [Highlight; 5],
    pub skater_count: i16,
    pub skater_id: i16,
    pub skater2_id: i16,
    pub level_id: i16,
    pub game_mode: i16,
    pub checksum: i16,
    pub replay_flags: u8,
}

#[derive(Debug, Clone, PartialEq, Eq)]
pub struct RecFrame {
    /// Whole world units (PS1 space, +Y down).
    pub pos: [i32; 3],
    /// 4096 = 360 degrees, Y-X-Z order, as stored (the engine negates the matrix's up column).
    pub euler: [i32; 3],
    pub state: u8,
    pub anim: u8,
    pub anim_frame: i32,
    pub regular_stance: bool,
    pub flip_active: bool,
    pub flip_angle: i32,
    /// 60 Hz vblanks this tick took when recorded (2 = steady 30 Hz).
    pub vb_delta: u8,
    /// `(is_play, sound_id)`.
    pub sound: Option<(bool, u8)>,
    pub splat_part: Option<u8>,
    pub trick_ob: Option<u8>,
    /// Bits this record occupied in the stream (verification aid).
    pub bits: u32,
}

#[derive(Debug, Clone, PartialEq, Eq)]
pub struct Replay {
    pub header: RecHeader,
    pub frames: Vec<RecFrame>,
    /// Byte offset just past the last stream word touched.
    pub end_byte: usize,
    pub checksum_ok: bool,
}

/// Wrapping 16-bit sum of `byte + 1` over `bytes[0x280..]`.
pub fn checksum(b: &[u8]) -> i16 {
    b.iter().skip(CHECKSUM_START).fold(0i16, |s, &x| s.wrapping_add(x as i16 + 1))
}

pub fn parse_header(b: &[u8]) -> Result<RecHeader> {
    if b.len() != FILE_SIZE {
        return fmt_err(format!("rec: expected {FILE_SIZE} bytes, got {}", b.len()));
    }
    let rd16 = |o: usize| u16le(b, o).unwrap() as i16;
    let mut highlights = [Highlight::default(); 5];
    for (i, h) in highlights.iter_mut().enumerate() {
        let o = 0x204 + i * 8;
        *h = Highlight { from_frame: rd16(o), to_frame: rd16(o + 2), score: u32le(b, o + 4).unwrap() as i32 };
    }
    let h = RecHeader {
        frame_count: u32le(b, 0x200).unwrap(),
        highlights,
        skater_count: rd16(0x22C),
        skater_id: rd16(0x22E),
        skater2_id: rd16(0x230),
        level_id: rd16(0x232),
        game_mode: rd16(0x234),
        checksum: rd16(0x236),
        replay_flags: b[0x238],
    };
    if h.frame_count == 0 || h.frame_count > MAX_FRAMES {
        return fmt_err(format!("rec: frame count {} out of range", h.frame_count));
    }
    if h.skater_count != 1 {
        return Err(crate::Error::Unsupported(format!("rec: {} skaters (only single-player replays)", h.skater_count)));
    }
    if !(0..=10).contains(&h.skater_id) || !(0..=8).contains(&h.level_id) {
        return fmt_err(format!("rec: skater {} / level {} out of range", h.skater_id, h.level_id));
    }
    Ok(h)
}

struct Bits<'a> {
    b: &'a [u8],
    pos: usize, // bit position from STREAM_OFFSET
}

impl Bits<'_> {
    fn total() -> usize {
        STREAM_WORDS * 32
    }
    fn uint(&mut self, n: u32) -> Result<u32> {
        if self.pos + n as usize > Self::total() {
            return fmt_err("rec: bitstream exhausted");
        }
        let mut v = 0u32;
        for i in 0..n {
            let p = self.pos + i as usize;
            let byte = self.b[STREAM_OFFSET + p / 8];
            v |= (((byte >> (p % 8)) & 1) as u32) << i;
        }
        self.pos += n as usize;
        Ok(v)
    }
    fn bit(&mut self) -> Result<bool> {
        Ok(self.uint(1)? != 0)
    }
    fn sint(&mut self, n: i32) -> Result<i32> {
        let x = self.uint(n as u32)?;
        Ok(if x & (1 << (n - 1)) != 0 { (x | !((1u32 << n) - 1)) as i32 } else { x as i32 })
    }
    fn prefix(&mut self) -> Result<usize> {
        let mut i = 0;
        while i < 6 {
            if !self.bit()? {
                break;
            }
            i += 1;
        }
        Ok(i)
    }
}

pub fn decode(b: &[u8]) -> Result<Replay> {
    let header = parse_header(b)?;
    let mut bits = Bits { b, pos: 0 };
    let mut frames = Vec::with_capacity(header.frame_count as usize);
    let (mut prev_pos, mut prev_pos2) = ([0i32; 3], [0i32; 3]);
    let mut prev_euler = [0i32; 3];
    let (mut state, mut anim, mut frame) = (0u32, 0u32, 0i32);
    let (mut prev_flip, mut flip_vel, mut flip_angle) = (0i32, 0i32, 0i32);
    for _ in 0..header.frame_count {
        let start = bits.pos;
        let pi = bits.prefix()?;
        let d = [bits.sint(POS_BITS[pi])?, bits.sint(POS_BITS[pi])?, bits.sint(POS_BITS[pi])?];
        let mut p = [0i32; 3];
        for k in 0..3 {
            p[k] = prev_pos[k].wrapping_mul(2).wrapping_sub(prev_pos2[k]).wrapping_add(d[k]);
        }
        prev_pos2 = prev_pos;
        prev_pos = p;
        let ei = bits.prefix()?;
        let mut euler = [0i32; 3];
        for k in 0..3 {
            let e = bits.sint(EULER_BITS[ei])? & 0xFFF;
            euler[k] = (prev_euler[k] + e + 0x4000) & 0xFFF;
        }
        prev_euler = euler;
        if bits.bit()? {
            state = bits.uint(4)?;
        }
        if bits.bit()? {
            anim = bits.uint(7)?;
        }
        if !bits.bit()? {
            frame += bits.uint(2)? as i32;
        } else {
            frame = bits.uint(8)? as i32;
        }
        let regular_stance = bits.bit()?;
        let flip_active = bits.bit()?;
        if !flip_active {
            prev_flip = 0;
            flip_vel = 0;
            flip_angle = 0;
        } else {
            let fi = bits.prefix()?;
            if FLIP_BITS[fi] < 0 {
                return fmt_err("rec: flip prefix index with no payload width");
            }
            if FLIP_BITS[fi] != 0 {
                let d = bits.sint(FLIP_BITS[fi])?;
                flip_angle = prev_flip + flip_vel + d;
                prev_flip = flip_angle;
                flip_vel = d;
            }
        }
        let vb_delta = bits.uint(2)? as u8 + 2;
        let sound = if bits.bit()? { Some((bits.bit()?, bits.uint(8)? as u8)) } else { None };
        let (mut splat_part, mut trick_ob) = (None, None);
        if bits.bit()? {
            if bits.bit()? {
                splat_part = Some(bits.uint(2)? as u8);
            }
            if bits.bit()? {
                trick_ob = Some(bits.uint(8)? as u8);
            }
        }
        frames.push(RecFrame {
            pos: p,
            euler,
            state: state as u8,
            anim: anim as u8,
            anim_frame: frame,
            regular_stance,
            flip_active,
            flip_angle,
            vb_delta,
            sound,
            splat_part,
            trick_ob,
            bits: (bits.pos - start) as u32,
        });
    }
    let end_byte = STREAM_OFFSET + bits.pos.div_ceil(32) * 4;
    Ok(Replay { checksum_ok: checksum(b) == header.checksum, header, frames, end_byte })
}

#[cfg(test)]
pub(crate) mod tests {
    use super::*;

    pub struct BitWriter {
        pub bytes: Vec<u8>,
        pub pos: usize,
    }
    impl BitWriter {
        pub fn new() -> Self {
            Self { bytes: vec![0; STREAM_WORDS * 4], pos: 0 }
        }
        pub fn uint(&mut self, v: u32, n: u32) {
            for i in 0..n {
                if (v >> i) & 1 != 0 {
                    self.bytes[self.pos / 8] |= 1 << (self.pos % 8);
                }
                self.pos += 1;
            }
        }
        pub fn sint(&mut self, v: i32, n: i32) {
            self.uint((v as u32) & ((1u32 << n) - 1), n as u32);
        }
        pub fn prefix(&mut self, i: usize) {
            for _ in 0..i {
                self.uint(1, 1);
            }
            if i < 6 {
                self.uint(0, 1);
            }
        }
    }

    fn fits(v: i32, bits: i32) -> bool {
        v >= -(1 << (bits - 1)) && v < (1 << (bits - 1))
    }

    /// Minimal encoder used only to exercise the decoder (inverse of the spec's decoding algorithm).
    pub fn encode(frames: &[RecFrame]) -> Vec<u8> {
        let mut w = BitWriter::new();
        let (mut pp, mut pp2) = ([0i32; 3], [0i32; 3]);
        let mut pe = [0i32; 3];
        let (mut st, mut an, mut fr) = (0u32, 0u32, 0i32);
        let (mut pf, mut fv) = (0i32, 0i32);
        for f in frames {
            let d: Vec<i32> = (0..3).map(|k| f.pos[k] - (2 * pp[k] - pp2[k])).collect();
            let pi = (0..7).find(|&i| d.iter().all(|&x| fits(x, POS_BITS[i]))).unwrap();
            w.prefix(pi);
            for &x in &d {
                w.sint(x, POS_BITS[pi]);
            }
            pp2 = pp;
            pp = f.pos;
            let ed: Vec<i32> = (0..3).map(|k| ((f.euler[k] - pe[k]) + 2048).rem_euclid(4096) - 2048).collect();
            let ei = (0..7).find(|&i| ed.iter().all(|&x| fits(x, EULER_BITS[i]))).unwrap();
            w.prefix(ei);
            for &x in &ed {
                w.sint(x, EULER_BITS[ei]);
            }
            pe = f.euler;
            if f.state as u32 != st {
                w.uint(1, 1);
                w.uint(f.state as u32, 4);
                st = f.state as u32;
            } else {
                w.uint(0, 1);
            }
            if f.anim as u32 != an {
                w.uint(1, 1);
                w.uint(f.anim as u32, 7);
                an = f.anim as u32;
            } else {
                w.uint(0, 1);
            }
            let dfr = f.anim_frame - fr;
            if (0..4).contains(&dfr) {
                w.uint(0, 1);
                w.uint(dfr as u32, 2);
            } else {
                w.uint(1, 1);
                w.uint(f.anim_frame as u32, 8);
            }
            fr = f.anim_frame;
            w.uint(f.regular_stance as u32, 1);
            if !f.flip_active {
                w.uint(0, 1);
                pf = 0;
                fv = 0;
            } else {
                w.uint(1, 1);
                let d = f.flip_angle - (pf + fv);
                let fi = (1..5).find(|&i| fits(d, FLIP_BITS[i])).unwrap();
                w.prefix(fi);
                w.sint(d, FLIP_BITS[fi]);
                pf = f.flip_angle;
                fv = d;
            }
            w.uint((f.vb_delta - 2) as u32, 2);
            match f.sound {
                Some((p, id)) => {
                    w.uint(1, 1);
                    w.uint(p as u32, 1);
                    w.uint(id as u32, 8);
                }
                None => w.uint(0, 1),
            }
            if f.splat_part.is_some() || f.trick_ob.is_some() {
                w.uint(1, 1);
                match f.splat_part {
                    Some(p) => {
                        w.uint(1, 1);
                        w.uint(p as u32, 2);
                    }
                    None => w.uint(0, 1),
                }
                match f.trick_ob {
                    Some(t) => {
                        w.uint(1, 1);
                        w.uint(t as u32, 8);
                    }
                    None => w.uint(0, 1),
                }
            } else {
                w.uint(0, 1);
            }
        }
        let mut file = vec![0u8; FILE_SIZE];
        file[STREAM_OFFSET..].copy_from_slice(&w.bytes);
        file[0x200..0x204].copy_from_slice(&(frames.len() as u32).to_le_bytes());
        file[0x22C..0x22E].copy_from_slice(&1i16.to_le_bytes());
        file[0x22E..0x230].copy_from_slice(&3i16.to_le_bytes());
        file[0x232..0x234].copy_from_slice(&0i16.to_le_bytes());
        file[0x234..0x236].copy_from_slice(&3i16.to_le_bytes());
        let c = checksum(&file);
        file[0x236..0x238].copy_from_slice(&c.to_le_bytes());
        file
    }

    pub fn sample_frames() -> Vec<RecFrame> {
        let mut v = Vec::new();
        for i in 0..60i32 {
            v.push(RecFrame {
                pos: [7585 + i * 3 + (i * i) / 7, -1441 - (i * i) / 5, 3241 + i * 40],
                euler: [(i * 5) % 4096, (2049 + i * 37) % 4096, (4000 + i * 11) % 4096],
                state: if i < 3 { 1 } else if i % 20 == 19 { 4 } else { 0 },
                anim: if i < 10 { 0 } else { 8 + (i / 10) as u8 },
                anim_frame: if i % 7 == 0 { 3 * i % 200 } else { (3 * (i - i % 7)) % 200 + (i % 7) / 3 },
                regular_stance: i % 2 == 0,
                flip_active: (20..30).contains(&i),
                flip_angle: if (20..30).contains(&i) { 90 * (i - 19) + (i - 20) * (i - 20) } else { 0 },
                vb_delta: 2 + (i % 4) as u8,
                sound: (i % 9 == 0).then_some((i % 2 == 0, (i * 5) as u8)),
                splat_part: (i % 13 == 0).then_some((i % 4) as u8),
                trick_ob: (i % 11 == 0).then_some(i as u8),
                bits: 0,
            });
        }
        v
    }

    #[test]
    fn roundtrip_encoder_decoder_and_invariants() {
        let frames = sample_frames();
        let file = encode(&frames);
        let r = decode(&file).unwrap();
        assert_eq!(r.frames.len(), 60);
        assert!(r.checksum_ok);
        assert_eq!((r.header.skater_id, r.header.level_id, r.header.game_mode), (3, 0, 3));
        for (a, b) in r.frames.iter().zip(&frames) {
            let mut b = b.clone();
            b.bits = a.bits;
            assert_eq!(a, &b);
        }
        assert!(file[r.end_byte..].iter().all(|&x| x == 0));
        assert_eq!(r.frames.iter().map(|f| f.bits as usize).sum::<usize>().div_ceil(32) * 4 + STREAM_OFFSET, r.end_byte);
    }

    #[test]
    fn rejects_bad_files() {
        let good = encode(&sample_frames());
        assert!(decode(&good[..FILE_SIZE - 1]).is_err());
        let mut b = good.clone();
        b[0x200..0x204].copy_from_slice(&0u32.to_le_bytes());
        assert!(decode(&b).is_err());
        let mut b = good.clone();
        b[0x200..0x204].copy_from_slice(&3601u32.to_le_bytes());
        assert!(decode(&b).is_err());
        let mut b = good.clone();
        b[0x22C] = 2;
        assert!(matches!(decode(&b), Err(crate::Error::Unsupported(_))));
        let mut b = good.clone();
        b[0x232] = 9;
        assert!(decode(&b).is_err());
        // Checksum mismatch is reported, not fatal (the retail loader only warns).
        let mut b = good.clone();
        b[0x300] ^= 0x55;
        assert!(!decode(&b).map(|r| r.checksum_ok).unwrap_or(true));
        // A stream that claims more frames than it holds runs out of bits, never panics.
        let mut b = good;
        b[0x200..0x204].copy_from_slice(&3600u32.to_le_bytes());
        b[STREAM_OFFSET..].fill(0xFF);
        assert!(decode(&b).is_err());
    }

    #[test]
    fn mutated_input_never_panics() {
        let good = encode(&sample_frames());
        let mut x = 0x1234_5678u32;
        for _ in 0..300 {
            let mut b = good.clone();
            for _ in 0..8 {
                x = x.wrapping_mul(1664525).wrapping_add(1013904223);
                let i = 0x200 + (x as usize >> 8) % (FILE_SIZE - 0x200);
                b[i] ^= (x >> 24) as u8 | 1;
            }
            let _ = decode(&b);
        }
    }
}
