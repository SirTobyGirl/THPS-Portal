//! `P2LV`: a converted PS2-era level (ADR-098). The PS2 porter turns a worldzone's geometry, textures and collision into this plain
//! structure (already in the engine's units and axes), and the FFI builds the same `Scene` / collision mesh from it that a PS1 `.PSX` level
//! gives, so the viewer, the physics and the renderer need nothing PS2-specific.
//!
//! Spaces: `vertices` are render space (Y-up, PS1 units, as `scene::SceneVertex`); `col` is PS1 physics space (whole units, +Y down) with the
//! PS1 face flag words, exactly what `collision::build` produces for a `.PSX` level.

use crate::scene::{self, Batch, SceneTexture, SceneVertex};
use crate::{fmt_err, Result};

pub const MAGIC: [u8; 4] = *b"P2LV";
const VERSION: u32 = 2;

#[derive(Debug, Clone, PartialEq)]
pub struct P2Vertex {
    pub pos: [f32; 3],
    pub uv: [f32; 2],
    /// Textured: 128 = 1.0x; untextured: 255 = 1.0 (as `SceneVertex`).
    pub rgba: [u8; 4],
}

#[derive(Debug, Clone, PartialEq, Eq)]
pub struct P2Batch {
    pub first_index: u32,
    pub index_count: u32,
    /// Index into `textures`, or -1.
    pub texture: i32,
    /// 255 opaque; 0..=3 the PS1 semi-transparency modes (0 average, 1 additive, 2 subtractive, 3 quarter).
    pub blend: u8,
    pub tiling: bool,
}

#[derive(Debug, Clone, PartialEq, Eq)]
pub struct P2Texture {
    pub width: u32,
    pub height: u32,
    /// RGBA8, top row first; alpha 0 discards.
    pub rgba: Vec<u8>,
}

#[derive(Debug, Clone, PartialEq, Eq)]
pub struct P2Col {
    /// Triangle corners, whole units, PS1 physics space (+Y down).
    pub v: [[i32; 3]; 3],
    /// Outward face normal, Q4.12, PS1 physics space.
    pub normal: [i16; 3],
    pub flags: u16,
    pub flags2: u16,
}

/// A grindable rail: a polyline in render space (Y-up, PS1 units) and its surface (0 concrete, 1 metal, 2 wood).
#[derive(Debug, Clone, PartialEq)]
pub struct P2Rail {
    pub surface: u8,
    pub points: Vec<[f32; 3]>,
}

#[derive(Debug, Clone, Default, PartialEq)]
pub struct P2Level {
    pub vertices: Vec<P2Vertex>,
    pub indices: Vec<u32>,
    pub batches: Vec<P2Batch>,
    pub textures: Vec<P2Texture>,
    pub col: Vec<P2Col>,
    pub rails: Vec<P2Rail>,
    /// Where the skater starts: render space position and the unit facing in the XZ plane. `None`: the engine picks a spot on the floor.
    pub start: Option<([f32; 3], [f32; 2])>,
}

struct W(Vec<u8>);
impl W {
    fn u32(&mut self, v: u32) {
        self.0.extend(v.to_le_bytes());
    }
    fn i32(&mut self, v: i32) {
        self.0.extend(v.to_le_bytes());
    }
    fn f32(&mut self, v: f32) {
        self.0.extend(v.to_le_bytes());
    }
    fn u16(&mut self, v: u16) {
        self.0.extend(v.to_le_bytes());
    }
}

struct R<'a>(&'a [u8], usize);
impl R<'_> {
    fn take(&mut self, n: usize) -> Result<&[u8]> {
        let end = self.1.checked_add(n).filter(|&e| e <= self.0.len());
        let Some(end) = end else { return fmt_err("p2lv: the data ends early") };
        let s = &self.0[self.1..end];
        self.1 = end;
        Ok(s)
    }
    fn u32(&mut self) -> Result<u32> {
        Ok(u32::from_le_bytes(self.take(4)?.try_into().unwrap()))
    }
    fn i32(&mut self) -> Result<i32> {
        Ok(self.u32()? as i32)
    }
    fn f32(&mut self) -> Result<f32> {
        Ok(f32::from_bits(self.u32()?))
    }
    fn u16(&mut self) -> Result<u16> {
        Ok(u16::from_le_bytes(self.take(2)?.try_into().unwrap()))
    }
}

impl P2Level {
    pub fn is_p2lv(data: &[u8]) -> bool {
        data.starts_with(&MAGIC)
    }

