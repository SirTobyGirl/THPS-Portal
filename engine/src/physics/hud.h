// HUD logic (clean-room, from the clean-room format spec Part B4): the trick-name scale state machine, the
// falling letters of a bail, the S-K-A-T-E strip slide, trick-line wrapping, run-timer text and the
// special-meter bar widths. Deterministic and GL-free; the drawing lives in engine/src/hud_draw.*.
// One `tick()` is one render frame; the viewer runs one per 30 Hz logic tick.
#pragma once
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "fixed.h"

namespace thps::phys {

inline constexpr int kHudWidth = 512, kHudHeight = 240;  // native single-player framebuffer
inline constexpr int kTrickNormalScale = 188, kTrickBigScale = 256;

struct HudState {
  int xblanks = 0;  // render-frame counter that drives the colour cycles and blinks
  // Trick-name scale machine (B4.3): 0 hidden, 1 pop-in, 2 settle, 3 hold, 4 shrink-out, 5 bail letters.
  int trick_state = 0, trick_timer = 0, scale = kTrickNormalScale;
  bool bail_fall_pending = false;
  int32_t wait_time[32] = {};
  // S-K-A-T-E strip: x slides 532 -> 480 while `skate_display` counts 40 -> 0.
  int skate_display = 0, skate_pos = 532;

  void trick_scored() { trick_state = 1; trick_timer = 0; }  // a new trick or a new 180 spin
  // A bail: the combo falls apart. Draws 32 PRNG values (one fall delay per character slot).
  void bail(Prng& rng, bool combo_visible);
  void letter_collected() { skate_display = 40; }
  void tick();
  // Vertical position of character `c` of a falling text whose rest position is `base_y` (B4.3).
  int fall_y(int c, int base_y) const;
  int line_height() const { return scale * 13 / 188; }
};

// "%ld:%02ld" of the ticks left (60 units per second; negative clamps to 0:00).
std::string format_timer(int32_t ticks);
// The red timer blinks during the last 10 seconds: visible iff not (0:00..0:10) or (xblanks % 60) >= 30.
bool timer_visible(int32_t ticks, int xblanks);
// Special-meter fill width in the 512-wide HUD: charging 0..120 = meter / 25, active = timer * 120 / 750.
int special_bar_width(int32_t meter, int32_t active_timer);

// Splits a combo's trick names into at most three lines of at most `max_width` (in the same units as
// `text_width`), joined with " + "; an overflow starts the next line with "+ " and the third line ends
// with " + ^...^" when more would not fit. `first_prefix` precedes the first name (spin count, "SWITCH ").
std::vector<std::string> wrap_trick_lines(const std::string& first_prefix, const std::vector<std::string>& names, int max_width,
                                          const std::function<int(const std::string&)>& text_width);

}  // namespace thps::phys
