// Software drawing of the single-player HUD (spec Part B4) into the native 512x240 framebuffer image:
// the disc's `scorep.bmp` and `spec_bar.bmp` sprites and the `score.fnt`, `time.fnt` and `ingame1.fnt`
// fonts at the spec's pixel positions. The viewer uploads the image and scales it to the window.
#pragma once
#include <algorithm>
#include <cstdint>
#include <string>
#include <vector>

#include "physics/hud.h"
#include "scene.h"

namespace thps {

struct HudGlyph {
  int w = 0, h = 0, param = 0, advance = 0;
  std::vector<uint8_t> rgba;
};
struct HudFont {
  std::vector<HudGlyph> glyphs;
  int line_h = 15;
  // The glyph index of `c` in this font, or -1 (spaces and unknown characters have no glyph).
  enum class Kind { Digits, Time, Letters } kind = Kind::Letters;
  int index_of(char c) const;
};
struct HudSprite {
  int w = 0, h = 0;
  std::vector<uint8_t> rgba;
};

struct HudAssets {
  HudFont score, time, ingame;
  HudSprite score_label, special_bar;
  // Reads the five assets from a package (THPS1 names). On failure `err` says which one.
  bool load(const Package& pkg, std::string* err);
  bool ready() const { return !score.glyphs.empty() && !time.glyphs.empty() && !ingame.glyphs.empty() && score_label.w > 0 && special_bar.w > 0; }
};

enum class Just { Center = 0, Left = 1, Right = 2 };
struct Rgb { int r = 128, g = 128, b = 128; };  // PS1 colour: 128 = 1.0x

class HudCanvas {
 public:
  HudCanvas() : px_(static_cast<size_t>(phys::kHudWidth) * phys::kHudHeight * 4, 0) {}
  void clear() { std::fill(px_.begin(), px_.end(), 0); }
  const uint8_t* data() const { return px_.data(); }
  uint8_t* data() { return px_.data(); }
  // Pixel readback for tests.
  const uint8_t* at(int x, int y) const { return &px_[(static_cast<size_t>(y) * phys::kHudWidth + x) * 4]; }
  void sprite(const HudSprite& s, int x, int y, Rgb tint = {});
  void fill_gradient(int x, int y, int w, int h, Rgb left, Rgb right);
  // The balance meter: a 120 x 6 track with a green centre, red ends and a marker at `balance` (-4096..4096).
  void balance_meter(int32_t balance);
  // Width in HUD pixels of `text` at `scale` (256 = 1.0). Control characters take no space.
  int text_width(const HudFont& f, const std::string& text, int scale) const;
  // Draws `text` with its top-left at the justified x and `y`. Inline controls: `{..}` orange specials,
  // `[..]` blue gaps, `<..>` dim, `^` toggles the full 256 scale; none of them are drawn.
  void text(const HudFont& f, const std::string& text, int x, int y, Just j, int scale, Rgb c, bool shadow = true);
  // Falling letters (bail): character `i` is drawn at the y given by `fall_y`.
  void text_falling(const HudFont& f, const std::string& text, int x, int y, Just j, int scale, Rgb c, const phys::HudState& st);

 private:
  void blit_glyph(const HudGlyph& g, int x, int y, int dw, int dh, Rgb c, bool shadow);
  void put(int x, int y, int r, int g, int b, int a);
  std::vector<uint8_t> px_;
};

// What the HUD shows this frame (filled by the skate session).
struct HudData {
  int32_t total_score = 0;
  int32_t combo_sum = 0, half_mult = 2, queue_count = 0, landed_bank = 0, last_holding_score = 0;
  int32_t special_meter = 0, special_active_timer = 0;
  bool show_timer = false;
  int32_t timer_ticks = 0;
  int letters = 0;  // bit per S, K, A, T, E
  int spins_180 = 0;
  std::vector<std::string> trick_names;
  // Balance meter of the THPS 4 controller (manual, grind, lip): -4096..4096, drawn only while `balance_active`.
  bool balance_active = false;
  int32_t balance = 0;
};

void draw_hud(HudCanvas& c, const HudAssets& a, const HudData& d, const phys::HudState& st);

}  // namespace thps
