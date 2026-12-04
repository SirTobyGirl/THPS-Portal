//! Deep `.PSX` (v4) level/model decoder for Milestone 2A, written from the clean-room spec in
//! the clean-room format spec (ADR-013). Decoding is bounds-checked and never panics; spec invariants
//! are reported separately by [`check_invariants`] so real-data deviations are visible, not fatal.
//!
//! Units: object positions Q20.12, model vertices integer units (Q12.4 for animated multi-part
//! files), normals Q4.12, palette entries ABGR1555.

use crate::psx::{self, PsxInfo, PKT_COLLISION_ZONES, PKT_HIER, PKT_RGBS};
use crate::{fmt_err, u16le, u32le, Result};

pub const OBJECT_SIZE: usize = psx::ITEM_SIZE;
const MAX_COUNT: u32 = 1 << 16;
const MAX_FACES: u32 = 1 << 16;
pub const PAL16_RECORD: usize = 36;
pub const PAL256_RECORD: usize = 516;
pub const TEXTURE_HEADER: usize = 20;

#[derive(Debug, Clone, PartialEq, Eq)]
pub struct Object {
    pub flags: u16,
    /// World position, Q20.12.
    pub position: [i32; 3],
    /// Euler angles, 4096 = 360 degrees, applied Y-X-Z.
    pub angles: [i16; 3],
    pub model_index: u16,
    pub sort_bias: [i8; 2],
    /// 0x00BBGGRR, 32 = 1.0x (only active with the tint flag).
    pub tint_rgb: u32,
}

impl Object {
    pub const HIDDEN: u16 = 0x0001;
    pub const MULTIPART: u16 = 0x0002;
    pub const NON_COLLIDABLE: u16 = 0x0020;
    pub const HIDDEN_P2: u16 = 0x0040;
    pub const SKIP_RENDER: u16 = 0x1000;
    pub const NO_FOG: u16 = 0x2000;
    /// Skipped by collision queries.
    pub fn is_collidable(&self) -> bool {
        self.flags & 0x0041 != 0x0041 && self.flags & Self::NON_COLLIDABLE == 0
    }
}

#[derive(Debug, Clone, Copy, PartialEq, Eq, Default)]
pub struct Vec3s {
    pub x: i16,
    pub y: i16,
    pub z: i16,
    pub attr: i16,
}

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub struct FaceTexture {
    /// Index into the file's texture checksum table (`Level::tex_checksums`).
    pub texture_index: u32,
    /// (u, v) per corner; corner 3 is ignored for triangles.
    pub uv: [[u8; 2]; 4],
    /// Raw 0xE2 texture-window word slot (32-byte faces only).
    pub window_slot: Option<u32>,
}

#[derive(Debug, Clone, PartialEq, Eq)]
pub struct Face {
    pub flags: u16,
    pub stride: u16,
    pub verts: [u8; 4],
    /// Flat 0x00BBGGRR, or four `RGBs` table indices when `FLAG_COLOR_TABLE` is set.
    pub color: u32,
    pub normal_index: u16,
    pub surface_flags: u16,
    pub texture: Option<FaceTexture>,
}

impl Face {
    pub const TEXTURED: u16 = 0x0001;
    pub const REFLECT_OR_UV: u16 = 0x0002;
    pub const TRIANGLE: u16 = 0x0010;
    pub const TILING_WINDOW: u16 = 0x0020;
    pub const SEMI_TRANSPARENT: u16 = 0x0040;
    pub const INVISIBLE_RAW: u16 = 0x0080;
    pub const COLOR_TABLE: u16 = 0x0800;

    pub fn is_triangle(&self) -> bool {
        self.flags & Self::TRIANGLE != 0
    }
    /// Collision-only faces are not drawn. Opaque faces store visibility inverted (bit 7 set = hidden).
    pub fn is_drawable(&self) -> bool {
        if self.flags & Self::SEMI_TRANSPARENT != 0 {
            true
        } else {
            self.flags & Self::INVISIBLE_RAW == 0
        }
    }
    /// 2-bit blend mode (0..=3) when semi-transparent.
    pub fn blend_mode(&self) -> Option<u8> {
        (self.flags & Self::SEMI_TRANSPARENT != 0).then_some(((self.flags >> 7) & 3) as u8)
    }
    /// Triangle index lists in draw winding: tris use (0,1,2); quads are Z-strips (0,1,2)+(1,3,2).
    pub fn triangles(&self) -> Vec<[u8; 3]> {
        let v = self.verts;
        if self.is_triangle() {
            vec![[v[0], v[1], v[2]]]
        } else {
            vec![[v[0], v[1], v[2]], [v[1], v[3], v[2]]]
        }
    }
    /// Collision flags (spec 6.2): rejected when `(surface & 3) == 1`.
    pub fn is_collidable(&self) -> bool {
        self.surface_flags & 3 != 1
    }
    pub fn terrain_id(&self) -> u8 {
        ((self.surface_flags >> 9) & 0x0F) as u8
    }
}

