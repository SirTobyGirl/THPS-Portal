#include "props.h"

#include <algorithm>
#include <cstdlib>

namespace thps::phys {

namespace {
int32_t isqrt_units(int64_t v) {
  int64_t r = 0;
  while ((r + 1) * (r + 1) <= v) ++r;  // small inputs only (whole-unit distances)
  return static_cast<int32_t>(r);
}
int32_t s_sin(int32_t a) { int32_t s, c; sincos_lookup(a & 0xfff, &s, &c); return s; }
}  // namespace

Pickup make_pickup(int32_t type, Vec3i origin, int32_t spin, Prng& rng) {
  Pickup p;
  p.type = type;
  p.origin = p.pos = origin;
  p.spin = spin;
  p.wobble_speed = rng.next(20) + 90;
  return p;
}

void pickup_mark_dead(Pickup& p) {
  p.body_flags |= kBodyDead;
  p.flags |= kPropHide1P;
}

bool pickup_tick(Pickup& p) {
  if (p.body_flags & kBodyDeletePending) return true;
  if (p.body_flags & kBodyDead) {
    p.body_flags |= kBodyDeletePending;
    return false;
  }
  ++p.timer;
  if (p.lifetime != 0xffff && --p.lifetime <= 0) pickup_mark_dead(p);
  p.angle_y = (p.angle_y + p.spin) & 0xfff;
  if (!p.dropping) {
    p.pos = p.origin;
    p.pos.y += ((p.wobble_amp * s_sin(p.wobble_phase)) / 4096) * 4096;
    p.wobble_phase += p.wobble_speed;
  }
  return false;
}

int line_to_sphere(Vec3i old_pos, Vec3i pos, const std::vector<Pickup>& list, int32_t* dist_along) {
  const int64_t dx = (pos.x - old_pos.x) >> 12, dy = (pos.y - old_pos.y) >> 12, dz = (pos.z - old_pos.z) >> 12;
  const int32_t len = isqrt_units(dx * dx + dy * dy + dz * dz);
  if (len == 0) return -1;
  const int64_t ux = (dx << 12) / len, uy = (dy << 12) / len, uz = (dz << 12) / len;
  const int64_t r2 = 300 * 300;
  int best = -1;
  int64_t best_t = 0x7fffffff;
  for (size_t i = 0; i < list.size(); ++i) {
    const Pickup& p = list[i];
    if (p.body_flags & kBodyDead) continue;
    const int64_t R = static_cast<int64_t>(p.sphere_radius) << 12;
    bool ok = true;
    for (int a = 0; a < 3 && ok; ++a) {
      const int64_t lo = std::min(old_pos[a], pos[a]) - R, hi = std::max(old_pos[a], pos[a]) + R;
      if (p.pos[a] < lo || p.pos[a] > hi) ok = false;
    }
    if (!ok) continue;
    const int64_t ox = (p.pos.x - old_pos.x) >> 12, oy = (p.pos.y - old_pos.y) >> 12, oz = (p.pos.z - old_pos.z) >> 12;
    const int64_t cx = (uy * oz - uz * oy) >> 12, cy = (uz * ox - ux * oz) >> 12, cz = (ux * oy - uy * ox) >> 12;
    if (cx * cx + cy * cy + cz * cz >= r2) continue;
    const int64_t t = (ux * ox + uy * oy + uz * oz) >> 12;
    if (t >= best_t) continue;
    if (t < 0 && ox * ox + oy * oy + oz * oz >= r2) continue;
    if (t > len) {
      const int64_t ex = (p.pos.x - pos.x) >> 12, ey = (p.pos.y - pos.y) >> 12, ez = (p.pos.z - pos.z) >> 12;
      if (ex * ex + ey * ey + ez * ez >= r2) continue;
    }
    best_t = t;
    best = static_cast<int>(i);
  }
  if (best >= 0 && dist_along) *dist_along = static_cast<int32_t>(best_t);
  return best;
}

void trigger_begin_sweep(std::vector<TriggerRegion>& regions) {
  for (auto& r : regions) r.contact = false;
}
bool trigger_hit(TriggerRegion& r) {
  r.contact = true;
  if (r.latched) return false;
  r.latched = true;
  return true;
}
void trigger_end_sweep(std::vector<TriggerRegion>& regions) {
  for (auto& r : regions)
    if (!r.contact) r.latched = false;
}
bool trigger_send_pulse(TriggerRegion& r) {
  if (r.pulse_limit == 0 || r.pulse_limit == 0xffff || r.pulses_received < r.pulse_limit) {
    ++r.pulses_received;
    ++r.fires;
    return true;
  }
  return false;
}

void GapState::poly_hit(uint32_t self, uint32_t target, int16_t gap_id, bool bailing, const std::function<bool(int16_t)>& in_table) {
  for (int i = 0; i < pending_count; ++i) {
    if (pending_checksum[i] != self) continue;
    pending_checksum[i] = 0;
    if (bailing || !in_table(pending_gap_id[i])) continue;
    if (pending_gap_id[i] < 20000) awards.push_back({pending_gap_id[i], true});
    else deferred_grind_gap = pending_gap_id[i];
  }
  if (target != 0 && pending_count < 10) {
    pending_checksum[pending_count] = target;
    pending_gap_id[pending_count] = gap_id;
    ++pending_count;
  }
}

void GapState::on_rail() {
  if (deferred_grind_gap >= 0) {
    awards.push_back({static_cast<int16_t>(deferred_grind_gap), false});
    deferred_grind_gap = -1;
  }
  for (int i = 0; i < pending_count; ++i)
    if (pending_gap_id[i] < 10000) pending_checksum[i] = 12345;
}

// ---------------------------------------------------------------------------------------------------
void trigger_bounce(BouncyProp& p, Vec3i dir, Prng& rng) {
  if (!(p.prop_flags & 0x10) || (p.prop_flags & 0x20)) return;
  const int32_t hx = dir.x >> 12, hz = dir.z >> 12;
  const int32_t horiz = isqrt_units(int64_t(hx) * hx + int64_t(hz) * hz);
  p.prop_flags |= 0x20;
  p.bounce_count = 0;
  p.flags |= 0x20;
  p.hit_event = true;
  p.hit_variant = -1;
  p.target[1] = static_cast<int16_t>(rng.next(4096));
  p.target[0] = static_cast<int16_t>(p.angles[0] - 1024 + (rng.next(2) << 11));
  p.target[2] = static_cast<int16_t>(p.angles[2] - 1024 + (rng.next(2) << 11));
  if (p.type == 1 || p.type == 3) {
    int32_t vy = -0x40000;
    if (horiz < 40) vy = -0x20000;
    if (horiz < 18) {
      p.target[1] = static_cast<int16_t>(p.angles[1] + rng.next(1024) - 512);
      p.target[0] = static_cast<int16_t>((p.angles[0] + 512) & 0xc00);
      p.target[2] = static_cast<int16_t>((p.angles[2] + 512) & 0xc00);
    }
    p.vel = {dir.x, vy, dir.z};
  } else {
    if (p.type == 2 && p.draws_hit_variant) p.hit_variant = rng.next(2);  // box-hit SFX variant (Warehouse)
    p.vel = {dir.x + (dir.x >> 1), -0x50000, dir.z + (dir.z >> 1)};
    if (std::abs(p.target[0]) == 0x800 && p.target[2] == 0) p.target[2] = p.angles[2];
    if (p.target[0] == 0 && std::abs(p.target[2]) == 0x800) p.target[0] = p.angles[0];
  }
}

bool bouncy_sweep(BouncyProp& p, Vec3i old_pos, Vec3i pos, Vec3i skater_vel, Prng& rng) {
  if (!((p.flags & 0x0100) && (p.prop_flags & 0x10))) return false;
  p.flags |= 0x20;
  if (p.prop_flags & 0x20) return false;
  for (int a = 0; a < 3; ++a) {
    const int32_t lo = std::min(old_pos[a], pos[a]) - 0x14000, hi = std::max(old_pos[a], pos[a]) + 0x14000;
    const int32_t blo = p.pos[a] + (p.box_min[a] << 12), bhi = p.pos[a] + (p.box_max[a] << 12);
    if (hi < blo || lo > bhi) return false;
  }
  trigger_bounce(p, skater_vel, rng);
  return true;
}

void bouncy_update(BouncyProp& p, const CollisionWorld& col, Prng& rng) {
  if (p.death_timer > 0) {
    if (--p.death_timer == 0) p.body_flags |= kBodyDead;
    return;
  }
  if (p.body_flags & kBodyDeletePending) { p.deleted = true; return; }
  if (p.body_flags & kBodyDead) { p.body_flags |= kBodyDeletePending; return; }
  if (!(p.prop_flags & 0x20)) return;
  for (int k = 0; k < 3; ++k) {
    p.target[k] = static_cast<int16_t>(p.target[k] & 0xfff);
    int32_t av = (p.target[k] - p.angles[k]) >> 5;
    if (av >= -1 && av <= 1) av = 0;
    if (std::abs(av) < 40 && std::abs(p.target[k] - p.angles[k]) > 40) av = av < 0 ? -40 : 40;
    p.angles[k] = static_cast<int16_t>((p.angles[k] + av) & 0xfff);
  }
  const Mat3 m = rot_matrix_yxz(p.angles[0], p.angles[1], p.angles[2]);
  const int32_t extent = (p.width * std::abs(m.m[1][0]) + p.height * std::abs(m.m[1][1]) + p.depth * std::abs(m.m[1][2])) >> 1;
  Vec3i nv = p.vel;
  nv.y += 0x8000;
  for (int a = 0; a < 3; ++a) {
    nv[a] -= nv[a] >> 6;
    if (nv[a] >= -2048 && nv[a] <= 2048) nv[a] = 0;
  }
  Vec3i np = p.pos + nv;
  auto horiz = [](Vec3i v) { const int64_t x = v.x >> 12, z = v.z >> 12; return isqrt_units(x * x + z * z); };
  int32_t horiz_speed = horiz(nv);
  for (int iter = 0; iter < 3; ++iter) {
    Hit h;
    bool hit = col.line(p.pos, np, Query::Skater, &h);
    if (!hit && nv.y > 0) hit = col.line({np.x, np.y - extent, np.z}, {np.x, np.y + extent, np.z}, Query::Skater, &h);
    if (!hit) {
      p.pos = np;
      p.vel = nv;
      return;
    }
    p.bounce_event = true;
    p.bounce_variant = (p.bounce_count < 5 && (p.type == 1 || p.type == 2 || p.type == 4 || p.type == 5)) ? rng.next(2) : -1;
    ++p.bounce_count;
    const Vec3i n = h.normal;
    const int32_t d = vec_dot(nv, n);
    nv = {nv.x - fix_mul(n.x, d) * 2, nv.y - fix_mul(n.y, d) * 2, nv.z - fix_mul(n.z, d) * 2};
    int sh[3];
    if (std::abs(nv.y) < 0xc000) {
      sh[0] = 2; sh[1] = 0; sh[2] = 2;
    } else {
      sh[0] = 3; sh[1] = 2; sh[2] = 3;
      p.target[1] = static_cast<int16_t>(rng.next(4096));
      if (p.bounce_count == 1) {
        p.target[0] = static_cast<int16_t>(p.target[0] + (rng.next(2) << 11) - 1024);
        p.target[2] = static_cast<int16_t>(p.target[2] + ((rng.next(3) - 1) << 10));
        if (p.type == 2 || p.type == 4) {
          if (std::abs(p.target[0]) == 0x800 && p.target[2] == 0) p.target[2] = p.angles[2];
          if (p.target[0] == 0 && std::abs(p.target[2]) == 0x800) p.target[0] = p.angles[0];
        }
        if (horiz_speed < 18) {
          p.target[1] = static_cast<int16_t>(p.angles[1] + rng.next(1024) - 512);
          p.target[0] = static_cast<int16_t>((p.angles[0] + 512) & 0xc00);
          p.target[2] = static_cast<int16_t>((p.angles[2] + 512) & 0xc00);
        }
      }
    }
    for (int a = 0; a < 3; ++a) {
      nv[a] -= nv[a] >> sh[a];
      if (nv[a] >= -2048 && nv[a] <= 2048) nv[a] = 0;
    }
    if (p.bounce_count >= 19) {
      p.angles[0] = p.target[0];
      p.angles[2] = p.target[2];
      p.vel = {0, 0, 0};
      p.pos = p.pos;
      p.death_timer = 10;
      p.prop_flags &= ~0x20;
      return;
    }
    np = {h.point.x + fix_mul(n.x, extent), h.point.y + fix_mul(n.y, extent), h.point.z + fix_mul(n.z, extent)};
  }
  p.pos = np;
  p.vel = nv;
}

// ---------------------------------------------------------------------------------------------------
int spawn_glass_shards(std::vector<GlassShard>& out, int n, Vec3i p0, Vec3i p1, Vec3i p2, Vec3i normal, int32_t ground_y, const int32_t rgb[3],
                       Prng& rng) {
  const Vec3i mid{(p1.x + p2.x) >> 1, (p1.y + p2.y) >> 1, (p1.z + p2.z) >> 1};
  (void)ground_y;
  const int64_t ux = (p2.x - p0.x) >> 12, uy = (p2.y - p0.y) >> 12, uz = (p2.z - p0.z) >> 12;
  const int64_t vx = (p1.x - p0.x) >> 12, vy = (p1.y - p0.y) >> 12, vz = (p1.z - p0.z) >> 12;
  for (int i = 0; i < n; ++i) {
    const int32_t alpha = rng.next(4096), beta = rng.next(4096);
    Vec3i p{static_cast<int32_t>(((alpha * ux + beta * vx) >> 12) << 12) + p0.x, static_cast<int32_t>(((alpha * uy + beta * vy) >> 12) << 12) + p0.y,
            static_cast<int32_t>(((alpha * uz + beta * vz) >> 12) << 12) + p0.z};
    const Vec3i w = p - mid;
    const int64_t wx = w.x >> 12, wy = w.y >> 12, wz = w.z >> 12;
    int32_t l = isqrt_units(wx * wx + wy * wy + wz * wz);
    if (l == 0) l = 1;
    const Vec3i dir{w.x / l, w.y / l, w.z / l};
    const int32_t a = rng.next(40), b = rng.next(40);
    GlassShard s;
    s.vel = {dir.x * a + normal.x * b, dir.y * a + normal.y * b, dir.z * a + normal.z * b};
    for (int c = 0; c < 3; ++c)
      for (int ax = 0; ax < 3; ++ax) s.corner[c][ax] = p[ax] + ((rng.next(201) - 100) << 12);
    s.lifetime = rng.next(30) + 30;
    s.ground_y = ground_y;
    for (int c = 0; c < 3; ++c) s.default_rgb[c] = s.rgb[c] = rgb[c] >> 2;
    out.push_back(s);
  }
  return n;
}

void glass_shard_tick(GlassShard& s, Prng& rng) {
  for (auto& c : s.corner) c = c + s.vel;
  s.vel.y += 10000;
  if (s.ground_y < s.corner[0].y) {
    if (s.age < 2) {
      s.corner[0].y = s.ground_y - (rng.next(50) << 12);
      s.corner[1].y = s.ground_y - (rng.next(50) << 12);
      s.vel.y = (-s.vel.y) >> 2;
      s.corner[2].y = s.ground_y - (rng.next(50) << 12);
      ++s.age;
    } else {
      s.vel.y = 0;
    }
    s.vel.x >>= 1;
    s.vel.z >>= 1;
  }
  if (s.age < 2 && rng.next(5) == 0) {
    s.rgb[0] = 48; s.rgb[1] = 48; s.rgb[2] = 64;
  } else {
    for (int c = 0; c < 3; ++c) s.rgb[c] = s.default_rgb[c];
  }
  if (s.lifetime == 0 || --s.lifetime == 0) {
    bool all0 = true;
    for (int c = 0; c < 3; ++c) {
      s.default_rgb[c] = std::max(0, s.default_rgb[c] - s.fade_rate);
      if (s.default_rgb[c]) all0 = false;
    }
    if (all0) s.dead = true;
  }
}

}  // namespace thps::phys

