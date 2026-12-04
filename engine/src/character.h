// A posed, skinned character mesh (ADR-033): bone matrices come from the decoded animation via the
// spec's pose composition; each part is rigid on its bone (stitch vertices are welded at build time).
#pragma once
#include <algorithm>
#include <memory>
#include <vector>

#include "vmath.h"
#include "physics/pose.h"
#include "scene.h"

namespace thps {

class Character {
 public:
  static std::unique_ptr<Character> load(const Package& pkg, const std::string& psx, std::string* err);
  const Scene& mesh() const { return *mesh_; }
  uint32_t anim_count() const { return mesh_->anim_count(); }
  uint32_t frame_count() const { return frames_; }
  // Selects an animation (decoded and cached); returns false if it cannot be decoded.
  bool set_animation(uint32_t id);
  uint32_t animation() const { return anim_; }
  // World-space (Y-up) vertices for `frame`, placed at `pos` and rotated by `yaw` radians about the
  // vertical axis (character +Z maps to heading yaw = 0 -> +Z), `scale` converts model units.
  const std::vector<ThpsVertex>& skin(uint32_t frame, Vec3 pos, float yaw, float scale = 1.0f, float flip = 0.0f);
  // Skins from explicit bone data (`bones * 6` i16: Euler x, y, z in brads, pivot x, y, z in Q12.4), e.g. a rest
  // frame with procedural rotations applied. `frame_data(0)` is the animation's first frame.
  const std::vector<ThpsVertex>& skin_bones(const int16_t* bone_data, Vec3 pos, float yaw, float scale = 1.0f, float flip = 0.0f);
  // Like `skin` / `skin_bones` but placed by a full orientation instead of a yaw: `m` is row-major, `out = pos + m * (x, y, z)` with (x, y, z) the
  // posed vertex in Y-up model units (ADR-095: the skater follows the surface, as the retail game draws him with his own basis).
  const std::vector<ThpsVertex>& skin_oriented(uint32_t frame, Vec3 pos, const float m[9], float scale = 1.0f, float flip = 0.0f);
  const int16_t* frame_data(uint32_t frame) const { return frames_data_.data() + static_cast<size_t>(frame % std::max(1u, frames_)) * parents_.size() * mesh_->stride(); }
  size_t bone_count() const { return parents_.size(); }

 private:
  std::unique_ptr<Scene> mesh_;
  std::vector<uint16_t> parents_;
  std::vector<int> order_;
  std::vector<int16_t> frames_data_;
  uint32_t frames_ = 0, anim_ = 0xffffffffu;
  std::vector<ThpsVertex> out_;
};

}  // namespace thps