#[derive(Debug, Clone, PartialEq, Eq)]
pub struct Model {
    pub offset: u32,
    /// One past the last byte of this model's face stream.
    pub end: u32,
    pub flags: u16,
    /// Q20.12 bounding-sphere radius.
    pub radius: i32,
    /// `[x_max, x_min, y_max, y_min, z_max, z_min]` (stored max-then-min), integer units.
    pub bbox: [i16; 6],
    pub lod_z_max: i16,
    pub next_lod: u16,
    pub vertices: Vec<Vec3s>,
    /// Q4.12 normals (attr unused).
    pub normals: Vec<Vec3s>,
    pub faces: Vec<Face>,
}

#[derive(Debug, Clone, PartialEq, Eq)]
pub struct Palette {
    pub checksum: u32,
    /// Raw ABGR1555 entries as stored on disk.
    pub entries: Vec<u16>,
}

#[derive(Debug, Clone, PartialEq, Eq)]
pub struct Texture {
    pub flags: u32,
    pub num_colors: u32,
    pub palette_checksum: u32,
    pub checksum_slot: u32,
    pub width: u16,
    pub height: u16,
    /// One palette index per pixel, row 0 = top, `width * height` bytes.
    pub indices: Vec<u8>,
}

#[derive(Debug, Clone, PartialEq, Eq)]
pub struct ZoneGrid {
    /// Q20.12 world bounds.
    pub x_min: i32,
    pub z_min: i32,
    pub x_max: i32,
    pub z_max: i32,
    pub width: i16,
    pub height: i16,
    /// `width * height` cells (Z outer, X inner), each a list of object indices.
    pub cells: Vec<Vec<u32>>,
}

impl ZoneGrid {
    /// Square cell size (Q20.12) shared by X and Z.
    pub fn cell_size(&self) -> i32 {
        (self.x_max - self.x_min) / self.width.max(1) as i32
    }
}

#[derive(Debug, Clone, PartialEq, Eq)]
pub struct Level {
    pub info: PsxInfo,
    pub objects: Vec<Object>,
    pub models: Vec<Model>,
    pub model_checksums: Vec<u32>,
    pub tex_checksums: Vec<u32>,
    pub pal16: Vec<Palette>,
    pub pal256: Vec<Palette>,
    pub textures: Vec<Texture>,
    /// `RGBs` Gouraud table, entries 0x00BBGGRR.
    pub rgbs: Vec<u32>,
    /// Per-model parent indices (`parent[root] == root`); empty when no HIER packet.
    pub hier: Vec<u16>,
    pub zone_grid: Option<ZoneGrid>,
}

/// Textures and palettes gathered from several loaded files (e.g. `skware.psx` + `skware_l.psx`),
/// keyed by checksum. Faces reference `Level::tex_checksums[texture_index]`, which resolves here.
#[derive(Debug, Default)]
pub struct TexturePool {
    /// texture checksum -> (texture, palette checksum source index)
    textures: std::collections::HashMap<u32, Texture>,
    pal16: std::collections::HashMap<u32, Palette>,
    pal256: std::collections::HashMap<u32, Palette>,
}

impl TexturePool {
    pub fn new() -> Self {
        Self::default()
    }
    /// Adds every texture/palette of `l`. Later files do not replace earlier entries.
    pub fn add(&mut self, l: &Level) {
        for t in &l.textures {
            if let Some(&sum) = l.tex_checksums.get(t.checksum_slot as usize) {
                self.textures.entry(sum).or_insert_with(|| t.clone());
            }
        }
        for p in &l.pal16 {
            self.pal16.entry(p.checksum).or_insert_with(|| p.clone());
        }
        for p in &l.pal256 {
            self.pal256.entry(p.checksum).or_insert_with(|| p.clone());
        }
    }
    pub fn texture_by_checksum(&self, sum: u32) -> Option<&Texture> {
        self.textures.get(&sum)
    }
    pub fn palette_for(&self, t: &Texture) -> Option<&Palette> {
        let m = if t.num_colors == 16 { &self.pal16 } else { &self.pal256 };
        m.get(&t.palette_checksum)
    }
    /// Resolves a face's `texture_index` within `level` to its texture and palette.
    pub fn resolve(&self, level: &Level, texture_index: u32) -> Option<(&Texture, &Palette)> {
        let sum = *level.tex_checksums.get(texture_index as usize)?;
        let t = self.texture_by_checksum(sum)?;
        Some((t, self.palette_for(t)?))
    }
    pub fn texture_count(&self) -> usize {
        self.textures.len()
    }
}

