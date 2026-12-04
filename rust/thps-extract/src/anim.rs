//! Skeletal animation decoder for the compressed (`0x2C`) packet of character `.PSX` files
//! (clean-room, from the clean-room format spec of 2026-12-01). Contains no game data.
//!
//! Each animation stores `models * 6` channels (rot x/y/z as 4096-per-turn angles, pivot x/y/z in
//! Q12.4), channel-major, each starting with a control byte: high nibble = key interval - 1, low
//! nibble = mode (0 raw, 1..=13 MSB-first signed deltas of mode+1 bits, 14 constant, 15 zero).

use crate::{fmt_err, psx, Result};

/// Decoded animation: `frames[f][model] = [rot_x, rot_y, rot_z, piv_x, piv_y, piv_z]`.
#[derive(Debug, Clone, PartialEq, Eq)]
pub struct Animation {
    pub frames: Vec<Vec<[i16; 6]>>,
    /// Bytes consumed from the start of the animation's data (for the boundary invariant).
    pub consumed: usize,
}

fn i16le(b: &[u8], p: usize) -> Option<i16> {
    Some(i16::from_le_bytes([*b.get(p)?, *b.get(p + 1)?]))
}

/// Decodes one channel starting at `*pos` (the control byte). Advances `*pos` past it.
pub fn decode_channel(src: &[u8], pos: &mut usize, n: usize) -> Result<Vec<i16>> {
    let short = || crate::Error::Format("anim: channel data truncated".into());
    let ctrl = *src.get(*pos).ok_or_else(short)?;
    *pos += 1;
    let interval = (ctrl >> 4) as usize + 1;
    let mode = ctrl & 0x0f;
    let mut out = Vec::with_capacity(n);
    match mode {
        15 => out.resize(n, 0),
        14 => {
            let v = i16le(src, *pos).ok_or_else(short)?;
            *pos += 2;
            out.resize(n, v);
        }
        _ => {
            let (segs, rem) = if interval >= 2 { ((n - 1) / interval, (n - 1) - (n - 1) / interval * interval) } else { (n - 1, 0) };
            let steps = (0..segs).map(|_| interval).chain((rem > 0).then_some(rem));
            let mut v = i16le(src, *pos).ok_or_else(short)?;
            *pos += 2;
            out.push(v);
            let bits = mode as u32 + 1;
            let mut bit_off = 0u32;
            for step in steps {
                let new_v = if mode == 0 {
                    let nv = i16le(src, *pos).ok_or_else(short)?;
                    *pos += 2;
                    nv
                } else {
                    let b = |i: usize| *src.get(*pos + i).unwrap_or(&0) as u32;
                    let raw = (b(0) << 16) | (b(1) << 8) | b(2);
                    let k = ((raw << (bit_off + 8)) as i32) >> (32 - bits);
                    let d = bit_off + bits;
                    *pos += (d >> 3) as usize;
                    bit_off = d & 7;
                    let nv = (v as i32 + k) as i16;
                    let inc = (k / step as i32) as i16;
                    for _ in 0..step - 1 {
                        v = v.wrapping_add(inc);
                        out.push(v);
                    }
                    out.push(nv);
                    v = nv;
                    continue;
                };
                let inc = ((new_v as i32 - v as i32) / step as i32) as i16;
                for _ in 0..step - 1 {
                    v = v.wrapping_add(inc);
                    out.push(v);
                }
                out.push(new_v);
                v = new_v;
            }
            if bit_off != 0 {
                *pos += 1;
            }
        }
    }
    Ok(out)
}

/// Decodes animation `anim` of a `0x2C` packet payload with `models` bones.
pub fn decode_animation(payload: &[u8], anim: usize, models: usize) -> Result<Animation> {
    let u32at = |p: usize| payload.get(p..p + 4).map(|b| u32::from_le_bytes([b[0], b[1], b[2], b[3]]));
    let count = u32at(0).ok_or_else(|| crate::Error::Format("anim: truncated packet".into()))? as usize;
    if anim >= count {
        return fmt_err(format!("anim: index {anim} out of {count}"));
    }
    let off = u32at(4 + anim * 8).ok_or_else(|| crate::Error::Format("anim: directory truncated".into()))? as usize;
    let frames = u32at(8 + anim * 8).ok_or_else(|| crate::Error::Format("anim: directory truncated".into()))? as usize;
    if frames == 0 || frames > 4096 || off > payload.len() {
        return fmt_err(format!("anim {anim}: bad frame count {frames} or offset {off:#x}"));
    }
    let mut pos = off;
    let mut out = vec![vec![[0i16; 6]; models]; frames];
    for m in 0..models {
        for ch in 0..6 {
            let v = decode_channel(payload, &mut pos, frames)?;
            for (frame, x) in out.iter_mut().zip(v) {
                frame[m][ch] = x;
            }
        }
    }
    Ok(Animation { frames: out, consumed: pos - off })
}

