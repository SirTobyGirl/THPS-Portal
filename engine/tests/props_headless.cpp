// Tier 3: props, pickups, triggers, gaps, bouncy props and glass shards. Expected numbers are the
// worked examples of the clean-room format spec section 8 (clean-room spec); no disc needed.
#include <cstdio>
#include <vector>

#include "physics/props.h"

using namespace thps::phys;
static int fails = 0, checks = 0;
#define CHECK(c) do { ++checks; if (!(c)) { std::fprintf(stderr, "FAIL %s:%d %s\n", __FILE__, __LINE__, #c); ++fails; } } while (0)
#define CHECK_EQ(a, b) do { ++checks; const long long x_ = (long long)(a), y_ = (long long)(b); if (x_ != y_) { std::fprintf(stderr, "FAIL %s:%d %s == %s (%lld vs %lld)\n", __FILE__, __LINE__, #a, #b, x_, y_); ++fails; } } while (0)

static Face floor_quad(int32_t half) {
  Face f{};
  const int32_t p[4][3] = {{-half, 0, -half}, {half, 0, -half}, {half, 0, half}, {-half, 0, half}};
  f.n[0] = 0; f.n[1] = -4096; f.n[2] = 0;
  const int32_t map[4] = {0, 1, 3, 2};
  for (int k = 0; k < 4; ++k) for (int a = 0; a < 3; ++a) f.v[map[k]][a] = p[k][a];
  CollisionWorld w; w.set_faces({f});
  Hit h;
  if (!w.line({0, -8 << 12, 0}, {0, 8 << 12, 0}, Query::Skater, &h))
    for (int a = 0; a < 3; ++a) { int32_t t = f.v[1][a]; f.v[1][a] = f.v[2][a]; f.v[2][a] = t; }
  return f;
}

