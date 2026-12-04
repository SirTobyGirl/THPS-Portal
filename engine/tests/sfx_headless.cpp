// Tier 3: gameplay sound events. Expected numbers are the worked examples of the clean-room format spec Part B1
// (rolling modulation, air wheel-spin volume decay and its PRNG draw, PRNG-drawing events); no disc needed.
#include <cstdio>
#include <map>
#include <vector>

#include "physics/sfx_events.h"

using namespace thps::phys;
static int fails = 0, checks = 0;
#define CHECK(c) do { ++checks; if (!(c)) { std::fprintf(stderr, "FAIL %s:%d %s\n", __FILE__, __LINE__, #c); ++fails; } } while (0)
#define CHECK_EQ(a, b) do { ++checks; const long long x_ = (long long)(a), y_ = (long long)(b); if (x_ != y_) { std::fprintf(stderr, "FAIL %s:%d %s == %s (%lld vs %lld)\n", __FILE__, __LINE__, #a, #b, x_, y_); ++fails; } } while (0)

struct Rec : SfxSink {
  struct Call { char op; int32_t a, b, c; };
  std::vector<Call> calls;
  uint32_t next = 1;
  uint32_t play(int32_t id, int32_t vol) override { calls.push_back({'p', id, vol, 0}); const uint32_t m = next; next <<= 1; return m; }
  void modify_vol(uint32_t m, int32_t l, int32_t r) override { calls.push_back({'v', static_cast<int32_t>(m), l, r}); }
  void set_pitch(uint32_t m, int32_t p) override { calls.push_back({'f', static_cast<int32_t>(m), p, 0}); }
  void stop(uint32_t m) override { calls.push_back({'s', static_cast<int32_t>(m), 0, 0}); }
  int count(char op, int32_t id = -1) const { int n = 0; for (const auto& c : calls) n += c.op == op && (id < 0 || c.a == id); return n; }
  const Call* last(char op) const { for (size_t i = calls.size(); i-- > 0;) if (calls[i].op == op) return &calls[i]; return nullptr; }
};

static bool same_state(const Prng& a, int draws) {
  Prng r;
  for (int i = 0; i < draws; ++i) r.next(1);
  return a.seed == r.seed && a.mul == r.mul && a.add == r.add;
}

static SoundFrame frame(const SkaterState& s, int32_t ms, State prev) {
  SoundFrame f;
  f.s = &s; f.max_speed = ms; f.prev_state = prev; f.level_id = 0;
  return f;
}

