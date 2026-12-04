// THPS-Paint: the trail logic and the hook registration. No disc, no GL.
#include <cstdio>
#include <string>
#include <vector>

#include "experiments/experiment_hook.h"
#include "experiments/paint/paint_trail.h"

static int g_fail = 0;
#define CHECK(c) do { if (!(c)) { ++g_fail; std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

int main() {
  using namespace thps::experiments;
  using paint::PaintTrail;

  {  // spacing: a dab only when the skater moved far enough
    PaintTrail t(100, 10.0f);
    CHECK(t.add(0, 0, 0, 0));
    CHECK(!t.add(5, 0, 0, 1));
    CHECK(t.add(10, 0, 0, 2));
    CHECK(!t.add(10, 9.9f, 0, 3));
    CHECK(t.add(10, 0, 10, 4));
    CHECK(t.size() == 3);
  }
  {  // lifting the brush starts a new stroke at once; clear empties the trail
    PaintTrail t(100, 10.0f);
    t.add(0, 0, 0, 0);
    CHECK(!t.add(1, 0, 0, 1, false));
    CHECK(t.add(1, 0, 0, 2));
    t.clear();
    CHECK(t.size() == 0 && t.add(0, 0, 0, 3));
  }
  {  // strokes: dabs joined while the brush stays down, a new stroke id after it was lifted
    PaintTrail t(100, 1.0f);
    t.add(0, 0, 0, 0); t.add(5, 0, 0, 1);
    t.add(9, 0, 0, 2, false);
    t.add(20, 0, 0, 3); t.add(25, 0, 0, 4);
    CHECK(t.dabs()[0].stroke == t.dabs()[1].stroke && t.dabs()[1].stroke != t.dabs()[2].stroke && t.dabs()[2].stroke == t.dabs()[3].stroke);
  }
  {  // capacity: the oldest dabs fall off
    PaintTrail t(5, 1.0f);
    for (int i = 0; i < 12; ++i) t.add(static_cast<float>(i) * 2, 0, 0, static_cast<uint32_t>(i));
    CHECK(t.size() == 5 && t.total_laid() == 12);
    CHECK(t.dabs().front().tick == 7 && t.dabs().back().tick == 11);
  }
  {  // colours cycle through the palette every kDabsPerColor dabs, and the trail is deterministic
    PaintTrail a(1000, 1.0f), b(1000, 1.0f);
    for (int i = 0; i < paint::kDabsPerColor * 9; ++i) { a.add(static_cast<float>(i) * 2, 0, 0, static_cast<uint32_t>(i)); b.add(static_cast<float>(i) * 2, 0, 0, static_cast<uint32_t>(i)); }
    CHECK(a.dabs()[0].color == 0 && a.dabs()[paint::kDabsPerColor].color == 1);
    CHECK(a.dabs()[paint::kDabsPerColor * 8].color == 0);  // wrapped
    bool same = a.size() == b.size();
    for (size_t i = 0; same && i < a.size(); ++i) same = a.dabs()[i].color == b.dabs()[i].color && a.dabs()[i].x == b.dabs()[i].x;
    CHECK(same);
  }
  {  // the hook is registered, survives a run without a skater, and reports its dab count
    CHECK(Host::registered_names() == std::vector<std::string>{"paint"});
    Host h;
    h.create({"paint"});
    CHECK(h.size() == 1);
    Context ctx;  // no session: a free-fly run
    std::string err;
    CHECK(h.init(ctx, &err));
    thps::phys::Input in;
    h.fixed_tick(ctx, in);
    const auto lines = h.render_overlay(ctx);
    CHECK(lines.size() == 1 && lines[0] == "PAINT: 0 dabs");
    h.shutdown();
  }
  std::printf(g_fail ? "FAILED %d\n" : "paint checks passed\n", g_fail);
  return g_fail ? 1 : 0;
}