impl Level {
    pub const OBJ_HIDDEN: u16 = Object::HIDDEN;
    pub const OBJ_SKIP_RENDER: u16 = Object::SKIP_RENDER;
    pub const OBJ_MULTIPART: u16 = Object::MULTIPART;
    pub fn texture_for_slot(&self, slot: u32) -> Option<&Texture> {
        self.textures.iter().find(|t| t.checksum_slot == slot)
    }
    /// Palette matching a texture's checksum in this file (shared-library palettes live elsewhere).
    pub fn palette_for(&self, t: &Texture) -> Option<&Palette> {
        let list = if t.num_colors == 16 { &self.pal16 } else { &self.pal256 };
        list.iter().find(|p| p.checksum == t.palette_checksum)
    }
}

/// Little-endian cursor with bounds-checked reads.
struct Cur<'a> {
    b: &'a [u8],
    p: usize,
}
impl<'a> Cur<'a> {
    fn at(b: &'a [u8], p: usize) -> Self {
        Cur { b, p }
    }
    fn u16(&mut self) -> Result<u16> {
        let v = u16le(self.b, self.p).ok_or_else(|| crate::Error::Format("level: truncated".into()))?;
        self.p += 2;
        Ok(v)
    }
    fn u32(&mut self) -> Result<u32> {
        let v = u32le(self.b, self.p).ok_or_else(|| crate::Error::Format("level: truncated".into()))?;
        self.p += 4;
        Ok(v)
    }
    fn i16(&mut self) -> Result<i16> {
        Ok(self.u16()? as i16)
    }
    fn i32(&mut self) -> Result<i32> {
        Ok(self.u32()? as i32)
    }
    fn u8(&mut self) -> Result<u8> {
        let v = *self.b.get(self.p).ok_or_else(|| crate::Error::Format("level: truncated".into()))?;
        self.p += 1;
        Ok(v)
    }
    fn bytes(&mut self, n: usize) -> Result<&'a [u8]> {
        let end = self.p.checked_add(n).filter(|&e| e <= self.b.len());
        match end {
            Some(e) => {
                let s = &self.b[self.p..e];
                self.p = e;
                Ok(s)
            }
            None => fmt_err("level: truncated"),
        }
    }
    fn count(&mut self, what: &str) -> Result<usize> {
        let n = self.u32()?;
        if n > MAX_COUNT {
            return fmt_err(format!("level: {what} count {n} out of range"));
        }
        Ok(n as usize)
    }
}

fn decode_object(b: &[u8], i: usize) -> Result<Object> {
    let mut c = Cur::at(b, 12 + i * OBJECT_SIZE);
    let flags = c.u16()?;
    let _stamp = c.u16()?;
    let position = [c.i32()?, c.i32()?, c.i32()?];
    let angles = [c.i16()?, c.i16()?, c.i16()?];
    let model_index = c.u16()?;
    let sort_bias = [c.u8()? as i8, { c.u8()?; c.u8()? as i8 }];
    c.u8()?; // region slot
    c.u32()?; // next link
    let tint_rgb = c.u32()?;
    Ok(Object { flags, position, angles, model_index, sort_bias, tint_rgb })
}

fn decode_model(b: &[u8], offset: u32) -> Result<Model> {
    let mut c = Cur::at(b, offset as usize);
    let flags = c.u16()?;
    let vc = c.u16()? as usize;
    let nc = c.u16()? as usize;
    let fc = c.u16()? as u32;
    let radius = c.i32()?;
    let mut bbox = [0i16; 6];
    for v in bbox.iter_mut() {
        *v = c.i16()?;
    }
    let lod_z_max = c.i16()?;
    let next_lod = c.u16()?;
    if fc > MAX_FACES {
        return fmt_err("level: face count out of range");
    }
    let mut vec3 = |n: usize| -> Result<Vec<Vec3s>> {
        let mut v = Vec::with_capacity(n);
        for _ in 0..n {
            v.push(Vec3s { x: c.i16()?, y: c.i16()?, z: c.i16()?, attr: c.i16()? });
        }
        Ok(v)
    };
    let vertices = vec3(vc)?;
    let normals = vec3(nc)?;
    let mut faces = Vec::with_capacity(fc as usize);
    for _ in 0..fc {
        let start = c.p;
        let flags = c.u16()?;
        let stride = c.u16()? & 0xFFFC;
        if !(16..=64).contains(&stride) {
            return fmt_err(format!("level: face stride {stride} out of range"));
        }
        let rec = c.bytes(stride as usize - 4)?;
        let mut r = Cur::at(rec, 0);
        let verts = [r.u8()?, r.u8()?, r.u8()?, r.u8()?];
        let color = r.u32()?;
        let normal_index = r.u16()?;
        let surface_flags = r.u16()?;
        let texture = if stride >= 28 && flags & 3 == 3 {
            let texture_index = r.u32()?;
            let mut uv = [[0u8; 2]; 4];
            for p in uv.iter_mut() {
                *p = [r.u8()?, r.u8()?];
            }
            let window_slot = if stride >= 32 { Some(r.u32()?) } else { None };
            Some(FaceTexture { texture_index, uv, window_slot })
        } else {
            None
        };
        debug_assert_eq!(c.p - start, stride as usize);
        faces.push(Face { flags, stride, verts, color, normal_index, surface_flags, texture });
    }
    Ok(Model { offset, end: c.p as u32, flags, radius, bbox, lod_z_max, next_lod, vertices, normals, faces })
}

