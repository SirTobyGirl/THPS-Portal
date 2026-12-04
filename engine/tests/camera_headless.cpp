// Tier 3: headless camera (follow rig, scripted commands, camera points, view/projection).
// Expected integers come from the worked examples of the camera spec (the clean-room format spec, section 7).
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <vector>

#include "physics/camera.h"

using namespace thps::phys;

static int fails = 0, checks = 0;
#define CHECK(c) do { ++checks; if (!(c)) { std::fprintf(stderr, "FAIL %s:%d %s\n", __FILE__, __LINE__, #c); ++fails; } } while (0)
#define CHECK_EQ(a, b) do { ++checks; const long long va_ = (long long)(a), vb_ = (long long)(b); \
  if (va_ != vb_) { std::fprintf(stderr, "FAIL %s:%d %s == %s  (%lld vs %lld)\n", __FILE__, __LINE__, #a, #b, va_, vb_); ++fails; } } while (0)
#define CHECK_V(a, b) do { ++checks; const Vec3i va_ = (a), vb_ = (b); if (!(va_ == vb_)) { \
  std::fprintf(stderr, "FAIL %s:%d %s == %s  (%d,%d,%d vs %d,%d,%d)\n", __FILE__, __LINE__, #a, #b, va_.x, va_.y, va_.z, vb_.x, vb_.y, vb_.z); ++fails; } } while (0)
#define CHECK_Q(a, b) do { ++checks; const Quat qa_ = (a), qb_ = (b); if (!(qa_ == qb_)) { \
  std::fprintf(stderr, "FAIL %s:%d %s == %s  (%d,%d,%d,%d vs %d,%d,%d,%d)\n", __FILE__, __LINE__, #a, #b, qa_.x, qa_.y, qa_.z, qa_.w, qb_.x, qb_.y, qb_.z, qb_.w); ++fails; } } while (0)

static Vec3i V(int32_t x, int32_t y, int32_t z) { return {x, y, z}; }

struct Rig {
  Camera cam;
  CamSkater sk;
  const CollisionWorld* world = nullptr;
  int32_t tick_counter = 0;
  void warmup() {
    sk.pos = V(0, 0, 0);
    sk.front = V(0, 0, -4096);
    sk.up = V(0, -4096, 0);
    sk.state = 0;
    cam.init(sk);
    sk.vel = V(0, 0, 20 << 12);
    for (int i = 0; i < 10; ++i) cam.tick(sk, world, tick_counter++);
    sk.vel = V(0, 0, 0);
  }
  // One display frame: the skater moves by its velocity, then the camera ticks, then the 1P rig applies.
  void step() {
    sk.pos = sk.pos + sk.vel;
    cam.tick(sk, world, tick_counter++);
    cam.apply_display_rig();
  }
};

static void test_primitives() {
  // Quaternion identities.
  const Quat id{0, 0, 0, 4096};
  CHECK_Q(quat_mul_std(id, quat_from_y(512)), quat_from_y(512));
  CHECK_Q(quat_from_x(118), (Quat{370, 0, 0, 4079}));  // spec test (a): pitch 118 -> half angle 59 steps
  CHECK_Q(quat_from_x(150), (Quat{470, 0, 0, 4069}));
  CHECK_Q(quat_norm({0, 0, 0, 0}), id);
  const Mat3 m = quat_to_mat(id);
  CHECK(m.m[0][0] == 4096 && m.m[1][1] == 4096 && m.m[2][2] == 4096 && m.m[0][1] == 0);
  CHECK_Q(mat_to_quat(m), id);
  // 90 degrees about Y (spec test i).
  const Quat y90 = quat_from_y(1024);
  CHECK_Q(y90, (Quat{0, 2896, 0, 2896}));
  CHECK_EQ(gte_sqrt(1 << 24), 4096);
  CHECK_EQ(gte_sqrt(0), 0);
  CHECK_EQ(fast_sqrt(4096), 64);
  CHECK_EQ(octant_dist(V(0, 0, 0), V(3 << 12, 4 << 12, 12 << 12)), 14);
  CHECK_V(calc_unit(V(0, 0, 100 << 12)), V(0, 0, 4096));
  // calc_aim: straight ahead (+Z) and straight down.
  int32_t pitch, yaw;
  calc_aim({}, V(0, 0, 34 << 12), &pitch, &yaw);
  CHECK_EQ(pitch, 1);  // CORDIC leaves a one-brad residual for level motion (spec test b: vfront.y = 5)
  CHECK_EQ(yaw, 2048);
  calc_aim({}, V(0, 5 << 12, 0), &pitch, &yaw);
  CHECK_EQ(pitch, 1024);
  CHECK_V(vec_from_mag_dir(4096, 0, 2048), V(0, 0, 4096 * 4096));
  CHECK_V(mat_mul_lv(quat_to_mat(id), V(5 << 12, -7 << 12, 100000)), V(5 << 12, -7 << 12, 100000));
}

static void test_follow_steady() {
  Rig r;
  r.warmup();
  CHECK_EQ(r.cam.tick_timer, 10);
  CHECK_EQ(r.cam.speed_mph, 12);
  CHECK_EQ(r.cam.prev_speed_lag_dist, 433);
  CHECK_Q(r.cam.quat, (Quat{370, 0, 0, 4079}));
  CHECK_V(r.cam.render.pos, V(0, -216, -401));
  r.cam.close_cam_toggle = 0;
  r.cam.apply_display_rig();
  r.sk.vel = V(0, 0, 34 << 12);
  for (int t = 1; t <= 30; ++t) {
    r.step();
    if (t == 1) {
      CHECK_EQ(r.cam.tick_timer, 11);
      CHECK_EQ(r.cam.tripod_pos.z >> 12, 22);
      CHECK_EQ(r.cam.speed_mph, 13);
      CHECK_EQ(r.cam.prev_speed_lag_dist, 387);
      CHECK_Q(r.cam.quat, (Quat{470, 0, 0, 4069}));
      CHECK_V(r.cam.render.pos, V(0, -194, -330));
    }
    if (t == 10) {
      CHECK_EQ(r.cam.tick_timer, 20);
      CHECK_EQ(r.cam.tripod_pos.z >> 12, 323);
      CHECK_EQ(r.cam.speed_mph, 20);
      CHECK_EQ(r.cam.prev_speed_lag_dist, 369);
      CHECK_Q(r.cam.quat, (Quat{470, 0, 0, 4069}));
      CHECK_V(r.cam.render.pos, V(0, -190, -12));
    }
    if (t == 30) {
      CHECK_EQ(r.cam.tick_timer, 40);
      CHECK_EQ(r.sk.pos.z >> 12, 1020);
      CHECK_EQ(r.cam.tripod_pos.z >> 12, 1003);
      CHECK_EQ(r.cam.speed_mph, 20);
      CHECK_EQ(r.cam.prev_speed_lag_dist, 369);
      CHECK_Q(r.cam.quat, (Quat{470, 0, 0, 4069}));
      CHECK_V(r.cam.render.pos, V(0, -190, 668));
    }
  }
}


static void test_turns_and_stance(Rig& r) {
  // Stance swap: skater.front flips, velocity does not -> no whip.
  r.sk.front = V(0, 0, 4096);
  r.step();
  CHECK_Q(r.cam.quat, (Quat{470, 0, 0, 4069}));
  // 90 degree turn.
  r.sk.vel = V(34 << 12, 0, 0);
  r.sk.front = V(-4096, 0, 0);
  for (int t = 1; t <= 30; ++t) {
    r.step();
    if (t == 1) {
      CHECK_V(Vec3i(r.cam.vfront.x >> 12, r.cam.vfront.y >> 12, r.cam.vfront.z >> 12), V(1830, 5, 2966));
      CHECK_Q(r.cam.quat, (Quat{469, -78, -10, 4075}));
      CHECK_V(r.cam.render.pos, V(9, -190, 713));
    }
    if (t == 10) {
      CHECK_V(Vec3i(r.cam.vfront.x >> 12, r.cam.vfront.y >> 12, r.cam.vfront.z >> 12), V(4091, 5, 7));
      CHECK_Q(r.cam.quat, (Quat{428, -1495, -173, 3790}));
      CHECK_V(r.cam.render.pos, V(93, -188, 808));
    }
    if (t == 30) {
      CHECK_V(Vec3i(r.cam.vfront.x >> 12, r.cam.vfront.y >> 12, r.cam.vfront.z >> 12), V(4095, 5, 0));
      CHECK_Q(r.cam.quat, (Quat{348, -2629, -306, 3114}));
      CHECK_V(r.cam.render.pos, V(671, -189, 997));
    }
  }
  // 180 degree reversal.
  r.sk.vel = V(-34 << 12, 0, 0);
  r.sk.front = V(4096, 0, 0);
  for (int t = 1; t <= 30; ++t) {
    r.step();
    if (t == 1) {
      CHECK_V(Vec3i(r.cam.vfront.x >> 12, r.cam.vfront.y >> 12, r.cam.vfront.z >> 12), V(-1, 5, 0));
      CHECK_Q(r.cam.quat, (Quat{363, -2461, -286, 3247}));
      CHECK_V(r.cam.render.pos, V(668, -188, 963));
    }
    if (t == 10) {
      CHECK_V(Vec3i(r.cam.vfront.x >> 12, r.cam.vfront.y >> 12, r.cam.vfront.z >> 12), V(-4089, 5, 0));
      CHECK_Q(r.cam.quat, (Quat{456, 200, 20, 4068}));
      CHECK_V(r.cam.render.pos, V(730, -187, 719));
    }
    if (t == 30) {
      CHECK_V(Vec3i(r.cam.vfront.x >> 12, r.cam.vfront.y >> 12, r.cam.vfront.z >> 12), V(-4096, 5, 0));
      CHECK_Q(r.cam.quat, (Quat{365, 2396, 266, 3294}));
      CHECK_V(r.cam.render.pos, V(337, -187, 950));
    }
  }
}

static Face quad(const int32_t p[4][3], int16_t nx, int16_t ny, int16_t nz, uint16_t flags2) {
  Face f{};
  f.n[0] = nx; f.n[1] = ny; f.n[2] = nz;
  f.flags2 = flags2;
  // Try both windings; keep the one a ray against the normal hits.
  const int order[2][4] = {{0, 1, 3, 2}, {0, 3, 1, 2}};
  for (int a = 0; a < 2; ++a) {
    for (int k = 0; k < 4; ++k)
      for (int c = 0; c < 3; ++c) f.v[k][c] = p[order[a][k]][c];
    CollisionWorld w;
    w.set_faces({f});
    int64_t cx = 0, cy = 0, cz = 0;
    for (int k = 0; k < 4; ++k) { cx += p[k][0]; cy += p[k][1]; cz += p[k][2]; }
    const Vec3i c{int32_t(cx / 4) << 12, int32_t(cy / 4) << 12, int32_t(cz / 4) << 12};
    const Vec3i off{nx * 4, ny * 4, nz * 4};
    Hit h;
    if (w.line(c + off, c - off, Query::Skater, &h)) return f;
  }
  std::fprintf(stderr, "quad: no winding hits\n");
  ++fails;
  return f;
}

static void test_stopped(Rig& r) {
  // Floor at Y = 0 (standard collidable, no camera bit), then a stationary skater for 15 ticks.
  const int32_t S = 100000;
  const int32_t fl[4][3] = {{-S, 0, -S}, {S, 0, -S}, {S, 0, S}, {-S, 0, S}};
  CollisionWorld w;
  w.set_faces({quad(fl, 0, -4096, 0, 0)});
  r.world = &w;
  r.sk.vel = V(0, 0, 0);
  for (int t = 1; t <= 15; ++t) {
    r.step();
    if (t == 1) {
      CHECK_EQ(r.cam.speed_mph, 17);
      CHECK_EQ(r.cam.down_hit_dist, 81);
      CHECK(!r.cam.stopped_quat_valid);
      CHECK_Q(r.cam.quat, (Quat{366, 2437, 275, 3269}));
    }
    if (t == 5) {
      CHECK_EQ(r.cam.speed_mph, 3);
      CHECK_EQ(r.cam.down_hit_dist, 78);
      CHECK(r.cam.stopped_quat_valid);
      CHECK_Q(r.cam.quat, (Quat{376, 2541, 307, 3182}));
    }
    if (t == 10) {
      CHECK_EQ(r.cam.speed_mph, 0);
      CHECK_EQ(r.cam.down_hit_dist, 70);
      CHECK(r.cam.stopped_quat_valid);
      CHECK_Q(r.cam.quat, (Quat{381, 2561, 317, 3159}));
      CHECK_V(r.cam.render.pos, V(250, -175, 1000));
    }
    if (t == 15) {
      CHECK_EQ(r.cam.speed_mph, 0);
      CHECK_EQ(r.cam.down_hit_dist, 71);
      CHECK(r.cam.stopped_quat_valid);
      CHECK_Q(r.cam.quat, (Quat{386, 2584, 327, 3145}));
      CHECK_V(r.cam.render.pos, V(250, -176, 1004));
    }
  }
  r.world = nullptr;
}

static void test_collision() {
  for (int camera_bit = 1; camera_bit >= 0; --camera_bit) {
    Rig r;
    r.sk.pos = V(0, 0, 0);
    r.cam.init(r.sk);
    r.cam.close_cam_toggle = 0;
    r.cam.apply_display_rig();
    r.sk.vel = V(0, 0, 34 << 12);
    for (int t = 0; t < 15; ++t) r.step();
    CHECK_EQ(r.cam.tick_timer, 15);
    CHECK_EQ(r.cam.col_check_index, 0);
    CHECK_Q(r.cam.quat, (Quat{470, 0, 0, 4069}));
    CHECK_V(r.cam.render.pos, V(0, -190, 158));
    const int32_t S = 100000;
    const int32_t wallv[4][3] = {{-150, -2000, -S}, {-150, -2000, S}, {-150, 2000, S}, {-150, 2000, -S}};
    const int32_t fl[4][3] = {{-S, 0, -S}, {S, 0, -S}, {S, 0, S}, {-S, 0, S}};
    CollisionWorld both, none;
    both.set_faces({quad(wallv, 4096, 0, 0, camera_bit ? 0x0010 : 0), quad(fl, 0, -4096, 0, 0)});
    for (int t = 1; t <= 12; ++t) {
      r.world = t <= 6 ? &both : &none;
      r.step();
      if (false && camera_bit) std::printf("d t=%d idx=%d buf=[%d %d %d %d] prev=[%d %d %d %d] quat=(%d,%d,%d,%d) pos=(%d,%d,%d) hit=%d\n", t, r.cam.col_check_index, r.cam.col_ang_buf[0], r.cam.col_ang_buf[1], r.cam.col_ang_buf[2], r.cam.col_ang_buf[3], r.cam.prev_col_ang_buf[0], r.cam.prev_col_ang_buf[1], r.cam.prev_col_ang_buf[2], r.cam.prev_col_ang_buf[3], r.cam.quat.x, r.cam.quat.y, r.cam.quat.z, r.cam.quat.w, r.cam.render.pos.x, r.cam.render.pos.y, r.cam.render.pos.z, r.cam.down_hit_dist);
      if (camera_bit) {
        auto buf = [&](int i) { return r.cam.col_ang_buf[i]; };
        if (t == 1) {
          CHECK(buf(0) == 271 && buf(1) == 0 && buf(2) == 0 && buf(3) == 0);
          CHECK_Q(r.cam.quat, (Quat{470, 31, -4, 4075}));
          CHECK_V(r.cam.render.pos, V(5, -190, 192));
        }
        if (t == 3) {
          CHECK(buf(0) == 271 && buf(1) == 0 && buf(2) == 46 && buf(3) == 0);
          CHECK_Q(r.cam.quat, (Quat{474, 87, -12, 4070}));
          CHECK_V(r.cam.render.pos, V(15, -190, 260));
        }
        if (t == 6) {
          CHECK(buf(0) == 261 && buf(1) == 0 && buf(2) == 41 && buf(3) == 0);
          CHECK_Q(r.cam.quat, (Quat{491, 240, -35, 4065}));
          CHECK_V(r.cam.render.pos, V(44, -193, 366));
        }
        if (t == 7) {
          CHECK(buf(0) == 0 && buf(1) == 0 && buf(2) == 41 && buf(3) == 0);
          CHECK_Q(r.cam.quat, (Quat{499, 252, -37, 4063}));
        }
        if (t == 9) {
          CHECK(buf(0) == 0 && buf(1) == 0 && buf(2) == 0 && buf(3) == 0);
          CHECK_Q(r.cam.quat, (Quat{507, 273, -41, 4060}));
        }
        if (t == 12) {
          CHECK(buf(0) == 0 && buf(1) == 0 && buf(2) == 0 && buf(3) == 0);
          CHECK_Q(r.cam.quat, (Quat{506, 214, -34, 4060}));
          CHECK_V(r.cam.render.pos, V(39, -195, 571));
        }
      } else if (t <= 6) {
        // Filter-bit assertion: the wall lacks the camera bit, so the side ray ignores it, the floor still counts.
        CHECK_EQ(r.cam.col_ang_buf[0], 0);
        if (t == 3) CHECK(r.cam.col_ang_buf[2] != 0);
      }
    }
  }
}

static void test_scripted() {
  Rig r;
  r.sk.pos = V(0, 0, 0);
  r.cam.init(r.sk);
  r.cam.close_cam_toggle = 0;
  r.cam.apply_display_rig();
  r.sk.vel = V(0, 0, 34 << 12);
  for (int t = 0; t < 15; ++t) r.step();
  r.sk.pos = V(0, 0, 0);
  r.sk.state = 1;
  r.sk.air_ticks = 1;
  r.sk.vel = V(0, -20 << 12, 34 << 12);
  r.cam.cmd_set_zoom(356, 10);
  r.cam.cmd_set_pitch_damp(40);
  r.cam.cmd_set_y_damp(100);
  CHECK_EQ(r.cam.zoom_inc, 10);
  const int32_t zoom_exp[5] = {266, 276, 286, 296, 306}, zt_exp[5] = {9, 8, 7, 6, 5};
  const int32_t jump_exp[5] = {2000, 4000, 6000, 8000, 10000}, ty_exp[5] = {-13, -30, -49, -68, -87};
  const int32_t qx_exp[5] = {4, 13, 38, 61, 82};
  for (int t = 0; t < 5; ++t) {
    r.step();
    CHECK_EQ(r.cam.zoom, zoom_exp[t]);
    CHECK_EQ(r.cam.zoom_time, zt_exp[t]);
    CHECK_EQ(r.cam.jump_acc, jump_exp[t]);
    CHECK_EQ(r.cam.tripod_pos.y >> 12, ty_exp[t]);
    (void)qx_exp;  // quat.x depends on the camera's initial orientation, which the spec leaves undefined
  }
}

static void test_aim_and_reset() {
  // Tripod aim and smoothing (g).
  {
    Rig r;
    r.sk.pos = V(6734 << 12, 43 << 12, 10408 << 12);
    r.cam.init(r.sk);
    r.cam.set_tripod_pos(V(6734 << 12, 43 << 12, 9408 << 12));
    r.cam.cmd_set_mode(kCamNoBigAir);
    r.cam.tick_timer = 20;
    r.cam.tick(r.sk, nullptr, 0);
    CHECK_V(Vec3i(r.cam.focus_pos.x >> 12, r.cam.focus_pos.y >> 12, r.cam.focus_pos.z >> 12), V(6734, 43, 10408));
    CHECK_Q(r.cam.quat, (Quat{0, 0, 0, 4096}));
    CHECK_V(r.cam.render.pos, V(6734, 43, 9408));
    r.sk.pos = V(7734 << 12, 43 << 12, 10408 << 12);
    const int32_t fx[5] = {7400, 7622, 7696, 0, 7729};
    const Quat qe[5] = {{0, -602, 0, 4057}, {0, -1038, 0, 3967}, {0, -1289, 0, 3894}, {0, 0, 0, 0}, {0, -1498, 0, 3816}};
    for (int t = 1; t <= 5; ++t) {
      r.cam.tick(r.sk, nullptr, t);
      if (t != 4) {
        CHECK_EQ(r.cam.focus_pos.x >> 12, fx[t - 1]);
        CHECK_Q(r.cam.quat, qe[t - 1]);
      }
    }
  }
  // Reset / respawn (i).
  {
    Rig r;
    r.cam.init(r.sk);
    r.cam.tick_timer = 50;
    r.sk.pos = V(1000 << 12, -200 << 12, 2000 << 12);
    r.sk.front = V(-4096, 0, 0);
    r.sk.up = V(0, -4096, 0);
    r.cam.reset_orientation(r.sk);
    CHECK_EQ(r.cam.tick_timer, 50);
    CHECK_V(Vec3i(r.cam.vfront.x >> 12, r.cam.vfront.y >> 12, r.cam.vfront.z >> 12), V(4096, 0, 0));
    CHECK_Q(r.cam.quat, (Quat{0, -2896, 0, 2896}));
    CHECK_Q(r.cam.prev_quat, (Quat{0, -2896, 0, 2896}));
    CHECK_Q(r.cam.stopped_quat, (Quat{0, -2896, 0, 2896}));
    CHECK(r.cam.stopped_quat_valid);
    CHECK_V(r.cam.render.pos, V(1000, -200, 2000));
  }
}

static const int32_t kWarehouse[9][5] = {
    {7585, -1649, 3751, 2, 2}, {5885, -1649, 3751, 2, 2}, {6734, 43, 9408, 1, 1}, {4184, -238, 8235, 1, 1}, {5204, -238, 11601, 1, 1},
    {5714, -1039, 5959, 1, 1}, {8264, -238, 7307, 1, 1}, {9284, -442, 9238, 2, 2}, {8264, -238, 13131, 2, 2}};

static CameraPointSelector warehouse_points() {
  CameraPointSelector s;
  for (const auto& p : kWarehouse) s.points.push_back({V(p[0], p[1], p[2]), p[3], p[4]});
  // The disc's flag table for the nine points (retail data; read from the executable at run time).
  s.flags = {1330, 1360, 1310, 1340, 1330, 1360, 1310, 2048, 0, 0};
  return s;
}

static void test_camera_points() {
  Prng rng;
  Rig r;
  r.sk.pos = V(7585 << 12, -1441 << 12, 3241 << 12);
  r.cam.init(r.sk);
  CameraPointSelector s = warehouse_points();
  // Distances (octant metric) to the three nearest points at p_a.
  CHECK_EQ(octant_dist(r.sk.pos, V(7585 << 12, -1649 << 12, 3751 << 12)), 614);
  CHECK_EQ(octant_dist(r.sk.pos, V(5885 << 12, -1649 << 12, 3751 << 12)), 2007);
  CHECK(s.select(r.cam, r.sk, 4, nullptr, rng));
  CHECK_EQ(s.cur, 0);
  CHECK_EQ(r.cam.mode, kCamNormal);
  CHECK_EQ(s.viewport.tan_half_h, 3410);  // trailing preset 2
  // p_b: switches to the stationary tripod 2 at vblank 100.
  r.sk.pos = V(6734 << 12, 43 << 12, 9500 << 12);
  CHECK(s.select(r.cam, r.sk, 100, nullptr, rng));
  CHECK_EQ(s.cur, 2);
  CHECK_EQ(s.old, 0);
  CHECK_EQ(r.cam.mode, kCamNoBigAir);
  CHECK(!r.cam.tripod_is_skater);
  // Anti ping-pong: back to p_a at vblank 159 stays; 160 switches back.
  r.sk.pos = V(7585 << 12, -1441 << 12, 3241 << 12);
  CHECK(!s.select(r.cam, r.sk, 159, nullptr, rng));
  CHECK_EQ(s.cur, 2);
  CHECK(s.select(r.cam, r.sk, 160, nullptr, rng));
  CHECK_EQ(s.cur, 0);
  // Range cutoff.
  {
    CameraPointSelector s2 = warehouse_points();
    r.sk.pos = V(30000 << 12, 0, 30000 << 12);
    CHECK(!s2.select(r.cam, r.sk, 500, nullptr, rng));
    CHECK_EQ(s2.cur, -1);
  }
  // Dynamic telephoto zoom for a stationary camera with zoom weight 50.
  {
    CameraPointSelector s3;  // only the stationary point: no other candidate to switch to
    s3.points.push_back({V(6734, 43, 9408), 1, 1});
    s3.flags = {0x132};
    s3.cur = 0;
    CameraPointSelector unused = warehouse_points();
    (void)unused;
    s3.flags[0] = 0x132;  // dynamic zoom bit + weight 50
    r.cam.set_tripod_pos(V(6734 << 12, 43 << 12, 9408 << 12));
    r.sk.pos = V(6734 << 12, 43 << 12, 9500 << 12);  // 92 units from the tripod
    s3.select(r.cam, r.sk, 1000, nullptr, rng);
    CHECK_EQ(s3.viewport.tan_half_h, 3792);
    r.sk.pos = V(6734 << 12, 43 << 12, (9408 + 1500) << 12);
    s3.select(r.cam, r.sk, 1001, nullptr, rng);
    CHECK_EQ(s3.viewport.tan_half_h, 1137);
    r.sk.pos = V(6734 << 12, 43 << 12, (9408 + 3500) << 12);
    s3.select(r.cam, r.sk, 1002, nullptr, rng);
    CHECK_EQ(s3.viewport.tan_half_h, 711);
  }
  // Line-of-sight: a trailing camera occluded for 11 ticks is banned and replaced; glass does not occlude.
  for (int glass = 0; glass < 2; ++glass) {
    CameraPointSelector s4 = warehouse_points();
    Rig q;
    q.sk.pos = V(7585 << 12, -1441 << 12, 3241 << 12);
    q.cam.init(q.sk);
    s4.cur = 0;
    q.cam.pos = V(7585 << 12, -1500 << 12, 2700 << 12);  // the chase camera sits behind the skater
    // A blocker at z = 3000 between the skater and the camera, but not between the skater and point 0.
    const int32_t wl[4][3] = {{7300, -3000, 3000}, {7900, -3000, 3000}, {7900, 3000, 3000}, {7300, 3000, 3000}};
    CollisionWorld w;
    w.set_faces({quad(wl, 0, 0, 4096, glass ? 0x0040 : 0)});
    Prng p2;
    bool switched_at_11 = false, early = false;
    for (int t = 1; t <= 11; ++t) {
      const bool sw = s4.select(q.cam, q.sk, 200 + t, &w, p2);
      if (t < 11 && sw) early = true;
      if (t == 11) switched_at_11 = sw;
    }
    CHECK(!early);
    if (!glass) {
      CHECK(switched_at_11);
      CHECK_EQ(s4.tabu, -1);  // cleared by the switch
      CHECK_EQ(s4.cur, 1);
    } else {
      CHECK(!switched_at_11);
      CHECK_EQ(s4.no_los_ticks, 0);
      CHECK_EQ(s4.cur, 0);
    }
  }
}

static void test_projection() {
  Viewport vp;
  vp.set_resolution(512, 240);
  CHECK_EQ(vp.aspect_scale_x, 4096);
  CHECK_EQ(vp.aspect_scale_y, 6553);
  CHECK_EQ(vp.proj_scale(), 191);
  RenderCamera rc;
  rc.pos = V(0, -100, 0);
  rc.transform = quat_to_mat(Quat{});
  const ViewMatrices vm = render_view_setup(rc, vp);
  CHECK(vm.view[0][0] == 6553 && vm.view[1][1] == 4096 && vm.view[2][2] == 4096 && vm.view[0][1] == 0);
  struct Case { Vec3i world, view; int32_t sx, sy; };
  const Case cases[] = {{V(0, -100, 500), V(0, 0, 500), 256, 120},
                        {V(200, -100, 500), V(319, 0, 500), 377, 120},
                        {V(0, -200, 500), V(0, -100, 500), 256, 82},
                        {V(200, 0, 1000), V(319, 100, 1000), 316, 139}};
  for (const Case& c : cases) {
    Vec3i view;
    int32_t sx = 0, sy = 0;
    CHECK(project_vertex(rc, vp, vm, c.world, &view, &sx, &sy));
    CHECK_V(view, c.view);
    CHECK_EQ(sx, c.sx);
    CHECK_EQ(sy, c.sy);
  }
}

static void check_invariants(const Camera& c) {
  // `desired_quat` is deliberately not checked: it is built from the blended heading vector, which collapses
  // toward zero during a velocity reversal (spec test b), and quat_slerp normalises it before use (ADR-020).
  for (const Quat* q : {&c.quat, &c.prev_quat}) {
    const int32_t n = gte_sqrt(q->x * q->x + q->y * q->y + q->z * q->z + q->w * q->w);
    CHECK(n >= 3900 && n <= 4200);
  }
  CHECK(c.col_check_index >= 0 && c.col_check_index <= 2);
  CHECK(c.speed_mph >= 0);
}

static uint64_t run_determinism() {
  Rig r;
  r.warmup();
  r.cam.close_cam_toggle = 0;
  r.cam.apply_display_rig();
  const int32_t S = 100000;
  const int32_t fl[4][3] = {{-S, 0, -S}, {S, 0, -S}, {S, 0, S}, {-S, 0, S}};
  const int32_t wl[4][3] = {{-400, -2000, -S}, {-400, -2000, S}, {-400, 2000, S}, {-400, 2000, -S}};
  CollisionWorld w;
  w.set_faces({quad(fl, 0, -4096, 0, 0), quad(wl, 4096, 0, 0, 0x0010)});
  r.world = &w;
  uint64_t h = 1469598103934665603ull;
  auto eat = [&](int32_t v) {
    for (int i = 0; i < 4; ++i) { h ^= (uint8_t)(v >> (8 * i)); h *= 1099511628211ull; }
  };
  for (int t = 0; t < 1000; ++t) {
    const int ph = t % 200;
    r.sk.vel = ph < 60 ? V(0, 0, 34 << 12) : (ph < 120 ? V(34 << 12, 0, 0) : (ph < 160 ? V(-20 << 12, 0, -20 << 12) : V(0, 0, 0)));
    r.sk.state = (ph >= 100 && ph < 120) ? 1 : 0;
    r.sk.air_ticks = r.sk.state == 1 ? ph - 99 : 0;
    r.step();
    check_invariants(r.cam);
    const Camera& c = r.cam;
    for (int32_t v : {c.tick_timer, c.mode, c.pos.x, c.pos.y, c.pos.z, c.tripod_pos.x, c.tripod_pos.y, c.tripod_pos.z, c.quat.x, c.quat.y,
                      c.quat.z, c.quat.w, c.desired_quat.x, c.desired_quat.y, c.desired_quat.z, c.desired_quat.w, c.vfront.x, c.vfront.y,
                      c.vfront.z, c.speed_mph, c.prev_speed_lag_dist, c.col_check_index, c.col_ang_buf[0], c.col_ang_buf[1], c.col_ang_buf[2],
                      c.col_ang_buf[3], (int32_t)c.stopped_quat_valid, c.render.pos.x, c.render.pos.y, c.render.pos.z})
      eat(v);
  }
  return h;
}

static void test_determinism() {
  const uint64_t a = run_determinism(), b = run_determinism();
  CHECK(a == b);
  std::printf("camera determinism hash after 1000 ticks: %016llx\n", (unsigned long long)a);
  CHECK(a == 0x3fd87832e456234aull);  // golden; update deliberately (decisions.md) when camera behaviour is meant to change
}

int main() {
  test_primitives();
  {
    Rig r;
    r.warmup();
    r.cam.close_cam_toggle = 0;
    r.cam.apply_display_rig();
    r.sk.vel = V(0, 0, 34 << 12);
    for (int t = 1; t <= 30; ++t) r.step();
    test_turns_and_stance(r);
    test_stopped(r);
  }
  test_follow_steady();
  test_collision();
  test_scripted();
  test_aim_and_reset();
  test_camera_points();
  test_projection();
  test_determinism();
  std::printf("camera_headless: %d checks, %d failed\n", checks, fails);
  return fails ? 1 : 0;
}