/// Animation count, bone count (from the model table) and the `0x2C` payload of a character `.PSX`.
pub fn character_packet(psx_bytes: &[u8]) -> Result<(usize, &[u8], Vec<u16>)> {
    let info = psx::parse(psx_bytes)?;
    let pk = |k: u32| info.packets.iter().find(|p| p.kind == k);
    let Some(a) = pk(psx::PKT_ANIM_EULER) else { return fmt_err("psx: no 0x2C animation packet") };
    let payload = &psx_bytes[a.start as usize..(a.start + a.size) as usize];
    let models = info.model_offsets.len();
    let hier = pk(psx::PKT_HIER)
        .map(|h| psx_bytes[h.start as usize..(h.start + h.size) as usize].as_chunks::<2>().0.iter().take(models).map(|c| u16::from_le_bytes(*c)).collect())
        .unwrap_or_default();
    Ok((models, payload, hier))
}

/// Packet `0x2A` (ADR-050, spec of the 0x2A handoff): pre-composed character-space part transforms. Header `u32 count`,
/// per clip `{u32 data_offset, u16 num_frames, u16 inbetween}`; a clip stores `ceil(num_frames / (inbetween + 1))`
/// keyframes of `parts * 24` bytes (12 x s16: a Q4.12 3x3 rotation, row-major, then a Q12.4 translation) and the
/// frames between them are linear blends with a Q12 weight. Bone `i` draws model `i`.
pub struct MatrixClip {
    pub frames: usize,
    /// `frames * parts * 12` i16, every logical frame reconstructed (looping tail).
    pub data: Vec<i16>,
}

pub struct MatrixCharacter {
    pub parts: usize,
    pub parents: Vec<u16>,
    pub clips: Vec<Option<MatrixClip>>,
}

/// One logical frame of a clip: the bracketing, blend weight and per-component interpolation of the spec (section 3.1),
/// in looping mode. `keys` holds `keyframes * parts * 12` values.
pub fn matrix_frame(keys: &[i16], parts: usize, num_frames: usize, inbetween: usize, frame: usize, out: &mut Vec<i16>) {
    let stride = parts * 12;
    let interval = inbetween + 1;
    if inbetween == 0 {
        out.extend_from_slice(&keys[frame * stride..(frame + 1) * stride]);
        return;
    }
    let frame0 = frame - frame % interval;
    let mut frame1 = frame0 + interval;
    let alpha: i32;
    if frame1 >= num_frames {
        frame1 = 0;
        alpha = (((frame - frame0) as i32) << 12) / ((num_frames - frame0) as i32).max(1);
    } else {
        alpha = (((frame - frame0) as i32) << 12) / ((frame1 - frame0) as i32);
    }
    let (k0, k1) = (frame0 / interval, frame1 / interval);
    let (a, b) = (&keys[k0 * stride..(k0 + 1) * stride], &keys[k1 * stride..(k1 + 1) * stride]);
    if alpha == 0 {
        out.extend_from_slice(a);
        return;
    }
    for (&p0, &p1) in a.iter().zip(b) {
        let d = (p1 as i32 - p0 as i32) as i16 as i32;
        let v = (((p0 as i32) << 12) + d * (alpha as i16 as i32)) >> 12;
        out.push(v as i16);
    }
}

pub fn matrix_character(psx_bytes: &[u8], level: &crate::level::Level) -> Result<MatrixCharacter> {
    let info = psx::parse(psx_bytes)?;
    let pk = |k: u32| info.packets.iter().find(|p| p.kind == k);
    let Some(a) = pk(psx::PKT_ANIM_MATRIX) else { return fmt_err("psx: no 0x2A animation packet") };
    let payload = &psx_bytes[a.start as usize..(a.start + a.size) as usize];
    let parts = level.objects.len();
    if parts == 0 {
        return fmt_err("psx: no objects");
    }
    let mut parents: Vec<u16> = pk(psx::PKT_HIER)
        .map(|h| psx_bytes[h.start as usize..(h.start + h.size) as usize].as_chunks::<2>().0.iter().take(parts).map(|c| u16::from_le_bytes(*c)).collect())
        .unwrap_or_default();
    parents.resize(parts, 0);
    let count = payload.get(0..4).map(|b| u32::from_le_bytes([b[0], b[1], b[2], b[3]]) as usize).unwrap_or(0);
    if count == 0 || 4 + count * 8 > payload.len() {
        return fmt_err("psx: bad 0x2A table");
    }
    let mut clips = Vec::with_capacity(count);
    for i in 0..count {
        let o = 4 + i * 8;
        let off = u32::from_le_bytes(payload[o..o + 4].try_into().unwrap()) as usize;
        let nf = u16::from_le_bytes([payload[o + 4], payload[o + 5]]) as usize;
        let inb = u16::from_le_bytes([payload[o + 6], payload[o + 7]]) as usize;
        let keys_n = nf.div_ceil(inb + 1);
        let bytes = keys_n * parts * 24;
        if nf == 0 || off + bytes > payload.len() {
            clips.push(None);
            continue;
        }
        let keys: Vec<i16> = payload[off..off + bytes].as_chunks::<2>().0.iter().map(|c| i16::from_le_bytes(*c)).collect();
        let mut data = Vec::with_capacity(nf * parts * 12);
        for f in 0..nf {
            matrix_frame(&keys, parts, nf, inb, f, &mut data);
        }
        clips.push(Some(MatrixClip { frames: nf, data }));
    }
    Ok(MatrixCharacter { parts, parents, clips })
}