fn decode_zone_grid(payload: &[u8]) -> Result<ZoneGrid> {
    let mut c = Cur::at(payload, 0);
    let (x_min, z_min, x_max, z_max) = (c.i32()?, c.i32()?, c.i32()?, c.i32()?);
    let (width, height) = (c.i16()?, c.i16()?);
    if !(1..=64).contains(&width) || !(1..=64).contains(&height) {
        return fmt_err("level: zone grid dimensions out of range");
    }
    let mut cells = Vec::with_capacity(width as usize * height as usize);
    for _ in 0..width as usize * height as usize {
        c.u32()?;
        c.u32()?;
        let n = c.count("zone cell item")?;
        let mut items = Vec::with_capacity(n);
        for _ in 0..n {
            items.push(c.u32()?);
        }
        if c.u32()? != 0 {
            return fmt_err("level: zone cell missing 0 terminator");
        }
        cells.push(items);
    }
    Ok(ZoneGrid { x_min, z_min, x_max, z_max, width, height, cells })
}

fn decode_palettes(c: &mut Cur, record: usize, entries: usize) -> Result<Vec<Palette>> {
    let n = c.count("palette")?;
    let mut out = Vec::with_capacity(n);
    for _ in 0..n {
        let rec = c.bytes(record)?;
        let mut r = Cur::at(rec, 0);
        let checksum = r.u32()?;
        let entries = (0..entries).map(|_| r.u16()).collect::<Result<Vec<_>>>()?;
        out.push(Palette { checksum, entries });
    }
    Ok(out)
}

fn decode_texture(b: &[u8], off: usize) -> Result<Texture> {
    let mut c = Cur::at(b, off);
    let flags = c.u32()?;
    let num_colors = c.u32()?;
    let palette_checksum = c.u32()?;
    let checksum_slot = c.u32()?;
    let width = c.u16()?;
    let height = c.u16()?;
    if width == 0 || height == 0 || width > 1024 || height > 1024 {
        return fmt_err("level: texture dimensions out of range");
    }
    let (w, h) = (width as usize, height as usize);
    let mut indices = Vec::with_capacity(w * h);
    match num_colors {
        16 => {
            let stride = w.div_ceil(4) * 4 / 2;
            for _ in 0..h {
                let row = c.bytes(stride)?;
                for x in 0..w {
                    let byte = row[x / 2];
                    indices.push(if x % 2 == 0 { byte & 0x0F } else { byte >> 4 });
                }
            }
        }
        256 => {
            let stride = (w + 1) & !1;
            for _ in 0..h {
                let row = c.bytes(stride)?;
                indices.extend_from_slice(&row[..w]);
            }
        }
        n => return fmt_err(format!("level: unsupported texture colour count {n}")),
    }
    Ok(Texture { flags, num_colors, palette_checksum, checksum_slot, width, height, indices })
}

pub fn decode(b: &[u8]) -> Result<Level> {
    let info = psx::parse(b)?;
    if info.is_dreamcast() {
        return Err(crate::Error::Unsupported("level: Dreamcast PSX v6".into()));
    }
    let objects = (0..info.num_objects as usize).map(|i| decode_object(b, i)).collect::<Result<Vec<_>>>()?;
    let models = info.model_offsets.iter().map(|&o| decode_model(b, o)).collect::<Result<Vec<_>>>()?;

    let (mut rgbs, mut hier, mut zone_grid) = (Vec::new(), Vec::new(), None);
    for p in &info.packets {
        let payload = &b[p.start as usize..(p.start + p.size) as usize];
        match p.kind {
            PKT_RGBS => rgbs = payload.as_chunks::<4>().0.iter().map(|c| u32::from_le_bytes([c[0], c[1], c[2], c[3]])).collect(),
            PKT_HIER => hier = payload.as_chunks::<2>().0.iter().map(|c| u16::from_le_bytes([c[0], c[1]])).collect(),
            PKT_COLLISION_ZONES => zone_grid = Some(decode_zone_grid(payload)?),
            _ => {}
        }
    }

    let mut c = Cur::at(b, info.terminator_off as usize + 4);
    let model_checksums = (0..models.len()).map(|_| c.u32()).collect::<Result<Vec<_>>>()?;
    let n = c.count("texture checksum")?;
    let tex_checksums = (0..n).map(|_| c.u32()).collect::<Result<Vec<_>>>()?;
    let pal16 = decode_palettes(&mut c, PAL16_RECORD, 16)?;
    let pal256 = decode_palettes(&mut c, PAL256_RECORD, 256)?;
    let nt = c.count("texture")?;
    let tex_offsets = (0..nt).map(|_| c.u32()).collect::<Result<Vec<_>>>()?;
    let textures = tex_offsets.iter().map(|&o| decode_texture(b, o as usize)).collect::<Result<Vec<_>>>()?;

    Ok(Level { info, objects, models, model_checksums, tex_checksums, pal16, pal256, textures, rgbs, hier, zone_grid })
}

