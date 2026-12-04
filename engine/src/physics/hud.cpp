#include "hud.h"

#include <algorithm>
#include <cstdio>

namespace thps::phys {

void HudState::bail(Prng& rng, bool combo_visible) {
  if (!combo_visible) return;
  for (auto& w : wait_time) w = rng.next(30) + 15;  // 32 draws, 15..44 frames
  trick_state = 5;
  trick_timer = 0;
  bail_fall_pending = false;
}

int HudState::fall_y(int c, int base_y) const {
  const int32_t d = wait_time[c & 31];
  if (d >= 0) return base_y;
  return std::min(240, base_y + d * d);
}

void HudState::tick() {
  ++xblanks;
  switch (trick_state) {
    case 1:
      scale = (kTrickBigScale - 60) * trick_timer / 5 + 60;
      if (trick_timer >= 5) { trick_state = 2; trick_timer = 0; } else ++trick_timer;
      break;
    case 2:
      scale = kTrickBigScale + (kTrickNormalScale - kTrickBigScale) * trick_timer / 5;
      if (trick_timer >= 5) { trick_state = 3; trick_timer = 0; } else ++trick_timer;
      break;
    case 3:
      scale = kTrickNormalScale;
      if (bail_fall_pending) { trick_state = 5; bail_fall_pending = false; }
      else if (trick_timer >= 30) { trick_state = 4; trick_timer = 0; }
      else ++trick_timer;
      break;
    case 4:
      scale = kTrickNormalScale - kTrickNormalScale * trick_timer / 10;
      if (trick_timer >= 10) { trick_state = 0; trick_timer = 0; } else ++trick_timer;
      break;
    case 5: {
      for (auto& w : wait_time) --w;
      bool all_down = true;
      for (int32_t w : wait_time) all_down = all_down && w < 0 && w * w >= kHudHeight;
      if (all_down) trick_state = 0;
      break;
    }
    default: break;
  }
  if (skate_display > 0) {
    if (skate_pos >= 483 && skate_display > 10) skate_pos -= 4;
    if (skate_display < 10) skate_pos = 522 - skate_display * 4;
    if (--skate_display == 0) skate_pos = 532;
  }
}

std::string format_timer(int32_t ticks) {
  if (ticks < 0) ticks = 0;
  const int32_t mins = ticks / 3600, secs = (ticks - mins * 3600) / 60;
  char buf[32];
  std::snprintf(buf, sizeof buf, "%d:%02d", mins, secs);
  return buf;
}

bool timer_visible(int32_t ticks, int xblanks) {
  if (ticks < 0) ticks = 0;
  const int32_t mins = ticks / 3600, secs = (ticks - mins * 3600) / 60;
  return !(mins == 0 && secs < 11) || (xblanks % 60) >= 30;
}

int special_bar_width(int32_t meter, int32_t active_timer) {
  if (active_timer > 0) return std::clamp(active_timer * 120 / 750, 0, 120);
  if (meter > 0) return std::clamp(meter / 25, 0, 120);
  return 0;
}

std::vector<std::string> wrap_trick_lines(const std::string& first_prefix, const std::vector<std::string>& names, int max_width,
                                          const std::function<int(const std::string&)>& text_width) {
  std::vector<std::string> lines(1);
  if (names.empty()) return {};
  lines[0] = first_prefix + names[0];
  for (size_t i = 1; i < names.size(); ++i) {
    const std::string joined = lines.back() + " + " + names[i];
    if (text_width(joined) <= max_width) {
      lines.back() = joined;
    } else if (lines.size() < 3) {
      lines.push_back("+ " + names[i]);
    } else {
      lines.back() += " + ^...^";
      break;
    }
  }
  return lines;
}

}  // namespace thps::phys
