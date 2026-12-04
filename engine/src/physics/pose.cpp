#include "pose.h"

#include <algorithm>

namespace thps::phys {

namespace {
int32_t sat16(int32_t v) { return std::clamp<int32_t>(v, -32768, 32767); }

// Bone matrices use pair products with a single shift (spec 4.2); this differs from the skater's
// `rot_matrix_yxz` in the last bit of some entries.
Mat3 bone_rot(int32_t rx, int32_t ry, int32_t rz) {
  int32_t sx, cx, sy, cy, sz, cz;
  sincos_lookup(rx & 0xfff, &sx, &cx);
  sincos_lookup(ry & 0xfff, &sy, &cy);
  sincos_lookup(rz & 0xfff, &sz, &cz);
  const int32_t sxsz = (sx * sz) >> 12, sxcz = (sx * cz) >> 12;
  Mat3 r;
  r.m[0][0] = static_cast<int16_t>(sat16((sy * sxsz + cy * cz) >> 12));
  r.m[0][1] = static_cast<int16_t>(sat16((sy * sxcz - cy * sz) >> 12));
  r.m[0][2] = static_cast<int16_t>(sat16((cx * sy) >> 12));
  r.m[1][0] = static_cast<int16_t>(sat16((cx * sz) >> 12));
  r.m[1][1] = static_cast<int16_t>(sat16((cx * cz) >> 12));
  r.m[1][2] = static_cast<int16_t>(sat16(-sx));
  r.m[2][0] = static_cast<int16_t>(sat16((cy * sxsz - sy * cz) >> 12));
  r.m[2][1] = static_cast<int16_t>(sat16((cy * sxcz + sy * sz) >> 12));
  r.m[2][2] = static_cast<int16_t>(sat16((cy * cx) >> 12));
  return r;
}
}  // namespace

std::vector<int> bone_order(const std::vector<uint16_t>& parents) {
  const int n = static_cast<int>(parents.size());
  std::vector<int> order;
  for (int r = 0; r < n; ++r)
    if (parents[r] == r) { order.push_back(r); break; }
  if (order.empty()) return order;
  for (size_t i = 0; i < order.size(); ++i)
    for (int m = 0; m < n; ++m)
      if (parents[m] == order[i] && m != order[i]) order.push_back(m);
  return order;
}

void compose_pose(const std::vector<uint16_t>& parents, const std::vector<int>& order, const int16_t* bones, std::vector<BonePose>* out) {
  out->assign(parents.size(), BonePose{});
  for (size_t i = 0; i < order.size(); ++i) {
    const int m = order[i];
    const int16_t* b = bones + m * 6;
    BonePose& p = (*out)[m];
    p.R = bone_rot(b[0], b[1], b[2]);
    if (i == 0) {
      p.t = {b[3], b[4], b[5]};
    } else {
      const BonePose& q = (*out)[parents[m]];
      Vec3i r;
      for (int row = 0; row < 3; ++row) {
        const int32_t s = q.R.m[row][0] * b[3] + q.R.m[row][1] * b[4] + q.R.m[row][2] * b[5];
        r[row] = sat16(s >> 12) + q.t[row];
      }
      p.t = r;
    }
  }
}

}  // namespace thps::phys
