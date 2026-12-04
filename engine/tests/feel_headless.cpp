// Tier 3: landing quality, bail state machine and wallrides (spec worked examples T3-4, T3-5, T3-7A of
// the clean-room format spec 2026-12-01). The thresholds use the skater's own clock (see ADR-036).
#include <cstdio>
#include <vector>

#include "physics/scoring.h"
#include "physics/skater.h"

using namespace thps::phys;
static int fails = 0;
#define CHECK(c) do { if (!(c)) { std::fprintf(stderr, "FAIL %s:%d %s\n", __FILE__, __LINE__, #c); ++fails; } } while (0)
#define CHECK_EQ(a, b) do { const long long x_ = (long long)(a), y_ = (long long)(b); if (x_ != y_) { std::fprintf(stderr, "FAIL %s:%d %s == %s (%lld vs %lld)\n", __FILE__, __LINE__, #a, #b, x_, y_); ++fails; } } while (0)

// A big quad with the given plane normal through `p0`, wound so that a segment against the normal hits it.
static Face plane_face(Vec3i centre_units, Vec3i normal, uint16_t flags2, int half = 4000) {
  Face f{};
  f.n[0] = int16_t(normal.x); f.n[1] = int16_t(normal.y); f.n[2] = int16_t(normal.z);
  f.flags2 = flags2;
  f.flags = 0;
  // two tangent axes
  Vec3i a, b;
  if (normal.y != 0) { a = {1, 0, 0}; b = {0, 0, 1}; }
  else if (normal.z != 0) { a = {1, 0, 0}; b = {0, 1, 0}; }
  else { a = {0, 0, 1}; b = {0, 1, 0}; }
  const int32_t c[3] = {centre_units.x, centre_units.y, centre_units.z};
  const int sgn[4][2] = {{-1, -1}, {1, -1}, {-1, 1}, {1, 1}};
  const int map[4] = {0, 1, 2, 3};
  for (int k = 0; k < 4; ++k)
    for (int ax = 0; ax < 3; ++ax) f.v[map[k]][ax] = c[ax] + (a[ax] * sgn[k][0] + b[ax] * sgn[k][1]) * half;
  for (int attempt = 0; attempt < 2; ++attempt) {
    CollisionWorld w;
    w.set_faces({f});
    Hit h;
    const Vec3i p{c[0] << 12, c[1] << 12, c[2] << 12};
    const Vec3i off{normal.x * 8, normal.y * 8, normal.z * 8};
    if (w.line(p + off, p - off, false, &h)) return f;
    std::swap(f.v[1], f.v[2]);  // other winding
  }
  std::fprintf(stderr, "plane_face: no winding hits\n");
  ++fails;
  return f;
}

static Skater make_skater(int stat = 5) {
  Skater k;
  for (int i = 0; i < 4; ++i) k.cfg.stats[i] = stat;
  k.cfg.safety_floor = false;
  k.cfg.anim_frames.assign(80, 12);
  k.cfg.anim_frames[54] = 123; k.cfg.anim_frames[46] = 76; k.cfg.anim_frames[55] = 40; k.cfg.anim_frames[56] = 50;
  k.apply_stats();
  return k;
}

