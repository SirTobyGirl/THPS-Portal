// Real-disc session test (run by the gate with the THPS1 package): the Warehouse's glass panes shatter when
// their trigger regions are crossed (60 shards for a two-quad pane, spec 3.1), gaps score through their
// polygons with the executable's table (spec 5.2), the box stacks and sawhorses tumble and are never solid,
// hidden objects are really hidden, and the sound events fire. Everything goes through SkateSession.
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "scene.h"
#include "skate_session.h"

using namespace thps;
static int fails = 0, checks = 0;
#define CHECK(c) do { ++checks; if (!(c)) { std::fprintf(stderr, "FAIL %s:%d %s\n", __FILE__, __LINE__, #c); ++fails; } } while (0)

struct Rec : phys::SfxSink {
  std::vector<int> ids;
  uint32_t play(int32_t id, int32_t) override { ids.push_back(id); return 0; }
  void modify_vol(uint32_t, int32_t, int32_t) override {}
  void set_pitch(uint32_t, int32_t) override {}
  void stop(uint32_t) override {}
  int count(int id) const { return static_cast<int>(std::count(ids.begin(), ids.end(), id)); }
};

// Centre of a trigger polygon with the given model checksum (whole units to Q20.12), or false.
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

// One sweep through a polygon, then one away from it so the region can fire again.
static void cross(SkateSession& s, phys::Vec3i centre) {
  s.sweep_triggers(centre - phys::Vec3i{0, 0, 40 * 4096}, centre);
  s.sweep_triggers(centre + phys::Vec3i{0, 400 * 4096, 0}, centre + phys::Vec3i{0, 401 * 4096, 0});
}

