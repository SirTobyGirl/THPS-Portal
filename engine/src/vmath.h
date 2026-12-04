// Minimal column-major math for the viewer (Y-up, left-handed world: +X right, +Y up, +Z forward).
#pragma once
#include <cmath>
#include <cstddef>

namespace thps {

struct Vec3 {
  float x = 0, y = 0, z = 0;
};
inline Vec3 operator+(Vec3 a, Vec3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
inline Vec3 operator-(Vec3 a, Vec3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
inline Vec3 operator*(Vec3 a, float s) { return {a.x * s, a.y * s, a.z * s}; }
inline float dot(Vec3 a, Vec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline Vec3 cross(Vec3 a, Vec3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
inline Vec3 normalize(Vec3 v) {
  float l = std::sqrt(dot(v, v));
  return l > 1e-12f ? v * (1.0f / l) : Vec3{0, 0, 1};
}

struct Mat4 {
  float m[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};  // column-major
};

inline Mat4 operator*(const Mat4& a, const Mat4& b) {
  Mat4 r;
  for (int c = 0; c < 4; ++c)
    for (int row = 0; row < 4; ++row) {
      float s = 0;
      for (int k = 0; k < 4; ++k) s += a.m[k * 4 + row] * b.m[c * 4 + k];
      r.m[c * 4 + row] = s;
    }
  return r;
}

// OpenGL-style perspective (clip z in [-w, w]), camera looks down -Z in view space.
inline Mat4 perspective(float fovy_rad, float aspect, float znear, float zfar) {
  const float f = 1.0f / std::tan(fovy_rad * 0.5f);
  Mat4 r;
  for (float& v : r.m) v = 0;
  r.m[0] = f / aspect;
  r.m[5] = f;
  r.m[10] = (zfar + znear) / (znear - zfar);
  r.m[11] = -1.0f;
  r.m[14] = (2.0f * zfar * znear) / (znear - zfar);
  return r;
}

// View matrix for a camera at `pos` looking along `forward` in the left-handed Y-up world:
// right = up x forward, up' = forward x right; view-space z = -dot(forward, d).
inline Mat4 view_from(Vec3 pos, Vec3 forward) {
  const Vec3 f = normalize(forward);
  const Vec3 r = normalize(cross(Vec3{0, 1, 0}, f));
  const Vec3 u = cross(f, r);
  Mat4 v;
  v.m[0] = r.x;  v.m[4] = r.y;  v.m[8] = r.z;   v.m[12] = -dot(r, pos);
  v.m[1] = u.x;  v.m[5] = u.y;  v.m[9] = u.z;   v.m[13] = -dot(u, pos);
  v.m[2] = -f.x; v.m[6] = -f.y; v.m[10] = -f.z; v.m[14] = dot(f, pos);
  v.m[3] = 0;    v.m[7] = 0;    v.m[11] = 0;    v.m[15] = 1;
  return v;
}

// View matrix from an explicit orthonormal camera basis (left-handed Y-up world, camera looks along `fwd`).
inline Mat4 view_from_basis(Vec3 pos, Vec3 right, Vec3 up, Vec3 fwd) {
  Mat4 v;
  v.m[0] = right.x; v.m[4] = right.y; v.m[8] = right.z;   v.m[12] = -dot(right, pos);
  v.m[1] = up.x;    v.m[5] = up.y;    v.m[9] = up.z;      v.m[13] = -dot(up, pos);
  v.m[2] = -fwd.x;  v.m[6] = -fwd.y;  v.m[10] = -fwd.z;   v.m[14] = dot(fwd, pos);
  v.m[3] = 0;       v.m[7] = 0;       v.m[11] = 0;        v.m[15] = 1;
  return v;
}

// One particle streak or tile, Y-up world space; drawn as a thin prism of half-width `width`.
struct FxLine {
  Vec3 a, b;
  float rgb[3] = {1, 1, 1};
  float width = 1.5f;
};

}  // namespace thps
