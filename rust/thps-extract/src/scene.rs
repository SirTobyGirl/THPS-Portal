//! Render-ready scene built from decoded PSX levels (Milestone 2A viewer).
//!
//! Static object instances are baked into world space, converted from the PS1 convention
//! (+Y down) to Y-up by negating Y (winding is kept: front faces are **clockwise** in Y-up
//! screen space, i.e. use `glFrontFace(GL_CW)`). Faces become triangles (quads: `(0,1,2)+(1,3,2)`),
//! UVs are normalised by texture size (texel coordinates, no half-texel offset), and textures are
//! expanded to RGBA8 with the PS1 transparency encoding of [`crate::level::texel_rgba`].

use crate::level::{self, Face, Level, TexturePool};
use std::collections::HashMap;

pub const BLEND_OPAQUE: u8 = 255;

#[derive(Debug, Clone, Copy, PartialEq)]
pub struct SceneVertex {
    pub pos: [f32; 3],
    pub uv: [f32; 2],
    /// Vertex colour bytes. Textured: 128 = 1.0x. Untextured: 255 = 1.0.
    pub rgba: [u8; 4],
    /// Owning bone for character meshes (positions are then bone-local, PS1 space, +Y down); 0 for levels.
    pub part: u16,
}

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub struct Batch {
    pub first_index: u32,
    pub index_count: u32,
    /// Index into `Scene::textures`, or -1 when untextured.
    pub texture: i32,
    /// `BLEND_OPAQUE` or the PS1 semi-transparency mode 0..=3.
    pub blend: u8,
    /// UVs wrap modulo the texture size (texture-window faces).
    pub tiling: bool,
}

#[derive(Debug, Clone, PartialEq, Eq)]
pub struct SceneTexture {
    pub width: u32,
    pub height: u32,
    pub rgba: Vec<u8>,
}

#[derive(Debug, Default)]
pub struct Scene {
    pub vertices: Vec<SceneVertex>,
    pub indices: Vec<u32>,
    pub batches: Vec<Batch>,
    pub textures: Vec<SceneTexture>,
    pub bounds_min: [f32; 3],
    pub bounds_max: [f32; 3],
    pub objects_drawn: u32,
    /// Owners of the level vertices (`SceneVertex::part` = index + 1): `(0, model checksum)` for geometry
    /// objects, `(1, .TRG node)` for placed props.
    pub owners: Vec<(u32, u32)>,
    /// `.TRG`-placed props that emitted geometry.
    pub props_drawn: u32,
    pub unresolved_faces: u32,
}

/// Rotation matrix for object Euler angles (4096 = 360 degrees), order Y-X-Z, PS1 (+Y down) space.
pub fn rotation_yxz(angles: [i16; 3]) -> [[f32; 3]; 3] {
    let a = |v: i16| (v as f32) * std::f32::consts::TAU / 4096.0;
    let (rx, ry, rz) = (a(angles[0]), a(angles[1]), a(angles[2]));
    let (sx, cx) = rx.sin_cos();
    let (sy, cy) = ry.sin_cos();
    let (sz, cz) = rz.sin_cos();
    [
        [cy * cz + sy * sx * sz, sy * sx * cz - cy * sz, sy * cx],
        [cx * sz, cx * cz, -sx],
        [cy * sx * sz - sy * cz, cy * sx * cz + sy * sz, cy * cx],
    ]
}

fn face_colors(f: &Face, rgbs: &[u32], textured: bool, n: usize) -> [[u8; 4]; 4] {
    let _ = textured;
    let mut out = [[255u8; 4]; 4];
    if f.flags & Face::COLOR_TABLE != 0 {
        for (i, o) in out.iter_mut().enumerate().take(n) {
            let idx = f.color.to_le_bytes()[i] as usize;
            let c = rgbs.get(idx).copied().unwrap_or(0x0080_8080).to_le_bytes();
            *o = [c[0], c[1], c[2], 255];
        }
    } else {
        let c = f.color.to_le_bytes();
        for o in out.iter_mut() {
            *o = [c[0], c[1], c[2], 255];
        }
    }
    out
}

/// A `PlatformProp` placed from the `.TRG` (model from a library level such as `skware_o.psx`).
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub struct PropPlacement {
    /// The `.TRG` node the prop came from (its owner key in `Scene::owners`).
    pub node: u32,
    /// Index into the `library` slice passed to [`build_scene_with_props`].
    pub library_index: usize,
    pub model_index: usize,
    /// Integer world units (PS1 space, +Y down).
    pub pos: [i32; 3],
    pub angles: [i16; 3],
}