    pub fn encode(&self) -> Vec<u8> {
        let mut w = W(Vec::new());
        w.0.extend(MAGIC);
        w.u32(VERSION);
        for n in [self.vertices.len(), self.indices.len(), self.batches.len(), self.textures.len(), self.col.len()] {
            w.u32(n as u32);
        }
        match &self.start {
            Some((p, f)) => {
                w.u32(1);
                for v in p.iter().chain(f.iter()) {
                    w.f32(*v);
                }
            }
            None => {
                w.u32(0);
                for _ in 0..5 {
                    w.f32(0.0);
                }
            }
        }
        for v in &self.vertices {
            for x in v.pos.iter().chain(v.uv.iter()) {
                w.f32(*x);
            }
            w.0.extend(v.rgba);
        }
        for &i in &self.indices {
            w.u32(i);
        }
        for b in &self.batches {
            w.u32(b.first_index);
            w.u32(b.index_count);
            w.i32(b.texture);
            w.u32(b.blend as u32 | (b.tiling as u32) << 8);
        }
        for t in &self.textures {
            w.u32(t.width);
            w.u32(t.height);
            w.0.extend(&t.rgba);
        }
        for c in &self.col {
            for p in &c.v {
                for &x in p {
                    w.i32(x);
                }
            }
            for &n in &c.normal {
                w.u16(n as u16);
            }
            w.u16(c.flags);
            w.u16(c.flags2);
        }
        w.u32(self.rails.len() as u32);
        for r in &self.rails {
            w.u32(r.surface as u32);
            w.u32(r.points.len() as u32);
            for p in &r.points {
                for &x in p {
                    w.f32(x);
                }
            }
        }
        w.0
    }

    pub fn decode(data: &[u8]) -> Result<Self> {
        let mut r = R(data, 0);
        if r.take(4)? != MAGIC {
            return fmt_err("p2lv: bad magic");
        }
        if r.u32()? != VERSION {
            return fmt_err("p2lv: unsupported version");
        }
        let (nv, ni, nb, nt, nc) = (r.u32()? as usize, r.u32()? as usize, r.u32()? as usize, r.u32()? as usize, r.u32()? as usize);
        let has_start = r.u32()? != 0;
        let s = [r.f32()?, r.f32()?, r.f32()?, r.f32()?, r.f32()?];
        // every count is bounded by the bytes that remain, so a corrupt header cannot ask for a huge allocation
        let rest = data.len() - r.1;
        if nv > rest / 24 || ni > rest / 4 || nb > rest / 16 || nt > rest / 8 || nc > rest / 44 {
            return fmt_err("p2lv: a count is larger than the data");
        }
        let mut l = P2Level { start: has_start.then_some(([s[0], s[1], s[2]], [s[3], s[4]])), ..Default::default() };
        for _ in 0..nv {
            let pos = [r.f32()?, r.f32()?, r.f32()?];
            let uv = [r.f32()?, r.f32()?];
            let c = r.take(4)?;
            l.vertices.push(P2Vertex { pos, uv, rgba: [c[0], c[1], c[2], c[3]] });
        }
        for _ in 0..ni {
            let i = r.u32()?;
            if i as usize >= nv {
                return fmt_err("p2lv: an index is out of range");
            }
            l.indices.push(i);
        }
        for _ in 0..nb {
            let (first, count, texture, f) = (r.u32()?, r.u32()?, r.i32()?, r.u32()?);
            if first as usize + count as usize > ni || texture >= nt as i32 {
                return fmt_err("p2lv: a batch is out of range");
            }
            l.batches.push(P2Batch { first_index: first, index_count: count, texture, blend: (f & 0xFF) as u8, tiling: f >> 8 & 1 != 0 });
        }
        for _ in 0..nt {
            let (w, h) = (r.u32()?, r.u32()?);
            let n = (w as usize).checked_mul(h as usize).and_then(|n| n.checked_mul(4));
            let Some(n) = n.filter(|&n| n <= data.len() - r.1) else { return fmt_err("p2lv: a texture is larger than the data") };
            l.textures.push(P2Texture { width: w, height: h, rgba: r.take(n)?.to_vec() });
        }
        for _ in 0..nc {
            let mut v = [[0i32; 3]; 3];
            for p in &mut v {
                for x in p.iter_mut() {
                    *x = r.i32()?;
                }
            }
            let normal = [r.u16()? as i16, r.u16()? as i16, r.u16()? as i16];
            l.col.push(P2Col { v, normal, flags: r.u16()?, flags2: r.u16()? });
        }
        let nr = r.u32()? as usize;
        if nr > (data.len() - r.1) / 8 {
            return fmt_err("p2lv: more rails than the data holds");
        }
        for _ in 0..nr {
            let surface = r.u32()? as u8;
            let np = r.u32()? as usize;
            if np > (data.len() - r.1) / 12 {
                return fmt_err("p2lv: a rail is longer than the data");
            }
            let mut points = Vec::with_capacity(np);
            for _ in 0..np {
                points.push([r.f32()?, r.f32()?, r.f32()?]);
            }
            l.rails.push(P2Rail { surface, points });
        }
        Ok(l)
    }

