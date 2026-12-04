// Run-time edits of the level's drawn objects (ADR-045): the scene bakes every object into one vertex
// buffer, tagging each vertex with its owner. This keeps an editable copy so triggers can hide and show
// objects (visibility commands, shattered glass, deleted props) and tumbling props can be moved; the
// renderer re-uploads the vertices when `dirty()`.
#pragma once
#include <cstdint>
#include <span>
#include <unordered_map>
#include <vector>

#include "scene.h"

namespace thps {

class SceneObjects {
 public:
  // `scene` must outlive this object (its owner list and rest vertices are read from it).
  void init(const Scene& scene);
  bool has(uint32_t kind, uint32_t key) const { return index_.count(pack(kind, key)) != 0; }
  void hide(uint32_t kind, uint32_t key, bool hidden);
  // Moves a prop (kind 1) from its placement pose to `pos` / `angles` (PS1 space: whole units, +Y down,
  // 4096 = 360 degrees, Y-X-Z order). `rest_*` is the pose it was baked at.
  void set_pose(uint32_t key, const float rest_pos[3], const int16_t rest_angles[3], const float pos[3], const int16_t angles[3]);
  // The prop's local-space bounding box (PS1 space, whole units) from its rest vertices.
  bool local_box(uint32_t key, const float rest_pos[3], const int16_t rest_angles[3], float box_min[3], float box_max[3]) const;
  // Back to the baked state: everything visible, every prop at its placement pose.
  void reset();
  bool dirty() const { return dirty_; }
  std::span<const ThpsVertex> vertices() { dirty_ = false; return cur_; }
  size_t object_count() const { return objects_.size(); }

 private:
  struct Obj {
    std::vector<uint32_t> first_vertex;  // first vertex of each triangle
    bool hidden = false;
    bool moved = false;
  };
  static uint64_t pack(uint32_t kind, uint32_t key) { return (static_cast<uint64_t>(kind) << 32) | key; }
  void rewrite(Obj& o);
  std::vector<ThpsVertex> rest_, cur_;
  std::vector<Obj> objects_;
  std::unordered_map<uint64_t, uint32_t> index_;
  bool dirty_ = false;
  // Pose applied to the owner's triangles (valid while `moved`).
  struct Pose { float rest_pos[3], pos[3]; int16_t rest_angles[3], angles[3]; };
  std::unordered_map<uint32_t, Pose> poses_;
};

}  // namespace thps
