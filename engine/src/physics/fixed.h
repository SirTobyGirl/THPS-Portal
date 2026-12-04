// Bit-exact fixed-point primitives of the skater simulation (clean-room, from the clean-room format spec
// section 1.3-1.5). Positions are Q20.12, matrices/normals Q4.12, angles 4096 = 360 degrees.
// All integers are 32-bit two's complement; C signed division truncates toward zero.
#pragma once
#include <cstdint>
#include <vector>

namespace thps::phys {

struct Vec3i {
  int32_t x = 0, y = 0, z = 0;
  int32_t& operator[](int i) { return i == 0 ? x : (i == 1 ? y : z); }
  const int32_t& operator[](int i) const { return i == 0 ? x : (i == 1 ? y : z); }
  bool operator==(const Vec3i&) const = default;
};
inline Vec3i operator+(Vec3i a, Vec3i b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
inline Vec3i operator-(Vec3i a, Vec3i b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
inline Vec3i operator*(Vec3i a, int32_t s) { return {a.x * s, a.y * s, a.z * s}; }
inline Vec3i operator-(Vec3i a) { return {-a.x, -a.y, -a.z}; }

struct Vec3s {
  int16_t x = 0, y = 0, z = 0;
  bool operator==(const Vec3s&) const = default;
};
inline Vec3i widen(Vec3s v) { return {v.x, v.y, v.z}; }

// Row-major int16 matrix; column 0 = right, 1 = up, 2 = front (the skater moves along -front).
struct Mat3 {
  int16_t m[3][3] = {{-4096, 0, 0}, {0, -4096, 0}, {0, 0, -4096}};
  bool operator==(const Mat3&) const = default;
  Vec3i col(int c) const { return {m[0][c], m[1][c], m[2][c]}; }
  void set_col(int c, Vec3i v) {
    m[0][c] = static_cast<int16_t>(v.x);
    m[1][c] = static_cast<int16_t>(v.y);
    m[2][c] = static_cast<int16_t>(v.z);
  }
};

// Lookup tables (retail: SLUS_008.60; both are reproduced exactly by closed-form definitions, so the
// simulation needs no game data). `use_tables` can install the disc's own copies instead.
struct Tables {
  std::vector<uint16_t> sqrt_lut;  // 3072 entries
  std::vector<int16_t> sincos;     // 2 x 4096+ entries: sin, cos pairs
  std::vector<uint16_t> gte_sqrt;  // 192 entries, m in 64..255: isqrt(m << 18)
  std::vector<uint16_t> gte_rsqrt; // 192 entries: floor(32768 / sqrt(m))
};
Tables generate_tables();
void use_tables(Tables t);
const Tables& tables();

int32_t fix_mul(int32_t a, int32_t b);
int32_t vec_dot(Vec3i a, Vec3i b);
int32_t dot2(int32_t a0, int32_t b0, int32_t a1, int32_t b1);
int32_t mul_div64(int32_t a, int32_t b, int32_t c);
int32_t sdiv(int32_t a, int32_t b);  // MIPS: never traps
int lzc(int32_t v);
int32_t fast_sqrt(int32_t n);
int32_t vec_speed(Vec3i v);
int32_t vec_len_units(Vec3i v);
Vec3i gte_cross(Vec3i a, Vec3i b, int sf);
Vec3i normalise_vec(Vec3i v);
void sincos_lookup(int32_t a, int32_t* s, int32_t* c);
Mat3 rot_matrix_yxz(int32_t rx, int32_t ry, int32_t rz);
Mat3 mul_matrix(const Mat3& a, const Mat3& b);
Vec3i project_plane(Vec3i v, Vec3i n);
Vec3i rotate_to_plane(Vec3i v, Vec3i n);

// Shared pseudo-random generator.
struct Prng {
  uint32_t seed = 0x12A6CC58u, mul = 0x12B9B0A1u, add = 0x0AA2FB3Fu;
  int32_t next(int32_t n);
};

}  // namespace thps::phys
