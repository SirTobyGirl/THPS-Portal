// Tier 3: grind animation selection and rail-aligned basis against the worked examples of docs/SCOUT_VERT_GRIND_SPEC.md
// (section 2d). Two-segment rail; every expected integer is from that spec. No disc.
#include <cstdio>
#include <cstdlib>
#include <vector>

#include "physics/skater.h"

using namespace thps::phys;

static int fails = 0, checks = 0;
static bool verbose = false;
#define CHECK(c) do { ++checks; if (!(c)) { std::fprintf(stderr, "FAIL %s:%d %s\n", __FILE__, __LINE__, #c); ++fails; } } while (0)

[[maybe_unused]] static void print_state(const char* tag, int t, const Skater& sk) {
  const auto& s = sk.s;
  std::printf("%s t%-2d st %d pos (%d,%d,%d) vel (%d,%d,%d) anim %d f%d bal %d  basis [[%d,%d,%d],[%d,%d,%d],[%d,%d,%d]] mode? yaw %d stance %u\n", tag, t, static_cast<int>(s.state), s.pos.x, s.pos.y, s.pos.z,
              s.vel.x, s.vel.y, s.vel.z, s.anim_id, s.anim_frame >> 16, s.balance, s.right.x, s.up.x, s.front.x, s.right.y, s.up.y, s.front.y, s.right.z, s.up.z, s.front.z, s.grind_yaw_offset, s.stance_flags);
}

static RailGraph two_segment_rail() {
  RailGraph g;
  g.nodes = {{{0, -409600, 0}, 1}, {{0, -409600, 1638400}, 2}, {{819200, -409600, 2457600}, -1}};
  RailChain c;
  c.start_node = 0;
  g.chains.push_back(c);
  g.finish();
  return g;
}

static Skater make_skater() {
  Skater sk;
  sk.cfg.stats[0] = 6; sk.cfg.stats[1] = 6; sk.cfg.stats[2] = 6; sk.cfg.stats[3] = 5; sk.cfg.stats[4] = 0;
  sk.cfg.truck_bonus = 5;
  sk.cfg.auto_kick = false;
  sk.cfg.run_timer = 7230;
  sk.cfg.safety_floor = false;  // no geometry in this test
  sk.cfg.anim_frames.assign(80, 12);
  sk.cfg.anim_frames[70] = 6; sk.cfg.anim_frames[67] = 9; sk.cfg.anim_frames[68] = 11; sk.cfg.anim_frames[42] = 11; sk.cfg.anim_frames[17] = 30;
  sk.cfg.anim_frames[58] = 9; sk.cfg.anim_frames[57] = 11; sk.cfg.anim_frames[37] = 10; sk.cfg.anim_frames[38] = 10; sk.cfg.anim_frames[39] = 10;
  sk.cfg.anim_frames[40] = 10; sk.cfg.anim_frames[41] = 10; sk.cfg.anim_frames[4] = 21;
  sk.apply_stats();
  sk.spawn({0, -480000, 1028800}, 2048);  // one tick (200000) before the rail point z = 300 u; front = (0, 0, -4096)
  sk.s.vel = {0, 0, 200000};
  sk.s.state = kInAir;
  sk.s.old_state = kInAir;
  sk.s.air_armed_for_grind = true;
  return sk;
}

// Finds the balance to start a tick from so that the tick's balance update lands on `target` (the spec's table lists the
// balance used for the lean, which the update itself produces), then ticks a copy and returns it.
static bool tick_to_balance(const Skater& base, const Input& in, const World& w, int32_t target, Skater* out) {
  for (int32_t b0 = -2000; b0 <= 2000; ++b0) {
    Skater c = base;
    c.s.balance = b0;
    c.s.balance_vel = 0;
    c.tick(in, w);
    if (c.s.balance == target) { *out = c; return true; }
  }
  return false;
}

static void basis_rows(const Skater& sk, int32_t m[3][3]) {
  for (int r = 0; r < 3; ++r) { m[r][0] = sk.s.right[r]; m[r][1] = sk.s.up[r]; m[r][2] = sk.s.front[r]; }
}

