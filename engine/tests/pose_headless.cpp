// Tier 3: skeleton pose composition against the worked example of the animation spec (2 bones, 3 frames).
#include <cstdio>
#include <cstring>

#include "physics/pose.h"

using namespace thps::phys;
static int fails = 0;
#define CHECK(c) do { if (!(c)) { std::fprintf(stderr, "FAIL %s:%d %s\n", __FILE__, __LINE__, #c); ++fails; } } while (0)

int main() {
  const std::vector<uint16_t> parents{0, 0};
  const auto order = bone_order(parents);
  CHECK(order.size() == 2 && order[0] == 0 && order[1] == 1);
  // Decoded frames [bone][rot xyz, pivot xyz] (from the packet in the spec).
  const int16_t frames[3][12] = {{0, 0, 0, 160, -320, 64, 256, 512, -64, 0, -480, 0},
                                 {128, 512, 0, 160, -322, 71, 281, 462, 236, 4096, -480, 0},
                                 {256, 1025, 0, 160, -321, 63, 251, 411, -164, -904, -480, 0}};
  const int16_t R0[3][3][3] = {{{4096, 0, 0}, {0, 4096, 0}, {0, 0, 4096}},
                               {{2896, 564, 2840}, {0, 4017, -799}, {-2896, 564, 2840}},
                               {{-6, 1567, 3784}, {0, 3784, -1567}, {-4096, -3, -6}}};
  const int16_t R1[3][3][3] = {{{2772, 1385, 2675}, {-371, 3765, -1567}, {-2991, 818, 2675}},
                               {{3303, -61, 2421}, {1318, 3480, -1711}, {-2034, 2159, 2825}},
                               {{2978, 1701, 2238}, {-946, 3676, -1538}, {-2649, 601, 3066}}};
  const int32_t T0[3][3] = {{160, -320, 64}, {160, -322, 71}, {160, -321, 63}};
  const int32_t T1[3][3] = {{160, -800, 64}, {2989, -793, -2892}, {-23, -765, 967}};
  for (int f = 0; f < 3; ++f) {
    std::vector<BonePose> pose;
    compose_pose(parents, order, frames[f], &pose);
    CHECK(std::memcmp(pose[0].R.m, R0[f], sizeof R0[f]) == 0);
    CHECK(std::memcmp(pose[1].R.m, R1[f], sizeof R1[f]) == 0);
    for (int a = 0; a < 3; ++a) { CHECK(pose[0].t[a] == T0[f][a]); CHECK(pose[1].t[a] == T1[f][a]); }
  }
  // A deeper chain keeps parent-before-child order.
  const auto o = bone_order({2, 0, 2, 1});
  CHECK(o.size() == 4 && o[0] == 2 && o[1] == 0 && o[2] == 1 && o[3] == 3);
  if (fails) return 1;
  std::puts("pose_headless: ok");
  return 0;
}
