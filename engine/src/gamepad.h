// Gamepad skating (ADR-077): the mapping from a controller snapshot to the skater's input, with no SDL in it so it is unit
// tested. Layout follows the PS1 game: Cross ollie, Square flip, Circle grab, Triangle grind, L1 / R1 spin, d-pad or left stick
// to move. On a DualSense (PS5) SDL names these by position: SOUTH = Cross, WEST = Square, EAST = Circle, NORTH = Triangle.
#pragma once
#include <cstdint>

#include "physics/skater.h"

namespace thps {

// One sampled state of a controller. Axes are SDL's signed 16 bit values (triggers 0..32767).
struct PadSnapshot {
  bool dpad_up = false, dpad_down = false, dpad_left = false, dpad_right = false;
  bool south = false, west = false, east = false, north = false;  // Cross, Square, Circle, Triangle
  bool l1 = false, r1 = false, l3 = false, r3 = false;
  int16_t left_x = 0, left_y = 0;     // left stick, +y is down (SDL)
  int16_t l2 = 0, r2 = 0;             // analog triggers
};

inline constexpr int kPadDeadZone = 20;     // out of 127: below this the stick reads as centred (the retail dead zone)
inline constexpr int kPadDigitalAt = 41;    // out of 127: the stick also counts as the digital direction (the physics reads > 40)
inline constexpr int16_t kPadTriggerOn = 8000;

// Fills `in` from the snapshot (buttons, directions, analog stick, spin, and the Spider-Man / blended buttons).
// Returns true when anything is pressed (so the caller can tell that the pad is being used).
bool pad_to_input(const PadSnapshot& p, phys::Input* in);

}  // namespace thps