namespace thps::phys {

int shatter_object(const CollisionWorld& col, uint32_t tag, std::vector<GlassShard>& out, const int32_t rgb[3], Prng& rng, std::vector<Face>* broken) {
  int total = 0;
  for (const Face& f : col.faces()) {
    if (f.tag != tag) continue;
    (void)rng.next(5);  // num_splits: drawn for every face of the model, used only by opaque faces
    if (!(f.flags2 & 0x0008)) continue;
    const bool quad = !f.triangle;
    const Vec3i p0{f.v[0][0] * 4096, f.v[0][1] * 4096, f.v[0][2] * 4096}, p1{f.v[1][0] * 4096, f.v[1][1] * 4096, f.v[1][2] * 4096};
    const int pi = quad ? 3 : 2;  // quads pass vertex 3 as the third point
    const Vec3i p2{f.v[pi][0] * 4096, f.v[pi][1] * 4096, f.v[pi][2] * 4096};
    const Vec3i normal{f.n[0], f.n[1], f.n[2]};
    const Vec3i mid{(p1.x + p2.x) >> 1, (p1.y + p2.y) >> 1, (p1.z + p2.z) >> 1};
    const Vec3i start = mid + normal * 500;
    Hit h;
    const int32_t ground_y = col.line(start, {start.x, start.y + 0xbb8000, start.z}, Query::Skater, &h) ? h.point.y : 0x7fffffff;
    total += spawn_glass_shards(out, quad ? 30 : 15, p0, p1, p2, normal, ground_y, rgb, rng);
    if (broken) broken->push_back(f);
  }
  return total;
}

}  // namespace thps::phys
