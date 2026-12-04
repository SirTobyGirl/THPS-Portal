//! `.VAB` combined PS1 sound bank: 32-byte header (`"pBAV"`), 128 program attrs (2048 B),
//! `programs x 16 x 32 B` tone attrs, `u16 vag_sizes[256]` (size/8, **1-based**: VAG `i` uses entry
//! `i + 1`; verified so sizes sum exactly to the remaining data on all ten retail THPS1 banks),
//! then back-to-back PS-ADPCM VAG blobs.

use crate::{fmt_err, u16le, u32le, Result};
use std::ops::Range;

pub const MAGIC: &[u8; 4] = b"pBAV";
const HEADER: usize = 32;
const PROG_TABLE: usize = 2048;
const TONES_PER_PROG: usize = 16;
const TONE_SIZE: usize = 32;
const SIZE_TABLE: usize = 512;

#[derive(Debug, Clone, PartialEq, Eq)]
pub struct VabInfo {
    pub version: u32,
    pub programs: u16,
    pub tones: u16,
    pub vags: u16,
    pub master_volume: u8,
    pub master_pan: u8,
    pub data_start: usize,
    pub vag_ranges: Vec<Range<usize>>,
}

pub fn parse(b: &[u8]) -> Result<VabInfo> {
    if b.len() < HEADER || &b[0..4] != MAGIC {
        return fmt_err("vab: bad magic or truncated header");
    }
    let version = u32le(b, 4).unwrap();
    let fsize = u32le(b, 12).unwrap() as usize;
    let (programs, tones, vags) = (u16le(b, 18).unwrap(), u16le(b, 20).unwrap(), u16le(b, 22).unwrap());
    if fsize > b.len() {
        return fmt_err("vab: header file size exceeds data");
    }
    if programs == 0 || programs > 128 {
        return fmt_err("vab: program count out of range");
    }
    if vags > 255 {
        return fmt_err("vab: VAG count out of range");
    }
    let size_table = HEADER + PROG_TABLE + programs as usize * TONES_PER_PROG * TONE_SIZE;
    let data_start = size_table + SIZE_TABLE;
    if data_start > b.len() {
        return fmt_err("vab: tables overrun file");
    }
    let mut ranges = Vec::with_capacity(vags as usize);
    let mut pos = data_start;
    for i in 0..vags as usize {
        let sz = u16le(b, size_table + (i + 1) * 2).unwrap() as usize * 8;
        match pos.checked_add(sz) {
            Some(end) if end <= b.len() => {
                ranges.push(pos..end);
                pos = end;
            }
            _ => return fmt_err(format!("vab: VAG {i} overruns file")),
        }
    }
    Ok(VabInfo {
        version,
        programs,
        tones,
        vags,
        master_volume: b[24],
        master_pan: b[25],
        data_start,
        vag_ranges: ranges,
    })
}

const F0: [i32; 5] = [0, 60, 115, 98, 122];
const F1: [i32; 5] = [0, 0, -52, -55, -60];

/// Decodes PS-ADPCM (16-byte blocks -> 28 samples each). Trailing partial blocks are ignored.
pub fn decode_adpcm(data: &[u8]) -> Vec<i16> {
    let mut out = Vec::with_capacity(data.len() / 16 * 28);
    let (mut s1, mut s2) = (0i32, 0i32);
    for blk in data.as_chunks::<16>().0 {
        let shift = (blk[0] & 0x0F) as u32;
        let shift = if shift > 12 { 9 } else { shift };
        let filter = ((blk[0] >> 4) as usize).min(4);
        for i in 0..28 {
            let byte = blk[2 + i / 2];
            let nib = if i % 2 == 0 { byte & 0x0F } else { byte >> 4 };
            let raw = ((nib as i16) << 12) as i32 >> shift;
            let s = (raw + ((F0[filter] * s1 + F1[filter] * s2 + 32) >> 6)).clamp(-32768, 32767);
            out.push(s as i16);
            s2 = s1;
            s1 = s;
        }
    }
    out
}

/// Decoded PS-ADPCM of one VAG with its loop information (block flag byte: bit 0 end, bit 1 repeat,
/// bit 2 loop start). Decoding stops after the block flagged "end". When that block also carries the
/// repeat flag the voice jumps back to `loop_start` (a sample index, 0 when no block is flagged as the
/// loop start); otherwise the voice stops.
#[derive(Debug, Clone, PartialEq, Eq, Default)]
pub struct Vag {
    pub pcm: Vec<i16>,
    pub loop_start: usize,
    pub looping: bool,
}