#[cfg(test)]
mod tests {
    use super::*;

    fn hex(s: &str) -> Vec<u8> {
        s.split_whitespace().map(|b| u8::from_str_radix(b, 16).unwrap()).collect()
    }

    #[test]
    fn matrix_interpolation_matches_the_spec_examples() {
        // One part; keyframes 0 and 1 of henchman clip 1, bone 3 (spec section 5.3, example 2).
        let k0 = [3163i16, -37, -2601, 4, 4095, -52, 2601, 37, 3163, 764, 1426, -110];
        let k1 = [3152i16, -21, -2615, -2, 4095, -36, 2615, 29, 3152, 760, 1428, -112];
        let keys: Vec<i16> = k0.iter().chain(&k1).copied().collect();
        let mut out = Vec::new();
        matrix_frame(&keys, 1, 6, 2, 1, &mut out);
        assert_eq!(out, [3159, -32, -2606, 2, 4095, -47, 2605, 34, 3159, 762, 1426, -111]);
        out.clear();
        matrix_frame(&keys, 1, 6, 2, 2, &mut out);
        assert_eq!(out, [3155, -27, -2611, 0, 4095, -42, 2610, 31, 3155, 761, 1427, -112]);
        out.clear();
        matrix_frame(&keys, 1, 6, 2, 0, &mut out);
        assert_eq!(out, k0);
        // Tail (looping): frame 71 of a 74-frame clip with interval 5 blends keyframe 14 and keyframe 0 at alpha 1024.
        let mut keys15 = vec![0i16; 15 * 12];
        keys15[..12].copy_from_slice(&[3466, 27, -2182, -44, 4095, -19, 2182, 39, 3466, 525, 1415, 327]);
        keys15[14 * 12..].copy_from_slice(&[3579, 63, -1989, -122, 4093, -89, 1986, 137, 3579, 525, 1404, 332]);
        out.clear();
        matrix_frame(&keys15, 1, 74, 4, 71, &mut out);
        assert_eq!(out, [3550, 54, -2038, -103, 4093, -72, 2035, 112, 3550, 525, 1406, 330]);
        // No in-betweens: frames are the keyframes themselves.
        out.clear();
        matrix_frame(&keys, 1, 2, 0, 1, &mut out);
        assert_eq!(out, k1);
    }

    #[test]
    fn spec_example_two_bones_three_frames() {
        let mut p = hex("01 00 00 00 0c 00 00 00 03 00 00 00");
        p.extend(hex("00 00 00 80 00 00 01 10 00 00 01 04 0f 0e a0 00 01 c0 fe 90 03 40 00 78 \
                      05 00 01 66 20 17 00 02 9b 09 c0 ff 4b 27 00 0d 00 00 40 02 c7 80 0e 20 fe 0f"));
        assert_eq!(p.len(), 62);
        let a = decode_animation(&p, 0, 2).unwrap();
        assert_eq!(a.consumed, 50);
        let expect: [[[i16; 6]; 2]; 3] = [
            [[0, 0, 0, 160, -320, 64], [256, 512, -64, 0, -480, 0]],
            [[128, 512, 0, 160, -322, 71], [281, 462, 236, 4096, -480, 0]],
            [[256, 1025, 0, 160, -321, 63], [251, 411, -164, -904, -480, 0]],
        ];
        for (f, fr) in expect.iter().enumerate() {
            for (m, bone) in fr.iter().enumerate() {
                assert_eq!(&a.frames[f][m], bone, "frame {f} bone {m}");
            }
        }
    }

    #[test]
    fn spec_example_remainder_segment() {
        let src = hex("24 64 00 5e 40");
        let mut pos = 0;
        assert_eq!(decode_channel(&src, &mut pos, 6).unwrap(), vec![100, 103, 106, 111, 108, 104]);
        assert_eq!(pos, 5);
    }

    #[test]
    fn rest_pose_block_is_284_bytes() {
        // 1 frame: 88 channels of mode 0 (3 bytes) and 20 of mode 15 (1 byte).
        let mut data = Vec::new();
        for i in 0..108 {
            if i % 5 == 4 { data.push(0x0f) } else { data.extend([0x00, i as u8, 0]) }
        }
        let mut pos = 0;
        for _ in 0..108 {
            decode_channel(&data, &mut pos, 1).unwrap();
        }
        assert_eq!(pos, data.len());
    }
}