struct Tri {
    key: (u8, i32, bool),
    v: [SceneVertex; 3],
}

struct Builder {
    pool: TexturePool,
    scene: Scene,
    tex_map: HashMap<u32, i32>,
    tris: Vec<Tri>,
    /// Owner stamped into the vertices of the model being emitted (index into `scene.owners` + 1, 0 = none).
    cur_owner: u16,
}

impl Builder {
    /// Starts a new owner: every vertex emitted until the next call carries its index + 1 in `part`, so the
    /// engine can hide, show or move an object's triangles at run time. Past 65534 owners the rest get 0.
    fn set_owner(&mut self, kind: u32, key: u32) {
        self.cur_owner = if self.scene.owners.len() < 65534 {
            self.scene.owners.push((kind, key));
            self.scene.owners.len() as u16
        } else {
            0
        };
    }

    /// Bakes one model instance into world space. Returns whether any face was emitted.
    fn emit_model(&mut self, lvl: &Level, model: &level::Model, r: [[f32; 3]; 3], t: [f32; 3]) -> bool {
        self.emit_model_skinned(lvl, model, r, t, None)
    }

    /// `skin`: per-vertex (bone-local position, owning bone) for character meshes; the placement is then ignored.
    fn emit_model_skinned(&mut self, lvl: &Level, model: &level::Model, r: [[f32; 3]; 3], t: [f32; 3], skin: Option<&[([f32; 3], u16)]>) -> bool {
        let world = |v: &level::Vec3s| -> [f32; 3] {
            let p = [v.x as f32, v.y as f32, v.z as f32];
            let w = |row: usize| r[row][0] * p[0] + r[row][1] * p[1] + r[row][2] * p[2] + t[row];
            [w(0), -w(1), w(2)] // Y-down -> Y-up
        };
        let mut drew = false;
        for f in &model.faces {
            if !f.is_drawable() {
                continue;
            }
            let n = if f.is_triangle() { 3 } else { 4 };
            if f.verts[..n].iter().any(|&i| i as usize >= model.vertices.len()) {
                continue;
            }
            let colors = face_colors(f, &lvl.rgbs, f.texture.is_some(), n);
            let mut tex_idx = -1i32;
            let mut dims = (1.0f32, 1.0f32);
            let mut tiling = false;
            if let Some(ft) = &f.texture {
                match self.pool.resolve(lvl, ft.texture_index) {
                    Some((tex, pal)) => {
                        let sum = lvl.tex_checksums[ft.texture_index as usize];
                        let scene = &mut self.scene;
                        tex_idx = *self.tex_map.entry(sum).or_insert_with(|| {
                            scene.textures.push(SceneTexture {
                                width: tex.width as u32,
                                height: tex.height as u32,
                                rgba: level::texture_rgba(tex, pal),
                            });
                            scene.textures.len() as i32 - 1
                        });
                        dims = (tex.width as f32, tex.height as f32);
                        tiling = f.flags & Face::TILING_WINDOW != 0;
                    }
                    None => self.scene.unresolved_faces += 1,
                }
            }
            let blend = f.blend_mode().unwrap_or(BLEND_OPAQUE);
            let owner = self.cur_owner;
            let vert = |corner: usize| -> SceneVertex {
                let vi = f.verts[corner] as usize;
                let (pos, part) = match skin {
                    Some(sk) => (sk[vi].0, sk[vi].1),
                    None => (world(&model.vertices[vi]), owner),
                };
                let uv = match &f.texture {
                    Some(ft) if tex_idx >= 0 => [ft.uv[corner][0] as f32 / dims.0, ft.uv[corner][1] as f32 / dims.1],
                    _ => [0.0, 0.0],
                };
                SceneVertex { pos, uv, rgba: colors[corner], part }
            };
            let key = (blend, tex_idx, tiling);
            let corner_tris: &[[usize; 3]] = if n == 3 { &[[0, 1, 2]] } else { &[[0, 1, 2], [1, 3, 2]] };
            for c in corner_tris {
                self.tris.push(Tri { key, v: [vert(c[0]), vert(c[1]), vert(c[2])] });
            }
            drew = true;
        }
        drew
    }
}

/// Builds a scene from `geometry` levels (objects are drawn) using textures/palettes pooled from
/// both `geometry` and `library` levels.
pub fn build_scene(geometry: &[&Level], library: &[&Level]) -> Scene {
    build_scene_with_props(geometry, library, &[])
}