/// Applies the mandatory load-time palette fix-up (spec 4.4): the first pure-magenta entry becomes
/// 0x0000 (cut-out) and every entry after it (and every opaque-black entry) gets STP set; if the
/// palette has no magenta, STP is set on every entry.
pub fn fixup_palette(entries: &[u16]) -> Vec<u16> {
    let mut out = entries.to_vec();
    let mut saw_magenta = false;
    for e in out.iter_mut() {
        if *e & 0x7FFF == 0x7C1F {
            *e = 0;
            saw_magenta = true;
        } else if saw_magenta || *e == 0 {
            *e |= 0x8000;
        }
    }
    if !saw_magenta {
        for e in out.iter_mut() {
            *e |= 0x8000;
        }
    }
    out
}

/// Expands a fixed-up ABGR1555 word to RGBA8. Alpha encodes the PS1 transparency rules:
/// 0 = discard (word 0x0000), 255 = STP clear (always opaque), 128 = STP set (blends only on
/// semi-transparent faces, otherwise drawn opaque).
pub fn texel_rgba(c: u16) -> [u8; 4] {
    if c == 0 {
        return [0, 0, 0, 0];
    }
    let e = |v: u16| ((v & 31) as u32 * 255 / 31) as u8;
    [e(c), e(c >> 5), e(c >> 10), if c & 0x8000 != 0 { 128 } else { 255 }]
}

/// Decodes a texture to RGBA8 (row-major, top row first) using `palette` (raw on-disk entries).
pub fn texture_rgba(t: &Texture, palette: &Palette) -> Vec<u8> {
    let fixed = fixup_palette(&palette.entries);
    let mut out = Vec::with_capacity(t.indices.len() * 4);
    for &i in &t.indices {
        let c = fixed.get(i as usize).copied().unwrap_or(0);
        out.extend_from_slice(&texel_rgba(c));
    }
    out
}