int main() {
  // (g) hide / show toggles collision in lockstep.
  CHECK(!prop_not_collidable(0x0000));
  CHECK(prop_not_collidable(prop_set_visible(0x0000, false)) && prop_set_visible(0, false) == 0x0041);
  CHECK(!prop_not_collidable(prop_set_visible(0x0041, true)) && prop_set_visible(0x0041, true) == 0);
  CHECK(!prop_not_collidable(0x0001) && !prop_not_collidable(0x0040) && prop_not_collidable(0x0020));  // shatter hide bit keeps collision to the face flags

  // (d) pickups: constructor draws, bob/spin, sphere collection.
  {
    Prng rng;
    Pickup s = make_pickup(5, {0, -409600, 2048000}, 100, rng);
    Pickup b = make_pickup(21, {0, -409600, 4915200}, 200, rng);
    CHECK_EQ(s.wobble_speed, 109);
    CHECK_EQ(b.wobble_speed, 102);
    const int32_t ys[4] = {-409600, -376832, -344064, -311296}, yb[4] = {-409600, -380928, -348160, -319488};
    const int32_t ps[4] = {109, 218, 327, 436}, pb[4] = {102, 204, 306, 408};
    for (int t = 0; t < 4; ++t) {
      pickup_tick(s);
      pickup_tick(b);
      CHECK_EQ(s.pos.y, ys[t]); CHECK_EQ(s.angle_y, 100 * (t + 1)); CHECK_EQ(s.wobble_phase, ps[t]);
      CHECK_EQ(b.pos.y, yb[t]); CHECK_EQ(b.angle_y, 200 * (t + 1)); CHECK_EQ(b.wobble_phase, pb[t]);
    }
    s.pos = s.origin;
    b.pos = b.origin;
    std::vector<Pickup> list{s, b};
    int32_t dist = 0;
    CHECK_EQ(line_to_sphere({0, -409600, 614400}, {0, -409600, 839680}, list, &dist), 0);
    CHECK_EQ(dist, 350);
    CHECK_EQ(line_to_sphere({0, -409600, 3604480}, {0, -409600, 3768320}, list, &dist), 1);
    CHECK_EQ(dist, 320);
    CHECK_EQ(line_to_sphere({0, -409600, 614400}, {0, -409600, 614400}, list), -1);  // stationary
    CHECK_EQ(line_to_sphere({0, -409600, 614400}, {0, -409600, 800000}, list), -1);  // ends 305 u short of the S
    pickup_mark_dead(list[0]);
    CHECK_EQ(list[0].body_flags, 0x40); CHECK_EQ(list[0].flags, 0x41);
    CHECK_EQ(line_to_sphere({0, -409600, 614400}, {0, -409600, 839680}, list), -1);  // dead pickups are skipped
    CHECK(!pickup_tick(list[0]));  // first tick while dead: delete pending
    CHECK(pickup_tick(list[0]));   // second: freed
  }

  // (e) trigger edge-triggering and pulse limits.
  for (int once = 1; once >= 0; --once) {
    std::vector<TriggerRegion> rg(1);
    if (once) rg[0].set_initial_pulses(1);
    const bool hits[4] = {true, true, false, true};
    const int fires_expected[2][4] = {{1, 1, 1, 2}, {1, 1, 1, 1}};
    for (int t = 0; t < 4; ++t) {
      trigger_begin_sweep(rg);
      if (hits[t] && trigger_hit(rg[0])) trigger_send_pulse(rg[0]);
      trigger_end_sweep(rg);
      CHECK_EQ(rg[0].fires, fires_expected[once][t]);
      CHECK_EQ(rg[0].contact, hits[t]);
      CHECK_EQ(rg[0].latched, hits[t]);  // re-armed on the first tick with no contact
    }
  }

  // (f) gaps.
  {
    auto in_table = [](int16_t) { return true; };
    GapState g;  // f1: instant air gap
    g.poly_hit(0x9801c4e5, 0x0108955f, 1007, false, in_table);
    CHECK_EQ(g.pending_count, 1); CHECK(g.awards.empty());
    g.poly_hit(0x0108955f, 0, 0, false, in_table);
    CHECK_EQ(g.awards.size(), 1u); CHECK_EQ(g.awards[0].gap_id, 1007); CHECK_EQ(g.pending_checksum[0], 0);
    GapState r;  // f2: grind gap awarded one tick later, on the rail
    r.poly_hit(0x46ba0d2b, 0xdfb35c91, 21000, false, in_table);
    r.on_rail();
    r.poly_hit(0xdfb35c91, 0, 0, false, in_table);
    CHECK(r.awards.empty()); CHECK_EQ(r.deferred_grind_gap, 21000);
    r.on_rail();
    CHECK_EQ(r.awards.size(), 1u); CHECK_EQ(r.awards[0].gap_id, 21000); CHECK(!r.awards[0].immediate); CHECK_EQ(r.deferred_grind_gap, -1);
    GapState c;  // f3: bail cancels
    c.poly_hit(0x9801c4e5, 0x0108955f, 1007, false, in_table);
    c.on_bail();
    c.poly_hit(0x0108955f, 0, 0, false, in_table);
    CHECK(c.awards.empty() && c.pending_count == 0);
    GapState a;  // pure air gaps die on a rail; air-or-rail gaps survive
    a.poly_hit(1, 2, 500, false, in_table);
    a.poly_hit(1, 3, 10500, false, in_table);
    a.on_rail();
    CHECK_EQ(a.pending_checksum[0], 12345); CHECK_EQ(a.pending_checksum[1], 3);
  }

  // (c) sawhorse bounce.
  {
    CollisionWorld w;
    w.set_faces({floor_quad(30000)});
    Prng rng;
    BouncyProp p;
    p.type = 1;
    p.pos = {0, -331776, 1638400};
    p.box_min = {-123, -81, -60}; p.box_max = {127, 80, 59};
    p.width = 250; p.height = 161; p.depth = 119;
    CHECK(bouncy_sweep(p, {0, -122880, 1269760}, {0, -122880, 1474560}, {0, 0, 204800}, rng));
    CHECK_EQ(p.vel.y, -262144); CHECK_EQ(p.vel.z, 204800);
    CHECK_EQ(p.target[0], 1024); CHECK_EQ(p.target[1], 4073); CHECK_EQ(p.target[2], 1024);
    CHECK(p.flags & 0x20);
    struct Exp { int t; int bounces; int32_t y, z, vy, vz; } ex[] = {
        {1, 0, -557568, 1840000, -225792, 201600}, {5, 0, -1108442, 2615392, -85975, 189294}, {14, 1, -578284, 4190208, -148648, 143747},
        {24, 2, -281966, 5509120, -130362, 107456},  {33, 5, -458181, 6340608, 0, 45903},      {47, 19, -571982, 6488064, 0, 0}};
    size_t next = 0;
    for (int t = 1; t <= 47; ++t) {
      bouncy_update(p, w, rng);
      if (next < sizeof ex / sizeof *ex && ex[next].t == t) {
        const Exp& e = ex[next++];
        if (p.bounce_count != e.bounces || p.pos.y != e.y || p.pos.z != e.z || p.vel.y != e.vy || p.vel.z != e.vz)
          std::fprintf(stderr, "tick %d: bounces %d pos (%d %d) vel (%d %d) ang (%d %d %d)\n", t, p.bounce_count, p.pos.y, p.pos.z, p.vel.y, p.vel.z,
                       p.angles[0], p.angles[1], p.angles[2]);
        CHECK_EQ(p.bounce_count, e.bounces); CHECK_EQ(p.pos.y, e.y); CHECK_EQ(p.pos.z, e.z); CHECK_EQ(p.vel.y, e.vy); CHECK_EQ(p.vel.z, e.vz);
      }
    }
    CHECK_EQ(p.death_timer, 10); CHECK(!(p.prop_flags & 0x20));
    for (int t = 48; t <= 57; ++t) bouncy_update(p, w, rng);
    CHECK(p.body_flags & kBodyDead);
    bouncy_update(p, w, rng);
    CHECK(p.body_flags & kBodyDeletePending);
    bouncy_update(p, w, rng);
    CHECK(p.deleted);
  }

  // (b) glass pane: face draw, 15 shards, first shard samples and three ticks.
  {
    Prng rng;
    CHECK_EQ(rng.next(5), 4);
    const Vec3i pos{0, -409600, 2048000};
    auto W = [&](int x, int y, int z) { return Vec3i{(x << 12) + pos.x, (y << 12) + pos.y, (z << 12) + pos.z}; };
    std::vector<GlassShard> sh;
    const int32_t rgb[3] = {192, 128, 64};
    spawn_glass_shards(sh, 15, W(-100, 100, 0), W(-100, -100, 0), W(100, 100, 0), {0, 0, -4096}, -100, rgb, rng);
    CHECK_EQ(sh.size(), 15u);
    CHECK_EQ(rng.seed, 0x6bf608d4u); CHECK_EQ(rng.mul, 0xfce96fe8u); CHECK_EQ(rng.add, 0x810d59d1u);
    CHECK_EQ(sh[0].vel.x, 0); CHECK_EQ(sh[0].vel.y, 0); CHECK_EQ(sh[0].vel.z, -126976);
    CHECK_EQ(sh[0].lifetime, 36); CHECK_EQ(sh[0].corner[0].x, 401408); CHECK_EQ(sh[0].corner[0].y, -544768); CHECK_EQ(sh[0].corner[0].z, 2387968);
    CHECK_EQ(sh[1].vel.x, 47632); CHECK_EQ(sh[1].vel.y, -23816); CHECK_EQ(sh[1].vel.z, -28672); CHECK_EQ(sh[1].lifetime, 32);
    CHECK_EQ(sh[1].corner[0].x, -229376); CHECK_EQ(sh[1].corner[0].y, -389120); CHECK_EQ(sh[1].corner[0].z, 2109440);
    const int32_t ay[3] = {-544768, -534768, -514768}, az[3] = {2260992, 2134016, 2007040};
    for (int t = 0; t < 3; ++t) {
      glass_shard_tick(sh[0], rng);
      CHECK_EQ(sh[0].corner[0].y, ay[t]); CHECK_EQ(sh[0].corner[0].z, az[t]); CHECK_EQ(sh[0].vel.y, 10000 * (t + 1)); CHECK_EQ(sh[0].lifetime, 35 - t);
    }
  }

  // (b2) the same pane through the world: shatter_object draws prng(5) per model face, finds the glass face by
  // its checksum, probes the floor from the midpoint (spec test (b): start [0, -409600, 0]) and spawns 15 shards.
  {
    Face glass{};
    const int32_t v[3][3] = {{-100, 0, 500}, {-100, -200, 500}, {100, 0, 500}};
    for (int k = 0; k < 3; ++k) for (int a = 0; a < 3; ++a) glass.v[k][a] = v[k][a];
    glass.triangle = true; glass.n[0] = 0; glass.n[1] = 0; glass.n[2] = -4096;
    glass.flags = 0x1053; glass.flags2 = 0x0119; glass.tag = 0xAAAA0001u;
    Face solid{};  // a second, non-glass face of the same model: its prng(5) is drawn, nothing spawns
    for (int k = 0; k < 3; ++k) for (int a = 0; a < 3; ++a) solid.v[k][a] = v[k][a];
    solid.triangle = true; solid.flags2 = 0x0000; solid.tag = 0xAAAA0001u;
    Face other = glass; other.tag = 0xBBBB0002u;  // another pane: untouched
    CollisionWorld w;
    w.set_faces({floor_quad(2000), solid, glass, other});
    Prng rng, ref;
    std::vector<GlassShard> sh;
    const int32_t rgb[3] = {192, 128, 64};
    std::vector<Face> broken;
    CHECK_EQ(shatter_object(w, 0xAAAA0001u, sh, rgb, rng, &broken), 15);
    CHECK_EQ(sh.size(), 15u); CHECK_EQ(broken.size(), 1u);
    for (int i = 0; i < 2 + 15 * 14; ++i) ref.next(1);  // two prng(5) (solid face, glass face) + 14 per shard
    CHECK(rng.seed == ref.seed && rng.mul == ref.mul && rng.add == ref.add);
    CHECK(sh[0].ground_y > -4096 && sh[0].ground_y < 4096);  // the floor under the pane (spec: -100 after its Q14 truncation)
    Prng q;
    std::vector<GlassShard> none;
    CHECK_EQ(shatter_object(w, 0xCCCC0003u, none, rgb, q, nullptr), 0);  // unknown object: nothing, no draws
    CHECK(q.seed == Prng{}.seed);
    // Quads: 30 shards, third point is vertex 3.
    Face quad = glass; quad.triangle = false; quad.tag = 0xDDDD0004u;
    for (int a = 0; a < 3; ++a) quad.v[3][a] = quad.v[2][a];
    w.set_faces({floor_quad(2000), quad});
    std::vector<GlassShard> qs; Prng r3;
    CHECK_EQ(shatter_object(w, 0xDDDD0004u, qs, rgb, r3, nullptr), 30);
  }

  // (f4) bouncy-prop events: a sawhorse hit and its bounces report the SFX variant they drew.
  {
    BouncyProp p; p.type = 1; p.pos = {0, -331776, 1638400}; p.box_min = {-123, -81, -60}; p.box_max = {127, 80, 59};
    p.width = 250; p.height = 161; p.depth = 119;
    Prng rng;
    CHECK(bouncy_sweep(p, {0, -122880, 1269760}, {0, -122880, 1474560}, {0, 0, 204800}, rng));
    CHECK(p.hit_event && p.hit_variant == -1);  // sawhorses draw no hit variant (3 target draws only)
    BouncyProp c; c.type = 2; c.draws_hit_variant = false; c.pos = p.pos; c.box_min = p.box_min; c.box_max = p.box_max;
    Prng r1, r2;
    trigger_bounce(c, {0, 0, 204800}, r1);
    BouncyProp d = c; d.prop_flags = 0x10; d.hit_event = false; d.draws_hit_variant = true;
    trigger_bounce(d, {0, 0, 204800}, r2);
    CHECK(d.hit_variant == 0 || d.hit_variant == 1);
    CHECK(r2.seed != r1.seed);  // the Warehouse cone draws one more value than other levels' cones
  }

  std::printf("props_headless: %d checks, %d failures\n", checks, fails);
  return fails ? 1 : 0;
}
