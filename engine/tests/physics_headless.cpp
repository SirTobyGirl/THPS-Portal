// Tier 3: headless skater physics (Milestone 2B). Every expected number below is derived from the
// formulas of the clean-room format spec section 7.4, 8.4 and 9 (clean-room spec). No disc, no renderer.
#include <cstdint>
#include <cstdlib>
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include <vector>

#include "physics/skater.h"

using namespace thps::phys;

static int fails = 0, checks = 0;
#define CHECK(c) do { ++checks; if (!(c)) { std::fprintf(stderr, "FAIL %s:%d %s\n", __FILE__, __LINE__, #c); ++fails; } } while (0)
#define CHECK_EQ(a, b) do { ++checks; const long long va_ = (long long)(a), vb_ = (long long)(b); \
  if (va_ != vb_) { std::fprintf(stderr, "FAIL %s:%d %s == %s  (%lld vs %lld)\n", __FILE__, __LINE__, #a, #b, va_, vb_); ++fails; } } while (0)

#define CHECK_V(a, b) do { ++checks; const Vec3i va_ = (a), vb_ = (b); if (!(va_ == vb_)) { \
  std::fprintf(stderr, "FAIL %s:%d %s == %s  (%d,%d,%d vs %d,%d,%d)\n", __FILE__, __LINE__, #a, #b, va_.x, va_.y, va_.z, vb_.x, vb_.y, vb_.z); ++fails; } } while (0)

static Vec3i V(int32_t x, int32_t y, int32_t z) { return {x, y, z}; }

// ---------------------------------------------------------------------------------------------
// Synthetic geometry. Perimeter order a,b,c,d; the helper picks the winding that a ray against
// the normal actually hits (the engine winds quads (v0, v1, v3, v2)).
static Face make_quad(const int32_t p[4][3], int16_t nx, int16_t ny, int16_t nz, uint16_t flags2 = 0) {
  Face f{};
  f.triangle = false;
  f.n[0] = nx; f.n[1] = ny; f.n[2] = nz;
  f.flags2 = flags2;
  const int order[2][4] = {{0, 1, 2, 3}, {0, 3, 2, 1}};
  for (int attempt = 0; attempt < 2; ++attempt) {
    for (int k = 0; k < 4; ++k) {
      // perimeter (a,b,c,d) -> (v0,v1,v3,v2)
      const int src = order[attempt][k];
      const int dst = k == 0 ? 0 : (k == 1 ? 1 : (k == 2 ? 3 : 2));
      for (int a = 0; a < 3; ++a) f.v[dst][a] = p[src][a];
    }
    CollisionWorld w;
    w.set_faces({f});
    int64_t cx = 0, cy = 0, cz = 0;
    for (int k = 0; k < 4; ++k) { cx += p[k][0]; cy += p[k][1]; cz += p[k][2]; }
    const Vec3i c{int32_t(cx / 4) << 12, int32_t(cy / 4) << 12, int32_t(cz / 4) << 12};
    const Vec3i off{nx * 8, ny * 8, nz * 8};  // 8 units along the normal
    Hit h;
    if (w.line(c + off, c - off, false, &h)) return f;
  }
  std::fprintf(stderr, "make_quad: no winding hits\n");
  ++fails;
  return f;
}

static CollisionWorld floor_world(uint16_t flags2 = 0, int32_t half = 10000) {
  const int32_t p[4][3] = {{-half, 0, -half}, {half, 0, -half}, {half, 0, half}, {-half, 0, half}};
  CollisionWorld w;
  w.set_faces({make_quad(p, 0, -4096, 0, flags2)});
  return w;
}

static Skater make_skater(bool auto_kick, int32_t truck = 5) {
  Skater sk;
  sk.cfg.stats[0] = 3; sk.cfg.stats[1] = 7; sk.cfg.stats[2] = 7; sk.cfg.stats[3] = 4; sk.cfg.stats[4] = 0;
  sk.cfg.truck_bonus = truck;
  sk.cfg.auto_kick = auto_kick;
  sk.cfg.run_timer = 7230;
  sk.cfg.anim_frames = {12, 12, 29, 31};
  sk.apply_stats();
  sk.spawn(V(0, -122880, 0), 2048);  // facing -Z: front = (0, 0, -4096)
  return sk;
}

// ---------------------------------------------------------------------------------------------
static void test_primitives() {
  CHECK_EQ(fix_mul(4096, 4096), 4096);
  CHECK_EQ(fix_mul(-4096, 2048), -2048);
  CHECK_EQ(fix_mul(123456, 3072), 92592);
  CHECK_EQ(fix_mul(-123456, 8), -242);  // floor, not -241
  CHECK_EQ(fix_mul(2147418112, 4096), 2147418112);
  CHECK_EQ(fix_mul(-1, 1), -1);
  CHECK_EQ(vec_dot(V(100000, -50000, 25000), V(0, -4096, 0)), 50000);
  CHECK_EQ(vec_dot(V(40960, 0, -40960), V(2896, 0, 2896)), 0);

  const int32_t in[8] = {0, -1, 1, 4096, 16777216, 0x3FFFFFFF, 0x40000000, 12345678};
  const int32_t out[8] = {0, 0, 1, 64, 4096, 32765, 32775, 3513};
  for (int i = 0; i < 8; ++i) CHECK_EQ(fast_sqrt(in[i]), out[i]);

  Mat3 m = rot_matrix_yxz(0, 0, 0);
  CHECK(m.m[0][0] == 4096 && m.m[1][1] == 4096 && m.m[2][2] == 4096 && m.m[0][1] == 0 && m.m[2][0] == 0);
  m = rot_matrix_yxz(0, 256, 0);
  const int16_t e1[3][3] = {{3784, 0, 1567}, {0, 4096, 0}, {-1567, 0, 3784}};
  CHECK(std::memcmp(m.m, e1, sizeof e1) == 0);
  m = rot_matrix_yxz(512, 1024, 256);
  const int16_t e2[3][3] = {{1107, 2675, 2896}, {1107, 2675, -2896}, {-3784, 1567, 0}};
  CHECK(std::memcmp(m.m, e2, sizeof e2) == 0);
  m = rot_matrix_yxz(0, -200, 0);
  const int16_t e3[3][3] = {{3905, 0, -1237}, {0, 4096, 0}, {1237, 0, 3905}};
  CHECK(std::memcmp(m.m, e3, sizeof e3) == 0);

  CHECK(normalise_vec(V(0, 0, 0)) == V(4096, 0, 0));
  CHECK(normalise_vec(V(100000, -50000, 25000)) == V(3575, -1787, 893));
  CHECK(normalise_vec(V(30000, 30000, 0)) == V(2896, 2896, 0));
  CHECK(normalise_vec(V(0, 0, 614400)) == V(0, 0, 4095));  // table rounding, spec 1.3

  Prng p;
  const int32_t exp[8] = {99, 63, 81, 0, 79, 86, 64, 91};  // the 8th draw needs the retail arithmetic shifts (ADR-032)
  for (int i = 0; i < 8; ++i) CHECK_EQ(p.next(100), exp[i]);

  // Spec section 5.1 literal: speed_limit(17) for Speed 7.
  Skater sk = make_skater(true);
  CHECK_EQ(sk.speed_limit(17), 157988);
  CHECK_EQ(sk.speed_limit(22), 190902);
  CHECK_EQ(sk.s.max_speed_cap, 302811);
  CHECK_EQ(sk.speed_limit(50), 375222);
}

// Tables are generated from closed-form definitions; pin them so any platform deviation is loud.
static uint64_t fnv(const void* p, size_t n, uint64_t h = 1469598103934665603ull) {
  const uint8_t* b = static_cast<const uint8_t*>(p);
  for (size_t i = 0; i < n; ++i) { h ^= b[i]; h *= 1099511628211ull; }
  return h;
}
static void test_tables() {
  const Tables t = generate_tables();
  CHECK_EQ(t.sqrt_lut.size(), 3072);
  CHECK_EQ(t.sqrt_lut[0], 32775);
  CHECK_EQ(t.sqrt_lut[3071], 65531);
  CHECK_EQ(t.sincos[2 * 1024], 4096);
  CHECK_EQ(t.sincos[2 * 2048 + 1], -4096);
  std::printf("table hashes: sqrt %016llx sincos %016llx\n", (unsigned long long)fnv(t.sqrt_lut.data(), t.sqrt_lut.size() * 2),
              (unsigned long long)fnv(t.sincos.data(), 4096 * 4));
  CHECK_EQ(fnv(t.sqrt_lut.data(), t.sqrt_lut.size() * 2), 0x6d738985ce1215ffull);
  CHECK_EQ(fnv(t.sincos.data(), 4096 * 4), 0xa7d4f816e4a7875bull);
}

static void test_flat_roll() {
  struct Sub { bool auto_kick; uint16_t flags2; int32_t v0, v1, p10, v10, p30, v30; };
  const Sub subs[] = {
      {true, 0, 163840, 163520, 1624092, 160672, 4778708, 154522},
      {false, 0, 163840, 163840, 1638400, 163840, 4915200, 163840},
      {false, 0, 61440, 59520, 534832, 44730, 1207728, 23712},
      {false, 5 << 9, 163840, 159040, 1438461, 121703, 3300710, 67157},
  };
  for (const Sub& sub : subs) {
    CollisionWorld col = floor_world(sub.flags2);
    World w{&col, nullptr};
    Skater sk = make_skater(sub.auto_kick);
    sk.s.state = kGround;
    sk.s.vel = V(0, 0, sub.v0);
    if (sub.auto_kick) sk.s.kick_timer = 20;  // suppress a push so only drag acts (spec b)
    Input in;
    for (int t = 1; t <= 30; ++t) {
      if (sub.auto_kick) sk.s.kick_timer = 20;
      sk.tick(in, w);
      if (t == 1) CHECK_EQ(sk.s.vel.z, sub.v1);
      if (t == 10) { CHECK_EQ(sk.s.pos.z, sub.p10); CHECK_EQ(sk.s.vel.z, sub.v10); }
      if (t == 30) { CHECK_EQ(sk.s.pos.z, sub.p30); CHECK_EQ(sk.s.vel.z, sub.v30); }
    }
    CHECK(sk.s.state == kGround);
  }
}

static void test_push() {
  CollisionWorld col = floor_world();
  World w{&col, nullptr};
  struct Chk { int tick; int anim, fr, kt; int32_t pz, vz; };
  {
    Skater sk = make_skater(true);
    sk.s.state = kGround;
    sk.s.anim_id = 0; sk.s.anim_frame = 0; sk.s.anim_finished = false;
    const Chk c[] = {{10, 1, 11, 11, 204483, 81603}, {25, 3, 17, 16, 1673487, 144341}, {60, 0, 11, 1, 7014896, 166725}};
    Input in;
    int ci = 0;
    for (int t = 1; t <= 60; ++t) {
      sk.tick(in, w);
      if (ci < 3 && t == c[ci].tick) {
        CHECK_EQ(sk.s.anim_id, c[ci].anim);
        CHECK_EQ(sk.s.anim_frame >> 16, c[ci].fr);
        CHECK_EQ(sk.s.kick_timer, c[ci].kt);
        CHECK_EQ(sk.s.pos.z, c[ci].pz);
        CHECK_EQ(sk.s.vel.z, c[ci].vz);
        ++ci;
      }
    }
  }
  {
    Skater sk = make_skater(false);
    sk.s.state = kGround;
    sk.s.anim_id = 0; sk.s.anim_frame = 0; sk.s.anim_finished = false;
    const Chk c[] = {{10, 0, 0, 0, 194798, 76958}, {25, 0, 0, 0, 1791536, 175262}, {60, 0, 0, 0, 8245194, 191646}};
    Input in;
    in.flip = true;
    int ci = 0;
    for (int t = 1; t <= 60; ++t) {
      sk.tick(in, w);
      if (ci < 3 && t == c[ci].tick) {
        CHECK_EQ(sk.s.pos.z, c[ci].pz);
        CHECK_EQ(sk.s.vel.z, c[ci].vz);
        ++ci;
      }
    }
  }
}

static void test_turn() {
  CollisionWorld col = floor_world();
  World w{&col, nullptr};
  Skater sk = make_skater(false, 1);
  sk.s.state = kGround;
  sk.s.vel = V(0, 0, 122880);
  Input in;
  in.left = true;
  struct Chk { int tick; int32_t lean, turn; Vec3i front, vel, pos; };
  const Chk c[] = {
      {1, -10240, -3, V(19, 0, -4096), V(-570, 0, 122880), V(0, -122880, 122880)},
      {5, -51200, -13, V(244, 0, -4091), V(-7347, 0, 122669), V(-9964, -122880, 614427)},
      {10, -102400, -25, V(870, 0, -4006), V(-26265, 0, 120110), V(-80030, -122880, 1224865)},
  };
  int ci = 0;
  for (int t = 1; t <= 10; ++t) {
    sk.tick(in, w);
    if (ci < 3 && t == c[ci].tick) {
      CHECK_EQ(sk.s.lean_angle, c[ci].lean);
      CHECK_EQ(sk.s.lean_angle >> 12, c[ci].turn);
      CHECK_V(sk.s.front, c[ci].front);
      CHECK_V(sk.s.vel, c[ci].vel);
      CHECK_V(sk.s.pos, c[ci].pos);
      ++ci;
    }
  }
}

static void test_ollie(bool auto_kick) {
  CollisionWorld col = floor_world();
  World w{&col, nullptr};
  Skater sk = make_skater(auto_kick);
  sk.s.state = kGround;
  sk.s.vel = V(0, 0, 122880);
  if (auto_kick) sk.s.kick_timer = 20;
  int launch = -1, apex = -1, land = -1;
  int32_t apex_y = 0;
  for (int t = 0; t < 40; ++t) {
    if (auto_kick) sk.s.kick_timer = 20;
    Input in;
    in.ollie = t <= 9;
    const State before = sk.s.state;
    sk.tick(in, w);
    if (t == 10) {
      CHECK(sk.s.state == kInAir);
      if (!auto_kick) {
        CHECK_V(sk.s.pos, V(0, -251904, 1351680));
        CHECK_V(sk.s.vel, V(0, -116024, 122880));
      }
      launch = t;
    }
    if (t == 11 && !auto_kick) {
      CHECK_V(sk.s.pos, V(0, -367928, 1474560));
      CHECK_V(sk.s.vel, V(0, -103024, 122880));
    }
    if (t == 19) {
      apex = t;
      apex_y = sk.s.pos.y;
      CHECK_EQ(sk.s.pos.y, -828120);
      if (!auto_kick) { CHECK_V(sk.s.pos, V(0, -828120, 2457600)); CHECK_V(sk.s.vel, V(0, 976, 122880)); }
    }
    if (before == kInAir && sk.s.state == kGround && land < 0) {
      land = t;
      if (!auto_kick) {
        CHECK_V(sk.s.pos, V(0, -122888, 3897045));
        CHECK_V(sk.s.vel, V(0, 0, 122880));
      } else {
        CHECK_V(sk.s.pos, V(0, -122888, 3832679));
        CHECK_V(sk.s.vel, V(0, 0, 120505));
      }
    }
  }
  CHECK_EQ(launch, 10);
  CHECK_EQ(apex, 19);
  CHECK_EQ(-122880 - apex_y, 705240);
  CHECK_EQ(land, 31);
}

static void test_free_fall() {
  {
    CollisionWorld col = floor_world();
    World w{&col, nullptr};
    Skater sk = make_skater(true);
    sk.s.pos = sk.s.old_pos = sk.s.safe_pos = V(0, -409600, 0);
    sk.s.state = kInAir;
    Input in;
    for (int t = 1; t <= 8; ++t) {
      sk.tick(in, w);
      if (t == 1) { CHECK_V(sk.s.pos, V(0, -409600, 0)); CHECK_V(sk.s.vel, V(0, 13000, 0)); }
      if (t == 5) { CHECK_V(sk.s.pos, V(0, -279600, 0)); CHECK_V(sk.s.vel, V(0, 65000, 0)); }
    }
    CHECK(sk.s.state == kGround);
    CHECK_V(sk.s.pos, V(0, -122891, 0));
    CHECK_V(sk.s.vel, V(0, 0, 0));
    CHECK_V(sk.s.up, V(0, -4096, 0));
    CHECK_V(sk.s.front, V(0, 0, -4096));
  }
  {
    // 30 degree slope through the origin, normal (2048, -3547, 0).
    const int32_t p[4][3] = {{0, 0, -10000}, {10000, 5774, 0}, {0, 0, 10000}, {-10000, -5774, 0}};
    CollisionWorld col;
    col.set_faces({make_quad(p, 2048, -3547, 0)});
    World w{&col, nullptr};
    Skater sk = make_skater(true);
    sk.s.pos = sk.s.old_pos = sk.s.safe_pos = V(0, -409600, 0);
    sk.s.state = kInAir;
    Input in;
    for (int t = 1; t <= 8; ++t) sk.tick(in, w);
    CHECK(sk.s.state == kGround);
    CHECK_V(sk.s.pos, V(61440, -106421, 0));
    CHECK_V(sk.s.vel, V(39402, 22760, 0));
    CHECK_V(sk.s.up, V(2048, -3547, 0));
    CHECK_V(sk.s.front, V(0, 0, -4096));
    CHECK(!sk.s.bailing);
  }
}

static CollisionWorld wall_world() {
  // Floor plus a vertical non-skateable wall at z = 200 facing -Z.
  const int32_t fl[4][3] = {{-10000, 0, -10000}, {10000, 0, -10000}, {10000, 0, 10000}, {-10000, 0, 10000}};
  const int32_t wl[4][3] = {{-10000, -10000, 200}, {10000, -10000, 200}, {10000, 10000, 200}, {-10000, 10000, 200}};
  CollisionWorld col;
  col.set_faces({make_quad(fl, 0, -4096, 0), make_quad(wl, 0, 0, -4096, 0x0100)});
  return col;
}

static void test_walls() {
  CollisionWorld col = wall_world();
  World w{&col, nullptr};
  {  // ground, 45 degree glancing hit
    Skater sk = make_skater(true);
    sk.s.rot_mat = mul_matrix(sk.s.rot_mat, rot_matrix_yxz(0, 512, 0));
    sk.s.right = sk.s.rot_mat.col(0); sk.s.up = sk.s.rot_mat.col(1); sk.s.front = sk.s.rot_mat.col(2);
    CHECK_V(sk.s.front, V(-2896, 0, -2896));
    sk.s.state = kGround;
    sk.s.pos = sk.s.old_pos = sk.s.safe_pos = V(0, -122880, 190 * 4096);
    sk.s.vel = V(86880, 0, 86880);
    Input in;
    sk.tick(in, w);
    CHECK_V(sk.s.vel, V(86880, 0, -205));
    CHECK_V(sk.s.front, V(-4093, 0, 156));
  }
  {  // ground, head-on
    Skater sk = make_skater(true);
    sk.s.state = kGround;
    sk.s.pos = sk.s.old_pos = sk.s.safe_pos = V(0, -122880, 190 * 4096);
    sk.s.vel = V(0, 0, 122880);
    Input in;
    sk.tick(in, w);
    CHECK_V(sk.s.vel, V(0, 0, -205));
    CHECK_V(sk.s.front, V(3905, 0, 1237));
  }
  {  // air, 45 degree hit, fresh PRNG: prng_next(3) == 2, no jitter
    Skater sk = make_skater(true);
    sk.s.rot_mat = mul_matrix(sk.s.rot_mat, rot_matrix_yxz(0, 512, 0));
    sk.s.right = sk.s.rot_mat.col(0); sk.s.up = sk.s.rot_mat.col(1); sk.s.front = sk.s.rot_mat.col(2);
    sk.s.state = kInAir;
    sk.s.pos = sk.s.old_pos = sk.s.safe_pos = V(0, -409600, 190 * 4096);
    sk.s.vel = V(86880, 0, 86880);
    Input in;
    sk.tick(in, w);
    // pos = hit + N (one unit off the wall); the hit z is within a few raw units of the wall plane.
    CHECK(sk.s.pos.z >= 200 * 4096 - 4096 - 16 && sk.s.pos.z <= 200 * 4096 - 4096 + 16);
    CHECK_V(sk.s.vel, V(86880, 0, -1229));
    CHECK_V(sk.s.front, V(-4093, 0, 156));
  }
}

static RailGraph three_point_rail() {
  RailGraph g;
  g.nodes = {{V(0, 0, 0), 1}, {V(0, 0, 614400), 2}, {V(163840, 0, 1024000), -1}};
  g.chains = {{0, 0, {}, {}}};
  g.finish();
  return g;
}

static void test_rail() {
  RailGraph g = three_point_rail();
  World w{nullptr, &g};
  Skater sk = make_skater(false);
  sk.cfg.safety_floor = false;
  sk.s.state = kInAir;
  sk.s.air_armed_for_grind = true;
  sk.s.vel = V(0, 20000, 122880);
  sk.s.rail_candidate_valid = true;
  sk.s.rail_pos = V(0, 0, 40960);
  sk.s.rail_dir = V(0, 0, 4095);
  sk.s.rail_node = 0;
  sk.s.rail_start_node = 0;
  sk.s.prev_rail_start = -1;
  Input in;
  in.grind = true;
  struct Chk { State st; int seg; Vec3i pos, vel; int32_t bal, bvel, lock, rt; };
  const Chk c[] = {
      {kOnRail, 0, V(0, -102400, 212896), V(0, 0, 171936), 0, 33, 0, 1},
      {kOnRail, 0, V(0, -102400, 384748), V(0, 0, 171852), 25, 33, 0, 2},
      {kOnRail, 0, V(0, -102400, 556516), V(0, 0, 171768), 50, 33, 0, 3},
      {kOnRail, 1, V(59176, -102400, 762321), V(59176, 0, 147921), 76, 33, 0, 4},
      {kOnRail, 1, V(118321, -102400, 910165), V(59145, 0, 147844), 102, 33, 0, 5},
      {kInAir, 1, V(118321, -102400, 910165), V(59114, 0, 147767), 130, 33, 5, 6},
  };
  for (int t = 0; t < 6; ++t) {
    sk.tick(in, w);
    CHECK(sk.s.state == c[t].st);
    CHECK_V(sk.s.pos, c[t].pos);
    CHECK_V(sk.s.vel, c[t].vel);
    CHECK_EQ(sk.s.balance, c[t].bal);
    CHECK_EQ(sk.s.balance_vel, c[t].bvel);
    CHECK_EQ(sk.s.regrab_lockout, c[t].lock);
    CHECK_EQ(sk.s.rail_time, c[t].rt);
  }
}

// Nearest-rail query + attach from a free skater (not bit-exact in the spec; behaviour only).
static void test_rail_scan_attach() {
  RailGraph g = three_point_rail();
  CollisionWorld col = floor_world(0, 100000);
  World w{&col, &g};
  Skater sk = make_skater(false);
  sk.s.state = kInAir;
  sk.s.air_armed_for_grind = true;
  sk.s.pos = sk.s.old_pos = sk.s.safe_pos = V(0, -102400 - 20000, 40960);
  sk.s.vel = V(0, 20000, 122880);
  Input in;
  in.grind = true;
  bool attached = false;
  for (int t = 0; t < 10 && !attached; ++t) {
    sk.tick(in, w);
    attached = sk.s.state == kOnRail;
  }
  CHECK(attached);
  CHECK(sk.s.on_rail_flag);
  CHECK_EQ(sk.s.pos.y, -0x19000);
}

static uint64_t hash_state(const Skater& sk) {
  uint64_t h = 1469598103934665603ull;
  const SkaterState& s = sk.s;
  auto add = [&](const void* p, size_t n) { h = fnv(p, n, h); };
  auto i32 = [&](int32_t v) { add(&v, 4); };
  i32(sk.sim_clock);
  const uint8_t flags[] = {s.state, s.old_state, s.bailing, s.terrain_id, s.crouched, s.jump_pending, s.on_rail_flag, uint8_t(s.stance_flags)};
  add(flags, sizeof flags);
  for (const Vec3i* v : {&s.pos, &s.old_pos, &s.vel, &s.acc}) { i32(v->x); i32(v->y); i32(v->z); }
  add(s.rot_mat.m, sizeof s.rot_mat.m);
  i32(s.lean_angle); i32(s.jump_strength); i32(s.kick_timer); i32(s.same_normal_ticks);
  i32(s.rail_node); i32(s.rail_time); i32(s.balance); i32(s.balance_vel); i32(s.regrab_lockout);
  i32(s.anim_id); i32(s.anim_frame);
  i32(int32_t(sk.rng.seed)); i32(int32_t(sk.rng.mul)); i32(int32_t(sk.rng.add));
  return h;
}

static void check_invariants(const Skater& sk) {
  const SkaterState& s = sk.s;
  CHECK(vec_speed(s.vel) <= sk.speed_limit(50) + 64);
  for (int c = 0; c < 3; ++c) {
    const Vec3i v = s.rot_mat.col(c);
    const int32_t sq = vec_dot(v, v);
    CHECK(sq >= 3900 && sq <= 4296);
  }
  for (int i = 0; i < 3; ++i) CHECK(std::abs(int64_t(s.pos[i])) < 0x40000000);
  if (s.state == kOnRail) CHECK(s.on_rail_flag && std::abs(s.balance) <= 4000);
  if (s.state == kGround) CHECK(s.balance == 0 && s.balance_vel == 0 && !s.on_rail_flag);
  CHECK(s.jump_strength >= 0);
}

static uint64_t run_determinism(std::vector<uint64_t>* checkpoints, bool verify_invariants) {
  // Flat floor inside four walls, plus the 3-point rail.
  const int32_t fl[4][3] = {{-50000, 0, -50000}, {50000, 0, -50000}, {50000, 0, 50000}, {-50000, 0, 50000}};
  std::vector<Face> faces{make_quad(fl, 0, -4096, 0)};
  const int32_t H = 40000;
  const int32_t walls[4][4][3] = {
      {{-H, -9000, -H}, {H, -9000, -H}, {H, 9000, -H}, {-H, 9000, -H}},
      {{-H, -9000, H}, {H, -9000, H}, {H, 9000, H}, {-H, 9000, H}},
      {{-H, -9000, -H}, {-H, -9000, H}, {-H, 9000, H}, {-H, 9000, -H}},
      {{H, -9000, -H}, {H, -9000, H}, {H, 9000, H}, {H, 9000, -H}}};
  const int16_t wn[4][3] = {{0, 0, 4096}, {0, 0, -4096}, {4096, 0, 0}, {-4096, 0, 0}};
  for (int i = 0; i < 4; ++i) faces.push_back(make_quad(walls[i], wn[i][0], wn[i][1], wn[i][2], 0x0100));
  CollisionWorld col;
  col.set_faces(faces);
  RailGraph g = three_point_rail();
  World w{&col, &g};
  Skater sk = make_skater(true, 3);
  sk.s.state = kGround;
  sk.s.vel = V(0, 0, 90000);
  for (int t = 0; t < 1000; ++t) {
    const int ph = t % 100;
    Input in;
    in.flip = ph < 30;
    in.left = ph >= 30 && ph < 45;
    in.ollie = ph >= 45 && ph < 55;
    in.hold_spin_r = ph >= 55 && ph < 75;
    in.down = ph >= 75 && ph < 90;
    sk.tick(in, w);
    if (verify_invariants) check_invariants(sk);
    if ((t + 1) % 100 == 0) checkpoints->push_back(hash_state(sk));
  }
  return hash_state(sk);
}

static void test_determinism() {
  std::vector<uint64_t> a, b;
  const uint64_t ha = run_determinism(&a, true), hb = run_determinism(&b, false);
  CHECK(ha == hb);
  CHECK(a == b);
  CHECK_EQ(a.size(), 10);
  std::printf("determinism hash after 1000 ticks: %016llx\n", (unsigned long long)ha);
  // Golden value: identical on every platform/compiler by construction. Update it deliberately (and
  // say why in decisions.md) whenever simulation behaviour is meant to change.
  CHECK(ha == 0x1bb45a289d5baea3ull);  // ADR-036: bails now recover and are locked out (was: stayed bailing forever)
}

int main() {
  test_primitives();
  test_tables();
  test_flat_roll();
  test_push();
  test_turn();
  test_ollie(false);
  test_ollie(true);
  test_free_fall();
  test_walls();
  test_rail();
  test_rail_scan_attach();
  test_determinism();
  std::printf("physics_headless: %d checks, %d failed\n", checks, fails);
  return fails ? 1 : 0;
}