int main() {
  use_tables(generate_tables());
  Skater sk;
  sk.cfg.stats[1] = 5;
  CHECK_EQ(sk.speed_limit(50), 362057);  // spec example: stat(1) = 5 -> max_speed 362057
  const int32_t ms = sk.speed_limit(50);

  // Rolling on concrete at spd = 90550: raw_vol 8099, out_vol 5669, pitch clamps to 700.
  {
    Rec r; SoundEvents ev(&r); Prng rng;
    SkaterState s; s.state = kGround; s.terrain_id = 0; s.vel = {90550 * 4096 / 4096, 0, 0};
    // vec_speed works on Q12 vectors scaled so that |vel| in Q12 units equals the speed: pick a vector with that length.
    s.vel = {0, 0, 0};
    // find a velocity whose vec_speed is exactly 90550 (the simulation's own length function)
    int32_t lo = 0, hi = 90550 * 8;
    while (lo < hi) { const int32_t mid = (lo + hi) / 2; if (vec_speed({mid, 0, 0}) < 90550) lo = mid + 1; else hi = mid; }
    s.vel = {lo, 0, 0};
    const int32_t spd = vec_speed(s.vel);
    CHECK(spd >= 90540 && spd <= 90560);
    ev.tick(frame(s, ms, kGround), rng);
    CHECK_EQ(r.count('p', 0), 1);  // concrete rolling loop
    CHECK_EQ(r.last('p')->b, 8192);
    const int32_t raw = static_cast<int32_t>((int64_t)spd * 2024 / (ms / 16));
    CHECK_EQ(r.last('v')->b, raw * 70 / 100);
    CHECK_EQ(r.last('v')->b, r.last('v')->c);
    CHECK_EQ(r.last('f')->b, 700);
    if (spd == 90550) { CHECK_EQ(raw, 8099); CHECK_EQ(r.last('v')->b, 5669); }
    // A terrain change restarts the loop with the new table entry.
    s.terrain_id = 2;
    ev.tick(frame(s, ms, kGround), rng);
    CHECK_EQ(r.count('s'), 1);
    CHECK_EQ(r.count('p', 1), 1);  // wood
    // Leaving the ground or bailing stops it.
    s.state = kInAir;
    ev.tick(frame(s, ms, kGround), rng);
    CHECK_EQ(r.count('s'), 2);
    CHECK_EQ(ev.roll_voice(), 0);
    CHECK_EQ(r.count('p', 7), 1);  // wheel spin starts in the air
  }
  // Roll table samples (spec B1.3).
  {
    auto a = SoundEvents::roll_for(0, 0); CHECK(a.id == 0 && a.vol_scale == 70 && a.pitch_scale == 100);
    auto b = SoundEvents::roll_for(1, 8); CHECK(b.id == 171 && b.vol_scale == 150);
    auto c = SoundEvents::roll_for(1, 3); CHECK(c.id == 73);
    auto d = SoundEvents::roll_for(4, 7); CHECK(d.id == 169 && d.pitch_scale == 110);
    auto e = SoundEvents::roll_for(4, 0); CHECK(e.id == 56 && e.vol_scale == 40 && e.pitch_scale == 90);
    auto f = SoundEvents::roll_for(10, 0); CHECK(f.id == 71 && f.vol_scale == 75 && f.pitch_scale == 150);
    auto g = SoundEvents::roll_for(11, 0); CHECK(g.id == 0 && g.vol_scale == 90 && g.pitch_scale == 70);
    auto h = SoundEvents::roll_for(15, 0); CHECK(h.id == 119 && h.vol_scale == 60);
    auto i = SoundEvents::roll_for(12, 8); CHECK(i.id == 143);
    CHECK_EQ(SoundEvents::grind_loop_id(true, 0, 0), 11);
    CHECK_EQ(SoundEvents::grind_loop_id(false, 2, 0), 13);
    CHECK_EQ(SoundEvents::grind_loop_id(false, 1, 0), 12);
    CHECK_EQ(SoundEvents::grind_loop_id(true, 1, 8), 170);
  }

  // Entering the air at spd = 181101: air_vol 1600, play(7, 1066) with one PRNG draw, pitch 1023; then 1550, 1502, 1456, 1411, 1367.
  {
    Rec r; SoundEvents ev(&r); Prng rng;
    SkaterState s; s.state = kInAir;
    int32_t lo = 0, hi = 181101 * 8;
    while (lo < hi) { const int32_t mid = (lo + hi) / 2; if (vec_speed({mid, 0, 0}) < 181101) lo = mid + 1; else hi = mid; }
    s.vel = {lo, 0, 0};
    const int32_t spd = vec_speed(s.vel);
    ev.tick(frame(s, ms, kGround), rng);
    const int32_t air_vol = static_cast<uint16_t>((int64_t)spd * 200 / (ms / 16));
    CHECK_EQ(r.last('p')->a, 7);
    CHECK_EQ(r.last('p')->b, air_vol * 2 / 3);
    CHECK(same_state(rng, 1));  // prng(pitch_jitter * 2) is drawn once
    CHECK_EQ(r.last('f')->b, 1023);
    if (spd == 181101) { CHECK_EQ(air_vol, 1600); CHECK_EQ(r.last('p')->b, 1066); }
    int32_t v = air_vol;
    for (int t = 0; t < 5; ++t) {
      ev.tick(frame(s, ms, kInAir), rng);
      v -= static_cast<uint32_t>(v) >> 5;
      CHECK_EQ(r.last('v')->b, v);
    }
    if (spd == 181101) CHECK_EQ(v, 1367);
    CHECK(same_state(rng, 1));  // no further draws
    // Handplant uses the fixed speed 300000 and InAirVertLock (3) does not count as air.
    SkaterState h; h.state = kHandplant;
    Rec r2; SoundEvents e2(&r2); Prng g;
    e2.tick(frame(h, ms, kGround), g);
    { int32_t vol7 = -1; for (const auto& c : r2.calls) if (c.op == 'p' && c.a == 7) vol7 = c.b; CHECK_EQ(vol7, static_cast<int32_t>((int64_t)300000 * 200 / (ms / 16)) * 2 / 3); }
    SkaterState l; l.state = kInAirVertLock;
    Rec r3; SoundEvents e3(&r3); Prng g3;
    e3.tick(frame(l, ms, kGround), g3);
    CHECK_EQ(r3.count('p', 7), 0);
  }

  // Landing: wood draws once, metal/tin none, water nothing, everything else sound 5.
  {
    struct Case { int terrain, id, draws; } cases[] = {{2, 38, 1}, {10, 35, 0}, {12, 35, 0}, {6, -1, 0}, {0, 5, 0}, {3, 5, 0}};
    for (const Case& c : cases) {
      Rec r; SoundEvents ev(&r); Prng rng;
      SkaterState s; s.state = kGround; s.terrain_id = static_cast<uint8_t>(c.terrain);
      SoundFrame f = frame(s, ms, kInAir);
      f.prev_air_trick_ready = true;
      ev.tick(f, rng);
      int landing_plays = 0, id = -1;
      for (const auto& call : r.calls) if (call.op == 'p' && call.a != 0 && call.a != 1 && call.a != 33 && call.a != 55 && call.a != 56 && call.a != 61 && call.a != 71 && call.a != 72) { ++landing_plays; id = call.a; }
      if (c.id < 0) CHECK_EQ(landing_plays, 0);
      else { CHECK_EQ(landing_plays, 1); CHECK(id == c.id || (c.id == 38 && (id == 38 || id == 39))); }
      CHECK(same_state(rng, c.draws));
    }
    // Bailing landing and ground-to-ground ticks do not play it.
    Rec r; SoundEvents ev(&r); Prng rng;
    SkaterState s; s.state = kGround; s.bailing = true;
    SoundFrame f = frame(s, ms, kInAir); f.prev_air_trick_ready = true;
    ev.tick(f, rng);
    CHECK_EQ(r.count('p', 5), 0);
  }

  // Grind start: metal draws once (36 or 37), wood once (38 or 39), default none; the loop picks 12 / 13 / 11.
  {
    for (int type = 0; type < 3; ++type) {
      Rec r; SoundEvents ev(&r); Prng rng;
      SkaterState s; s.state = kOnRail; s.rail_type = static_cast<uint8_t>(type); s.grind_style = 0;
      ev.tick(frame(s, ms, kInAir), rng);
      CHECK(same_state(rng, type == 0 ? 0 : 1));
      const int loop = type == 1 ? 12 : 13;
      CHECK_EQ(r.count('p', loop), 1);
      CHECK_EQ(ev.grind_voice() != 0, true);
      if (type == 1) CHECK(r.count('p', 36) + r.count('p', 37) == 1);
      if (type == 2) CHECK(r.count('p', 38) + r.count('p', 39) == 1);
      // Leaving the rail stops the loop; leaving a metal rail by its end plays sound 16.
      s.state = kInAir;
      ev.tick(frame(s, ms, kOnRail), rng);
      CHECK(r.count('s') >= 1);
      CHECK_EQ(r.count('p', 16), type == 1 ? 1 : 0);
    }
  }

  // Bail: male draws once (9 or 10), female plays 8 and 2 with no draw.
  {
    Rec r; SoundEvents ev(&r); Prng rng;
    SkaterState s; s.state = kInAir; s.bailing = true;
    SoundFrame f = frame(s, ms, kGround); f.prev_bailing = false;
    ev.tick(f, rng);
    CHECK(same_state(rng, 1));  // the bail pick (the air loop starts silent at zero speed and draws nothing)
    CHECK_EQ(r.count('p', 9) + r.count('p', 10), 1);
    Rec r2; SoundEvents e2(&r2); Prng g;
    f.female = true;
    SkaterState g2 = s; g2.state = kGround;  // no air loop: isolate the bail draws
    SoundFrame f2 = frame(g2, ms, kGround); f2.female = true;
    e2.tick(f2, g);
    CHECK_EQ(r2.count('p', 8), 1);
    CHECK_EQ(r2.count('p', 2), 1);
    CHECK(same_state(g, 0));
    // Ground slam.
    Rec r3; SoundEvents e3(&r3); Prng g3;
    SkaterState g4; g4.state = kGround; g4.bailing = true;
    SoundFrame f4 = frame(g4, ms, kGround); f4.prev_bailing = true; f4.bail_slam = true;
    e3.tick(f4, g3);
    CHECK_EQ(r3.count('p', 38), 1);
  }

  // Ollie: from the ground, and off a metal rail.
  {
    Rec r; SoundEvents ev(&r); Prng rng;
    SkaterState s; s.state = kInAir;
    std::vector<uint8_t> evs = {static_cast<uint8_t>(SoundKind::Ollie)};
    SoundFrame f = frame(s, ms, kGround); f.skater_events = &evs;
    ev.tick(f, rng);
    CHECK_EQ(r.count('p', 6), 1);
    evs = {static_cast<uint8_t>(SoundKind::OllieOffMetalRail)};
    ev.tick(f, rng);
    CHECK_EQ(r.count('p', 16), 1);
  }

  // Pickups: letter 20, score tape 19, hidden tape 159, bonus 18 with pitch 900 / 1114 / 1500.
  {
    Rec r; SoundEvents ev(&r);
    ev.pickup_letter(); ev.pickup_score_tape(); ev.pickup_hidden_tape();
    CHECK(r.count('p', 20) == 1 && r.count('p', 19) == 1 && r.count('p', 159) == 1);
    ev.pickup_bonus(100); CHECK_EQ(r.last('f')->b, 900);
    ev.pickup_bonus(200); CHECK_EQ(r.last('f')->b, 1114);
    ev.pickup_bonus(500); CHECK_EQ(r.last('f')->b, 1500);
    CHECK_EQ(r.count('p', 18), 3);
    ev.glass(0); CHECK_EQ(r.last('p')->a, 42);
    ev.glass(1); CHECK_EQ(r.last('p')->a, 58);
    ev.glass(4); CHECK_EQ(r.last('p')->a, 58);
    ev.glass(8); CHECK_EQ(r.last('p')->a, 42);
  }

  if (fails) { std::fprintf(stderr, "%d of %d checks failed\n", fails, checks); return 1; }
  std::printf("sfx_headless: %d checks passed\n", checks);
  return 0;
}
