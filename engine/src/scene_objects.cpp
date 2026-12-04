#include "scene_objects.h"

#include <cmath>

namespace thps {
namespace {

// Y-X-Z rotation, PS1 space (the same matrix the scene builder bakes props with).
void rot_yxz(const int16_t a[3], float r[3][3]) {
  const float k = 6.2831853f / 4096.0f;
  const float sx = std::sin(a[0] * k), cx = std::cos(a[0] * k), sy = std::sin(a[1] * k), cy = std::cos(a[1] * k), sz = std::sin(a[2] * k),
              cz = std::cos(a[2] * k);
  r[0][0] = cy * cz + sy * sx * sz; r[0][1] = sy * sx * cz - cy * sz; r[0][2] = sy * cx;
  r[1][0] = cx * sz;                r[1][1] = cx * cz;                r[1][2] = -sx;
  r[2][0] = cy * sx * sz - sy * cz; r[2][1] = cy * sx * cz + sy * sz; r[2][2] = cy * cx;
}

}  // namespace

void SceneObjects::init(const Scene& scene) {
  rest_.assign(scene.vertices().begin(), scene.vertices().end());
  cur_ = rest_;
  objects_.clear();
  index_.clear();
  poses_.clear();
  const auto owners = scene.owners();
  objects_.resize(owners.size());
  for (size_t i = 0; i < owners.size(); ++i) index_[pack(owners[i].kind, owners[i].key)] = static_cast<uint32_t>(i);
  for (size_t v = 0; v + 2 < rest_.size(); v += 3) {
    const uint32_t part = rest_[v].part;
    if (part >= 1 && part <= objects_.size()) objects_[part - 1].first_vertex.push_back(static_cast<uint32_t>(v));
  }
  dirty_ = false;
}

void SceneObjects::reset() {
  bool any = false;
  for (Obj& o : objects_) any = any || o.hidden || o.moved;
  if (!any) return;
  cur_ = rest_;
  for (Obj& o : objects_) { o.hidden = false; o.moved = false; }
  poses_.clear();
  dirty_ = true;
}

void SceneObjects::rewrite(Obj& o) {
  for (uint32_t v : o.first_vertex) {
    for (int k = 0; k < 3; ++k) cur_[v + k] = rest_[v + k];
    if (o.hidden) {  // collapse the triangle to a point: nothing is rasterised
      for (int k = 1; k < 3; ++k) {
        for (int a = 0; a < 3; ++a) cur_[v + k].pos[a] = cur_[v].pos[a];
      }
    }
  }
  dirty_ = true;
}

void SceneObjects::hide(uint32_t kind, uint32_t key, bool hidden) {
  auto it = index_.find(pack(kind, key));
  if (it == index_.end()) return;
  Obj& o = objects_[it->second];
  if (o.hidden == hidden) return;
  o.hidden = hidden;
  if (!o.moved) {
    rewrite(o);
    return;
  }
  // A moved object: re-apply its pose (or collapse it).
  const auto pit = poses_.find(key);
  if (pit != poses_.end() && !hidden) set_pose(key, pit->second.rest_pos, pit->second.rest_angles, pit->second.pos, pit->second.angles);
  else rewrite(o);
}

void SceneObjects::set_pose(uint32_t key, const float rest_pos[3], const int16_t rest_angles[3], const float pos[3], const int16_t angles[3]) {
  auto it = index_.find(pack(1, key));
  if (it == index_.end()) return;
  Obj& o = objects_[it->second];
  Pose& ps = poses_[key];
  for (int a = 0; a < 3; ++a) { ps.rest_pos[a] = rest_pos[a]; ps.pos[a] = pos[a]; ps.rest_angles[a] = rest_angles[a]; ps.angles[a] = angles[a]; }
  o.moved = true;
  float r0[3][3], r1[3][3];
  rot_yxz(rest_angles, r0);
  rot_yxz(angles, r1);
  for (uint32_t v : o.first_vertex)
    for (int k = 0; k < 3; ++k) {
      const ThpsVertex& rv = rest_[v + k];
      // scene position is Y-up; PS1 space is +Y down
      const float w[3] = {rv.pos[0] - rest_pos[0], -rv.pos[1] - rest_pos[1], rv.pos[2] - rest_pos[2]};
      float local[3], out[3];
      for (int i = 0; i < 3; ++i) local[i] = r0[0][i] * w[0] + r0[1][i] * w[1] + r0[2][i] * w[2];  // R0^T * w
      for (int i = 0; i < 3; ++i) out[i] = r1[i][0] * local[0] + r1[i][1] * local[1] + r1[i][2] * local[2] + pos[i];
      cur_[v + k] = rv;
      cur_[v + k].pos[0] = out[0];
      cur_[v + k].pos[1] = -out[1];
      cur_[v + k].pos[2] = out[2];
    }
  if (o.hidden) rewrite(o);
  dirty_ = true;
}

bool SceneObjects::local_box(uint32_t key, const float rest_pos[3], const int16_t rest_angles[3], float bmin[3], float bmax[3]) const {
  auto it = index_.find(pack(1, key));
  if (it == index_.end()) return false;
  const Obj& o = objects_[it->second];
  if (o.first_vertex.empty()) return false;
  float r0[3][3];
  rot_yxz(rest_angles, r0);
  bool first = true;
  for (uint32_t v : o.first_vertex)
    for (int k = 0; k < 3; ++k) {
      const ThpsVertex& rv = rest_[v + k];
      const float w[3] = {rv.pos[0] - rest_pos[0], -rv.pos[1] - rest_pos[1], rv.pos[2] - rest_pos[2]};
      float local[3];
      for (int i = 0; i < 3; ++i) local[i] = r0[0][i] * w[0] + r0[1][i] * w[1] + r0[2][i] * w[2];
      for (int i = 0; i < 3; ++i) {
        if (first || local[i] < bmin[i]) bmin[i] = local[i];
        if (first || local[i] > bmax[i]) bmax[i] = local[i];
      }
      first = false;
    }
  return true;
}

}  // namespace thps