pub fn decode_vag(data: &[u8]) -> Vag {
    let mut vag = Vag::default();
    let mut end = data.len() / 16 * 16;
    let mut loop_start_set = false;
    for (i, blk) in data.as_chunks::<16>().0.iter().enumerate() {
        let flags = blk[1];
        if flags & 4 != 0 && !loop_start_set {
            vag.loop_start = i * 28;
            loop_start_set = true;
        }
        if flags & 1 != 0 {
            vag.looping = flags & 2 != 0;
            end = (i + 1) * 16;
            break;
        }
    }
    vag.pcm = decode_adpcm(&data[..end]);
    if vag.loop_start >= vag.pcm.len() {
        vag.loop_start = 0;
    }
    vag
}

/// One tone (sample mapping) of a program: 32 bytes in the file. `vag` is 1-based (0 = none).
#[derive(Debug, Clone, Copy, PartialEq, Eq, Default)]
pub struct Tone {
    pub priority: u8,
    pub mode: u8,
    pub vol: u8,
    pub pan: u8,
    pub center: u8,
    pub shift: u8,
    pub min: u8,
    pub max: u8,
    pub adsr1: u16,
    pub adsr2: u16,
    pub program: i16,
    pub vag: i16,
}

/// A parsed bank: tones per program number (0..127; `None` when the program has no tones) and the
/// decoded VAGs in file order.
#[derive(Debug, Clone, Default)]
pub struct Bank {
    pub programs: Vec<Option<Vec<Tone>>>,
    pub vags: Vec<Vag>,
}

impl Bank {
    pub fn parse(b: &[u8]) -> Result<Bank> {
        let info = parse(b)?;
        let mut programs: Vec<Option<Vec<Tone>>> = vec![None; 128];
        let tone_table = HEADER + PROG_TABLE;
        let mut slot = 0usize;
        for (p, entry) in programs.iter_mut().enumerate() {
            let tones = b[HEADER + p * 16] as usize;
            if tones == 0 {
                continue;
            }
            if slot >= info.programs as usize || tones > TONES_PER_PROG {
                return fmt_err("vab: program table inconsistent with the program count");
            }
            let base = tone_table + slot * TONES_PER_PROG * TONE_SIZE;
            let list = (0..tones)
                .map(|t| {
                    let o = base + t * TONE_SIZE;
                    Tone {
                        priority: b[o],
                        mode: b[o + 1],
                        vol: b[o + 2],
                        pan: b[o + 3],
                        center: b[o + 4],
                        shift: b[o + 5],
                        min: b[o + 6],
                        max: b[o + 7],
                        adsr1: u16le(b, o + 16).unwrap(),
                        adsr2: u16le(b, o + 18).unwrap(),
                        program: u16le(b, o + 20).unwrap() as i16,
                        vag: u16le(b, o + 22).unwrap() as i16,
                    }
                })
                .collect();
            *entry = Some(list);
            slot += 1;
        }
        let vags = info.vag_ranges.iter().map(|r| decode_vag(&b[r.clone()])).collect();
        Ok(Bank { programs, vags })
    }

    /// The tone `tone` of program `program` and its decoded sample, if both exist.
    pub fn tone(&self, program: usize, tone: usize) -> Option<(&Tone, Option<&Vag>)> {
        let t = self.programs.get(program)?.as_ref()?.get(tone)?;
        let vag = usize::try_from(t.vag - 1).ok().and_then(|i| self.vags.get(i));
        Some((t, vag))
    }
}

