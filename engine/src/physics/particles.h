// Gameplay particles (clean-room, from the clean-room format spec Part B3): grind sparks, terrain dust and
// spray, blood splats and water ripples. Deterministic: every random draw comes from the shared PRNG in
// the exact order and count the spec lists, so the stream stays in step with the rest of the simulation.
// Lists keep the retail "newest at the head" order: the head is the back of each vector.
#pragma once
#include <cstdint>
#include <vector>

#include "fixed.h"

namespace thps::phys {

inline constexpr int32_t kParticleCap = 200;  // global live-particle cap, checked by every spawner

// Spec B3.1: velocity from a magnitude and Euler brads (4096 = 360 degrees); y is Q20.12 +Y down.
Vec3i vec_from_mag_dir(int32_t mag, Vec3i dir_brads);
// Brads of the horizontal direction (sin, cos) = (x, z) of `front`, used as the skater's spark yaw.
int32_t heading_brads(Vec3i front);

struct SparkParticle {  // terrain dust, grass, water spray and blood droplets (PixelList)
  Vec3i pos, vel;
  int32_t gravity = 0;  // added to vel.y each tick (Q20.12)
  int32_t floor_y = 0;  // 0: no floor
  int32_t age = 0, lifetime = 0;
  uint8_t rgb[3] = {0, 0, 0};
  int32_t size = 1;     // 1: 1x1 tile, 2: 2x2 tile
  bool semi_trans = true, dead = false;
};

struct GrindSpark {  // GLineList: a short streak from its start (orange) to its tail (black)
  Vec3i pos, old_pos, vel;        // relative to the parent (the skater)
  Vec3i world_start, world_end;   // refreshed by move_all
  int32_t age = 0, lifetime = 0;
  uint8_t g_nibble = 2;           // start colour: R 0x80, G g_nibble << 4, B 0
  bool dead = false;
};

struct WaterRipple {  // PolyLineList: 12-segment ring on the water surface
  Vec3i center;
  int32_t radius = 0, max_radius = 0, grow_rate = 0, ring_angle = 0;
  bool dead = false;
  int32_t intensity() const { return max_radius > 0 ? ((max_radius - radius) << 8) / max_radius : 0; }  // 0..256
};

struct DustParams {  // inputs of one terrain-dust tick
  Vec3i pos, vel;
  int32_t heading = 0;  // skater yaw in brads (heading_brads)
  int terrain = 0;      // 3 dirt, 5 grass, 6 water
  int32_t speed = 0;    // vec_speed(vel), Q20.12 per tick
};

class Particles {
 public:
  int32_t active() const { return static_cast<int32_t>(dust_.size() + sparks_.size() + ripples_.size()); }
  // Each returns the number of particles created (0 when gated off). None of them draws when gated.
  int spawn_grind_sparks(Prng& rng, Vec3i skater_pos, int32_t heading);                      // 9 sparks, 45 draws
  int spawn_terrain_dust(Prng& rng, const DustParams& p, int32_t free_heap = 1 << 20);        // 6 particles, 18 draws
  // Blood: `body_part` 0 head, 1 body; `floor_hit` / `floor_hit_y` are the downward probe result.
  int spawn_blood(Prng& rng, Vec3i hook_pos, Vec3i skater_vel, int body_part, bool floor_hit, int32_t floor_hit_y, int32_t max_bits = 50,
                  int32_t free_heap = 1 << 20);
  bool spawn_water_ripple(Prng& rng, Vec3i skater_pos, int32_t water_level, uint32_t logic_tick);  // 5 draws every 4th tick
  void move_all(Vec3i parent_pos);  // spec B3.1 order: PixelList, PolyLineList, GLineList
  void remove_dead();
  void clear() { dust_.clear(); sparks_.clear(); ripples_.clear(); }
  const std::vector<SparkParticle>& dust() const { return dust_; }
  const std::vector<GrindSpark>& sparks() const { return sparks_; }
  const std::vector<WaterRipple>& ripples() const { return ripples_; }

 private:
  std::vector<SparkParticle> dust_;
  std::vector<GrindSpark> sparks_;
  std::vector<WaterRipple> ripples_;
};

}  // namespace thps::phys
