// Props, pickups, triggers and gaps (clean-room, from the clean-room format spec sections 1-6, 8). All
// fixed-point and deterministic; one call per 30 Hz logic tick, never scaled by dt.
#pragma once
#include <cstdint>
#include <functional>
#include <vector>

#include "collision.h"
#include "fixed.h"

namespace thps::phys {

// --- 1.5 visibility and collision ---------------------------------------------------------------
inline constexpr uint16_t kPropHidden = 0x0001, kPropNonCollidable = 0x0020, kPropHide1P = 0x0041;
inline bool prop_not_collidable(uint16_t flags) { return (flags & kPropHide1P) == kPropHide1P || (flags & kPropNonCollidable) != 0; }
// Opcode 0x0d / 0x8d in one-player mode: show clears both bits, hide sets both.
inline uint16_t prop_set_visible(uint16_t flags, bool visible) { return visible ? uint16_t(flags & ~kPropHide1P) : uint16_t(flags | kPropHide1P); }

// --- 4 pickups -----------------------------------------------------------------------------------
inline constexpr uint16_t kBodyDead = 0x0040, kBodyDeletePending = 0x0080;

struct Pickup {
  int32_t type = 0;
  Vec3i origin, pos;
  int32_t angle_y = 0, spin = 100;
  int32_t wobble_speed = 90, wobble_phase = 0, wobble_amp = 50;
  uint16_t flags = 0, body_flags = 0;
  int32_t lifetime = 0xffff, timer = 0;
  bool dropping = false;
  int16_t sphere_radius = 300;
};

Pickup make_pickup(int32_t type, Vec3i origin, int32_t spin, Prng& rng);  // constructor draws wobble_speed = next(20) + 90
// Per-tick bob/spin/lifetime. Returns true when the entity has been freed this tick (two-tick deferred deletion).
bool pickup_tick(Pickup& p);
void pickup_mark_dead(Pickup& p);
// Nearest pickup along the segment, or -1. A stationary skater collects nothing.
int line_to_sphere(Vec3i old_pos, Vec3i pos, const std::vector<Pickup>& list, int32_t* dist_along = nullptr);

// --- 5.1 trigger regions (edge triggered) ----------------------------------------------------------
struct TriggerRegion {
  uint32_t checksum = 0;
  bool contact = false, latched = false, pulse_limit_set = false;
  int32_t pulse_limit = 0, pulses_received = 0;
  int32_t fires = 0;  // pulses actually dispatched (observable effect)
  void set_initial_pulses(int32_t n) { if (!pulse_limit_set) { pulse_limit = n; pulse_limit_set = true; } }
};
void trigger_begin_sweep(std::vector<TriggerRegion>& regions);
// Returns true when the region's command list ran this call (first contact tick).
bool trigger_hit(TriggerRegion& r);
void trigger_end_sweep(std::vector<TriggerRegion>& regions);
// SEND_PULSE (0x03): counts and dispatches only while the pulse limit allows. Returns true if dispatched.
bool trigger_send_pulse(TriggerRegion& r);

// --- 5.2 gaps ----------------------------------------------------------------------------------------
struct GapEntry {
  int16_t gap_id = -1;
  int16_t score = 0;
};
struct GapAward {
  int16_t gap_id = 0;
  bool immediate = true;
};
struct GapState {
  uint32_t pending_checksum[10] = {};
  int16_t pending_gap_id[10] = {};
  int pending_count = 0;
  int32_t deferred_grind_gap = -1;  // gap id or -1
  std::vector<GapAward> awards;     // awards issued so far (observable)

  // GAP_POLY_HIT executed by a crossed trigger polygon whose own checksum is `self`.
  void poly_hit(uint32_t self, uint32_t target, int16_t gap_id, bool bailing, const std::function<bool(int16_t)>& in_table);
  void on_ground() { pending_count = 0; deferred_grind_gap = -1; }
  void on_bail() { on_ground(); }
  void on_rail();  // awards a deferred grind gap, invalidates air-only gaps
};

// --- 3.2 bouncy dynamic props -------------------------------------------------------------------------
struct BouncyProp {
  int32_t type = 1;  // 1 sawhorse, 2 cone, 3 trash can, 4 chair, 5 wooden box
  uint16_t flags = 0x0111, body_flags = 0x0001, prop_flags = 0x10;
  Vec3i pos, vel;
  int16_t angles[3] = {0, 0, 0}, target[3] = {0, 0, 0};
  int32_t width = 0, height = 0, depth = 0;  // whole units from the model box
  int32_t bounce_count = 0, death_timer = 0;
  bool deleted = false;
  int32_t dead_ticks = 0;
  Vec3i box_min, box_max;  // whole units, unrotated model box
  // Sound events of the last trigger_bounce / bouncy_update (read and cleared by the session): the variant
  // drawn for the SFX choice (-1: none drawn). Cones draw the hit variant on the Warehouse only.
  bool hit_event = false, bounce_event = false, draws_hit_variant = true;
  int32_t hit_variant = -1, bounce_variant = -1;
};
// Sets the tumbling state; `dir` is the skater velocity. Consumes PRNG draws exactly as specified.
void trigger_bounce(BouncyProp& p, Vec3i dir, Prng& rng);
// Skater swept-box sweep (padded 20 units). Triggers the bounce on overlap.
bool bouncy_sweep(BouncyProp& p, Vec3i old_pos, Vec3i pos, Vec3i skater_vel, Prng& rng);
void bouncy_update(BouncyProp& p, const CollisionWorld& col, Prng& rng);

// --- 3.1 glass ------------------------------------------------------------------------------------------
struct GlassShard {
  Vec3i corner[3];
  Vec3i vel;
  int32_t ground_y = 0x7fffffff;
  int32_t age = 0, lifetime = 0, fade_rate = 4;
  int32_t rgb[3] = {0, 0, 0}, default_rgb[3] = {0, 0, 0};
  bool dead = false;
};
// Spawns the shards of one glass face (p0, p1, p2; quads pass vertex 3 as p2). Returns the shard count.
// Shatters every glass face of the static object with model checksum `tag` (props spec 3.1): one `prng(5)`
// per face of the model, then 15 / 30 shards per glass face; the ground probe starts 500 units out along the
// face normal from the midpoint of p1 and p2. Returns the number of shards spawned; `any` is set when a face
// shattered. Faces already broken (flags2 bit 0x0008 clear) are skipped by the caller's flag update.
int shatter_object(const CollisionWorld& col, uint32_t tag, std::vector<GlassShard>& out, const int32_t rgb[3], Prng& rng, std::vector<Face>* broken = nullptr);

int spawn_glass_shards(std::vector<GlassShard>& out, int n, Vec3i p0, Vec3i p1, Vec3i p2, Vec3i normal, int32_t ground_y, const int32_t rgb[3],
                       Prng& rng);
void glass_shard_tick(GlassShard& s, Prng& rng);

}  // namespace thps::phys
