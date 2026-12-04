// Bridges the fixed-point game camera (physics/camera.h, PS1 space: -Y up, camera columns U/V/N) to the
// viewer's float Y-up world: position, basis and the original vertical field of view.
#pragma once
#include <cmath>

#include "vmath.h"
#include "physics/camera.h"

namespace thps {

struct CamView {
  Vec3 pos{0, 0, 0}, right{1, 0, 0}, up{0, 1, 0}, fwd{0, 0, 1};
  float vfov = 1.1219f;  // radians; 64.28 degrees for the retail 3413 half-tangent
  Mat4 view() const { return view_from_basis(pos, right, up, fwd); }
};

inline CamView make_cam_view(const phys::Camera& cam, const phys::Viewport& vp) {
  CamView v;
  const phys::Mat3& m = cam.render.transform;
  auto col = [&](int c) { return Vec3{m.m[0][c] / 4096.0f, -m.m[1][c] / 4096.0f, m.m[2][c] / 4096.0f}; };  // Y flip
  const Vec3 u = col(0), d = col(1), n = col(2);
  v.right = u;
  v.up = {-d.x, -d.y, -d.z};  // camera V points down in the PS1 world
  v.fwd = n;
  v.pos = {static_cast<float>(cam.render.pos.x), -static_cast<float>(cam.render.pos.y), static_cast<float>(cam.render.pos.z)};
  phys::Viewport w = vp;
  w.set_resolution(512, 240);
  // Vertical framing is the original's: tan(vfov / 2) = (240 / 2) / proj_scale, so it is kept for any window aspect.
  v.vfov = 2.0f * std::atan(120.0f / static_cast<float>(w.proj_scale()));
  return v;
}

}  // namespace thps
