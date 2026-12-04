//! Static collision mesh for the skater simulation (spec section 6.1): every face of every
//! collidable object, baked to world whole units. Warehouse objects are unrotated and sit on whole
//! unit positions (verified on the disc), which is what the spec's "item-local whole unit"
//! arithmetic relies on; anything else is rejected rather than approximated.

use crate::level::{Face, Level};
use crate::{fmt_err, Result};

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub struct ColFace {
    /// World whole-unit vertices; a triangle uses `v[0..3]`, a quad winds `(v0, v1, v3, v2)`.
    pub v: [[i32; 3]; 4],
    pub triangle: bool,
    /// Q4.12 face normal.
    pub normal: [i16; 3],
    pub flags: u16,
    /// Second flag word (terrain, skateable, wallride, trigger, air bits).
    pub flags2: u16,
    /// Checksum of the owning model (0 for props), used to hide objects and to identify trigger regions.
    pub tag: u32,
}

#[derive(Debug, Clone, Default, PartialEq, Eq)]
pub struct CollisionMesh {
    pub faces: Vec<ColFace>,
}

pub fn build(levels: &[&Level]) -> Result<CollisionMesh> {
    build_with_hidden(levels, &[])
}

/// Like [`build`], skipping objects whose model checksum is in `hidden`.
pub fn build_with_hidden(levels: &[&Level], hidden: &[u32]) -> Result<CollisionMesh> {
    let mut faces = Vec::new();
    for lvl in levels {
        for (oi, obj) in lvl.objects.iter().enumerate() {
            if !obj.is_collidable() {
                continue;
            }
            let tag = lvl.model_checksums.get(obj.model_index as usize).copied().unwrap_or(0);
            if tag != 0 && hidden.contains(&tag) {
                continue;
            }
            if obj.angles != [0, 0, 0] || obj.position.iter().any(|p| p & 0xFFF != 0) {
                return fmt_err(format!("collision: object {oi} is rotated or off the whole-unit grid"));
            }
            let Some(model) = lvl.models.get(obj.model_index as usize) else { continue };
            let p = obj.position.map(|v| v >> 12);
            for f in &model.faces {
                if let Some(mut cf) = col_face(model, f, p) {
                    cf.tag = tag;
                    faces.push(cf);
                }
            }
        }
    }
    Ok(CollisionMesh { faces })
}

fn col_face(model: &crate::level::Model, f: &Face, p: [i32; 3]) -> Option<ColFace> {
    let n = model.normals.get(f.normal_index as usize)?;
    let nv = if f.is_triangle() { 3 } else { 4 };
    let mut v = [[0i32; 3]; 4];
    for (slot, &vi) in v.iter_mut().zip(&f.verts).take(nv) {
        let w = model.vertices.get(vi as usize)?;
        *slot = [p[0] + w.x as i32, p[1] + w.y as i32, p[2] + w.z as i32];
    }
    Some(ColFace { v, triangle: f.is_triangle(), normal: [n.x, n.y, n.z], flags: f.flags, flags2: f.surface_flags, tag: 0 })
}

/// Bakes one `.TRG`-placed prop (model from a library level) into world whole-unit collision faces.
///
/// Unlike world objects, props carry Y-X-Z Euler angles, so vertices and normals are rotated here in
/// double precision and rounded to whole units / Q4.12. This is an approximation of the original's
/// fixed-point item transform (no spec yet, see ADR-021); it is exact for unrotated props and for
/// quarter-turn yaws.
pub fn bake_prop(model: &crate::level::Model, pos: [i32; 3], angles: [i16; 3]) -> Vec<ColFace> {
    let r = crate::scene::rotation_yxz(angles).map(|row| row.map(f64::from));
    let rot = |p: [f64; 3]| -> [f64; 3] {
        [
            r[0][0] * p[0] + r[0][1] * p[1] + r[0][2] * p[2],
            r[1][0] * p[0] + r[1][1] * p[1] + r[1][2] * p[2],
            r[2][0] * p[0] + r[2][1] * p[1] + r[2][2] * p[2],
        ]
    };
    let mut out = Vec::new();
    for f in &model.faces {
        let Some(n) = model.normals.get(f.normal_index as usize) else { continue };
        let nv = if f.is_triangle() { 3 } else { 4 };
        let mut v = [[0i32; 3]; 4];
        let mut ok = true;
        for (slot, &vi) in v.iter_mut().zip(&f.verts).take(nv) {
            match model.vertices.get(vi as usize) {
                Some(w) => {
                    let q = rot([w.x as f64, w.y as f64, w.z as f64]);
                    *slot = [pos[0] + q[0].round() as i32, pos[1] + q[1].round() as i32, pos[2] + q[2].round() as i32];
                }
                None => ok = false,
            }
        }
        if !ok {
            continue;
        }
        let qn = rot([n.x as f64, n.y as f64, n.z as f64]);
        let c = |x: f64| x.round().clamp(-4096.0, 4096.0) as i16;
        out.push(ColFace { v, triangle: f.is_triangle(), normal: [c(qn[0]), c(qn[1]), c(qn[2])], flags: f.flags, flags2: f.surface_flags, tag: 0 });
    }
    out
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::level;

    #[test]
    fn builds_from_synthetic_level() {
        let l = level::decode(&level::build_synthetic()).unwrap();
        // The synthetic object is rotated 90 degrees about Y: rejected, never approximated.
        assert!(build(&[&l]).is_err());
    }

    #[test]
    fn bakes_props_with_rotation() {
        let l = level::decode(&level::build_synthetic()).unwrap();
        let m = &l.models[0];
        let flat = bake_prop(m, [100, 200, 300], [0, 0, 0]);
        let turned = bake_prop(m, [100, 200, 300], [0, 1024, 0]);
        assert_eq!(flat.len(), turned.len());
        assert!(!flat.is_empty());
        // A quarter turn about Y maps (x, y, z) to (z, y, -x): check the first vertex of the first face.
        let a = flat[0].v[0];
        let b = turned[0].v[0];
        let (lx, ly, lz) = (a[0] - 100, a[1] - 200, a[2] - 300);
        assert_eq!([b[0] - 100, b[1] - 200, b[2] - 300], [lz, ly, -lx]);
    }
}
