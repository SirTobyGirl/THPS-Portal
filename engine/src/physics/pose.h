// Skeleton pose composition for decoded character animations (clean-room, spec of 2026-12-01 section 4.2).
#pragma once
#include <cstdint>
#include <vector>

#include "fixed.h"

namespace thps::phys {

struct BonePose {
  Mat3 R;   // Q4.12, character space (child Euler angles are already character-local)
  Vec3i t;  // Q12.4, character space
};

// Parent-before-child order (breadth first from the root, children in ascending index).
std::vector<int> bone_order(const std::vector<uint16_t>& parents);
// `bones` points at `parents.size()` records of 6 i16 (rot xyz, pivot xyz) for one frame.
void compose_pose(const std::vector<uint16_t>& parents, const std::vector<int>& order, const int16_t* bones, std::vector<BonePose>* out);

}  // namespace thps::phys
