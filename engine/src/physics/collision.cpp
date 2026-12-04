#include <cmath>
#include "collision.h"

#include <algorithm>
#include <utility>

namespace thps::phys {
namespace {

using i64 = int64_t;

struct V3 {
  i64 x, y, z;
};
V3 sub(V3 a, V3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
V3 cross(V3 a, V3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
i64 dot(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }

}  // namespace

void CollisionWorld::set_faces(std::vector<Face> f) {
  faces_ = std::move(f);
  bb_.assign(faces_.size() * 6, 0);
  for (size_t i = 0; i < faces_.size(); ++i) {
    const Face& fc = faces_[i];
    const int nv = fc.triangle ? 3 : 4;
    for (int a = 0; a < 3; ++a) {
      int32_t lo = fc.v[0][a], hi = fc.v[0][a];
      for (int k = 1; k < nv; ++k) {
        lo = std::min(lo, fc.v[k][a]);
        hi = std::max(hi, fc.v[k][a]);
      }
      bb_[i * 6 + a] = lo;
      bb_[i * 6 + 3 + a] = hi;
    }
  }
}

void CollisionWorld::hide(uint32_t tag, bool hidden) {
  const auto it = std::lower_bound(hidden_.begin(), hidden_.end(), tag);
  const bool present = it != hidden_.end() && *it == tag;
  if (hidden && !present) hidden_.insert(it, tag);
  if (!hidden && present) hidden_.erase(it);
}

bool CollisionWorld::is_hidden(uint32_t tag) const { return tag != 0 && std::binary_search(hidden_.begin(), hidden_.end(), tag); }

namespace {
// Segment (whole-unit endpoints l0 -> l1, direction d) against one face's plane and edges (spec 6.1).
bool segment_crosses_face(const Face& f, V3 l0, V3 l1, V3 d, i64* s0_out, i64* s1_out) {
  const V3 v0{f.v[0][0], f.v[0][1], f.v[0][2]};
  const i64 s0 = f.n[0] * (l0.x - v0.x) + f.n[1] * (l0.y - v0.y) + f.n[2] * (l0.z - v0.z);
  const i64 s1 = f.n[0] * (l1.x - v0.x) + f.n[1] * (l1.y - v0.y) + f.n[2] * (l1.z - v0.z);
  if (s0 < 0 || s1 > 0) return false;
  auto rel = [&](int k) { return V3{f.v[k][0] - l0.x, f.v[k][1] - l0.y, f.v[k][2] - l0.z}; };
  const V3 a0 = rel(0), a1 = rel(1), a2 = rel(2);
  bool inside;
  if (f.triangle) {
    inside = dot(d, cross(a2, a0)) >= 0 && dot(d, cross(a0, a1)) >= 0 && dot(d, cross(a1, a2)) >= 0;
  } else {
    const V3 a3 = rel(3);
    inside = dot(d, cross(a2, a0)) >= 0 && dot(d, cross(a0, a1)) >= 0 && dot(d, cross(a1, a3)) >= 0 && dot(d, cross(a3, a2)) >= 0;
  }
  *s0_out = s0;
  *s1_out = s1;
  return inside;
}
}  // namespace

void CollisionWorld::trigger_hits(Vec3i start, Vec3i end, std::vector<uint32_t>* tags) const {
  const V3 l0{start.x >> 12, start.y >> 12, start.z >> 12};
  const V3 l1{end.x >> 12, end.y >> 12, end.z >> 12};
  const i64 qlo[3] = {std::min(l0.x, l1.x) - 4, std::min(l0.y, l1.y) - 4, std::min(l0.z, l1.z) - 4};
  const i64 qhi[3] = {std::max(l0.x, l1.x) + 4, std::max(l0.y, l1.y) + 4, std::max(l0.z, l1.z) + 4};
  const V3 d = sub(l1, l0);
  for (size_t i = 0; i < faces_.size(); ++i) {
    const Face& f = faces_[i];
    if (!(f.flags2 & 2) || f.tag == 0) continue;
    const int32_t* bb = &bb_[i * 6];
    if (bb[0] > qhi[0] || bb[3] < qlo[0] || bb[1] > qhi[1] || bb[4] < qlo[1] || bb[2] > qhi[2] || bb[5] < qlo[2]) continue;
    i64 s0, s1;
    if (!segment_crosses_face(f, l0, l1, d, &s0, &s1)) continue;
    if (std::find(tags->begin(), tags->end(), f.tag) == tags->end()) tags->push_back(f.tag);
  }
}

// Portal cut-outs (ADR-085): the face is a wall parallel to the aperture and the hit point is inside its rectangle.
bool CollisionWorld::in_aperture(const Face& f, double t_num, double t_den, const int64_t l0[3], const int64_t d[3]) const {
  const double t = t_den != 0 ? t_num / t_den : 0.0;
  const double px = static_cast<double>(l0[0]) + static_cast<double>(d[0]) * t;
  const double py = -(static_cast<double>(l0[1]) + static_cast<double>(d[1]) * t);  // Y-up
  const double pz = static_cast<double>(l0[2]) + static_cast<double>(d[2]) * t;
  for (const Aperture& a : apertures_) {
    const double par = (f.n[0] * a.nx + f.n[2] * a.nz) / 4096.0;
    if (std::fabs(par) < 0.9) continue;
    const double off = (px - a.cx) * a.nx + (pz - a.cz) * a.nz;
    if (std::fabs(off) > 24.0) continue;
    const double across = (px - a.cx) * a.nz - (pz - a.cz) * a.nx;
    if (std::fabs(across) <= a.half_w * 1.1 && std::fabs(py - a.cy) <= a.half_h * 1.1) return true;
  }
  return false;
}

bool CollisionWorld::line(Vec3i start, Vec3i end, Query kind, Hit* out) const {
  // Whole-unit segment endpoints (floor), query box padded by 4 units.
  const V3 l0{start.x >> 12, start.y >> 12, start.z >> 12};
  const V3 l1{end.x >> 12, end.y >> 12, end.z >> 12};
  const i64 qlo[3] = {std::min(l0.x, l1.x) - 4, std::min(l0.y, l1.y) - 4, std::min(l0.z, l1.z) - 4};
  const i64 qhi[3] = {std::max(l0.x, l1.x) + 4, std::max(l0.y, l1.y) + 4, std::max(l0.z, l1.z) + 4};
  const V3 d = sub(l1, l0);
  const uint32_t one_mask = kind == Query::Bullet ? 0x00400000u : 0u;

  int32_t t_near = 0x7FFFFFFF;
  const Face* best = nullptr;
  for (size_t i = 0; i < faces_.size(); ++i) {
    const int32_t* bb = &bb_[i * 6];
    if (bb[0] > qhi[0] || bb[3] < qlo[0] || bb[1] > qhi[1] || bb[4] < qlo[1] || bb[2] > qhi[2] || bb[5] < qlo[2]) continue;
    const Face& f = faces_[i];
    const uint32_t w = (static_cast<uint32_t>(f.flags2) << 16);
    if ((w & one_mask) != 0) continue;
    if (((w >> 16) & 3) == 1) continue;  // non-collidable
    if (((w >> 16) & 2) != 0) continue;  // trigger faces never block
    if (f.tag != 0 && !hidden_.empty() && is_hidden(f.tag)) continue;
    if (kind == Query::CameraFloor || kind == Query::CameraCol || kind == Query::Los) {
      if (f.flags2 & 0x0020) continue;
      if (kind == Query::CameraCol && !(f.flags2 & 0x0010)) continue;
      if (kind == Query::Los && (f.flags2 & 0x0040)) continue;
    }
    const V3 v0{f.v[0][0], f.v[0][1], f.v[0][2]};
    const i64 s0 = f.n[0] * (l0.x - v0.x) + f.n[1] * (l0.y - v0.y) + f.n[2] * (l0.z - v0.z);
    const i64 s1 = f.n[0] * (l1.x - v0.x) + f.n[1] * (l1.y - v0.y) + f.n[2] * (l1.z - v0.z);
    if (s0 < 0 || s1 > 0) continue;
    auto rel = [&](int k) { return V3{f.v[k][0] - l0.x, f.v[k][1] - l0.y, f.v[k][2] - l0.z}; };
    const V3 a0 = rel(0), a1 = rel(1), a2 = rel(2);
    bool inside;
    if (f.triangle) {
      inside = dot(d, cross(a2, a0)) >= 0 && dot(d, cross(a0, a1)) >= 0 && dot(d, cross(a1, a2)) >= 0;
    } else {
      const V3 a3 = rel(3);
      inside = dot(d, cross(a2, a0)) >= 0 && dot(d, cross(a0, a1)) >= 0 && dot(d, cross(a1, a3)) >= 0 && dot(d, cross(a3, a2)) >= 0;
    }
    if (!inside) continue;
    if (!apertures_.empty()) {
      const int64_t l0a[3] = {l0.x, l0.y, l0.z}, da[3] = {d.x, d.y, d.z};
      if (in_aperture(f, static_cast<double>(s0), static_cast<double>(s0 - s1), l0a, da)) continue;
    }
    const int32_t t = mul_div64(static_cast<int32_t>(s0), 0x4000, static_cast<int32_t>(s0 - s1));
    if (t < t_near) {
      t_near = t;
      best = &f;
    }
  }
  if (!best) return false;
  if (out) {
    const int32_t lo[3] = {static_cast<int32_t>(l0.x), static_cast<int32_t>(l0.y), static_cast<int32_t>(l0.z)};
    const int32_t dd[3] = {static_cast<int32_t>(d.x), static_cast<int32_t>(d.y), static_cast<int32_t>(d.z)};
    for (int a = 0; a < 3; ++a) out->point[a] = dot2(lo[a] << 12, 0x4000, dd[a] << 12, t_near) >> 2;
    out->normal = {best->n[0], best->n[1], best->n[2]};
    const int32_t line_len = vec_len_units(end - start);
    out->dist_q2 = fix_mul(line_len, t_near);
    out->dist = out->dist_q2 >> 2;
    out->flags = best->flags;
    out->flags2 = best->flags2;
  }
  return true;
}

}  // namespace thps::phys