    /// The render scene the viewer draws.
    pub fn to_scene(&self) -> scene::Scene {
        let mut s = scene::Scene::default();
        let (mut lo, mut hi) = ([f32::MAX; 3], [f32::MIN; 3]);
        for v in &self.vertices {
            for k in 0..3 {
                lo[k] = lo[k].min(v.pos[k]);
                hi[k] = hi[k].max(v.pos[k]);
            }
            s.vertices.push(SceneVertex { pos: v.pos, uv: v.uv, rgba: v.rgba, part: 0 });
        }
        if self.vertices.is_empty() {
            lo = [0.0; 3];
            hi = [0.0; 3];
        }
        s.indices = self.indices.clone();
        s.batches = self.batches.iter().map(|b| Batch { first_index: b.first_index, index_count: b.index_count, texture: b.texture, blend: b.blend, tiling: b.tiling }).collect();
        s.textures = self.textures.iter().map(|t| SceneTexture { width: t.width, height: t.height, rgba: t.rgba.clone() }).collect();
        s.bounds_min = lo;
        s.bounds_max = hi;
        s.objects_drawn = 1;
        s
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn sample() -> P2Level {
        P2Level {
            vertices: vec![
                P2Vertex { pos: [0.0, 0.0, 0.0], uv: [0.0, 0.0], rgba: [128, 128, 128, 255] },
                P2Vertex { pos: [100.0, 0.0, 0.0], uv: [1.0, 0.0], rgba: [128, 128, 128, 255] },
                P2Vertex { pos: [0.0, 0.0, 100.0], uv: [0.0, 1.0], rgba: [128, 128, 128, 255] },
            ],
            indices: vec![0, 1, 2],
            batches: vec![P2Batch { first_index: 0, index_count: 3, texture: 0, blend: 255, tiling: true }],
            textures: vec![P2Texture { width: 2, height: 1, rgba: vec![1, 2, 3, 4, 5, 6, 7, 8] }],
            col: vec![P2Col { v: [[0, 0, 0], [100, 0, 0], [0, 0, 100]], normal: [0, -4096, 0], flags: 3, flags2: 0x20 }],
            rails: vec![P2Rail { surface: 1, points: vec![[0.0, 10.0, 0.0], [50.0, 10.0, 0.0]] }],
            start: Some(([1.0, 2.0, 3.0], [0.0, 1.0])),
        }
    }

    #[test]
    fn round_trips_and_builds_the_scene() {
        let l = sample();
        let bytes = l.encode();
        assert!(P2Level::is_p2lv(&bytes));
        assert_eq!(P2Level::decode(&bytes).unwrap(), l);
        let s = l.to_scene();
        assert_eq!((s.vertices.len(), s.indices.len(), s.batches.len(), s.textures.len()), (3, 3, 1, 1));
        assert_eq!((s.bounds_min, s.bounds_max), ([0.0, 0.0, 0.0], [100.0, 0.0, 100.0]));
        assert!(s.batches[0].tiling);
        assert_eq!(l.rails.len(), 1);
        let none = P2Level { start: None, ..l };
        assert_eq!(P2Level::decode(&none.encode()).unwrap().start, None);
    }

    #[test]
    fn corrupt_data_is_refused_without_a_huge_allocation() {
        let good = sample().encode();
        assert!(P2Level::decode(&good[..good.len() - 1]).is_err());
        assert!(P2Level::decode(b"P2LV").is_err());
        assert!(P2Level::decode(b"XXXX0000").is_err());
        let mut bad = good.clone();
        bad[8..12].copy_from_slice(&0x7FFF_FFFFu32.to_le_bytes());  // a billion vertices
        assert!(P2Level::decode(&bad).is_err());
        let mut idx = good.clone();
        let at = 4 + 4 + 20 + 4 + 20 + 3 * 24;  // the first index
        idx[at..at + 4].copy_from_slice(&9u32.to_le_bytes());
        assert!(P2Level::decode(&idx).is_err());
    }
}
