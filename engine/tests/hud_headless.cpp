// Tier 3: HUD logic and drawing. Expected numbers are the worked examples of the clean-room format spec
// Part B4 (scale sequences, falling-letter PRNG, S-K-A-T-E slide, timer text, meter widths) and the layout
// table (pixel positions at 512x240). Synthetic fonts: no disc needed. With a package path as argument it
// also decodes the real HUD assets and checks their sizes; `--png out.png` writes the sample frame.
#include <cstdio>
#include <cstring>
#include <memory>

#include "hud_draw.h"
#include "png.h"
#include "physics/hud.h"

using namespace thps;
static int fails = 0, checks = 0;
#define CHECK(c) do { ++checks; if (!(c)) { std::fprintf(stderr, "FAIL %s:%d %s\n", __FILE__, __LINE__, #c); ++fails; } } while (0)
#define CHECK_EQ(a, b) do { ++checks; const long long x_ = (long long)(a), y_ = (long long)(b); if (x_ != y_) { std::fprintf(stderr, "FAIL %s:%d %s == %s (%lld vs %lld)\n", __FILE__, __LINE__, #a, #b, x_, y_); ++fails; } } while (0)

static HudFont synth_font(HudFont::Kind k, int n, int w, int h, int adv) {
  HudFont f;
  f.kind = k;
  f.line_h = h;
  for (int i = 0; i < n; ++i) {
    HudGlyph g;
    g.w = w; g.h = h; g.advance = adv;
    g.rgba.assign(static_cast<size_t>(w) * h * 4, 255);
    f.glyphs.push_back(std::move(g));
  }
  return f;
}

static bool opaque(const HudCanvas& c, int x, int y) { return c.at(x, y)[3] != 0; }
// Bounding box of opaque pixels inside [x0,x1) x [y0,y1).
static bool bbox(const HudCanvas& c, int x0, int y0, int x1, int y1, int* minx, int* miny, int* maxx, int* maxy) {
  bool any = false;
  for (int y = y0; y < y1; ++y)
    for (int x = x0; x < x1; ++x)
      if (opaque(c, x, y)) {
        if (!any) { *minx = *maxx = x; *miny = *maxy = y; any = true; }
        *minx = std::min(*minx, x); *maxx = std::max(*maxx, x); *miny = std::min(*miny, y); *maxy = std::max(*maxy, y);
      }
  return any;
}