/// Like [`build_scene`], plus `.TRG`-placed props drawn from `library` levels (their own
/// `ObjectRecord`s are never drawn, spec section 7).
pub fn build_scene_with_props(geometry: &[&Level], library: &[&Level], props: &[PropPlacement]) -> Scene {
    build_scene_hidden(geometry, library, props, &[])
}

/// Like [`build_scene_with_props`], not drawing geometry objects whose model checksum is in `hidden`.
pub fn build_scene_hidden(geometry: &[&Level], library: &[&Level], props: &[PropPlacement], hidden: &[u32]) -> Scene {
    let mut pool = TexturePool::new();
    for l in geometry.iter().chain(library.iter()) {
        pool.add(l);
    }
    let mut b = Builder {
        pool,
        scene: Scene { bounds_min: [f32::MAX; 3], bounds_max: [f32::MIN; 3], ..Default::default() },
        tex_map: HashMap::new(),
        tris: Vec::new(),
        cur_owner: 0,
    };

    for lvl in geometry {
        for obj in &lvl.objects {
            if obj.flags & (Level::OBJ_HIDDEN | Level::OBJ_SKIP_RENDER | Level::OBJ_MULTIPART) != 0 {
                continue;
            }
            if lvl.model_checksums.get(obj.model_index as usize).is_some_and(|c| hidden.contains(c)) {
                continue;
            }
            let Some(model) = lvl.models.get(obj.model_index as usize) else { continue };
            let r = rotation_yxz(obj.angles);
            let t = obj.position.map(|p| p as f32 / 4096.0);
            b.set_owner(0, lvl.model_checksums.get(obj.model_index as usize).copied().unwrap_or(0));
            if b.emit_model(lvl, model, r, t) {
                b.scene.objects_drawn += 1;
            }
        }
    }
    for p in props {
        let Some(lvl) = library.get(p.library_index) else { continue };
        let Some(model) = lvl.models.get(p.model_index) else { continue };
        let r = rotation_yxz(p.angles);
        let t = p.pos.map(|v| v as f32);
        b.set_owner(1, p.node);
        if b.emit_model(lvl, model, r, t) {
            b.scene.props_drawn += 1;
        }
    }
    finish_scene(b)
}

fn finish_scene(b: Builder) -> Scene {
    let Builder { mut scene, tris, .. } = b;

    // Opaque first, then semi-transparent modes; stable within a key so object order is kept.
    let mut order: Vec<usize> = (0..tris.len()).collect();
    order.sort_by_key(|&i| {
        let (blend, tex, tiling) = tris[i].key;
        (blend != BLEND_OPAQUE, blend, tex, tiling)
    });
    for &i in &order {
        let t = &tris[i];
        let base = scene.vertices.len() as u32;
        for v in &t.v {
            for k in 0..3 {
                scene.bounds_min[k] = scene.bounds_min[k].min(v.pos[k]);
                scene.bounds_max[k] = scene.bounds_max[k].max(v.pos[k]);
            }
            scene.vertices.push(*v);
        }
        scene.indices.extend_from_slice(&[base, base + 1, base + 2]);
        let key = t.key;
        match scene.batches.last_mut() {
            Some(b) if (b.blend, b.texture, b.tiling) == key => b.index_count += 3,
            _ => scene.batches.push(Batch {
                first_index: (scene.indices.len() - 3) as u32,
                index_count: 3,
                blend: key.0,
                texture: key.1,
                tiling: key.2,
            }),
        }
    }
    if scene.vertices.is_empty() {
        scene.bounds_min = [0.0; 3];
        scene.bounds_max = [0.0; 3];
    }
    scene
}

