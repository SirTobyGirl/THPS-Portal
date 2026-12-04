#include "particles.h"

#include <algorithm>
#include <cmath>

namespace thps::phys {
namespace {

int32_t rsin(int32_t a) { int32_t s, c; sincos_lookup(a & 0xFFFF, &s, &c); return s; }
int32_t rcos(int32_t a) { int32_t s, c; sincos_lookup(a & 0xFFFF, &s, &c); return c; }

// calc_spark_vel: the trajectory plus up to three cone draws (axes with a zero cone draw nothing).
Vec3i calc_spark_vel(Prng& rng, int32_t mag, Vec3i traj, Vec3i cone) {
  Vec3i d = traj;
  for (int c = 0; c < 3; ++c)
    if (cone[c] != 0) d[c] += rng.next(cone[c]) - (cone[c] >> 1);
  return vec_from_mag_dir(mag, d);
}

// The shared per-tick drag: velocity loses one eighth (arithmetic shift per axis).
void drag(Vec3i& v) {
  v.x -= v.x >> 3;
  v.y -= v.y >> 3;
  v.z -= v.z >> 3;
}

SparkParticle make_spark(Prng& rng, Vec3i pos, Vec3i traj, Vec3i cone, int32_t vel_param, int32_t gravity, int32_t life_param) {
  SparkParticle p;
  p.pos = pos;
  const int32_t mag = vel_param < 0 ? -((-vel_param >> 1) + rng.next(-vel_param)) : vel_param;
  p.vel = calc_spark_vel(rng, mag, traj, cone);
  p.gravity = gravity;
  p.lifetime = rng.next(life_param);
  return p;
}

}  // namespace

Vec3i vec_from_mag_dir(int32_t mag, Vec3i dir) {
  const int32_t cx = rcos(dir.x), sx = rsin(dir.x);
  return {-(((mag * cx) >> 12) * rsin(dir.y)), mag * sx, -(((mag * cx) >> 12) * rcos(dir.y))};
}

int32_t heading_brads(Vec3i front) {
  const double a = std::atan2(static_cast<double>(front.x), static_cast<double>(front.z));
  return static_cast<int32_t>(std::lround(a * 4096.0 / 6.283185307179586)) & 0xFFF;
}

int Particles::spawn_grind_sparks(Prng& rng, Vec3i skater_pos, int32_t heading) {
  (void)skater_pos;  // sparks are stored relative to the skater and follow it (world ends are refreshed in move_all)
  if (active() >= kParticleCap) return 0;
  const Vec3i traj{0, heading, 0}, cone{450, 900, 0};
  for (int i = 0; i < 9; ++i) {
    GrindSpark g;
    g.pos = {0, 0x19000, 0};  // 25 units down, at the board trucks
    g.old_pos = g.pos;
    const int32_t mag = -(20 + rng.next(40));             // draw 1
    g.vel = calc_spark_vel(rng, mag, traj, cone);         // draws 2 and 3
    g.lifetime = rng.next(5) + 1;                         // draw 4
    g.g_nibble = static_cast<uint8_t>((rng.next(159) >> 5) + 2);  // draw 5
    sparks_.push_back(g);
  }
  return 9;
}

int Particles::spawn_terrain_dust(Prng& rng, const DustParams& d, int32_t free_heap) {
  if (active() >= kParticleCap || d.speed <= 0x10000) return 0;
  if (d.terrain != 3 && d.terrain != 5 && d.terrain != 6) return 0;
  const Vec3i traj{0, d.heading, 0}, cone{512, 4096, 0};
  int n = 0;
  for (int i = 0; i < 6; ++i) {
    if (free_heap <= 10000) continue;
    SparkParticle p = make_spark(rng, d.pos, traj, cone, 20, d.speed >> 16, 20);
    p.vel = p.vel + d.vel;
    p.size = 1;
    p.semi_trans = true;
    const uint8_t grass[3] = {2, 160, 32}, water[3] = {160, 160, 160}, dirt[3] = {128, 64, 32};
    const uint8_t* c = d.terrain == 5 ? grass : (d.terrain == 6 ? water : dirt);
    std::copy(c, c + 3, p.rgb);
    dust_.push_back(p);
    ++n;
  }
  return n;
}

int Particles::spawn_blood(Prng& rng, Vec3i hook_pos, Vec3i skater_vel, int body_part, bool floor_hit, int32_t floor_hit_y, int32_t max_bits,
                           int32_t free_heap) {
  if (active() >= kParticleCap || free_heap < 10000) return 0;
  const int32_t floor_y = floor_hit ? floor_hit_y - 16384 : hook_pos.y - 16384;
  Vec3i origin = hook_pos;
  origin.y -= 122880;
  const Vec3i traj{-1024, 0, 0}, cone = body_part == 1 ? Vec3i{1600, 1600, 0} : Vec3i{1200, 800, 0};
  const int32_t count = std::min(max_bits, kParticleCap - active());
  for (int32_t i = 0; i < count; ++i) {
    SparkParticle p = make_spark(rng, origin, traj, cone, (i >> 2) + 14, 10240 + i * 256, (i & 7) + 50);
    p.size = (i & 1) + 1;
    p.semi_trans = false;
    p.rgb[0] = 72;
    p.vel = p.vel + skater_vel;
    p.floor_y = floor_y;
    dust_.push_back(p);
  }
  return count;
}

bool Particles::spawn_water_ripple(Prng& rng, Vec3i pos, int32_t water_level, uint32_t logic_tick) {
  if (!(pos.y + 0x19000 > water_level) || (logic_tick & 3) != 0 || active() >= kParticleCap) return false;
  WaterRipple r;
  const int32_t offset = rng.next(24) + 16;
  const int32_t ang = rng.next(4096) & 4095;
  r.center = {pos.x + offset * rsin(ang), water_level, pos.z + offset * rcos(ang)};
  r.max_radius = rng.next(24) + 40;
  r.grow_rate = rng.next(3) + 4;
  r.ring_angle = rng.next(4096);
  ripples_.push_back(r);
  return true;
}

void Particles::move_all(Vec3i parent_pos) {
  for (auto it = dust_.rbegin(); it != dust_.rend(); ++it) {  // PixelList, head (newest) first
    SparkParticle& p = *it;
    const Vec3i n = p.pos + p.vel;
    if (p.floor_y != 0 && p.floor_y < n.y) {
      p.pos.y = p.floor_y;  // sticks to the floor
    } else {
      p.pos = n;
      p.vel.y += p.gravity;
      drag(p.vel);
    }
    if (++p.age >= p.lifetime) p.dead = true;
  }
  for (auto it = ripples_.rbegin(); it != ripples_.rend(); ++it) {  // PolyLineList
    it->radius += it->grow_rate;
    if (it->radius >= it->max_radius) it->dead = true;
  }
  for (auto it = sparks_.rbegin(); it != sparks_.rend(); ++it) {  // GLineList
    GrindSpark& g = *it;
    g.old_pos = g.pos;
    g.world_end = g.old_pos + parent_pos;
    g.pos = g.pos + g.vel;
    g.world_start = g.pos + parent_pos;
    g.vel.y += 4096;
    drag(g.vel);
    if (++g.age >= g.lifetime) g.dead = true;
  }
}

void Particles::remove_dead() {
  std::erase_if(dust_, [](const SparkParticle& p) { return p.dead; });
  std::erase_if(sparks_, [](const GrindSpark& p) { return p.dead; });
  std::erase_if(ripples_, [](const WaterRipple& p) { return p.dead; });
}

}  // namespace thps::phys