/// Reports violations of the spec's verification invariants (section 8). Empty = fully consistent.
pub fn check_invariants(b: &[u8], l: &Level) -> Vec<String> {
    let mut v = Vec::new();
    let mc = l.models.len() as u32;
    if !l.info.packets_off.is_multiple_of(4) {
        v.push("packets_offset not 4-aligned".into());
    }
    for (i, o) in l.objects.iter().enumerate() {
        if o.model_index as u32 >= mc {
            v.push(format!("object {i}: model_index {} >= model_count {mc}", o.model_index));
        }
    }
    let first = 16 + OBJECT_SIZE * l.objects.len() + 4 * l.models.len();
    let mut prev_end = first as u32;
    for (m, md) in l.models.iter().enumerate() {
        if md.offset % 4 != 0 {
            v.push(format!("model {m}: offset not 4-aligned"));
        }
        if md.offset < prev_end {
            v.push(format!("model {m}: offset {} overlaps/precedes previous end {prev_end}", md.offset));
        } else if m > 0 && md.offset != prev_end {
            v.push(format!("model {m}: gap of {} bytes after previous model", md.offset - prev_end));
        }
        prev_end = md.end;
        if md.vertices.len() > 256 {
            v.push(format!("model {m}: {} vertices > 256", md.vertices.len()));
        }
        if md.end > l.info.packets_off {
            v.push(format!("model {m}: ends past packets_offset"));
        }
        let bb = md.bbox;
        if !(bb[1] <= bb[0] && bb[3] <= bb[2] && bb[5] <= bb[4]) {
            v.push(format!("model {m}: bbox min/max ordering violated {bb:?}"));
        }
        if md.next_lod != 0xFFFF && md.next_lod as u32 >= mc {
            v.push(format!("model {m}: next_lod {} out of range", md.next_lod));
        }
        for (f, face) in md.faces.iter().enumerate() {
            let textured = face.flags & 3 == 3;
            // Per-vertex-lit faces (both lighting bits) carry 8 extra zeroed bytes on disk (observed on
            // the animated multi-part files; not in the spec): strides 36 / 40.
            let lit_pad = if face.flags & 0x000C == 0x000C { 8 } else { 0 };
            let want = lit_pad
                + match (textured, face.flags & Face::TILING_WINDOW != 0) {
                    (false, _) => 16,
                    (true, false) => 28,
                    (true, true) => 32,
                };
            if face.flags & 3 != 2 && face.stride != want {
                v.push(format!("model {m} face {f}: stride {} != {want} for flags {:#x}", face.stride, face.flags));
            }
            let nv = if face.is_triangle() { 3 } else { 4 };
            if face.verts[..nv].iter().any(|&i| i as usize >= md.vertices.len()) {
                v.push(format!("model {m} face {f}: vertex index out of range"));
            }
            if !md.normals.is_empty() && face.normal_index as usize >= md.normals.len() {
                v.push(format!("model {m} face {f}: normal_index out of range"));
            }
            if let Some(t) = &face.texture {
                if t.texture_index as usize >= l.tex_checksums.len() {
                    v.push(format!("model {m} face {f}: texture_index {} >= {}", t.texture_index, l.tex_checksums.len()));
                }
            }
            if face.flags & Face::COLOR_TABLE != 0 && face.color.to_le_bytes()[..nv].iter().any(|&i| i as usize >= l.rgbs.len()) {
                v.push(format!("model {m} face {f}: RGBs index out of range"));
            }
        }
    }
    for p in &l.info.packets {
        if p.size % 4 != 0 {
            v.push(format!("packet {:#x}: payload size {} not multiple of 4", p.kind, p.size));
        }
    }
    if !l.hier.is_empty() {
        // Observed: entries = bones/parts, which can exceed the model count (skater 20 vs 19 models,
        // vehicles 6 vs 5). Vehicle (0x2A) files are all self-parented; skaters (0x2C) are rooted at 0.
        if l.hier.len() < l.models.len() {
            v.push("HIER: fewer entries than models".into());
        }
        if l.hier.iter().any(|&p| p as usize >= l.hier.len()) {
            v.push("HIER: parent index out of range".into());
        }
        if !l.hier.iter().enumerate().any(|(i, &p)| p as usize == i) {
            v.push("HIER: no root entry (parent == self)".into());
        }
    }
    if l.rgbs.len() > 256 {
        v.push("RGBs: more than 256 entries".into());
    }
    if let Some(z) = &l.zone_grid {
        if !(1..=20).contains(&z.width) || !(1..=20).contains(&z.height) {
            v.push("zone grid dims outside 1..=20".into());
        }
        if z.x_min >= z.x_max || z.z_min >= z.z_max {
            v.push("zone grid bounds not min<max".into());
        }
        if z.cells.iter().flatten().any(|&i| i as usize >= l.objects.len()) {
            v.push("zone grid: object index out of range".into());
        }
    }
    for (i, t) in l.textures.iter().enumerate() {
        if t.checksum_slot as usize >= l.tex_checksums.len() {
            v.push(format!("texture {i}: checksum_slot out of range"));
        }
        if l.palette_for(t).is_none() {
            v.push(format!("texture {i}: palette {:#010x} not found locally", t.palette_checksum));
        }
    }
    if b.len() < 16 {
        v.push("file shorter than 16 bytes".into());
    }
    v
}

