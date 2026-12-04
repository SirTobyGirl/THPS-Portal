// Free-fly camera. yaw 0 looks along +Z, positive yaw turns toward +X; pitch > 0 looks up.
#pragma once
#include <algorithm>
#include <cmath>
#include "vmath.h"

namespace thps {

struct FlyCamera {
  Vec3 pos{0, 0, 0};
  float yaw = 0;    // radians
  float pitch = 0;  // radians, clamped to +-89 degrees

  Vec3 forward() const {
    const float cp = std::cos(pitch);
    return {std::sin(yaw) * cp, std::sin(pitch), std::cos(yaw) * cp};
  }
  Vec3 right() const { return normalize(cross(Vec3{0, 1, 0}, forward())); }

  void look(float dyaw, float dpitch) {
    yaw += dyaw;
    const float lim = 89.0f * 3.14159265f / 180.0f;
    pitch = std::clamp(pitch + dpitch, -lim, lim);
  }
  // move: x = strafe right, y = world up, z = forward (all in [-1, 1]); speed in units/second.
  void move(float x, float y, float z, float speed, float dt) {
    pos = pos + right() * (x * speed * dt) + Vec3{0, 1, 0} * (y * speed * dt) + forward() * (z * speed * dt);
  }
  Mat4 view() const { return view_from(pos, forward()); }
};

}  // namespace thps
