#include "fixed.h"

#include <cmath>
#include <utility>

namespace thps::phys {
namespace {
Tables g_tables;
bool g_have = false;

int16_t s16(int32_t v) { return static_cast<int16_t>(v); }
}  // namespace

Tables generate_tables() {
  Tables t;
  t.sqrt_lut.resize(3072);
  for (uint64_t k = 0; k < 3072; ++k) {
    const uint64_t n = (2 * (1024 + k) + 1) << 19;
    uint64_t r = static_cast<uint64_t>(std::sqrt(static_cast<long double>(n)));
    while (r * r > n) --r;
    while ((r + 1) * (r + 1) <= n) ++r;
    t.sqrt_lut[k] = static_cast<uint16_t>(r);
  }
  t.sincos.resize(2 * 4100);
  const long double tau = 6.283185307179586476925286766559L;
  for (int i = 0; i < 4096; ++i) {
    const long double a = tau * static_cast<long double>(i) / 4096.0L;
    t.sincos[2 * i] = static_cast<int16_t>(std::floor(std::sin(a) * 4096.0L + 0.5L));
    t.sincos[2 * i + 1] = static_cast<int16_t>(std::floor(std::cos(a) * 4096.0L + 0.5L));
  }
  for (int k = 0; k < 4; ++k) {
    t.sincos[2 * (4096 + k)] = static_cast<int16_t>(6144 + k);
    t.sincos[2 * (4096 + k) + 1] = 8064;
  }
  t.gte_sqrt.resize(192);
  t.gte_rsqrt.resize(192);
  for (uint64_t m = 64; m < 256; ++m) {
    auto isq = [](uint64_t n) {
      uint64_t r = static_cast<uint64_t>(std::sqrt(static_cast<long double>(n)));
      while (r * r > n) --r;
      while ((r + 1) * (r + 1) <= n) ++r;
      return r;
    };
    t.gte_sqrt[m - 64] = static_cast<uint16_t>(isq(m << 18));
    t.gte_rsqrt[m - 64] = static_cast<uint16_t>(isq((1ull << 30) / m));
  }
  return t;
}

void use_tables(Tables t) {
  g_tables = std::move(t);
  g_have = true;
}

const Tables& tables() {
  if (!g_have) use_tables(generate_tables());
  return g_tables;
}

int32_t fix_mul(int32_t a, int32_t b) {
  return static_cast<int32_t>(static_cast<uint64_t>(static_cast<int64_t>(a) * static_cast<int64_t>(b)) >> 12);
}

int32_t vec_dot(Vec3i a, Vec3i b) {
  const uint64_t s = static_cast<uint64_t>(static_cast<int64_t>(a.x) * b.x) + static_cast<uint64_t>(static_cast<int64_t>(a.y) * b.y) +
                     static_cast<uint64_t>(static_cast<int64_t>(a.z) * b.z);
  return static_cast<int32_t>(s >> 12);
}

int32_t dot2(int32_t a0, int32_t b0, int32_t a1, int32_t b1) {
  const uint64_t s = static_cast<uint64_t>(static_cast<int64_t>(a0) * b0) + static_cast<uint64_t>(static_cast<int64_t>(a1) * b1);
  return static_cast<int32_t>(s >> 12);
}

int32_t mul_div64(int32_t a, int32_t b, int32_t c) {
  if (c == 0) return 0;
  return static_cast<int32_t>((static_cast<int64_t>(a) * static_cast<int64_t>(b)) / static_cast<int64_t>(c));
}

int32_t sdiv(int32_t a, int32_t b) {
  if (b == 0) return a >= 0 ? -1 : 1;
  if (a == INT32_MIN && b == -1) return INT32_MIN;
  return a / b;
}

int lzc(int32_t v) {
  uint32_t u = static_cast<uint32_t>(v);
  if (u >> 31) u = ~u;
  int n = 0;
  for (uint32_t bit = 0x80000000u; bit && !(u & bit); bit >>= 1) ++n;
  return n;  // 0 and -1 both give 32
}

int32_t fast_sqrt(int32_t n) {
  if (n <= 0) return 0;
  const auto& lut = tables().sqrt_lut;
  if (n >= 0x40000000) return lut[(static_cast<uint32_t>(n) >> 20) - 1024];
  const int sh = lzc(n) & ~1;
  const uint32_t idx = (static_cast<uint32_t>(n) << sh) >> 20;
  return lut[idx - 1024] >> (sh >> 1);
}

int32_t vec_speed(Vec3i v) { return fast_sqrt(vec_dot(v, v)) << 6; }

int32_t vec_len_units(Vec3i v) {
  const int32_t x = s16(v.x >> 12), y = s16(v.y >> 12), z = s16(v.z >> 12);
  return fast_sqrt(x * x + y * y + z * z);
}

Vec3i gte_cross(Vec3i a, Vec3i b, int sf) {
  const int64_t ax = s16(a.x), ay = s16(a.y), az = s16(a.z), bx = s16(b.x), by = s16(b.y), bz = s16(b.z);
  return {static_cast<int32_t>((ay * bz - az * by) >> sf), static_cast<int32_t>((az * bx - ax * bz) >> sf),
          static_cast<int32_t>((ax * by - ay * bx) >> sf)};
}

Vec3i normalise_vec(Vec3i v) {
  auto big = [](Vec3i q) { return std::abs(static_cast<int64_t>(q.x)) > 26754 || std::abs(static_cast<int64_t>(q.y)) > 26754 || std::abs(static_cast<int64_t>(q.z)) > 26754; };
  while (big(v)) v = {v.x >> 1, v.y >> 1, v.z >> 1};
  const int32_t x = s16(v.x), y = s16(v.y), z = s16(v.z);
  const int32_t len = fast_sqrt(x * x + y * y + z * z);
  if (len == 0) return {4096, 0, 0};
  return {(v.x << 12) / len, (v.y << 12) / len, (v.z << 12) / len};
}

void sincos_lookup(int32_t a, int32_t* s, int32_t* c) {
  const auto& t = tables().sincos;
  if (a < 0) {
    const uint32_t idx = static_cast<uint32_t>(-a) & 0xFFF;
    *s = -static_cast<int16_t>(t[2 * idx]);
    *c = t[2 * idx + 1];
  } else {
    const uint32_t idx = static_cast<uint32_t>(a) & 0xFFF;
    *s = t[2 * idx];
    *c = t[2 * idx + 1];
  }
}

Mat3 rot_matrix_yxz(int32_t rx, int32_t ry, int32_t rz) {
  int32_t sx, cx, sy, cy, sz, cz;
  sincos_lookup(rx, &sx, &cx);
  sincos_lookup(ry, &sy, &cy);
  sincos_lookup(rz, &sz, &cz);
  const int32_t sxsy = (sx * sy) >> 12, sxcy = (sx * cy) >> 12;
  Mat3 r;
  r.m[0][0] = s16(((cy * cz) >> 12) + ((sxsy * sz) >> 12));
  r.m[0][1] = s16(((-cy * sz) >> 12) + ((sxsy * cz) >> 12));
  r.m[0][2] = s16((cx * sy) >> 12);
  r.m[1][0] = s16((cx * sz) >> 12);
  r.m[1][1] = s16((cx * cz) >> 12);
  r.m[1][2] = s16(-sx);
  r.m[2][0] = s16(((-sy * cz) >> 12) + ((sxcy * sz) >> 12));
  r.m[2][1] = s16(((sy * sz) >> 12) + ((sxcy * cz) >> 12));
  r.m[2][2] = s16((cx * cy) >> 12);
  return r;
}

Mat3 mul_matrix(const Mat3& a, const Mat3& b) {
  Mat3 o;
  for (int c = 0; c < 3; ++c)
    for (int r = 0; r < 3; ++r) {
      const int64_t acc = (static_cast<int64_t>(a.m[r][0]) * b.m[0][c] + static_cast<int64_t>(a.m[r][1]) * b.m[1][c] +
                           static_cast<int64_t>(a.m[r][2]) * b.m[2][c]) >> 12;
      o.m[r][c] = static_cast<int16_t>(acc < -32768 ? -32768 : (acc > 32767 ? 32767 : acc));
    }
  return o;
}

Vec3i project_plane(Vec3i v, Vec3i n) {
  const int32_t d = vec_dot(v, n);
  return {v.x - fix_mul(d, n.x), v.y - fix_mul(d, n.y), v.z - fix_mul(d, n.z)};
}

Vec3i rotate_to_plane(Vec3i v, Vec3i n) {
  const int32_t m0 = vec_speed(v);
  const Vec3i o = project_plane(v, n);
  const int32_t m1 = vec_speed(o);
  auto wrap = [](int64_t x) { return static_cast<int32_t>(static_cast<uint32_t>(static_cast<uint64_t>(x))); };
  return {sdiv(wrap(static_cast<int64_t>(o.x) * (m0 >> 8)), m1 >> 8), sdiv(wrap(static_cast<int64_t>(o.y) * (m0 >> 8)), m1 >> 8),
          sdiv(wrap(static_cast<int64_t>(o.z) * (m0 >> 8)), m1 >> 8)};
}

int32_t Prng::next(int32_t n) {
  seed = seed * mul + add;
  const int32_t r = static_cast<int32_t>((seed & 0xFFFF) * static_cast<uint32_t>(n));
  // The retail code uses arithmetic (sign-extending) shifts here (ADR-032); a logical shift diverges
  // from the seventh draw onwards.
  mul = (mul ^ seed) + static_cast<uint32_t>(static_cast<int32_t>(seed) >> 4);
  add = add - 0x10101010u;
  add = add + static_cast<uint32_t>(static_cast<int32_t>(seed) >> 3);
  return r >> 16;
}

}  // namespace thps::phys
