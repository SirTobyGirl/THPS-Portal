#include "hud_draw.h"

#include <algorithm>
#include <cstdio>
#include <cstring>

namespace thps {
namespace {

bool load_gfx(const Package& pkg, const char* name, bool font, std::vector<HudGlyph>* out, std::string* err) {
  ThpsGfx* g = nullptr;
  if (thps_gfx_load(pkg.raw(), name, font ? 1 : 0, &g) != THPS_OK) {
    char buf[256] = {};
    thps_last_error(buf, sizeof buf);
    if (err) *err = std::string(name) + ": " + buf;
    return false;
  }
  const size_t n = thps_gfx_count(g);
  out->clear();
  for (size_t i = 0; i < n; ++i) {
    ThpsGlyph gl{};
    if (thps_gfx_item(g, i, &gl) != THPS_OK) continue;
    HudGlyph h;
    h.w = static_cast<int>(gl.width);
    h.h = static_cast<int>(gl.height);
    h.param = gl.param;
    h.advance = gl.advance;
    h.rgba.assign(gl.rgba, gl.rgba + static_cast<size_t>(gl.width) * gl.height * 4);
    out->push_back(std::move(h));
  }
  thps_gfx_free(g);
  return !out->empty();
}

}  // namespace

bool HudAssets::load(const Package& pkg, std::string* err) {
  std::vector<HudGlyph> v;
  if (!load_gfx(pkg, "score.fnt", true, &score.glyphs, err)) return false;
  score.kind = HudFont::Kind::Digits;
  score.line_h = 16;
  if (!load_gfx(pkg, "time.fnt", true, &time.glyphs, err)) return false;
  time.kind = HudFont::Kind::Time;
  time.line_h = 26;
  if (!load_gfx(pkg, "ingame1.fnt", true, &ingame.glyphs, err)) return false;
  ingame.kind = HudFont::Kind::Letters;
  ingame.line_h = 15;
  if (!load_gfx(pkg, "scorep.bmp", false, &v, err)) return false;
  score_label = {v[0].w, v[0].h, v[0].rgba};
  if (!load_gfx(pkg, "spec_bar.bmp", false, &v, err)) return false;
  special_bar = {v[0].w, v[0].h, v[0].rgba};
  return true;
}

// Glyph order, read off the disc's fonts: score.fnt and time.fnt hold "0123456789:"; ingame1.fnt holds
// A-Z, 0-9 and then "?!:.,-%+'#" (ADR-043).
int HudFont::index_of(char c) const {
  int i = -1;
  if (c >= 'a' && c <= 'z') c = static_cast<char>(c - 'a' + 'A');
  if (kind == Kind::Letters) {
    if (c >= 'A' && c <= 'Z') i = c - 'A';
    else if (c >= '0' && c <= '9') i = 26 + (c - '0');
    else {
      const char* extra = "?!:.,-%+'#";
      const char* p = c ? std::strchr(extra, c) : nullptr;
      if (p) i = 36 + static_cast<int>(p - extra);
    }
  } else {
    if (c >= '0' && c <= '9') i = c - '0';
    else if (c == ':') i = 10;
  }
  return i >= 0 && i < static_cast<int>(glyphs.size()) ? i : -1;
}

void HudCanvas::put(int x, int y, int r, int g, int b, int a) {
  if (x < 0 || y < 0 || x >= phys::kHudWidth || y >= phys::kHudHeight || a <= 0) return;
  uint8_t* p = &px_[(static_cast<size_t>(y) * phys::kHudWidth + x) * 4];
  if (a >= 255) {
    p[0] = static_cast<uint8_t>(r); p[1] = static_cast<uint8_t>(g); p[2] = static_cast<uint8_t>(b); p[3] = 255;
    return;
  }
  const int pa = p[3];
  const int oa = a + pa * (255 - a) / 255;
  if (oa == 0) return;
  p[0] = static_cast<uint8_t>((r * a + p[0] * pa * (255 - a) / 255) / oa);
  p[1] = static_cast<uint8_t>((g * a + p[1] * pa * (255 - a) / 255) / oa);
  p[2] = static_cast<uint8_t>((b * a + p[2] * pa * (255 - a) / 255) / oa);
  p[3] = static_cast<uint8_t>(oa);
}

void HudCanvas::sprite(const HudSprite& s, int x, int y, Rgb t) {
  for (int j = 0; j < s.h; ++j)
    for (int i = 0; i < s.w; ++i) {
      const uint8_t* p = &s.rgba[(static_cast<size_t>(j) * s.w + i) * 4];
      if (p[3] == 0) continue;
      put(x + i, y + j, std::min(255, p[0] * t.r / 128), std::min(255, p[1] * t.g / 128), std::min(255, p[2] * t.b / 128), 255);
    }
}

void HudCanvas::fill_gradient(int x, int y, int w, int h, Rgb l, Rgb r) {
  for (int i = 0; i < w; ++i) {
    const int den = std::max(1, w - 1);
    const int cr = l.r + (r.r - l.r) * i / den, cg = l.g + (r.g - l.g) * i / den, cb = l.b + (r.b - l.b) * i / den;
    for (int j = 0; j < h; ++j) put(x + i, y + j, std::clamp(cr, 0, 255), std::clamp(cg, 0, 255), std::clamp(cb, 0, 255), 255);
  }
}

namespace {
struct Seg { char ch; int scale; Rgb col; };
// Expands the inline control characters into per-character scale and colour overrides.
std::vector<Seg> parse_text(const std::string& s, int scale, Rgb base) {
  std::vector<Seg> v;
  int cur_scale = scale;
  Rgb col = base;
  for (char c : s) {
    switch (c) {
      case '{': col = {255, 128, 0}; break;
      case '[': col = {0, 128, 255}; break;
      case '<': col = {64, 64, 64}; break;
      case '}': case ']': case '>': col = base; break;
      case '^': cur_scale = cur_scale == 256 ? scale : 256; break;
      default: v.push_back({c, cur_scale, col});
    }
  }
  return v;
}
}  // namespace

int HudCanvas::text_width(const HudFont& f, const std::string& text, int scale) const {
  int w = 0;
  for (const Seg& s : parse_text(text, scale, {})) {
    const int i = f.index_of(s.ch);
    w += (i >= 0 ? f.glyphs[i].advance : 8) * s.scale / 256;
  }
  return w;
}

void HudCanvas::blit_glyph(const HudGlyph& g, int x, int y, int dw, int dh, Rgb c, bool shadow) {
  if (dw <= 0 || dh <= 0) return;
  const int off = std::max(1, dw / g.w);
  for (int pass = shadow ? 0 : 1; pass < 2; ++pass)
    for (int j = 0; j < dh; ++j)
      for (int i = 0; i < dw; ++i) {
        const uint8_t* p = &g.rgba[(static_cast<size_t>(j * g.h / dh) * g.w + i * g.w / dw) * 4];
        if (p[3] == 0) continue;
        if (pass == 0) put(x + i + off, y + j + off, 0, 0, 0, 128);
        else put(x + i, y + j, std::min(255, p[0] * c.r / 128), std::min(255, p[1] * c.g / 128), std::min(255, p[2] * c.b / 128), 255);
      }
}

namespace {
// Vertical placement of small glyphs inside the line box (the disc's glyph "param" is not a placement).
int glyph_y(const HudFont& f, char ch, const HudGlyph& g) {
  if (f.kind != HudFont::Kind::Letters) return 0;
  switch (ch) {
    case '.': case ',': return f.line_h - g.h;
    case ':': return (f.line_h - g.h) / 2;
    case '-': case '+': return (f.line_h - g.h) / 2;
    default: return 0;
  }
}
}  // namespace

void HudCanvas::text(const HudFont& f, const std::string& t, int x, int y, Just j, int scale, Rgb base, bool shadow) {
  const int w = text_width(f, t, scale);
  int pen = j == Just::Center ? x - w / 2 : (j == Just::Right ? x - w : x);
  for (const Seg& s : parse_text(t, scale, base)) {
    const int i = f.index_of(s.ch);
    if (i < 0) { pen += 8 * s.scale / 256; continue; }
    const HudGlyph& g = f.glyphs[i];
    blit_glyph(g, pen, y + glyph_y(f, s.ch, g) * s.scale / 256, g.w * s.scale / 256, g.h * s.scale / 256, s.col, shadow);
    pen += g.advance * s.scale / 256;
  }
}

void HudCanvas::text_falling(const HudFont& f, const std::string& t, int x, int y, Just j, int scale, Rgb base, const phys::HudState& st) {
  const int w = text_width(f, t, scale);
  int pen = j == Just::Center ? x - w / 2 : (j == Just::Right ? x - w : x);
  int ci = 0;
  for (const Seg& s : parse_text(t, scale, base)) {
    const int i = f.index_of(s.ch);
    const int dy = st.fall_y(ci++, y);
    if (i < 0) { pen += 8 * s.scale / 256; continue; }
    const HudGlyph& g = f.glyphs[i];
    if (dy < phys::kHudHeight) blit_glyph(g, pen, dy + glyph_y(f, s.ch, g) * s.scale / 256, g.w * s.scale / 256, g.h * s.scale / 256, s.col, true);
    pen += g.advance * s.scale / 256;
  }
}

void HudCanvas::balance_meter(int32_t balance) {
  const int x0 = 196, y0 = 192, w = 120, h = 6;
  fill_gradient(x0, y0, w, h, {0, 0, 0}, {0, 0, 0});
  fill_gradient(x0, y0, 24, h, {160, 20, 20}, {160, 20, 20});             // danger zones
  fill_gradient(x0 + w - 24, y0, 24, h, {160, 20, 20}, {160, 20, 20});
  fill_gradient(x0 + 40, y0, w - 80, h, {20, 140, 40}, {20, 140, 40});    // safe centre
  const int mx = x0 + w / 2 + std::clamp(balance, -4096, 4096) * (w / 2 - 2) / 4096;
  fill_gradient(mx - 2, y0 - 3, 4, h + 6, {255, 255, 255}, {255, 255, 255});
}

void draw_hud(HudCanvas& c, const HudAssets& a, const HudData& d, const phys::HudState& st) {
  const int x = st.xblanks;
  const bool special = d.special_active_timer > 0;
  const int cycle = (x % 40) * 6;
  // Score header, digits and the special meter (frame, then the fill bar).
  c.sprite(a.score_label, 25, 25);
  if (d.total_score > 999999) c.text(a.ingame, "YOWZA!", 150, 41, Just::Right, 256, {(x % 20) * 12, 100, 100});
  else c.text(a.score, std::to_string(d.total_score), 150, 41, Just::Right, 256, {});
  c.sprite(a.special_bar, 21, 45, special ? Rgb{cycle, cycle, 50} : Rgb{});
  if (const int w = phys::special_bar_width(d.special_meter, d.special_active_timer); w > 0) {
    if (special) c.fill_gradient(24, 55, w, 3, {cycle, cycle, 50}, {cycle, cycle, 50});
    else c.fill_gradient(24, 55, w, 3, {0, 150, 50}, {0, 150, 0});
  }
  if (d.show_timer && phys::timer_visible(d.timer_ticks, x)) c.text(a.time, phys::format_timer(d.timer_ticks), 256, 48, Just::Center, 256, {128, 0, 0});
  // Combo readout: the unmultiplied sum and the multiplier while the combo runs, the landed total while it holds.
  const Rgb red{255, 48, 48};
  if (st.trick_state == 5) {
    c.text_falling(a.ingame, std::to_string(d.last_holding_score), 256, 224, Just::Center, 256, red, st);
  } else if (d.queue_count > 0) {
    const int half = d.half_mult;
    if (half < 3) {
      c.text(a.ingame, std::to_string(d.combo_sum), 256, 224, Just::Center, 256, {});
    } else {
      const std::string mult = " X" + std::to_string(half / 2) + (half % 2 ? ".5" : "");
      c.text(a.ingame, std::to_string(d.combo_sum), 256, 224, Just::Right, 256, {});
      c.text(a.ingame, mult, 256, 224, Just::Left, 256, {});
    }
  } else if (d.landed_bank > 0) {
    c.text(a.ingame, std::to_string(d.landed_bank), 256, 224, Just::Center, 256, {});
  }
  // Trick names: up to three lines stacked upward from y = 205, at the animated scale.
  if (!d.trick_names.empty() && st.trick_state != 0) {
    const int scale = std::max(1, st.scale);
    const std::string prefix = d.spins_180 > 0 ? std::to_string(d.spins_180 * 180) + " " : std::string();
    const auto lines = phys::wrap_trick_lines(prefix, d.trick_names, 480, [&](const std::string& s) { return c.text_width(a.ingame, s, scale); });
    const int lh = st.line_height();
    for (size_t i = 0; i < lines.size(); ++i) {
      const int y = 205 - static_cast<int>(lines.size() - 1 - i) * lh;
      if (st.trick_state == 5) c.text_falling(a.ingame, lines[i], 256, y, Just::Center, scale, red, st);
      else c.text(a.ingame, lines[i], 256, y, Just::Center, scale, {});
    }
  }
  if (d.balance_active) c.balance_meter(d.balance);
  // S-K-A-T-E letters slide in from the right while they are shown.
  if (st.skate_display > 0) {
    const Rgb col{((x % 20) * 12) & 252, 100, 100};
    static const char* kLetters = "SKATE";
    for (int i = 0; i < 5; ++i)
      if ((d.letters >> i) & 1) c.text(a.ingame, std::string(1, kLetters[i]), st.skate_pos, 80 + i * 25, Just::Left, 255, col);
  }
}

}  // namespace thps