/// Synthetic fixture: 1 object, 1 model (3 verts, 2 normals, 1 textured triangle + 1 untextured quad),
/// `RGBs`, `HIER` and `0x0A` packets, one 4bpp texture + palette. Contains no game data.
pub fn build_synthetic() -> Vec<u8> {
    let mut f = Vec::new();
    let w16 = |f: &mut Vec<u8>, v: u16| f.extend_from_slice(&v.to_le_bytes());
    let w32 = |f: &mut Vec<u8>, v: u32| f.extend_from_slice(&v.to_le_bytes());
    // Header + 1 object.
    w32(&mut f, 0x0002_0004);
    w32(&mut f, 0); // packets_off patched later
    w32(&mut f, 1);
    w16(&mut f, 0); // flags
    w16(&mut f, 0);
    for p in [4096i32 * 10, -4096 * 2, 4096 * 3] {
        w32(&mut f, p as u32);
    }
    for a in [0i16, 1024, 0] {
        w16(&mut f, a as u16);
    }
    w16(&mut f, 0); // model_index
    f.extend_from_slice(&[0, 0, 0, 0]); // biases/unused/region
    w32(&mut f, 0); // next link
    w32(&mut f, 0x0000_2020); // tint
    // Models: count + offsets.
    w32(&mut f, 1);
    let model_off = f.len() as u32 + 4;
    w32(&mut f, model_off);
    // Model header.
    w16(&mut f, 0);
    w16(&mut f, 3); // verts
    w16(&mut f, 2); // normals
    w16(&mut f, 2); // faces
    w32(&mut f, 100 << 12);
    for v in [10i16, -10, 5, -5, 10, -10] {
        w16(&mut f, v as u16); // bbox: x_max,x_min,y_max,y_min,z_max,z_min
    }
    w16(&mut f, 0xFFFF); // lod_z_max = -1
    w16(&mut f, 0xFFFF); // next_lod
    for (x, y, z) in [(0i16, 0i16, 0i16), (8, 0, 0), (0, 0, 8)] {
        for v in [x, y, z, 0] {
            w16(&mut f, v as u16);
        }
    }
    for (x, y, z) in [(0i16, -4096i16, 0i16), (0, 4096, 0)] {
        for v in [x, y, z, 0] {
            w16(&mut f, v as u16);
        }
    }
    // Face 0: textured triangle, 28 bytes. flags: textured|uv|tri = 0x13.
    w16(&mut f, 0x0013);
    w16(&mut f, 28);
    f.extend_from_slice(&[0, 1, 2, 0]);
    w32(&mut f, 0x0080_8080);
    w16(&mut f, 0);
    w16(&mut f, 0x0000);
    w32(&mut f, 0); // texture_index
    f.extend_from_slice(&[0, 0, 7, 0, 0, 7, 0, 0]);
    // Face 1: untextured quad, 16 bytes, collision-only (opaque, raw bit7 set).
    w16(&mut f, 0x0080);
    w16(&mut f, 16);
    f.extend_from_slice(&[0, 1, 2, 2]);
    w32(&mut f, 0);
    w16(&mut f, 1);
    w16(&mut f, 0x0002);
    let packets_off = f.len() as u32;
    f[4..8].copy_from_slice(&packets_off.to_le_bytes());
    // Packets.
    let pk = |f: &mut Vec<u8>, id: u32, payload: &[u8]| {
        w32(f, id);
        w32(f, payload.len() as u32);
        f.extend_from_slice(payload);
    };
    pk(&mut f, psx::PKT_RGBS, &[1, 2, 3, 0, 4, 5, 6, 0]);
    pk(&mut f, psx::PKT_HIER, &[0, 0, 0, 0]);
    let mut zg = Vec::new();
    for v in [0i32, 0, 4096 * 100, 4096 * 100] {
        zg.extend_from_slice(&v.to_le_bytes());
    }
    zg.extend_from_slice(&1i16.to_le_bytes());
    zg.extend_from_slice(&1i16.to_le_bytes());
    for v in [0u32, 0, 1, 0, 0] {
        zg.extend_from_slice(&v.to_le_bytes()); // unused, unused, count=1, object 0, terminator
    }
    pk(&mut f, psx::PKT_COLLISION_ZONES, &zg);
    w32(&mut f, psx::PACKET_END);
    // Post tables.
    w32(&mut f, 0xAAAA_0001); // model checksum
    w32(&mut f, 1);
    w32(&mut f, 0xBBBB_0001); // tex checksum
    w32(&mut f, 1); // pal16 count
    w32(&mut f, 0xCCCC_0001);
    for i in 0..16u16 {
        w16(&mut f, if i == 5 { 0x7C1F } else { 0x0421 * (i + 1) });
    }
    w32(&mut f, 0); // pal256 count
    w32(&mut f, 1); // texture count
    let tex_off = f.len() as u32 + 4;
    w32(&mut f, tex_off);
    w32(&mut f, 0); // flags
    w32(&mut f, 16);
    w32(&mut f, 0xCCCC_0001);
    w32(&mut f, 0); // slot
    w16(&mut f, 8);
    w16(&mut f, 2);
    // 8x2 4bpp: row stride = ((8+3)&~3)/2 = 4 bytes; low nibble = left pixel.
    f.extend_from_slice(&[0x10, 0x32, 0x54, 0x76]);
    f.extend_from_slice(&[0x98, 0xBA, 0xDC, 0xFE]);
    f
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn decodes_synthetic_level() {
        let b = build_synthetic();
        let l = decode(&b).unwrap();
        assert_eq!(l.objects.len(), 1);
        assert_eq!(l.objects[0].position, [40960, -8192, 12288]);
        assert_eq!(l.objects[0].angles, [0, 1024, 0]);
        assert!(l.objects[0].is_collidable());
        let m = &l.models[0];
        assert_eq!((m.vertices.len(), m.normals.len(), m.faces.len()), (3, 2, 2));
        assert_eq!(m.bbox, [10, -10, 5, -5, 10, -10]);
        assert_eq!(m.lod_z_max, -1);
        assert_eq!(m.vertices[1].x, 8);
        assert_eq!(m.normals[0].y, -4096);
        let f0 = &m.faces[0];
        assert!(f0.is_triangle() && f0.is_drawable());
        let t = f0.texture.as_ref().unwrap();
        assert_eq!((t.texture_index, t.uv[1], t.window_slot), (0, [7, 0], None));
        assert_eq!(f0.triangles(), vec![[0, 1, 2]]);
        let f1 = &m.faces[1];
        assert!(!f1.is_drawable(), "opaque face with raw bit 7 set is collision-only");
        assert_eq!(f1.triangles(), vec![[0, 1, 2], [1, 2, 2]]);
        assert_eq!(f1.surface_flags & 3, 2);
        assert!(f1.is_collidable());
        assert_eq!(l.rgbs, vec![0x0003_0201, 0x0006_0504]);
        assert_eq!(l.hier, vec![0, 0]);
        let z = l.zone_grid.as_ref().unwrap();
        assert_eq!((z.width, z.height, z.cell_size()), (1, 1, 4096 * 100));
        assert_eq!(z.cells, vec![vec![0u32]]);
        assert_eq!(l.model_checksums, vec![0xAAAA_0001]);
        assert_eq!(l.pal16.len(), 1);
        assert!(l.pal256.is_empty());
        let tex = &l.textures[0];
        assert_eq!((tex.width, tex.height), (8, 2));
        assert_eq!(&tex.indices[..8], &[0, 1, 2, 3, 4, 5, 6, 7]);
        assert_eq!(&tex.indices[8..], &[8, 9, 10, 11, 12, 13, 14, 15]);
        assert!(l.palette_for(tex).is_some());
        assert_eq!(check_invariants(&b, &l), Vec::<String>::new());
    }

    #[test]
    fn palette_fixup_and_rgba() {
        // magenta at index 1: [black(opaque)->STP, magenta->0, later->STP]
        let fixed = fixup_palette(&[0x0000, 0x7C1F, 0x0421, 0x8421]);
        assert_eq!(fixed[0], 0x8000);
        assert_eq!(fixed[1], 0x0000);
        assert_eq!(fixed[2], 0x0421 | 0x8000);
        // No magenta: every entry gets STP.
        let all = fixup_palette(&[0x0001, 0x0002]);
        assert!(all.iter().all(|e| e & 0x8000 != 0));
        assert_eq!(texel_rgba(0), [0, 0, 0, 0]);
        assert_eq!(texel_rgba(0x001F), [255, 0, 0, 255]);
        assert_eq!(texel_rgba(0x801F)[3], 128);
        assert_eq!(texel_rgba(0x7C00 | 0x8000)[..3], [0, 0, 255]);
    }

    #[test]
    fn texture_to_rgba_uses_fixed_palette() {
        let b = build_synthetic();
        let l = decode(&b).unwrap();
        let t = &l.textures[0];
        let rgba = texture_rgba(t, l.palette_for(t).unwrap());
        assert_eq!(rgba.len(), 8 * 2 * 4);
        assert_eq!(rgba[5 * 4 + 3], 0, "palette index 5 is magenta -> transparent");
        assert_eq!(rgba[3], 255, "entries before the first magenta keep STP clear");
        assert_eq!(rgba[6 * 4 + 3], 128, "entries after the first magenta get STP set");
    }

    #[test]
    fn never_panics_on_truncation_or_mutation() {
        let b = build_synthetic();
        for n in 0..b.len() {
            let _ = decode(&b[..n]);
        }
        let mut s = 0x1234_5678u64;
        for _ in 0..30_000 {
            let mut c = b.clone();
            for _ in 0..1 + (s % 4) {
                s = s.wrapping_mul(6364136223846793005).wrapping_add(1442695040888963407);
                let i = (s >> 33) as usize % c.len();
                s = s.wrapping_mul(6364136223846793005).wrapping_add(1442695040888963407);
                c[i] = (s >> 40) as u8;
            }
            if let Ok(l) = decode(&c) {
                let _ = check_invariants(&c, &l);
            }
        }
    }

    #[test]
    fn pool_resolves_across_files() {
        let b = build_synthetic();
        let tex_file = decode(&b).unwrap();
        // A second level file that only references the texture checksum, with no textures of its own.
        let mut user = tex_file.clone();
        user.textures.clear();
        user.pal16.clear();
        let mut pool = TexturePool::new();
        assert!(pool.resolve(&user, 0).is_none());
        pool.add(&tex_file);
        let (t, p) = pool.resolve(&user, 0).unwrap();
        assert_eq!((t.width, p.checksum), (8, 0xCCCC_0001));
        assert!(pool.resolve(&user, 5).is_none());
        assert_eq!(pool.texture_count(), 1);
    }

    #[test]
    fn rejects_dreamcast_and_bad_counts() {
        let mut b = build_synthetic();
        b[0] = 6;
        assert!(decode(&b).is_err());
    }
}