int main() {
  RailGraph rails;
  // --- T3-5: clean, perpendicular and leaning landings on a flat floor ------------------------------
  {
    CollisionWorld col;
    col.set_faces({plane_face({0, 0, 0}, {0, -4096, 0}, 0)});
    World w{&col, &rails};
    struct Case { Vec3i front, right, up; };
    const Case cases[3] = {{{1401, 0, 3849}, {-3849, 0, 1401}, {0, -4096, 0}},   // 20 degrees off travel: clean
                           {{3849, 0, 1401}, {-1401, 0, 3849}, {0, -4096, 0}},   // 70 degrees off travel: perpendicular
                           {{0, 0, 4096}, {0, 4096, 0}, {3811, -1500, 0}}};      // 68.5 degrees tilted: leaning
    for (int c = 0; c < 3; ++c) {
      Skater k = make_skater();
      k.spawn({0, -50 << 12, 0}, 0);
      k.s.state = kInAir;
      k.s.vel = {0, 40960, -163840};  // 10 units/tick downwards onto the floor
      k.s.front = cases[c].front; k.s.right = cases[c].right; k.s.up = cases[c].up;
      k.s.rot_mat.set_col(0, k.s.right); k.s.rot_mat.set_col(1, k.s.up); k.s.rot_mat.set_col(2, k.s.front);
      k.s.pos = {0, -5 << 12, 0}; k.s.old_pos = k.s.pos;
      Input in;
      k.tick(in, w);
      if (c == 0) CHECK(!k.s.bailing);
      if (c == 1) { CHECK(k.s.bailing); CHECK_EQ(k.s.anim_id, 46); CHECK_EQ(k.s.bail_substate, 5); CHECK(k.s.board_off); }
      if (c == 2) { CHECK(k.s.bailing); CHECK_EQ(k.s.anim_id, 56); CHECK_EQ(k.s.bail_substate, 9); }
    }
  }

  // --- T3-7A: hard bail on the ground: velocity decay, get-up, input recovery -------------------------
  {
    CollisionWorld col;
    col.set_faces({plane_face({0, 0, 0}, {0, -4096, 0}, 0, 200000)});
    World w{&col, &rails};
    Skater k = make_skater();
    k.spawn({0, -30 << 12, 0}, 0);
    k.s.state = kGround;
    k.s.vel = {204800, 0, 0};
    Input in;
    k.tick(in, w);  // settle on the floor
    k.s.vel = {204800, 0, 0};
    k.bail();
    CHECK(k.s.bailing && k.s.anim_id == 54 && k.s.bail_substate == 1 && k.s.board_off);
    int ticks = 0;
    bool saw_slide = false, saw_getup = false;
    while (k.s.bailing && ticks < 400) {
      k.tick(in, w);
      ++ticks;
      saw_slide |= k.s.bail_substate == 3;
      saw_getup |= k.s.bail_substate == 4;
    }
    std::printf("bail recovered after %d ticks\n", ticks);
    CHECK(!k.s.bailing && saw_slide && saw_getup);
    CHECK(!k.s.board_off);
    CHECK(k.s.vel.x == 0 && k.s.vel.z == 0);
    // Locked while bailing: an ollie press does nothing.
    Skater b = make_skater();
    b.spawn({0, -30 << 12, 0}, 0);
    b.tick(in, w);
    b.bail();
    Input oll; oll.ollie = true;
    for (int t = 0; t < 5; ++t) b.tick(oll, w);
    CHECK(b.s.jump_strength == 0 && !b.s.jump_pending);
  }

  // --- T3-4: wallride entry; the ollie kick values ---------------------------------------------------
  {
    CollisionWorld col;
    col.set_faces({plane_face({0, 0, 0}, {0, 0, 4096}, 0x0100)});  // non-skateable, wallrideable wall at z = 0
    World w{&col, &rails};
    Skater k = make_skater();
    k.spawn({0, -100 << 12, 6 << 12}, 0);
    k.s.state = kInAir;
    k.s.vel = {163840, -40960, -40960};
    k.sim_clock = 100;  // far past the 41 cooldown
    Input in; in.grind = true;
    k.tick(in, w);
    CHECK_EQ(k.s.state, kWallride);
    CHECK_EQ(k.s.vel.x, 163840);
    CHECK_EQ(k.s.vel.z, 0);
    CHECK_EQ(k.s.vel.y, -40960 + 9000);  // wall gravity applied in the entry tick
    CHECK(k.s.anim_id == 35 || k.s.anim_id == 36);
    // Wall ride along the wall, then ollie off it.
    for (int t = 0; t < 3; ++t) k.tick(in, w);
    CHECK_EQ(k.s.state, kWallride);
    Input oll; oll.ollie = true;
    k.tick(oll, w);
    Input rel;
    k.s.vel.y = -31960;
    const int32_t vy_before = k.s.vel.y;
    k.tick(rel, w);
    CHECK_EQ(k.s.state, kInAir);
    CHECK(k.events.size() == 1 && k.events[0].slot == 64 && k.events[0].value == 500 && k.events[0].kind == ScoreEvent::Award);
    CHECK(k.s.vel.y < vy_before - 132096);  // jump boost (AIR stat 5 on a wall) plus the 0xf000 kick
  }

  // A glancing-angle gate failure bails; a recent wallride (cooldown) bails too.
  {
    CollisionWorld col;
    col.set_faces({plane_face({0, 0, 0}, {0, 0, 4096}, 0x0100)});
    World w{&col, &rails};
    Skater k = make_skater();
    k.spawn({0, -100 << 12, 6 << 12}, 0);
    k.s.state = kInAir;
    k.s.vel = {40960, -40960, -163840};  // head-on
    k.sim_clock = 100;
    Input in; in.grind = true;
    k.tick(in, w);
    CHECK(k.s.bailing);
  }

  // --- trick machine: selection by direction and button, safe window award, landing bails --------------------
  {
    CollisionWorld col;
    col.set_faces({plane_face({0, 0, 0}, {0, -4096, 0}, 0, 200000)});
    World w{&col, &rails};
    auto table = [] {
      std::vector<Trick> t(67);
      for (Trick& x : t) { x.anim_id = 78; x.anim_speed = -1; }
      t[66].flags = -1;
      t[4] = Trick{0, 20, 0x10000, 0, 6, 10, 100, 0, 0, 0, "KICKFLIP"};  // flip + left
      t[16 + 1] = Trick{0, 31, 0x10000, 8, 4, 0, 350, 0, 0, 0, "GRAB UP"};  // grab + up, holds at frame 8
      t[8] = Trick{0, 22, 0x10000, 0, 3, 6, 250, 1, 120, 0, "BACKFLIP"};  // flip + right, one body flip
      return t;
    };
    auto fresh = [&] {
      Skater k = make_skater();
      k.cfg.tricks = table();
      k.cfg.anim_frames[20] = 20; k.cfg.anim_frames[31] = 20; k.cfg.anim_frames[22] = 20; k.cfg.anim_frames[14] = 12;
      k.spawn({0, -3000 << 12, 0}, 0);  // a long fall (about 43 ticks) so a whole trick fits in the air
      k.s.state = kInAir;
      k.s.air_trick_ready = true;
      return k;
    };
    {  // flip + left selects trick 4, awards its base score once at the safe frame
      Skater k = fresh();
      Input in; in.flip = true; in.left = true;
      k.tick(in, w);
      CHECK(k.s.doing_trick && k.s.trick_id == 4 && k.s.anim_id == 20);
      Input none;
      int awards = 0, safe_frame = -1;
      for (int t = 0; t < 30 && k.s.doing_trick; ++t) {
        k.tick(none, w);
        for (const ScoreEvent& e : k.events) if (e.kind == ScoreEvent::Award && e.slot == 4) { ++awards; safe_frame = k.s.anim_frame >> 16; CHECK_EQ(e.value, 100); }
        k.events.clear();
      }
      CHECK_EQ(awards, 1);
      CHECK(safe_frame >= 13);  // frame >= last(19) - safe window(6)
      CHECK(!k.s.doing_trick);
      CHECK_EQ(k.s.anim_id, 14);  // back to the air-neutral animation
    }
    {  // grab + up: holds at its hold frame while held, scores a hold bonus per tick, unwinds on release
      Skater k = fresh();
      Input in; in.grab = true; in.up = true;
      int holds = 0;
      for (int t = 0; t < 25; ++t) { k.tick(in, w); for (const ScoreEvent& e : k.events) holds += e.kind == ScoreEvent::Hold; k.events.clear(); }
      CHECK(k.s.doing_trick && (k.s.trick_flags & 0x0800));
      CHECK(holds > 10);
      Input none;
      for (int t = 0; t < 60 && k.s.doing_trick; ++t) k.tick(none, w);
      CHECK(!k.s.doing_trick);
    }
    {  // a body flip counts down one revolution at flip_speed and locks out new tricks while turning
      Skater k = fresh();
      Input in; in.flip = true; in.right = true;
      k.tick(in, w);
      CHECK_EQ(k.s.flip_count, 1);
      Input none;
      int ticks = 0;
      while (k.s.flip_count > 0 && ticks < 100) { k.tick(none, w); ++ticks; }
      CHECK(ticks >= 4096 / 120 - 3 && ticks <= 4096 / 120 + 3);
      CHECK_EQ(k.s.flip_angle, 0);
    }
    {  // landing in the middle of a trick is a bail; a finished one is clean
      Skater k = fresh();
      k.s.pos = {0, -60 << 12, 0}; k.s.old_pos = k.s.pos;
      k.s.vel = {0, 100000, 0};
      Input in; in.flip = true; in.left = true;
      k.tick(in, w);
      for (int t = 0; t < 40 && !k.s.bailing && k.s.state == kInAir; ++t) k.tick(Input{}, w);
      CHECK(k.s.bailing);
    }
    {  // no table (empty): nothing happens
      Skater k = make_skater();
      k.spawn({0, -400 << 12, 0}, 0);
      k.s.state = kInAir; k.s.air_trick_ready = true;
      Input in; in.flip = true; in.left = true;
      k.tick(in, w);
      CHECK(!k.s.doing_trick);
    }
  }

  // --- nollie, fastplant and handplant ------------------------------------------------------------------
  {
    CollisionWorld col;
    col.set_faces({plane_face({0, 0, 0}, {0, -4096, 0}, 0, 200000)});
    World w{&col, &rails};
    auto rolling = [&] {
      Skater k = make_skater();
      k.cfg.tricks.assign(67, Trick{});
      k.spawn({0, -30 << 12, 0}, 0);
      k.s.state = kGround;
      k.s.vel = {0, 0, -80000};
      Input idle;
      for (int t = 0; t < 3; ++t) k.tick(idle, w);
      return k;
    };
    {  // Up + Ollie: NOLLIE (slot 75, 200), animation 13
      Skater k = rolling();
      Input up; up.up = true; up.ollie = true;
      for (int t = 0; t < 6; ++t) k.tick(up, w);
      Input rel; rel.up = true;
      k.tick(rel, w);
      bool nollie = false;
      for (const ScoreEvent& e : k.events) nollie |= e.kind == ScoreEvent::Award && e.slot == 75 && e.value == 200;
      CHECK(nollie);
      CHECK_EQ(k.s.anim_id, 13);
    }
    {  // Up, release, Up again, then Ollie: FASTPLANT (slot 65, 250), animation 45 from frame 16
      Skater k = rolling();
      Input up; up.up = true;
      Input none;
      k.tick(up, w); k.tick(none, w); k.tick(up, w);
      Input both; both.up = true; both.ollie = true;
      for (int t = 0; t < 4; ++t) k.tick(both, w);
      Input rel; rel.up = true;
      k.tick(rel, w);
      bool fast = false;
      for (const ScoreEvent& e : k.events) fast |= e.kind == ScoreEvent::Award && e.slot == 65 && e.value == 250;
      CHECK(fast);
    }
    {  // a plain ollie scores nothing
      Skater k = rolling();
      Input o; o.ollie = true;
      for (int t = 0; t < 5; ++t) k.tick(o, w);
      k.tick(Input{}, w);
      CHECK(k.events.empty());
    }
    {  // handplant: Grind + Up while climbing next to a lip rail
      RailGraph lip;
      RailNode a, b;
      a.pos = {-2000 << 12, -300 << 12, 0}; a.next = 1;
      b.pos = {2000 << 12, -300 << 12, 0};
      lip.nodes = {a, b};
      RailChain c; c.start_node = 0; c.surface = 0;
      lip.chains = {c};
      lip.finish();
      World wl{&col, &lip};
      Skater k = make_skater();
      k.cfg.tricks.assign(67, Trick{});
      k.cfg.anim_frames[34] = 41;
      k.spawn({0, -330 << 12, 0}, 0);
      k.s.state = kInAir;
      k.s.vel = {0, -60000, 0};
      k.s.air_armed_for_grind = true;
      k.s.right = {-4096, 0, 0}; k.s.up = {0, -2000, -3574}; k.s.front = {0, -3574, 2000};  // climbing a vertical face
      k.s.rot_mat.set_col(0, k.s.right); k.s.rot_mat.set_col(1, k.s.up); k.s.rot_mat.set_col(2, k.s.front);
      Input in; in.grind = true; in.up = true;
      bool planted = false;
      for (int t = 0; t < 6 && !planted; ++t) { k.tick(in, wl); planted = k.s.state == kHandplant; }
      CHECK(planted);
      bool scored = false;
      for (const ScoreEvent& e : k.events) scored |= e.kind == ScoreEvent::Award && e.slot == 79 && e.value == 1000;
      CHECK(scored);
      // Held for 21 ticks it is a bail; released it drops back onto the ramp (ground state).
      int ticks = 0;
      while (k.s.state == kHandplant && ticks < 80) { k.tick(in, wl); ++ticks; }
      CHECK(k.s.state != kHandplant);
      CHECK(k.s.bailing || k.s.state == kGround);
    }
  }

  // --- spec A: style flip copy rule, wall-bounce lockout, 3-tick re-entry ------------------------------
  {
    Skater k = make_skater();
    k.cfg.tricks.assign(67, Trick{});
    k.cfg.style_alt.resize(6);
    for (int i = 0; i < 6; ++i) k.cfg.style_alt[i].anim_id = 50 + i;
    const int expect[5][3] = {{1, 2, 0}, {4, 5, 3}, {0, 2, 3}, {1, 5, 0}, {1, 5, 0}};  // slots 9, 10, 6
    for (int st = 0; st < 5; ++st) {
      k.cfg.style = st;
      k.apply_style();
      CHECK_EQ(k.cfg.tricks[9].anim_id, 50 + expect[st][0]);
      CHECK_EQ(k.cfg.tricks[10].anim_id, 50 + expect[st][1]);
      CHECK_EQ(k.cfg.tricks[6].anim_id, 50 + expect[st][2]);
    }
    k.cfg.style = 7;
    k.cfg.tricks[9].anim_id = 3;
    k.apply_style();
    CHECK_EQ(k.cfg.tricks[9].anim_id, 3);  // other styles leave the table alone
  }
  {
    CollisionWorld col;
    col.set_faces({plane_face({0, 0, 0}, {0, -4096, 0}, 0, 200000)});
    World w{&col, &rails};
    auto fresh = [&] {
      Skater k = make_skater();
      k.cfg.tricks.assign(67, Trick{});
      k.cfg.tricks[4] = Trick{0, 20, 0x10000, 0, 6, 10, 100, 0, 0, 0, "KICKFLIP"};
      k.cfg.tricks[2] = Trick{0, 21, 0x10000, 0, 6, 10, 100, 0, 0, 0, "OTHER"};
      k.cfg.anim_frames[20] = 20; k.cfg.anim_frames[21] = 20;
      k.spawn({0, -3000 << 12, 0}, 0);
      k.s.state = kInAir;
      k.s.air_trick_ready = true;
      return k;
    };
    {  // lockout: 15 ticks of no trick processing after a wall bounce
      Skater k = fresh();
      k.s.trick_lockout = 15;
      Input in; in.flip = true; in.left = true;
      for (int t = 0; t < 15; ++t) { k.tick(in, w); CHECK(!k.s.doing_trick); }
      CHECK_EQ(k.s.trick_lockout, 0);
      Input rel;
      k.tick(rel, w);  // buttons up, then pressed again after the lockout
      k.tick(in, w);
      CHECK(k.s.doing_trick);
    }
    {  // re-entry: holding the button never queues a second trick; release for 3 ticks first
      Skater k = fresh();
      Input in; in.flip = true; in.left = true;
      k.tick(in, w);
      CHECK(k.s.doing_trick && k.s.trick_id == 4);
      k.s.doing_trick = false; k.s.trick_flags = 0;  // pretend the first trick ended at once
      Input down; down.flip = true; down.down = true;
      for (int t = 0; t < 6; ++t) { k.tick(down, w); CHECK(!k.s.doing_trick); }
      Input none;
      for (int t = 0; t < 3; ++t) { k.tick(none, w); CHECK(!k.s.doing_trick); }
      k.tick(none, w);
      Input again; again.flip = true; again.left = true;
      k.tick(again, w);
      CHECK(k.s.doing_trick);
    }
  }

  // --- T3-6: combo score, repeat depreciation, gap, spins, landing speed boost, special meter -----------
  {
    Scoring sc;
    sc.takeoff();
    CHECK_EQ(sc.award(17, 500), 500);
    for (int t = 0; t < 10; ++t) sc.hold_bonus(500 / 20);
    CHECK_EQ(sc.queue[0].points, 750);
    CHECK_EQ(sc.award(17, 500), 375);
    CHECK_EQ(sc.award(77, -500), 500);  // gap: no depreciation
    sc.add_spin(4096);
    sc.add_spin(1600);
    const LandResult r = sc.land(false);
    CHECK_EQ(sc.queue_count, 0);
    CHECK_EQ(r.entries, 3);
    CHECK_EQ(r.combo_score, 8125);
    CHECK_EQ(r.speed_bonus, 16);
    CHECK_EQ(sc.special_meter, 0);
    CHECK_EQ(sc.special_active_timer, 750);
    CHECK_EQ(sc.stat_bonus(), 3);
    Scoring d;  // repeat depreciation over six uses of one slot
    const int32_t expect[6] = {500, 375, 250, 125, 50, 50};
    for (int i = 0; i < 6; ++i) CHECK_EQ(d.award(5, 500), expect[i]);
    d.bail();  // a bail gives the uses back
    CHECK_EQ(d.run_trick_count[5], 0);
    CHECK_EQ(d.queue_count, 0);
    Scoring v;  // a single 180 off a quarter-pipe does not score; a spin-only ollie does
    v.add_spin(2048);
    v.takeoff();
    CHECK_EQ(v.land(true).combo_score, 0);
    Scoring o;
    o.add_spin(2 * 2048);
    const LandResult ro = o.land(false);
    CHECK_EQ(ro.combo_score, 200);  // "360 OLLIE" = 100 points, N=1, S=2 -> half_mult 4 -> 200
    Scoring bank;  // spec: landing 10510 holds 40 frames, then 250, 500, 750, 850 (steps drop to 100 below 10000)
    bank.landed_bank = 10510;
    bank.landed_hold_timer = 40;
    for (int f = 0; f < 40; ++f) bank.roll_total();
    CHECK_EQ(bank.total_score, 0);
    const int32_t want_total[4] = {250, 500, 750, 850}, want_rem[4] = {10260, 10010, 9760, 9660};
    for (int f = 0; f < 4; ++f) {
      bank.roll_total();
      CHECK_EQ(bank.total_score, want_total[f]);
      CHECK_EQ(bank.landed_bank, want_rem[f]);
    }
  }

  if (fails) return 1;
  std::puts("feel_headless: ok");
  return 0;
}