static void check_basis(const char* what, const Skater& sk, const int32_t want[3][3]) {
  ++checks;
  int32_t m[3][3];
  basis_rows(sk, m);
  bool ok = true;
  for (int r = 0; r < 3; ++r) for (int c = 0; c < 3; ++c) ok = ok && m[r][c] == want[r][c];
  if (!ok) {
    std::fprintf(stderr, "FAIL %s: basis [[%d,%d,%d],[%d,%d,%d],[%d,%d,%d]] want [[%d,%d,%d],[%d,%d,%d],[%d,%d,%d]]\n", what, m[0][0], m[0][1], m[0][2], m[1][0], m[1][1], m[1][2], m[2][0], m[2][1], m[2][2],
                 want[0][0], want[0][1], want[0][2], want[1][0], want[1][1], want[1][2], want[2][0], want[2][1], want[2][2]);
    ++fails;
  }
}
static void check_i(const char* what, long long got, long long want) {
  ++checks;
  if (got != want) { std::fprintf(stderr, "FAIL %s: got %lld want %lld\n", what, got, want); ++fails; }
}

int main(int argc, char**) {
  verbose = argc > 1;
  RailGraph rails = two_segment_rail();
  CollisionWorld col;
  World world{&col, &rails};
  Input grind;
  grind.grind = true;
  // ---- Case 2A: inline 50-50 (regular skater), neutral d-pad
  {
    Skater sk = make_skater();
    sk.tick(grind, world);  // the tick that sets up the grab
    Skater entry = sk;
    sk.tick(grind, world);  // the entry tick
    check_i("2A entry state", sk.s.state, kOnRail);
    check_i("2A entry pos.y", sk.s.pos.y, -512000);
    check_i("2A entry anim", sk.s.anim_id, 70);
    check_i("2A entry frame (retail: the first recorded frame of a grind clip is 1)", sk.s.anim_frame >> 16, 1);
    check_i("2A grind id", sk.s.grind_dir, 6);
    const int32_t entry_basis[3][3] = {{-4096, 0, 0}, {0, -4095, 0}, {0, 0, -4095}};
    check_basis("2A entry basis", sk, entry_basis);
    Skater t;
    const int32_t plus[3][3] = {{-4093, 157, 0}, {-157, -4093, 0}, {0, 0, -4095}};
    CHECK(tick_to_balance(entry, grind, world, 250, &t));
    check_basis("2A balance +250", t, plus);
    check_i("2A anim at +250", t.s.anim_id, 70);
    const int32_t minus[3][3] = {{-4088, -264, 0}, {263, -4088, 0}, {0, 0, -4095}};
    CHECK(tick_to_balance(entry, grind, world, -420, &t));
    check_basis("2A balance -420", t, minus);
    // The corner: walk ticks until the rail's second segment is entered, then the -420 basis from the state before that tick.
    Skater c = sk;
    Skater before = c;
    int corner_tick = -1;
    for (int k = 0; k < 8 && corner_tick < 0; ++k) {
      before = c;
      c.tick(grind, world);
      if (c.s.rail_node == 1) corner_tick = k;
    }
    CHECK(corner_tick >= 0);
    const int32_t corner[3][3] = {{-2891, -187, -2895}, {263, -4087, 0}, {2890, 186, -2895}};
    CHECK(tick_to_balance(before, grind, world, -420, &t));
    check_basis("2A corner -420", t, corner);
    // The entry clip hands over to the loop: 70 frames 0..5, held one extra tick, then 42 from frame 0.
    Skater h = sk;
    int ticks_on_70 = 1;
    for (int k = 0; k < 12; ++k) {
      h.tick(grind, world);
      if (h.s.anim_id == 70) ++ticks_on_70;
      else break;
    }
    check_i("2A ticks on clip 70 (frames 1..5 and the held 5)", ticks_on_70, 6);
    check_i("2A loop clip", h.s.anim_id, 42);
    check_i("2A loop frame (first recorded frame of a loop is 1)", h.s.anim_frame >> 16, 1);
  }
  // ---- Case 2A-2: Smith grind (Down + Left): yaw offset -180
  {
    Skater sk = make_skater();
    Input dl = grind;
    dl.down = true;
    dl.left = true;
    sk.tick(dl, world);
    Skater entry = sk;
    sk.tick(dl, world);
    check_i("smith grind id", sk.s.grind_dir, 7);
    check_i("smith yaw offset", sk.s.grind_yaw_offset, -180);
    check_i("smith entry anim", sk.s.anim_id, 58);
    Skater t;
    const int32_t b0[3][3] = {{-3941, 0, 1117}, {0, -4095, 0}, {-1117, 0, -3941}};
    CHECK(tick_to_balance(entry, dl, world, 0, &t));
    check_basis("smith balance 0", t, b0);
    const int32_t b250[3][3] = {{-3939, 151, 1117}, {-157, -4093, 0}, {-1117, 42, -3941}};
    CHECK(tick_to_balance(entry, dl, world, 250, &t));
    check_basis("smith balance +250", t, b250);
  }
  // ---- Case 2B: sideways approach, regular (mirror flag set in retail = our bit 1 clear) and goofy
  struct Side { uint32_t stance; int gd; int entry_frame; int32_t b0[3][3], b250[3][3], bm420[3][3]; };
  const Side sides[2] = {
      {0x01, 2, 2, {{0, 0, 4095}, {0, -4095, 0}, {-4096, 0, 0}}, {{0, 156, 4092}, {0, -4093, 156}, {-4096, 0, 0}}, {{0, -264, 4087}, {0, -4088, -264}, {-4096, 0, 0}}},
      {0x03, 3, 1, {{0, 0, -4095}, {0, -4095, 0}, {4096, 0, 0}}, {{0, 156, -4093}, {0, -4093, -157}, {4096, 0, 0}}, {{0, -264, -4088}, {0, -4088, 263}, {4096, 0, 0}}},
  };
  for (const Side& sd : sides) {
    Skater sk = make_skater();
    sk.s.stance_flags = sd.stance;
    sk.s.front = {-3849, 0, -1401};
    sk.s.right = {-1401, 0, 3849};
    sk.s.rot_mat.set_col(0, sk.s.right);
    sk.s.rot_mat.set_col(2, sk.s.front);
    sk.tick(grind, world);
    Skater entry = sk;
    sk.tick(grind, world);
    check_i("2B grind id (2 = FS, 3 = BS)", sk.s.grind_dir, sd.gd);
    check_i("2B entry anim", sk.s.anim_id, 17);
    check_i("2B entry frame (retail records FS from 2, BS from 1)", sk.s.anim_frame >> 16, sd.entry_frame);
    check_i("2B mirror flag cleared (ours: bit 1 set)", sk.s.stance_flags & 2, 2);
    Skater t;
    CHECK(tick_to_balance(entry, grind, world, 0, &t));
    check_basis("2B balance 0", t, sd.b0);
    CHECK(tick_to_balance(entry, grind, world, 250, &t));
    check_basis("2B balance +250", t, sd.b250);
    CHECK(tick_to_balance(entry, grind, world, -420, &t));
    check_basis("2B balance -420", t, sd.bm420);
  }
  // ---- the clip sequences of the retail replays (democ.rec 326..350 for the 50-50, demof.rec 572..617 for the BS boardslide):
  // (animation, frame) of every tick from the entry tick on, on one long rail.
  {
    RailGraph longrail;
    longrail.nodes = {{{0, -409600, 0}, 1}, {{0, -409600, 500000 * 4096}, -1}};
    RailChain c;
    c.start_node = 0;
    longrail.chains.push_back(c);
    longrail.finish();
    World w2{&col, &longrail};
    struct Seq { uint32_t stance; std::vector<std::pair<int, int>> want; bool sideways; };
    std::vector<std::pair<int, int>> fifty = {{70, 1}, {70, 2}, {70, 3}, {70, 4}, {70, 5}, {70, 5}};
    for (int f = 1; f <= 10; ++f) fifty.push_back({42, f});
    fifty.push_back({42, 10});
    fifty.push_back({42, 1});
    fifty.push_back({42, 2});
    std::vector<std::pair<int, int>> bs;
    for (int f = 1; f <= 29; ++f) bs.push_back({17, f});
    bs.push_back({17, 29});
    for (int f = 1; f <= 9; ++f) bs.push_back({39, f});
    bs.push_back({39, 9});
    bs.push_back({39, 1});
    for (const Seq& sq : {Seq{0x01, fifty, false}, Seq{0x03, bs, true}}) {
      Skater sk = make_skater();
      sk.s.stance_flags = sq.stance;
      sk.s.pos = {0, -480000, 1028800};
      if (sq.sideways) {
        sk.s.front = {-3849, 0, -1401};
        sk.s.right = {-1401, 0, 3849};
        sk.s.rot_mat.set_col(0, sk.s.right);
        sk.s.rot_mat.set_col(2, sk.s.front);
      }
      sk.tick(grind, w2);  // the grab is set up
      bool ok = true;
      for (size_t k = 0; k < sq.want.size(); ++k) {
        sk.tick(grind, w2);
        if (sk.s.state != kOnRail || sk.s.anim_id != sq.want[k].first || (sk.s.anim_frame >> 16) != sq.want[k].second) {
          std::fprintf(stderr, "FAIL retail sequence step %zu: got %d:%d state %d want %d:%d\n", k, sk.s.anim_id, sk.s.anim_frame >> 16, static_cast<int>(sk.s.state), sq.want[k].first, sq.want[k].second);
          ok = false;
          break;
        }
      }
      ++checks;
      if (!ok) ++fails;
    }
  }
  // ---- the other grinds pick their clips: 5-0 (Down), nosegrind (Up), crooked (Up + Left)
  {
    struct G { bool up, down, left; int gd, anim; };
    for (const G& g : {G{false, true, false, 4, 67}, G{true, false, false, 5, 68}, G{true, false, true, 8, 57}}) {
      Skater sk = make_skater();
      Input in = grind;
      in.up = g.up; in.down = g.down; in.left = g.left;
      sk.tick(in, world);
      sk.tick(in, world);
      check_i("grind id", sk.s.grind_dir, g.gd);
      check_i("grind entry anim", sk.s.anim_id, g.anim);
    }
  }
  for (int left = 0; left < 2; ++left) {  // ollie off the rail at full charge (9): neutral and Left
    Skater sk = make_skater();
    sk.tick(grind, world);
    sk.tick(grind, world);
    sk.s.vel = {0, 0, 245056};
    sk.s.jump_pending = true;
    sk.s.jump_strength = 9;
    Input rel;  // the ollie button is released this tick; the grind button stays held
    rel.grind = true;
    rel.left = left == 1;
    sk.tick(rel, world);
    check_i("exit state (InAir)", sk.s.state, kInAir);
    check_i("exit anim (the ollie)", sk.s.anim_id, 4);
    check_i("exit frame", sk.s.anim_frame >> 16, 0);
    // the spec lists the velocity straight after the jump; the same tick's 13000 gravity is already in ours
    check_i("exit vel.y = jump boost -132096 + 13000", sk.s.vel.y, -132096 + 13000);
    if (left) {
      CHECK(std::abs(sk.s.vel.x - (-74008)) < 100 && std::abs(sk.s.vel.z - 233628) < 200);  // a 200-unit steer to the left
      CHECK(sk.s.front.x == 1237 && sk.s.right.x == -3905);
    } else {
      CHECK(sk.s.vel.x == 0 && std::abs(sk.s.vel.z - 245056) < 200);
      CHECK(sk.s.right.x == -4096 && sk.s.front.z == -4095);
    }
    CHECK(sk.s.regrab_lockout >= 4);  // the spec: 5 at the exit; ours counts one down within the same tick
  }
  std::printf("grind_headless: %d checks, %d failures\n", checks, fails);
  return fails == 0 ? 0 : 1;
}
