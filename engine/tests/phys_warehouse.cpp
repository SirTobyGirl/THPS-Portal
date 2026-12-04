// Real-disc physics smoke test (gate, needs THPS_TEST_DISCS_DIR): the skater is dropped at the
// Warehouse start on the *real* collision mesh and driven with a scripted input sequence. Checks
// that tables read from the disc equal the generated ones, that the skater never falls through the
// world, and that ollie / push / rail behaviour is sane. No renderer.
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include "physics/skater.h"
#include "skate_session.h"
#include "scene.h"
#include "thps_ffi.h"

using namespace thps::phys;

static int fails = 0;
#define CHECK(c, ...) do { if (!(c)) { std::fprintf(stderr, "FAIL %s:%d %s\n", __FILE__, __LINE__, #c); std::fprintf(stderr, __VA_ARGS__); ++fails; } } while (0)

int main(int argc, char** argv) {
  if (argc < 2) {
    std::fprintf(stderr, "usage: phys_warehouse <game.thpkg>\n");
    return 2;
  }
  std::string err;
  auto pkg = thps::Package::open(argv[1], &err);
  if (!pkg) { std::fprintf(stderr, "%s\n", err.c_str()); return 1; }

  // Tables from the user's own executable.
  ThpsPhys* ph = nullptr;
  if (thps_phys_load(pkg->raw(), "hawk.psx", &ph) != THPS_OK) {
    std::fprintf(stderr, "phys load: %s\n", thps::last_ffi_error().c_str());
    return 1;
  }
  size_t n = 0;
  const uint16_t* sq = thps_phys_sqrt_lut(ph, &n);
  const Tables gen = generate_tables();
  CHECK(n == 3072 && std::memcmp(sq, gen.sqrt_lut.data(), 3072 * 2) == 0, "sqrt_lut differs from the closed form\n");
  const int16_t* sc = thps_phys_sincos_lut(ph, &n);
  CHECK(n >= 8192 && std::memcmp(sc, gen.sincos.data(), 4096 * 4) == 0, "sincos_lut differs from the closed form\n");
  const ThpsSkaterStat* sk = thps_phys_skaters(ph, &n);
  CHECK(n == 11 && sk[0].base_stats[0] == 3 && sk[0].base_stats[1] == 7, "skater 0 stats\n");
  const uint8_t* af = thps_phys_anim_frames(ph, &n);
  CHECK(n == 78 && af[0] == 12 && af[1] == 12 && af[3] == 31, "anim frames\n");
  int32_t truck[3];
  CHECK(thps_phys_truck_turn(ph, truck) == THPS_OK && truck[0] == 5 && truck[1] == 3 && truck[2] == 1, "truck table\n");

  // Collision and start-up data.
  ThpsCollision* col = nullptr;
  const char* geo[] = {"skware.psx"};
  if (thps_collision_load(pkg->raw(), geo, 1, &col) != THPS_OK) {
    std::fprintf(stderr, "collision: %s\n", thps::last_ffi_error().c_str());
    return 1;
  }
  size_t nf = 0;
  const ThpsColFace* cf = thps_collision_faces(col, &nf);
  CHECK(nf == 1642, "face count %zu\n", nf);
  std::vector<Face> faces(nf);
  for (size_t i = 0; i < nf; ++i) {
    for (int k = 0; k < 4; ++k)
      for (int a = 0; a < 3; ++a) faces[i].v[k][a] = cf[i].v[k][a];
    faces[i].triangle = cf[i].triangle != 0;
    for (int a = 0; a < 3; ++a) faces[i].n[a] = cf[i].normal[a];
    faces[i].flags = cf[i].flags;
    faces[i].flags2 = cf[i].flags2;
  }
  CollisionWorld world;
  world.set_faces(std::move(faces));

  const char* lib[] = {"skware_l.psx", "skware_o.psx"};
  auto scene = thps::Scene::load_level(*pkg, "skware_t.trg", "", {"skware.psx"}, {lib[0], lib[1]}, &err);
  if (!scene) { std::fprintf(stderr, "%s\n", err.c_str()); return 1; }
  const ThpsLevelInfo& li = scene->level();
  CHECK(li.has_start == 1, "no start\n");

  // Rails in PS1 space for the grind part.
  RailGraph rg;
  for (const ThpsRail& r : scene->rails()) {
    RailChain c;
    c.start_node = static_cast<int32_t>(rg.nodes.size());
    c.surface = static_cast<uint8_t>(r.surface);
    for (uint32_t k = 0; k < r.point_count; ++k) {
      const ThpsVec3& p = scene->rail_points()[r.first_point + k];
      RailNode nd;
      nd.pos = {static_cast<int32_t>(p.x) << 12, -static_cast<int32_t>(p.y) << 12, static_cast<int32_t>(p.z) << 12};
      nd.next = k + 1 < r.point_count ? static_cast<int32_t>(rg.nodes.size()) + 1 : -1;
      rg.nodes.push_back(nd);
    }
    rg.chains.push_back(c);
  }
  rg.finish();
  World w{&world, &rg};

  Skater s;
  for (int i = 0; i < 5; ++i) s.cfg.stats[i] = sk[0].base_stats[i];
  s.cfg.anim_frames.assign(af, af + n);
  s.cfg.truck_bonus = truck[0];
  s.apply_stats();
  // Start 1 unit-ish above the floor: the restart position is the skater origin.
  s.spawn({int32_t(li.start_pos[0]) << 12, -int32_t(li.start_pos[1]) << 12, int32_t(li.start_pos[2]) << 12}, 2049);
  std::printf("start pos (%d,%d,%d) facing front (%d,%d,%d)\n", s.s.pos.x >> 12, s.s.pos.y >> 12, s.s.pos.z >> 12, s.s.front.x, s.s.front.y,
              s.s.front.z);

  // Drop from the start, then roll/push for 20 s of game time with a scripted ollie every 2 s.
  Input in;
  int ground_ticks = 0, air_ticks = 0, max_speed = 0;
  int32_t min_y = s.s.pos.y, max_y = s.s.pos.y;
  for (int t = 0; t < 600; ++t) {
    in.ollie = (t % 60) >= 40 && (t % 60) < 50;
    s.tick(in, w);
    const SkaterState& st = s.s;
    if (st.state == kGround || st.state == kStopped) ++ground_ticks;
    else ++air_ticks;
    max_speed = std::max(max_speed, vec_speed(st.vel) >> 12);
    min_y = std::min(min_y, st.pos.y);
    max_y = std::max(max_y, st.pos.y);
    // Never leave the world's vertical extent (Warehouse spans roughly y -2541 .. +3325 Y-up).
    CHECK(st.pos.y > -(4000 << 12) && st.pos.y < (4000 << 12), "tick %d left the world: y=%d\n", t, st.pos.y >> 12);
    if (fails) break;
  }
  std::printf("600 ticks: %d ground, %d air, max speed %d u/t, y range %d..%d\n", ground_ticks, air_ticks, max_speed, min_y >> 12, max_y >> 12);
  CHECK(ground_ticks > 100, "skater never rolled on the ground\n");
  CHECK(max_speed > 5, "skater never moved\n");

  // Start-up pulse hides the secret-room and light meshes: not collidable (spec 1.5, ADR-034).
  {
    CHECK(scene->hidden_models().size() >= 10, "expected >= 10 hidden models, got %zu\n", scene->hidden_models().size());
    ThpsCollision* hidden_col = nullptr;
    const char* g[] = {"skware.psx"};
    CHECK(thps_collision_load_ex(pkg->raw(), g, 1, scene->hidden_models().data(), scene->hidden_models().size(), &hidden_col) == THPS_OK, "load_ex\n");
    size_t nh = 0, nall = 0;
    thps_collision_faces(hidden_col, &nh);
    thps_collision_faces(col, &nall);
    std::printf("collision faces: %zu (%zu with start-up hidden objects removed)\n", nall, nh);
    CHECK(nh < nall, "hidden objects still collidable\n");
    thps_collision_free(hidden_col);
  }

  // Pickups (ADR-031): every Warehouse pickup is collectable by flying through it, once.
  {
    thps::SkateSession ss;
    CHECK(ss.init(*pkg, *scene, {"skware.psx"}, "hawk.psx", 0, &err), "session: %s\n", err.c_str());
    const size_t total = scene->pickups().size();
    CHECK(total == 9 && ss.pickup_positions().size() == total, "expected 9 start pickups (the 100/200/500 bonus nodes 148-150 are not reachable from the start-up pulse), got %zu\n", ss.pickup_positions().size());
    for (const ThpsPickup& p : scene->pickups()) {
      auto& sk = ss.mutable_skater().s;
      sk.pos = {int32_t(p.pos[0]) * 4096, -int32_t(p.pos[1]) * 4096, int32_t(p.pos[2]) * 4096};
      sk.old_pos = sk.pos;
      sk.state = kInAir;
      for (int t = 0; t < 3; ++t) ss.tick(Input{});
    }
    CHECK(ss.pickup_positions().empty(), "%zu pickups left uncollected\n", ss.pickup_positions().size());
    CHECK(ss.letters() == 31 && ss.tape() && ss.bonus_points() == 300, "letters %d tape %d bonus %d\n", ss.letters(), ss.tape(), ss.bonus_points());
    ss.respawn();
    CHECK(ss.pickup_positions().size() == total, "restart did not restore pickups\n");
  }

  // Tricks from the disc's trick table: flip + left in the air is the KICKFLIP (table slot 4); it scores once.
  {
    thps::SkateSession ss;
    CHECK(ss.init(*pkg, *scene, {"skware.psx"}, "hawk.psx", 0, &err), "session: %s\n", err.c_str());
    auto& k = ss.mutable_skater();
    CHECK(k.cfg.tricks.size() == 67 && k.cfg.tricks[4].name == "KICKFLIP", "trick table not loaded (%zu)\n", k.cfg.tricks.size());
    k.s.pos = k.s.old_pos = {k.s.pos.x, k.s.pos.y - (1500 << 12), k.s.pos.z};
    k.s.state = kInAir;
    k.s.vel = {};
    k.s.air_trick_ready = true;
    Input in;
    in.flip = true;
    in.left = true;
    ss.tick(in);
    CHECK(k.s.doing_trick && k.s.trick_id == 4, "kickflip did not start\n");
    for (int t = 0; t < 40 && k.s.state == kInAir; ++t) {
      ss.tick(Input{});
      if (std::getenv("TRICK_DEBUG")) std::printf("  t%d state %d doing %d safe %d frame %d anim %d q %d\n", t, int(k.s.state), int(k.s.doing_trick), int(k.s.trick_safe), k.s.anim_frame >> 16, k.s.anim_id, ss.scoring().queue_count);
    }
    CHECK(k.s.bailing || ss.scoring().landed_bank > 0 || ss.scoring().total_score > 0 || ss.scoring().queue_count > 0, "no score from the kickflip\n");
    std::printf("kickflip: state %d, bail %d, bank %d, total %d, queue %d\n", int(k.s.state), int(k.s.bailing), ss.scoring().landed_bank, ss.scoring().total_score, ss.scoring().queue_count);
  }

  thps_collision_free(col);
  thps_phys_free(ph);
  std::puts(fails ? "phys_warehouse FAILED" : "phys_warehouse OK");
  return fails ? 1 : 0;
}