/// Builds the rest mesh of a character `.PSX`: one part per model, vertices in bone-local PS1 space
/// (Q12.4 -> units, +Y down) with stitch-import vertices welded to their exporter's part and
/// position (spec: export flag 1 pushes a pool slot, import flag 2 reads slot `u16(y)`).
pub fn build_character(level: &Level) -> Scene {
    let mut b = Builder {
        pool: TexturePool::new(),
        scene: Scene { bounds_min: [f32::MAX; 3], bounds_max: [f32::MIN; 3], ..Default::default() },
        tex_map: HashMap::new(),
        tris: Vec::new(),
        cur_owner: 0,
    };
    b.pool.add(level);
    // The stitch pool is filled from the whole file first: a part may import vertices exported by a part with a HIGHER index
    // (the THPS 2-4 skins number the limb chains from the end: the shoe is part 1 and imports from the shin, part 2), so a
    // single pass would find the slot still empty and leave the importer's raw fields (a slot index in y) as its position.
    let local = |v: &level::Vec3s| [v.x as f32 / 16.0, v.y as f32 / 16.0, v.z as f32 / 16.0];
    let mut slots: Vec<([f32; 3], u16)> = Vec::new();
    for (m, model) in level.models.iter().enumerate() {
        for v in &model.vertices {
            if v.attr as u16 & 1 != 0 {
                slots.push((local(v), m as u16));
            }
        }
    }
    for (m, model) in level.models.iter().enumerate() {
        let resolved: Vec<([f32; 3], u16)> = model
            .vertices
            .iter()
            .map(|v| {
                let a = v.attr as u16;
                if a & 1 == 0 && a & 2 != 0 { slots.get(v.y as u16 as usize).copied().unwrap_or((local(v), m as u16)) } else { (local(v), m as u16) }  // an exporter keeps its own position
            })
            .collect();
        if b.emit_model_skinned(level, model, rotation_yxz([0, 0, 0]), [0.0; 3], Some(&resolved)) {
            b.scene.objects_drawn += 1;
        }
    }
    finish_scene(b)
}

/// Like [`build_character`] for enemies that are rigged by objects (ADR-048): bone `i` is object `i` and its part is
/// that object's model, vertices local to the joint (Q12.4 -> units).
pub fn build_object_character(level: &Level) -> Scene {
    let mut b = Builder {
        pool: TexturePool::new(),
        scene: Scene { bounds_min: [f32::MAX; 3], bounds_max: [f32::MIN; 3], ..Default::default() },
        tex_map: HashMap::new(),
        tris: Vec::new(),
        cur_owner: 0,
    };
    b.pool.add(level);
    // Bone `i` uses model `i` (the object's own model index selects something else: the file holds 45 models for
    // 15 bones, the first 15 are the body parts in bone order, verified by their extents against the joints).
    for i in 0..level.objects.len() {
        let Some(model) = level.models.get(i) else { continue };
        let resolved: Vec<([f32; 3], u16)> = model.vertices.iter().map(|v| ([v.x as f32 / 16.0, v.y as f32 / 16.0, v.z as f32 / 16.0], i as u16)).collect();
        if b.emit_model_skinned(level, model, rotation_yxz([0, 0, 0]), [0.0; 3], Some(&resolved)) {
            b.scene.objects_drawn += 1;
        }
    }
    finish_scene(b)
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn rotation_identity_and_quarter_turn() {
        let id = rotation_yxz([0, 0, 0]);
        assert!((id[0][0] - 1.0).abs() < 1e-6 && (id[1][1] - 1.0).abs() < 1e-6 && (id[2][2] - 1.0).abs() < 1e-6);
        // 90 degrees about Y (1024): x axis maps to -z in rows form: row0 = (0,0,1), row2 = (-1,0,0).
        let r = rotation_yxz([0, 1024, 0]);
        assert!((r[0][2] - 1.0).abs() < 1e-5 && (r[2][0] + 1.0).abs() < 1e-5);
    }

    #[test]
    fn builds_synthetic_scene() {
        let b = level::build_synthetic();
        let l = level::decode(&b).unwrap();
        let s = build_scene(&[&l], &[]);
        // One drawable textured triangle (the quad is collision-only).
        assert_eq!(s.vertices.len(), 3);
        assert_eq!(s.indices, vec![0, 1, 2]);
        assert_eq!(s.batches.len(), 1);
        assert_eq!(s.batches[0].texture, 0);
        assert_eq!(s.batches[0].blend, BLEND_OPAQUE);
        assert_eq!(s.textures.len(), 1);
        assert_eq!(s.textures[0].rgba.len(), 8 * 2 * 4);
        assert_eq!(s.unresolved_faces, 0);
        // Object at (10, -2, 3) rotated 90deg about Y; Y is negated: -(-2) = +2 height for model y = 0.
        assert!((s.vertices[0].pos[1] - 2.0).abs() < 1e-4);
        // UV of corner 1 is (7,0) in an 8x2 texture.
        assert!((s.vertices[1].uv[0] - 7.0 / 8.0).abs() < 1e-6);
        assert!(s.bounds_min[1] <= s.bounds_max[1]);
    }
}