int main(int argc, char** argv) {
  using namespace phys;
  // (1) Trick-name scale machine: pop-in 60,99,138,177,216,256 then settle 256,243,229,216,202,188 (B4.3).
  {
    HudState h;
    h.trick_scored();
    const int pop[6] = {60, 99, 138, 177, 216, 256}, settle[6] = {256, 243, 229, 216, 202, 188};
    for (int i = 0; i < 6; ++i) { h.tick(); CHECK_EQ(h.scale, pop[i]); CHECK_EQ(h.trick_state, i == 5 ? 2 : 1); }
    for (int i = 0; i < 6; ++i) { h.tick(); CHECK_EQ(h.scale, settle[i]); }
    CHECK_EQ(h.trick_state, 3);
    for (int i = 0; i < 31; ++i) h.tick();  // hold: 30 frames at 188, then shrink-out begins
    CHECK_EQ(h.trick_state, 4);
    for (int i = 0; i < 11; ++i) h.tick();
    CHECK_EQ(h.trick_state, 0);
    CHECK_EQ(h.line_height(), h.scale * 13 / 188);
  }
  // Bail: 32 PRNG draws, delays 15..44, fall = min(240, y + d*d) once d < 0, ends when all letters are down.
  {
    HudState h; Prng rng, ref;
    h.bail(rng, true);
    for (int i = 0; i < 32; ++i) ref.next(30);
    CHECK(rng.seed == ref.seed && rng.mul == ref.mul && rng.add == ref.add);
    CHECK_EQ(h.trick_state, 5);
    int mx = 0;
    for (int32_t w : h.wait_time) { CHECK(w >= 15 && w <= 44); mx = std::max<int>(mx, w); }
    CHECK_EQ(h.fall_y(3, 224), 224);  // still waiting
    for (int i = 0; i < mx + 1; ++i) h.tick();  // the slowest letter just went below zero
    int frames = mx + 1;
    while (h.trick_state == 5 && frames < 200) { h.tick(); ++frames; }
    CHECK_EQ(h.trick_state, 0);
    CHECK(frames <= 44 + 16 + 1);
    HudState quiet; Prng r2; Prng before = r2;
    quiet.bail(r2, false);
    CHECK(r2.seed == before.seed && quiet.trick_state == 0);  // no combo on screen: nothing falls, no draws
    HudState d; d.wait_time[5] = -4;
    CHECK_EQ(d.fall_y(5, 224), 240);   // 224 + 16 clips at the bottom
    CHECK_EQ(d.fall_y(37, 205), 221);  // character 37 shares slot 5: 205 + 16
    d.wait_time[5] = -2;
    CHECK_EQ(d.fall_y(5, 224), 228);
  }
  // S-K-A-T-E strip: 532 -> 480 in 13 frames, then holds until the last 10 frames slide it out.
  {
    HudState h;
    h.letter_collected();
    for (int i = 0; i < 13; ++i) h.tick();
    CHECK_EQ(h.skate_pos, 480);
    CHECK_EQ(h.skate_display, 27);
    for (int i = 0; i < 17; ++i) h.tick();  // display 27 -> 10
    CHECK_EQ(h.skate_display, 10);
    h.tick();  // display 10 -> 9 (the slide-out applies from display < 10)
    h.tick();
    CHECK_EQ(h.skate_pos, 522 - 9 * 4);  // the slide uses the display value before it is decremented
    for (int i = 0; i < 20; ++i) h.tick();
    CHECK_EQ(h.skate_display, 0);
    CHECK_EQ(h.skate_pos, 532);
  }
  // Timer text, blink and meter widths.
  CHECK(format_timer(7200) == "2:00" && format_timer(7199) == "1:59" && format_timer(3599) == "0:59" && format_timer(-5) == "0:00" && format_timer(60) == "0:01");
  CHECK(timer_visible(7200, 0) && timer_visible(659, 30) && !timer_visible(659, 0) && !timer_visible(0, 29) && timer_visible(0, 30));
  CHECK_EQ(special_bar_width(1500, 0), 60);  // spec example 5: 1500 / 25
  CHECK_EQ(special_bar_width(3000, 0), 120);
  CHECK_EQ(special_bar_width(0, 0), 0);
  CHECK_EQ(special_bar_width(3000, 750), 120);
  CHECK_EQ(special_bar_width(3000, 375), 60);
  // Wrapping: widths are 10 per character, limit 480.
  {
    auto w = [](const std::string& s) { return static_cast<int>(s.size()) * 10; };
    auto l1 = wrap_trick_lines("", {"KICKFLIP", "HEELFLIP"}, 480, w);
    CHECK_EQ(l1.size(), 1);
    CHECK(l1[0] == "KICKFLIP + HEELFLIP");
    const std::string longname(30, 'A');
    auto l2 = wrap_trick_lines("180 ", {longname, longname, longname}, 480, w);
    CHECK_EQ(l2.size(), 3);  // 34 + 3 + 30 characters overflow 480, so every further name starts its own line
    CHECK(l2[0] == "180 " + longname && l2[1] == "+ " + longname && l2[2] == "+ " + longname);
    auto l3 = wrap_trick_lines("", {std::string(47, 'A'), std::string(47, 'B'), std::string(47, 'C'), std::string(47, 'D')}, 480, w);
    CHECK_EQ(l3.size(), 3);
    CHECK(l3[1] == "+ " + std::string(47, 'B') && l3[2] == "+ " + std::string(47, 'C') + " + ^...^");
  }

  // (5) Drawing with synthetic fonts at the layout-table positions.
  HudAssets a;
  a.score = synth_font(HudFont::Kind::Digits, 11, 16, 16, 13);
  a.time = synth_font(HudFont::Kind::Time, 11, 20, 26, 19);
  a.ingame = synth_font(HudFont::Kind::Letters, 46, 12, 15, 12);
  a.score_label = {32, 10, std::vector<uint8_t>(32 * 10 * 4, 255)};
  a.special_bar = {130, 16, std::vector<uint8_t>(130 * 16 * 4, 0)};  // transparent: only the fill shows
  CHECK(a.ready());
  CHECK_EQ(a.ingame.index_of('A'), 0);
  CHECK_EQ(a.ingame.index_of('Z'), 25);
  CHECK_EQ(a.ingame.index_of('0'), 26);
  CHECK_EQ(a.ingame.index_of('9'), 35);
  CHECK_EQ(a.ingame.index_of('?'), 36);
  CHECK_EQ(a.ingame.index_of('.'), 39);
  CHECK_EQ(a.ingame.index_of('#'), 45);
  CHECK_EQ(a.ingame.index_of(' '), -1);
  CHECK_EQ(a.time.index_of(':'), 10);
  HudData d;
  d.total_score = 12345;
  d.special_meter = 1500;
  d.show_timer = true;
  d.timer_ticks = 7200;
  d.queue_count = 2;
  d.combo_sum = 800;
  d.half_mult = 4;
  d.trick_names = {"KICKFLIP", "HEELFLIP"};
  d.letters = 0b00101;
  HudState st;
  st.trick_scored();
  for (int i = 0; i < 20; ++i) st.tick();  // settled at 188, hold
  st.letter_collected();
  st.tick();
  for (int i = 0; i < 12; ++i) st.tick();  // the letter strip has slid in to x = 480
  CHECK_EQ(st.skate_pos, 480);
  HudCanvas c;
  draw_hud(c, a, d, st);
  int x0, y0, x1, y1;
  HudData d0 = d;
  d0.special_meter = 0;
  HudCanvas c0;
  draw_hud(c0, a, d0, st);
  // Score label at (25, 25), 32 x 10.
  CHECK(opaque(c, 25, 25) && !opaque(c, 24, 25) && opaque(c, 56, 34) && !opaque(c, 57, 34) && !opaque(c, 25, 35));
  // Score digits: right-justified at x = 150, top at y = 41 (five glyphs of advance 13 end at the pen).
  CHECK(bbox(c0, 60, 36, 200, 70, &x0, &y0, &x1, &y1));
  CHECK_EQ(y0, 41);
  CHECK_EQ(x0, 150 - 5 * 13);
  CHECK_EQ(x1, 150 - 5 * 13 + 4 * 13 + 15 + 1);  // the last glyph (16 wide, advance 13) overhangs the pen by 3; +1 for the drop shadow
  // Special meter fill: x = 24, y = 55, 60 wide (1500 / 25), 3 high, green gradient.
  CHECK(opaque(c, 24, 55) && opaque(c, 83, 55) && !opaque(c, 84, 55) && opaque(c, 24, 57) && !opaque(c, 24, 58) && !opaque(c, 23, 55));
  CHECK_EQ(c.at(24, 55)[0], 0); CHECK_EQ(c.at(24, 55)[1], 150); CHECK_EQ(c.at(24, 55)[2], 50);
  CHECK_EQ(c.at(83, 55)[2], 0);
  // Timer "2:00": centred on x = 256, top y = 48, red.
  CHECK(bbox(c, 200, 46, 320, 80, &x0, &y0, &x1, &y1));
  CHECK_EQ(y0, 48);
  CHECK(std::abs((x0 + x1) / 2 - 256) <= 20);
  CHECK(c.at(x0 + 1, 49)[0] == 255 && c.at(x0 + 1, 49)[1] == 0);  // red tint (128, 0, 0) on a white glyph
  // Combo readout (multiplier 2 = half 4): score right-justified and multiplier left-justified at x = 256, y = 224.
  CHECK(bbox(c, 100, 222, 256, 240, &x0, &y0, &x1, &y1));
  CHECK_EQ(y0, 224);
  CHECK(x1 <= 256);
  CHECK(bbox(c, 256, 222, 400, 240, &x0, &y0, &x1, &y1) && x0 >= 256);
  // Trick names: one line (KICKFLIP + HEELFLIP) centred on 256 with its top at y = 205 at scale 188.
  CHECK(bbox(c, 20, 190, 500, 223, &x0, &y0, &x1, &y1));
  CHECK_EQ(y0, 205);
  CHECK(std::abs((x0 + x1) / 2 - 256) <= 8);
  // S-K-A-T-E letters S and A at x = skate_pos, y = 80 and 130 (K is missing), tinted (R cycles, G = B = 100).
  CHECK(opaque(c, st.skate_pos, 80) && !opaque(c, st.skate_pos, 105) && opaque(c, st.skate_pos, 130));
  CHECK_EQ(c.at(st.skate_pos, 80)[1], 100 * 255 / 128);
  // Special active: the bar shows the remaining glow time, tinted by the cycle.
  {
    HudData e = d;
    e.special_active_timer = 375;
    HudCanvas c2; draw_hud(c2, a, e, st);
    CHECK(opaque(c2, 24 + 59, 55) && !opaque(c2, 24 + 60, 55));
  }
  // Score above 999999 prints "YOWZA!" instead of digits.
  {
    HudData e = d0;
    e.total_score = 1000000;
    HudCanvas c2; draw_hud(c2, a, e, st);
    CHECK(bbox(c2, 60, 36, 200, 60, &x0, &y0, &x1, &y1));
    CHECK_EQ(x0, 150 - 6 * 12);
  }

  // Real assets (optional): sizes from the spec's disc table.
  if (argc > 1 && argv[1][0] != '-') {
    std::string err;
    auto pkg = Package::open(argv[1], &err);
    CHECK(pkg != nullptr);
    if (pkg) {
      HudAssets r;
      const bool ok = r.load(*pkg, &err);
      if (!ok) std::fprintf(stderr, "load: %s\n", err.c_str());
      CHECK(ok);
      if (ok) {
        CHECK_EQ(r.score.glyphs.size(), 11);
        CHECK_EQ(r.time.glyphs.size(), 11);
        CHECK_EQ(r.ingame.glyphs.size(), 46);
        CHECK(r.score_label.w == 32 && r.score_label.h == 10);
        CHECK(r.special_bar.w == 130 && r.special_bar.h == 16);
        HudCanvas rc;
        draw_hud(rc, r, d, st);
        CHECK(bbox(rc, 60, 36, 200, 70, &x0, &y0, &x1, &y1));  // the real digits land inside the score box
        CHECK(opaque(rc, 25 + 3, 25 + 3) || opaque(rc, 25 + 8, 25 + 5));
        for (int i = 2; i < argc - 1; ++i)
          if (!std::strcmp(argv[i], "--png")) write_png(argv[i + 1], std::vector<uint8_t>(rc.data(), rc.data() + 512 * 240 * 4), 512, 240);
      }
    }
  }
  if (fails) { std::fprintf(stderr, "%d of %d checks failed\n", fails, checks); return 1; }
  // (x) The THPS 4 balance meter: a marker that follows the balance, nothing drawn until it is called.
  {
    HudCanvas c;
    CHECK(!opaque(c, 256, 195));
    c.balance_meter(0);
    CHECK(opaque(c, 256, 195) && opaque(c, 200, 195) && opaque(c, 312, 195));  // marker centred, both danger zones drawn
    HudCanvas l, r;
    l.balance_meter(-4096);
    r.balance_meter(4096);
    CHECK(opaque(l, 199, 190) && !opaque(l, 313, 190));  // the marker sticks out above the track at the left end
    CHECK(opaque(r, 313, 190) && !opaque(r, 199, 190));
    HudCanvas over;
    over.balance_meter(100000);  // clamped
    CHECK(opaque(over, 313, 190));
  }
  std::printf("hud_headless: %d checks passed\n", checks);
  return 0;
}
