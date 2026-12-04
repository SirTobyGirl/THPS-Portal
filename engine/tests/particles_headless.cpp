// Tier 3: gameplay particles. Expected numbers are the worked examples of the clean-room format spec
// Part B3 and "Headless Verification Examples" item 6 (clean-room spec); no disc needed.
#include <cstdio>

#include "physics/particles.h"

using namespace thps::phys;
static int fails = 0, checks = 0;
#define CHECK(c) do { ++checks; if (!(c)) { std::fprintf(stderr, "FAIL %s:%d %s\n", __FILE__, __LINE__, #c); ++fails; } } while (0)
#define CHECK_EQ(a, b) do { ++checks; const long long x_ = (long long)(a), y_ = (long long)(b); if (x_ != y_) { std::fprintf(stderr, "FAIL %s:%d %s == %s (%lld vs %lld)\n", __FILE__, __LINE__, #a, #b, x_, y_); ++fails; } } while (0)

// The PRNG state only depends on how many draws were taken (the argument only scales the result).
static bool same_state(const Prng& a, int draws) {
  Prng r;
  for (int i = 0; i < draws; ++i) r.next(1);
  return a.seed == r.seed && a.mul == r.mul && a.add == r.add;
}

int main() {
  use_tables(generate_tables());

  // vec_from_mag_dir: magnitude -40 along yaw 0 goes +40 units in z; yaw 1024 (quarter turn) goes +40 in x.
  CHECK(vec_from_mag_dir(-40, {0, 0, 0}) == (Vec3i{0, 0, 163840}));
  CHECK(vec_from_mag_dir(-40, {0, 1024, 0}) == (Vec3i{163840, 0, 0}));
  CHECK_EQ(vec_from_mag_dir(10, {1024, 0, 0}).y, 40960);  // pitch 90 degrees: all vertical

  // (6a) One tick of grinding emits 9 sparks and draws 45 PRNG values.
  {
    Particles ps; Prng rng;
    CHECK_EQ(ps.spawn_grind_sparks(rng, {}, 0), 9);
    CHECK_EQ(ps.active(), 9);
    CHECK(same_state(rng, 45));
    for (const auto& g : ps.sparks()) {
      CHECK(g.lifetime >= 1 && g.lifetime <= 5);
      CHECK(g.g_nibble >= 2 && g.g_nibble <= 6);
      CHECK_EQ(g.pos.y, 0x19000);
    }
    // Update: pos advances by vel, then vel gains gravity and loses 1/8; sparks die at their lifetime.
    GrindSpark first = ps.sparks().back();  // head of the list = newest
    ps.move_all({4096, 8192, 12288});
    const GrindSpark& m = ps.sparks().back();
    CHECK(m.pos == first.pos + first.vel);
    CHECK(m.world_end == (first.pos + Vec3i{4096, 8192, 12288}));
    const int32_t vy = first.vel.y + 4096;
    CHECK_EQ(m.vel.y, vy - (vy >> 3));
    for (int t = 1; t < 5; ++t) { ps.remove_dead(); ps.move_all({}); }
    ps.remove_dead();
    CHECK_EQ(ps.active(), 0);  // every spark lives at most 5 ticks
  }
  // Cap: at 200 live particles nothing spawns and nothing is drawn.
  {
    Particles ps; Prng rng;
    for (int i = 0; i < 23; ++i) ps.spawn_grind_sparks(rng, {}, 0);  // 207 live (the cap is checked before each burst)
    CHECK_EQ(ps.active(), 207);
    Prng before = rng;
    CHECK_EQ(ps.spawn_grind_sparks(rng, {}, 0), 0);
    CHECK(rng.seed == before.seed);
  }

  // (6b) Dust above 0x10000: 6 particles, 18 draws; speed 0x30000 gives gravity 3.
  {
    Particles ps; Prng rng;
    DustParams d; d.pos = {0, 0, 0}; d.vel = {4096, 0, 0}; d.terrain = 5; d.speed = 0x30000;
    CHECK_EQ(ps.spawn_terrain_dust(rng, d), 6);
    CHECK(same_state(rng, 18));
    for (const auto& p : ps.dust()) {
      CHECK_EQ(p.gravity, 3);
      CHECK(p.lifetime >= 0 && p.lifetime <= 19);
      CHECK(p.rgb[0] == 2 && p.rgb[1] == 160 && p.rgb[2] == 32);
      CHECK(p.size == 1 && p.semi_trans);
    }
    // lifetime 0 dies on its first move
    Particles q; q.spawn_terrain_dust(rng, d);
    q.move_all({});
    int dead = 0;
    for (const auto& p : q.dust()) dead += p.dead && p.lifetime <= 1;
    q.remove_dead();
    CHECK(q.active() <= 6 - dead + 0);
    // Too slow, or the wrong terrain: nothing spawns, nothing is drawn.
    Prng r2; Prng ref = r2;
    d.speed = 0x10000;
    CHECK_EQ(ps.spawn_terrain_dust(r2, d), 0);
    d.speed = 0x30000; d.terrain = 4;
    CHECK_EQ(ps.spawn_terrain_dust(r2, d), 0);
    CHECK(r2.seed == ref.seed);
    d.terrain = 6;
    Particles w; CHECK_EQ(w.spawn_terrain_dust(r2, d), 6);
    CHECK(w.dust()[0].rgb[0] == 160 && w.dust()[0].rgb[2] == 160);
    d.terrain = 3;
    Particles e; e.spawn_terrain_dust(r2, d);
    CHECK(e.dust()[0].rgb[0] == 128 && e.dust()[0].rgb[1] == 64 && e.dust()[0].rgb[2] == 32);
  }

  // (6c) A full head blood splat: 50 droplets, 150 draws, gravities 10240..22784, sizes alternating.
  {
    Particles ps; Prng rng;
    CHECK_EQ(ps.spawn_blood(rng, {0, 0, 0}, {}, 0, true, 1000 << 12), 50);
    CHECK(same_state(rng, 150));
    const auto& v = ps.dust();
    CHECK_EQ(v.size(), 50);
    for (int i = 0; i < 50; ++i) {
      CHECK_EQ(v[i].gravity, 10240 + i * 256);
      CHECK_EQ(v[i].size, (i & 1) + 1);
      CHECK(!v[i].semi_trans && v[i].rgb[0] == 72 && v[i].rgb[1] == 0);
      CHECK_EQ(v[i].floor_y, (1000 << 12) - 16384);
      CHECK(v[i].lifetime >= 0 && v[i].lifetime < (i & 7) + 50);
      CHECK_EQ(v[i].pos.y, -122880);
    }
    CHECK_EQ(v[49].gravity, 22784);
    // A probe miss puts the floor 4 units above the hook; a full pool shortens the splat.
    Particles m; Prng r2;
    m.spawn_blood(r2, {0, 5 << 12, 0}, {}, 1, false, 0);
    CHECK_EQ(m.dust()[0].floor_y, (5 << 12) - 16384);
    Particles busy; Prng r3;
    for (int i = 0; i < 20; ++i) busy.spawn_grind_sparks(r3, {}, 0);  // 180 live
    Prng r4;
    CHECK_EQ(busy.spawn_blood(r4, {}, {}, 0, false, 0), 20);
    CHECK(same_state(r4, 60));
    // Droplets stick to the floor once past it and die at their lifetime.
    Particles f; Prng r5;
    f.spawn_blood(r5, {0, 0, 0}, {}, 0, true, 100 << 12);
    for (int t = 0; t < 60; ++t) { f.move_all({}); f.remove_dead(); }
    CHECK_EQ(f.active(), 0);
  }

  // Ripples: only every fourth tick while below the surface; five draws each.
  {
    Particles ps; Prng rng;
    const Vec3i pos{0, 0, 0};
    CHECK(!ps.spawn_water_ripple(rng, pos, 0x19000, 4));    // pos.y + 0x19000 > water_level fails (equal)
    CHECK(!ps.spawn_water_ripple(rng, pos, -0x19000, 5));   // wrong tick
    CHECK(same_state(rng, 0));
    CHECK(ps.spawn_water_ripple(rng, pos, -0x19000, 8));
    CHECK(same_state(rng, 5));
    const WaterRipple& r = ps.ripples()[0];
    CHECK(r.max_radius >= 40 && r.max_radius <= 63);
    CHECK(r.grow_rate >= 4 && r.grow_rate <= 6);
    CHECK_EQ(r.center.y, -0x19000);
    ps.move_all({});
    CHECK_EQ(ps.ripples()[0].radius, r.grow_rate);
    for (int t = 0; t < 20; ++t) { ps.move_all({}); ps.remove_dead(); }
    CHECK_EQ(ps.active(), 0);
  }

  if (fails) { std::fprintf(stderr, "%d of %d checks failed\n", fails, checks); return 1; }
  std::printf("particles_headless: %d checks passed\n", checks);
  return 0;
}