int main(int argc, char** argv) {
  if (argc < 2) { std::fprintf(stderr, "usage: session_headless <thps1.thpkg>\n"); return 2; }
  std::string err;
  auto pkg = Package::open(argv[1], &err);
  if (!pkg) { std::fprintf(stderr, "%s\n", err.c_str()); return 1; }
  auto scene = Scene::load_level(*pkg, "skware_t.trg", "", {"skware.psx"}, {"skware_l.psx", "skware_o.psx"}, &err);
  if (!scene) { std::fprintf(stderr, "%s\n", err.c_str()); return 1; }
  SkateSession s;
  if (!s.init(*pkg, *scene, {"skware.psx"}, "hawk.psx", 0, &err)) { std::fprintf(stderr, "%s\n", err.c_str()); return 1; }
  Rec rec;
  s.set_sound(&rec, 0);
  phys::use_tables(phys::generate_tables());

  // Objects hidden at level start are hidden in the drawn vertices too.
  CHECK(s.objects_dirty());
  const size_t nv = scene->vertices().size();
  {
    auto v = s.object_vertices();
    CHECK(v.size() == nv);
    size_t degenerate = 0;
    for (size_t i = 0; i + 2 < v.size(); i += 3) degenerate += std::memcmp(v[i].pos, v[i + 1].pos, 12) == 0 && std::memcmp(v[i].pos, v[i + 2].pos, 12) == 0;
    CHECK(degenerate > 0);
  }

  // Bouncy props: 6 sawhorses + 24 boxes at least (the spec's inventory has 40), none of them solid.
  std::printf("bouncy props: %zu\n", s.bouncy_count());
  CHECK(s.bouncy_count() >= 30);
  size_t tumbling_before = 0;
  for (size_t i = 0; i < s.bouncy_count(); ++i) tumbling_before += (s.bouncy_prop(i)->prop_flags & 0x20) != 0;
  CHECK(tumbling_before == 0);

  // Glass: the upper starting-room window (node 240, checksum 0xd68eb245, two quads) is killed by trigger 0x0d703818.
  phys::Vec3i c;
  CHECK(trigger_centre(s.world(), 0x0d703818u, &c));
  cross(s, c);
  std::printf("glass shards after one pane: %zu\n", s.glass_shards().size());
  CHECK(s.glass_shards().size() == 60);
  CHECK(s.objects_dirty());
  const size_t shards = s.glass_shards().size();
  cross(s, c);  // a broken pane does not shatter again
  CHECK(s.glass_shards().size() == shards);
  phys::Input idle;
  s.tick(idle);
  CHECK(rec.count(42) == 1);  // the shatter sound plays once, bank 0 in the Warehouse
  for (int i = 0; i < 120; ++i) s.tick(idle);
  CHECK(s.glass_shards().size() < shards);  // shards live 30..59 ticks and fade out

  // Gaps: the first instant gap whose start polygon arms a completion polygon that also exists.
  {
    SkateSession g;
    CHECK(g.init(*pkg, *scene, {"skware.psx"}, "hawk.psx", 0, &err));
    Rec r2;
    g.set_sound(&r2, 0);
    bool done = false;
    for (const ThpsGapPoly& a : scene->gap_polys()) {
      if (a.target_hash == 0 || a.gap_id >= 20000) continue;
      phys::Vec3i sc, ec;
      bool have_end = false;
      for (const ThpsGapPoly& b : scene->gap_polys()) have_end |= b.trigger_hash == a.target_hash;
      if (!have_end || !trigger_centre(g.world(), a.trigger_hash, &sc) || !trigger_centre(g.world(), a.target_hash, &ec)) continue;
      g.respawn();
      g.mutable_skater().s.state = phys::kInAir;
      cross(g, sc);
      CHECK(g.gaps().pending_count >= 1);
      cross(g, ec);
      std::printf("gap %u: queue %d, sum %d\n", a.gap_id, g.scoring().queue_count, g.scoring().unmultiplied_sum());
      CHECK(g.scoring().queue_count == 1);
      CHECK(g.scoring().unmultiplied_sum() > 0);
      g.tick(idle);
      CHECK(r2.count(161) == 1);  // the gap sound
      CHECK(g.hud_data().trick_names.size() == 1 && g.hud_data().trick_names[0].front() == '[');  // gap names draw blue
      done = true;
      break;
    }
    CHECK(done);
  }

  // Box stacks: crossing a stack's trigger region tumbles its boxes (through the pulse chain); they are not solid.
  {
    SkateSession b;
    CHECK(b.init(*pkg, *scene, {"skware.psx"}, "hawk.psx", 0, &err));
    Rec r3;
    b.set_sound(&r3, 0);
    uint32_t tag = 0;
    for (const ThpsTriggerKill& k : scene->trigger_kills()) if (k.target_node != 0xFFFFFFFFu) { tag = k.trigger_hash; break; }
    CHECK(tag != 0);
    phys::Vec3i bc;
    CHECK(trigger_centre(b.world(), tag, &bc));
    cross(b, bc);
    size_t tumbling = 0;
    for (size_t i = 0; i < b.bouncy_count(); ++i) tumbling += (b.bouncy_prop(i)->prop_flags & 0x20) != 0;
    std::printf("boxes tumbling after one stack trigger: %zu\n", tumbling);
    CHECK(tumbling >= 4);
    b.tick(idle);
    CHECK(b.objects_dirty());
    for (int i = 0; i < 90; ++i) b.tick(idle);
    int moved = 0;
    for (size_t i = 0; i < b.bouncy_count(); ++i) moved += b.bouncy_prop(i)->bounce_count > 0 || b.bouncy_prop(i)->deleted || b.bouncy_prop(i)->death_timer > 0;
    CHECK(moved >= 4);
    // At least one box produced a bounce sound (83 / 84).
    CHECK(r3.count(83) + r3.count(84) > 0);
  }

  if (fails) { std::fprintf(stderr, "%d of %d checks failed\n", fails, checks); return 1; }
  std::printf("session_headless: %d checks passed\n", checks);
  return 0;
}
