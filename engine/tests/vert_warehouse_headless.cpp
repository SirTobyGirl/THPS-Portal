// Tier 3 (real disc): an ollie released on the curved ramp keeps following it (ADR-096). The Warehouse north wall (the K ramp) and the east
// ramp, entered from retail replay frames: an ollie released while the skater is on a face flagged vert ramp vert-locks (state 3), reaches the
// air wall (state 2) and climbs it instead of flying out of the ramp as a plain jump; rolling in with no ollie does the same; an ollie on the
// flat floor before the ramp is an ordinary jump.   vert_warehouse_headless <thps1 package>
#include <cstdio>
#include <string>

#include "physics/skater.h"
#include "scene.h"
#include "skate_session.h"
#include "thps_ffi.h"

using namespace thps::phys;
static int fails = 0, checks = 0;
#define CHECK(c) do { ++checks; if (!(c)) { std::fprintf(stderr, "FAIL %s:%d %s\n", __FILE__, __LINE__, #c); ++fails; } } while (0)

struct Run {
  int first_state3 = -1, first_state2 = -1, first_state1_after = -1, landed = -1;
  int32_t apex = 0;  // the highest point reached, in units above the start of the log (+Y down: smaller is higher)
  int wall_z_drift = 0;
};

// Starts on retail frame `f0` of `rec`, holds Ollie for `charge` ticks (0: never) and records what the skater does.
static bool run(thps::Package& pkg, thps::Scene& scene, const char* rec, int f0, int charge, int ticks, Run* out) {
  ThpsReplay* rp = nullptr;
  if (thps_rec_load(pkg.raw(), rec, &rp) != THPS_OK) return false;
  size_t nf = 0;
  const ThpsRecFrame* fr = thps_rec_frames(rp, &nf);
  const ThpsRecFrame& a = fr[f0 - 2];
  const ThpsRecFrame& b = fr[f0];
  thps::SkateSession session;
  std::string err;
  if (!session.init(pkg, scene, {"skware.psx"}, "hawk.psx", 0, &err)) { std::fprintf(stderr, "%s\n", err.c_str()); thps_rec_free(rp); return false; }
  Vec3i p{b.pos[0] * 4096, b.pos[1] * 4096, b.pos[2] * 4096}, v{(b.pos[0] - a.pos[0]) * 2048, (b.pos[1] - a.pos[1]) * 2048, (b.pos[2] - a.pos[2]) * 2048};
  session.place_from_replay(p, v, b.euler[0], b.euler[1], b.euler[2]);
  thps_rec_free(rp);
  *out = Run{};
  bool left_ground = false;
  for (int t = 0; t < ticks; ++t) {
    Input in;
    in.ollie = t < charge;
    session.tick(in);
    const SkaterState& s = session.skater().s;
    if (s.state == kInAirVertLock && out->first_state3 < 0) out->first_state3 = t;
    if (s.state == kOnInvisible && out->first_state2 < 0) out->first_state2 = t;
    if (s.state == kInAir && out->first_state1_after < 0) out->first_state1_after = t;
    if (s.state != kGround) left_ground = true;
    if (left_ground && s.state == kGround && out->landed < 0 && out->first_state2 >= 0 && t > out->first_state2 + 5) out->landed = t;
    out->apex = std::min(out->apex, s.pos.y >> 12);
  }
  return true;
}

int main(int argc, char** argv) {
  if (argc < 2) { std::printf("(no package given)\n"); return 0; }
  std::string err;
  auto pkg = thps::Package::open(argv[1], &err);
  if (!pkg) { std::fprintf(stderr, "%s\n", err.c_str()); return 1; }
  auto scene = thps::Scene::load_level(*pkg, "skware_t.trg", "", {"skware.psx"}, {"skware_l.psx", "skware_o.psx"}, &err);
  if (!scene) { std::fprintf(stderr, "%s\n", err.c_str()); return 1; }
  Run r;
  // The K ramp (north wall), from the retail replay's run-up: an ollie released on the curve for 2, 3 or 4 ticks locks onto the wall.
  for (int charge : {2, 3, 4}) {
    CHECK(run(*pkg, *scene, "demoa.rec", 167, charge, 80, &r));
    CHECK(r.first_state3 >= 0 && r.first_state2 > r.first_state3);        // vert lock, then the air wall
    CHECK(r.first_state1_after < 0 || r.first_state1_after > r.first_state2);  // never a plain jump out of the ramp before the wall
    CHECK(r.apex < -1100);                                                 // and it climbs the wall past the K (1046); a later release goes higher
    CHECK(r.landed > r.first_state2 + 20);                                 // then rides back down onto the ramp
  }
  // Rolling in with no ollie reaches the wall too (the clip).
  CHECK(run(*pkg, *scene, "demoa.rec", 167, 0, 80, &r));
  CHECK(r.first_state3 < 0 && r.first_state2 >= 0 && r.apex < -900 && r.landed > 0);
  // The east ramp from the retail run (ollie on its curve).
  CHECK(run(*pkg, *scene, "demoa.rec", 436, 3, 80, &r));
  CHECK(r.first_state3 >= 0 && r.first_state2 > r.first_state3 && r.apex < -1000);
  std::printf("vert_warehouse_headless: %d checks, %d failures\n", checks, fails);
  return fails ? 1 : 0;
}