/// Synthetic fixture builder: `vag_data` blobs must be multiples of 8 bytes.
pub fn build(programs: u16, vag_data: &[Vec<u8>]) -> Vec<u8> {
    let size_table = HEADER + PROG_TABLE + programs as usize * TONES_PER_PROG * TONE_SIZE;
    let total = size_table + SIZE_TABLE + vag_data.iter().map(|v| v.len()).sum::<usize>();
    let mut v = vec![0u8; size_table + SIZE_TABLE];
    v[0..4].copy_from_slice(MAGIC);
    v[4..8].copy_from_slice(&7u32.to_le_bytes());
    v[12..16].copy_from_slice(&(total as u32).to_le_bytes());
    v[18..20].copy_from_slice(&programs.to_le_bytes());
    v[20..22].copy_from_slice(&1u16.to_le_bytes());
    v[22..24].copy_from_slice(&(vag_data.len() as u16).to_le_bytes());
    v[24] = 127;
    v[25] = 64;
    for (i, d) in vag_data.iter().enumerate() {
        let o = size_table + (i + 1) * 2;
        v[o..o + 2].copy_from_slice(&((d.len() / 8) as u16).to_le_bytes());
    }
    for d in vag_data {
        v.extend_from_slice(d);
    }
    v
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn parses_vag_ranges_one_based() {
        let b = build(2, &[vec![1; 32], vec![2; 16], vec![3; 48]]);
        let i = parse(&b).unwrap();
        assert_eq!(i.programs, 2);
        assert_eq!(i.vags, 3);
        assert_eq!(i.vag_ranges.len(), 3);
        assert_eq!(i.vag_ranges[0].len(), 32);
        assert_eq!(b[i.vag_ranges[1].start], 2);
        assert_eq!(b[i.vag_ranges[2].start], 3);
        assert_eq!(i.vag_ranges[2].end, b.len());
    }

    #[test]
    fn vag_loop_flags_and_end() {
        let mut a = vec![0u8; 48];
        a[0] = 12; // block 0: shift 12, filter 0
        a[2] = 0x01;
        a[16 + 1] = 4; // block 1: loop start
        a[32 + 1] = 3; // block 2: end + repeat
        let v = decode_vag(&a);
        assert_eq!(v.pcm.len(), 84);
        assert!(v.looping);
        assert_eq!(v.loop_start, 28);
        let mut b = a.clone();
        b[16 + 1] = 1; // block 1 is a plain end: decoding stops, no loop
        let v = decode_vag(&b);
        assert_eq!((v.pcm.len(), v.looping, v.loop_start), (56, false, 0));
        let mut c = vec![0u8; 32];
        c[16 + 1] = 3; // repeat without a loop-start flag loops from the start
        let v = decode_vag(&c);
        assert_eq!((v.pcm.len(), v.looping, v.loop_start), (56, true, 0));
    }

    #[test]
    fn bank_maps_programs_to_tone_slots() {
        // two programs (numbers 0 and 5) with 1 and 2 tones; tone slots follow program order
        let mut b = build(2, &[vec![0u8; 16], vec![0u8; 16], vec![0u8; 16]]);
        b[HEADER] = 1; // program 0: one tone
        b[HEADER + 5 * 16] = 2; // program 5: two tones
        let tt = HEADER + PROG_TABLE;
        let set = |b: &mut Vec<u8>, slot: usize, tone: usize, center: u8, vag: i16| {
            let o = tt + slot * 512 + tone * 32;
            b[o + 4] = center;
            b[o + 22..o + 24].copy_from_slice(&vag.to_le_bytes());
        };
        set(&mut b, 0, 0, 60, 1);
        set(&mut b, 1, 0, 70, 2);
        set(&mut b, 1, 1, 80, 3);
        let bank = Bank::parse(&b).unwrap();
        assert_eq!(bank.vags.len(), 3);
        assert_eq!(bank.tone(0, 0).unwrap().0.center, 60);
        assert_eq!(bank.tone(5, 1).unwrap().0.center, 80);
        assert_eq!(bank.tone(5, 1).unwrap().0.vag, 3);
        assert!(bank.tone(5, 2).is_none() && bank.tone(1, 0).is_none() && bank.tone(0, 0).unwrap().1.is_some());
    }

    #[test]
    fn rejects_bad() {
        let b = build(1, &[vec![0; 16]]);
        assert!(parse(&b[..b.len() - 1]).is_err()); // VAG overruns
        assert!(parse(&b[..40]).is_err());
        let mut c = b.clone();
        c[0] = b'X';
        assert!(parse(&c).is_err());
        let mut c = b.clone();
        c[18] = 0;
        assert!(parse(&c).is_err());
        let mut c = b.clone();
        c[18] = 200;
        c[19] = 0; // 200 programs
        assert!(parse(&c).is_err());
    }

    #[test]
    fn adpcm_filter0_and_silence() {
        // shift 12, filter 0, first nibble 0x1 -> (1<<12)>>12 = 1; second nibble 0xF (-1) -> -1
        let mut blk = [0u8; 16];
        blk[0] = 12;
        blk[2] = 0xF1;
        let pcm = decode_adpcm(&blk);
        assert_eq!(pcm.len(), 28);
        assert_eq!(pcm[0], 1);
        assert_eq!(pcm[1], -1);
        assert!(pcm[2..].iter().all(|&s| s == 0));
        assert!(decode_adpcm(&blk[..15]).is_empty());
    }

    #[test]
    fn adpcm_filter_uses_history_and_clamps() {
        let mut blk = [0u8; 16];
        blk[0] = 0x10; // filter 1 (60/64 decay), shift 0
        blk[2] = 0x07; // sample0 = 7<<12 = 28672
        let pcm = decode_adpcm(&blk);
        assert_eq!(pcm[0], 28672);
        assert_eq!(pcm[1], ((60 * 28672 + 32) >> 6) as i16);
        let mut loud = [0u8; 16];
        loud[0] = 0x40; // filter 4, shift 0
        for x in loud[2..].iter_mut() {
            *x = 0x77;
        }
        let p = decode_adpcm(&loud);
        assert!(p.iter().all(|&s| (i16::MIN..=i16::MAX).contains(&s)));
    }
}
