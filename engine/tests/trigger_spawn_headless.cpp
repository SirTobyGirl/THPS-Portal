// Real-disc test (run by the gate): pickups that only a trigger region's pulse chain reaches are created when the skater
// crosses that region, once per run, and vanish on a restart (ADR-079). Usage:
//   trigger_spawn_headless <level pkg> <level, e.g. skbul> <expected trigger pickups> <expected trigger props> [skater tables pkg]
// Props that a region creates start hidden and non-solid and appear (visible and solid) when it fires.
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <set>
#include <string>

#include "scene.h"
#include "skate_session.h"

using namespace thps;
static int fails = 0, checks = 0;
#define CHECK(c) do { ++checks; if (!(c)) { std::fprintf(stderr, "FAIL %s:%d %s\n", __FILE__, __LINE__, #c); ++fails; } } while (0)

static bool trigger_centre(const phys::CollisionWorld& w, uint32_t tag, phys::Vec3i* out) {
  for (const phys::Face& f : w.faces()) {
    if (f.tag != tag || !(f.flags2 & 0x0002)) continue;
    const int n = f.triangle ? 3 : 4;
    int64_t c[3] = {0, 0, 0};
    for (int k = 0; k < n; ++k) for (int a = 0; a < 3; ++a) c[a] += f.v[k][a];
    *out = {static_cast<int32_t>(c[0] / n) * 4096, static_cast<int32_t>(c[1] / n) * 4096, static_cast<int32_t>(c[2] / n) * 4096};
    return true;
  }
  return false;
}

// One sweep through a polygon along `dir` (0..5: +/-x, +/-y, +/-z), then one away from it so the region can fire again.
static void cross(SkateSession& s, phys::Vec3i centre, int dir) {
  const int sign = dir % 2 == 0 ? 1 : -1;
  phys::Vec3i d{0, 0, 0};
  (dir < 2 ? d.x : dir < 4 ? d.y : d.z) = 40 * 4096 * sign;
  s.sweep_triggers(centre - d, centre + d);
  s.sweep_triggers(centre + phys::Vec3i{0, 400 * 4096, 0}, centre + phys::Vec3i{0, 401 * 4096, 0});
}

int main(int argc, char** argv) {
  if (argc < 5) { std::fprintf(stderr, "usage: trigger_spawn_headless <pkg> <level> <pickups> <props> [tables pkg]\n"); return 2; }
  std::string err;
  auto pkg = Package::open(argv[1], &err);
  if (!pkg) { std::fprintf(stderr, "%s\n", err.c_str()); return 1; }
  std::unique_ptr<Package> tables;
  if (argc > 5) tables = Package::open(argv[5], &err);
  // the level's files by name (the same rule as the viewer's --level)
  const std::string name = argv[2];
  auto is_psx = [&](const std::string& n) { return pkg->asset_type(n) == "PSX4"; };
  struct { std::string trg; std::vector<std::string> geometry, library; } zl;
  zl.geometry = {is_psx(name + "_g.psx") ? name + "_g.psx" : name + ".psx"};
  for (const char* suf : {"_l.psx", "_o.psx"}) if (is_psx(name + suf)) zl.library.push_back(name + suf);
  zl.trg = name + "_t.trg";
  auto scene = Scene::load_level(*pkg, zl.trg, "", zl.geometry, zl.library, &err);
  if (!scene) { std::fprintf(stderr, "%s\n", err.c_str()); return 1; }
  const int expected = std::atoi(argv[3]), expected_props = std::atoi(argv[4]);
  CHECK(static_cast<int>(scene->trigger_spawns().size()) == expected);
  CHECK(static_cast<int>(scene->trigger_props().size()) == expected_props);
  SkateSession s;
  if (!s.init(*pkg, *scene, zl.geometry, "hawk.psx", 0, &err, tables.get())) { std::fprintf(stderr, "%s\n", err.c_str()); return 1; }
  phys::use_tables(phys::generate_tables());
  const size_t before = s.pickup_positions().size();
  std::set<uint32_t> hashes;
  for (const auto& t : scene->trigger_spawns()) hashes.insert(t.trigger_hash);
  for (const auto& t : scene->trigger_props()) hashes.insert(t.trigger_hash);
  for (const auto& t : scene->trigger_props()) CHECK(s.prop_pending(t.node) && s.world().is_hidden(0xFFFF0000u | t.node));  // hidden and non-solid until the region fires
  size_t created = 0;
  std::set<uint32_t> dangling;
  for (uint32_t h : hashes) {
    phys::Vec3i c;
    if (!trigger_centre(s.world(), h, &c)) {  // a Command node whose checksum no polygon of the level carries: it can never fire
      std::printf("note: no trigger polygon for region %08x (its pickups and props can never appear)\n", h);
      dangling.insert(h);
      continue;
    }
    size_t mine = 0, mine_props = 0;
    for (const auto& t : scene->trigger_spawns()) mine += t.trigger_hash == h;
    for (const auto& t : scene->trigger_props()) mine_props += t.trigger_hash == h;
    const size_t was = s.pickup_positions().size(), spawned_before = s.trigger_pickups_spawned(), props_before = s.trigger_props_spawned();
    for (int dir = 0; dir < 6 && (s.trigger_pickups_spawned() < spawned_before + mine || s.trigger_props_spawned() < props_before + mine_props); ++dir) cross(s, c, dir);
    CHECK(s.trigger_props_spawned() == props_before + mine_props);  // the region's props appear  // the polygon is crossed along whichever axis it faces
    CHECK(s.trigger_pickups_spawned() == spawned_before + mine);  // the region's pickups are created
    CHECK(s.pickup_positions().size() == was + mine);             // and are live
    created += mine;
    for (int dir = 0; dir < 6; ++dir) cross(s, c, dir);
    CHECK(s.trigger_pickups_spawned() == spawned_before + mine);  // crossing again creates nothing more
  }
  CHECK(s.pickup_positions().size() == before + created);
  CHECK(dangling.size() <= 1);  // at most the one dangling region seen on the Hangar
  for (const auto& t : scene->trigger_props()) CHECK(dangling.count(t.trigger_hash) || (!s.prop_pending(t.node) && !s.world().is_hidden(0xFFFF0000u | t.node)));  // visible and solid now
  s.respawn();
  CHECK(s.pickup_positions().size() == before);  // a restart takes them away again
  for (const auto& t : scene->trigger_props()) CHECK(s.prop_pending(t.node) && s.world().is_hidden(0xFFFF0000u | t.node));
  std::printf("trigger_spawn_headless %s %s: %zu regions, %zu pickups (expected %d) and %zu props (expected %d) created, start-of-run pickups %zu: %d checks, %d failures\n", argv[1], argv[2], hashes.size(), created, expected, scene->trigger_props().size(), expected_props, before, checks, fails);
  return fails == 0 ? 0 : 1;
}
