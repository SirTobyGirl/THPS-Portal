#include "camera.h"

#include <algorithm>
#include <cstdlib>

namespace thps::phys {
namespace {

int32_t iabs(int32_t v) { return v < 0 ? -v : v; }
int32_t wrap32(int64_t x) { return static_cast<int32_t>(static_cast<uint32_t>(static_cast<uint64_t>(x))); }
Vec3i shl12(Vec3i v) { return {v.x * 4096, v.y * 4096, v.z * 4096}; }
Vec3i sar12(Vec3i v) { return {v.x >> 12, v.y >> 12, v.z >> 12}; }
int32_t dot_q12(Vec3i a, Vec3i b) { return vec_dot(a, b); }
int32_t sin_of(int32_t a) { int32_t s, c; sincos_lookup(a, &s, &c); return s; }
int32_t cos_of(int32_t a) { int32_t s, c; sincos_lookup(a, &s, &c); return c; }

constexpr int32_t kCordic[12] = {511, 302, 159, 81, 41, 20, 10, 5, 3, 1, 0, 0};

}  // namespace

// ---------------------------------------------------------------------------------------------
// Primitives (spec section 0)

int32_t gte_sqrt(int32_t n) {
  int lz = lzc(n);
  if (lz == 32) return 0;
  lz &= ~1;
  const int sh = (31 - lz) >> 1;
  const int32_t idx = lz >= 24 ? static_cast<int32_t>(static_cast<uint32_t>(n) << (lz - 24)) : (n >> (24 - lz));
  return static_cast<int32_t>((static_cast<uint32_t>(tables().gte_sqrt[idx - 64]) << sh) >> 12);
}

Quat quat_mul_std(const Quat& a, const Quat& b) {
  auto m = [](int64_t v) { return static_cast<int32_t>(v >> 12); };
  return {m(int64_t(a.w) * b.x + int64_t(a.x) * b.w + int64_t(a.y) * b.z - int64_t(a.z) * b.y),
          m(int64_t(a.w) * b.y + int64_t(a.y) * b.w + int64_t(a.z) * b.x - int64_t(a.x) * b.z),
          m(int64_t(a.w) * b.z + int64_t(a.z) * b.w + int64_t(a.x) * b.y - int64_t(a.y) * b.x),
          m(int64_t(a.w) * b.w - int64_t(a.x) * b.x - int64_t(a.y) * b.y - int64_t(a.z) * b.z)};
}
Quat quat_mul_rev(const Quat& a, const Quat& b) { return quat_mul_std(b, a); }

Quat quat_from_x(int32_t ang) { int32_t s, c; sincos_lookup((ang >> 1) & 4095, &s, &c); return {s, 0, 0, c}; }
Quat quat_from_y(int32_t ang) { int32_t s, c; sincos_lookup((ang >> 1) & 4095, &s, &c); return {0, s, 0, c}; }
Quat quat_from_z(int32_t ang) { int32_t s, c; sincos_lookup((ang >> 1) & 4095, &s, &c); return {0, 0, s, c}; }

Quat quat_norm(Quat q) {
  const int32_t m = gte_sqrt(q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w);
  if (m == 0) return {0, 0, 0, 4096};
  return {(q.x << 12) / m, (q.y << 12) / m, (q.z << 12) / m, (q.w << 12) / m};
}

Mat3 quat_to_mat(const Quat& q) {
  const int32_t wx = (q.w * q.x) >> 11, wy = (q.w * q.y) >> 11, wz = (q.w * q.z) >> 11;
  const int32_t xx = (q.x * q.x) >> 11, xy = (q.x * q.y) >> 11, xz = (q.x * q.z) >> 11;
  const int32_t yy = (q.y * q.y) >> 11, yz = (q.y * q.z) >> 11, zz = (q.z * q.z) >> 11;
  Mat3 m;
  auto s = [](int32_t v) { return static_cast<int16_t>(v); };
  m.m[0][0] = s(4096 - (yy + zz)); m.m[0][1] = s(xy + wz);          m.m[0][2] = s(xz - wy);
  m.m[1][0] = s(xy - wz);          m.m[1][1] = s(4096 - (xx + zz)); m.m[1][2] = s(yz + wx);
  m.m[2][0] = s(xz + wy);          m.m[2][1] = s(yz - wx);          m.m[2][2] = s(4096 - (xx + yy));
  return m;
}

Quat mat_to_quat(const Mat3& mm) {
  int32_t m[3][3];
  for (int r = 0; r < 3; ++r)
    for (int c = 0; c < 3; ++c) m[r][c] = mm.m[r][c];
  const int32_t tr = m[0][0] + m[1][1] + m[2][2];
  Quat q;
  if (tr > 0) {
    const int32_t s = gte_sqrt((tr + 4096) << 12);
    q.w = s >> 1;
    const int32_t k = s ? 0x800000 / s : 0;
    q.x = ((m[1][2] - m[2][1]) * k) >> 12;
    q.y = ((m[2][0] - m[0][2]) * k) >> 12;
    q.z = ((m[0][1] - m[1][0]) * k) >> 12;
    return q;
  }
  int i = 0;
  if (m[1][1] > m[0][0]) i = 1;
  if (m[2][2] > m[i][i]) i = 2;
  static const int next[3] = {1, 2, 0};
  const int j = next[i], k = next[j];
  int32_t s = gte_sqrt(((m[i][i] - (m[j][j] + m[k][k])) + 4096) << 12);
  int32_t qa[4];
  qa[i] = s >> 1;
  if (s != 0) s = 0x800000 / s;
  qa[3] = ((m[j][k] - m[k][j]) * s) >> 12;
  qa[j] = ((m[i][j] + m[j][i]) * s) >> 12;
  qa[k] = ((m[i][k] + m[k][i]) * s) >> 12;
  return {qa[0], qa[1], qa[2], qa[3]};
}

// 10-step binary search over the cosine table for the angle (brads) whose cosine equals `cosom`;
// it stops early on an exact match (spec 0.1; the early exit is needed to reproduce the worked
// camera examples bit for bit, see ADR-020).
static int32_t arccos_bsearch(int32_t cosom) {
  const auto& t = tables().sincos;
  int32_t idx = 512;
  for (int32_t step = 256; step >= 1; step >>= 1) {
    const int32_t c = t[2 * idx + 1];
    if (c > cosom) idx += step;
    else if (c == cosom) break;
    else idx -= step;
  }
  return idx;
}

Quat quat_slerp(Quat p, Quat q, int32_t t) {
  p = quat_norm(p);
  q = quat_norm(q);
  int32_t cosom = (p.x * q.x + p.y * q.y + p.z * q.z + p.w * q.w) >> 12;
  if (cosom < 0) {
    cosom = -cosom;
    p = {-p.x, -p.y, -p.z, -p.w};
  }
  if (cosom > 4096) cosom = 4096;
  int32_t o[4];
  const int32_t pp[4] = {p.x, p.y, p.z, p.w}, qq[4] = {q.x, q.y, q.z, q.w};
  if (4096 + cosom > 128) {
    int32_t sclp, sclq;
    if (4096 - cosom > 128) {
      const int32_t omega = arccos_bsearch(cosom);
      const int32_t sinom = sin_of(omega);
      sclp = (sin_of(((4096 - t) * omega) >> 12) << 12) / sinom;
      sclq = (sin_of((t * omega) >> 12) << 12) / sinom;
    } else {
      sclp = 4096 - t;
      sclq = t;
    }
    for (int i = 0; i < 4; ++i) o[i] = (sclp * pp[i] + sclq * qq[i]) >> 12;
  } else {
    const int32_t a[4] = {-pp[1], pp[0], -pp[3], pp[2]};
    const int32_t sclp = sin_of(((4096 - t) * 3217) >> 11), sclq = sin_of((t * 3217) >> 11);
    for (int i = 0; i < 3; ++i) o[i] = (sclp * pp[i] + sclq * a[i]) >> 12;
    o[3] = a[3];
  }
  return quat_norm({o[0], o[1], o[2], o[3]});
}

int32_t cordic_atan(int32_t a) {
  int32_t x = 4096, y = a, z = 0;
  for (int i = 0; i < 12; ++i) {
    const int32_t xs = x >> i, ys = y >> i;
    if (y < 0) {
      x -= ys;
      y += xs;
      z -= kCordic[i];
    } else {
      x += ys;
      y -= xs;
      z += kCordic[i];
    }
  }
  return z;
}

void calc_aim(Vec3i a, Vec3i b, int32_t* pitch, int32_t* yaw) {
  const Vec3i d = sar12(b - a);
  const int32_t dh = fast_sqrt(d.x * d.x + d.z * d.z);
  if (dh == 0) {
    *pitch = d.y > 0 ? 1024 : (d.y < 0 ? -1024 : 0);
    *yaw = 0;
    return;
  }
  *pitch = cordic_atan((d.y * 4096) / dh);
  if (d.z == 0) *yaw = d.x < 0 ? 1024 : (d.x > 0 ? -1024 : 0);
  else if (d.x == 0) *yaw = d.z > 0 ? 2048 : 0;
  else if (d.z < 0 && d.x < 0) *yaw = cordic_atan((d.x * 4096) / d.z);
  else if (d.z < 0 && d.x > 0) *yaw = -cordic_atan(((-d.x) * 4096) / d.z);
  else if (d.z > 0 && d.x < 0) *yaw = 2048 - cordic_atan((d.x * 4096) / (-d.z));
  else *yaw = cordic_atan(((-d.x) * 4096) / (-d.z)) - 2048;
}

Vec3i vec_from_mag_dir(int32_t mag, int32_t pitch, int32_t yaw) {
  const int32_t c = (mag * cos_of(pitch)) >> 12;
  return {-(c * sin_of(yaw)), mag * sin_of(pitch), -(c * cos_of(yaw))};
}

int32_t octant_dist(Vec3i a, Vec3i b) {
  int32_t d[3] = {iabs(b.x - a.x), iabs(b.y - a.y), iabs(b.z - a.z)};
  std::sort(d, d + 3);
  return ((d[0] >> 2) + (d[1] >> 1) + d[2]) >> 12;
}

int32_t exact_dist(Vec3i a, Vec3i b) {
  const Vec3i d = sar12(b - a);
  return fast_sqrt(d.x * d.x + d.y * d.y + d.z * d.z);
}

Vec3i calc_unit(Vec3i v) {
  const Vec3i t = sar12(v);
  const int32_t l = fast_sqrt(t.x * t.x + t.y * t.y + t.z * t.z);
  return l ? Vec3i{v.x / l, v.y / l, v.z / l} : Vec3i{};
}

Vec3i mat_mul_lv(const Mat3& m, Vec3i v) {
  Vec3i out;
  for (int r = 0; r < 3; ++r) {
    int64_t h = 0, l = 0;
    for (int c = 0; c < 3; ++c) {
      const int32_t a = v[c];
      const int32_t mag = a < 0 ? -a : a;
      const int32_t lo = (a < 0 ? -1 : 1) * (mag & 0x7FFF);
      const int32_t hi = static_cast<int16_t>((a < 0 ? -1 : 1) * (mag >> 15));
      h += int64_t(m.m[r][c]) * hi;
      l += int64_t(m.m[r][c]) * lo;
    }
    out[r] = wrap32((l >> 12) + (h << 3));
  }
  return out;
}

// ---------------------------------------------------------------------------------------------
// Viewport

void Viewport::set_resolution(int32_t w, int32_t h) {
  if (w * 3 > h * 4) {
    aspect_scale_x = 4096;
    aspect_scale_y = ((w * 3) << 12) / (h * 4);
  } else {
    aspect_scale_y = 4096;
    aspect_scale_x = ((h * 4) << 12) / (w * 3);
  }
}

int32_t Viewport::proj_scale() const {
  const int32_t half_w = (xR - xL) >> 1;
  return (((half_w << 12) / tan_half_h) << 12) / aspect_scale_y;
}

// ---------------------------------------------------------------------------------------------
// Camera

void Camera::init(const CamSkater& sk, int32_t preset_dist, int32_t preset_pitch, int32_t preset_y_offset) {
  *this = Camera{};
  cam_dist = preset_dist;
  cam_pitch = preset_pitch;
  cam_y_offset = preset_y_offset;
  active_cam_dist = cam_dist;
  active_cam_pitch = cam_pitch;
  pos = old_pos = tripod_pos = old_tripod_pos = focus_pos = old_focus_pos = sk.pos;
}

void Camera::cmd_set_zoom(int32_t z, int32_t ticks) {
  zoom_time = ticks;
  if (ticks > 0) zoom_inc = (z - zoom) / ticks;
  else zoom = z;
}

void Camera::set_tripod_pos(Vec3i p) {
  tripod_is_skater = false;
  calc_tripod = false;
  tripod_pos = old_tripod_pos = p;
  new_focus = true;
}

void Camera::set_tripod_skater(const CamSkater& sk) {
  tripod_is_skater = true;
  calc_tripod = true;
  tripod_pos = old_tripod_pos = sk.pos;
}

void Camera::apply_display_rig() {
  if (close_cam_toggle == 0) {
    cam_dist = 290;
    cam_pitch = 150;
    cam_y_offset = -108;
  } else {
    cam_dist = 386;
    cam_pitch = 30;
    cam_y_offset = -160;
  }
}

void Camera::shake(int32_t ax, int32_t ay, int32_t az) {
  shake_amp = {ax, ay, az};
  shake_decay = {3, 0, 3};
  shake_speed = {600, 0, 600};
}

void Camera::smooth_anchors(const CamSkater& sk) {
  auto smooth = [&](Vec3i* cur, Vec3i* old, Vec3i target) {
    *old = *cur;
    if (new_focus) *cur = target;
    else
      *cur = {static_cast<int32_t>((int64_t(target.x) * 2 + old->x) / 3), static_cast<int32_t>((int64_t(target.y) * 2 + old->y) / 3),
              static_cast<int32_t>((int64_t(target.z) * 2 + old->z) / 3)};
  };
  if (calc_tripod && tripod_is_skater) smooth(&tripod_pos, &old_tripod_pos, sk.pos);
  if (calc_focus && focus_is_skater) smooth(&focus_pos, &old_focus_pos, sk.pos);
}

void Camera::follow_heading_step(const CamSkater& sk, bool allow_big_air) {
  const Vec3i temp_vel = tripod_pos - old_tripod_pos;
  int32_t pitch, yaw;
  calc_aim({}, temp_vel, &pitch, &yaw);
  const Vec3i temp_front = vec_from_mag_dir(4096, pitch, yaw);
  const int32_t dot_up = iabs(dot_q12({0, 4096, 0}, sk.up));
  const int32_t dot_front = iabs(dot_q12(temp_front, sk.up));
  ++in_pool_timer;
  if (allow_big_air && dot_up < 3572 && (sk.state == 2 || sk.state == 8)) {
    if (++turn_delay_timer >= 4) vfront_work = {0, 0x1000000, 0};
    else vfront_work = temp_front;
    big_air = true;
    in_pool_timer = 0;
  } else if ((dot_front >> 12) > 2000 || vec_len_units(temp_vel) < 5) {
    turn_delay_timer = 0;
    if (dot_up < 3572 && big_air) in_pool_timer = 0;
    big_air = false;
  } else {
    turn_delay_timer = 0;
    vfront_work = temp_front;
    if (dot_up < 3572 && big_air) in_pool_timer = 0;
    big_air = false;
  }
  old_vfront = vfront;
  if (tripod_pos == old_tripod_pos) vfront = old_vfront;
  else vfront = {(old_vfront.x + vfront_work.x) >> 1, (old_vfront.y + vfront_work.y) >> 1, (old_vfront.z + vfront_work.z) >> 1};
  if (tick_timer < 12) {
    const Vec3i f = shl12(-sk.front);
    vfront = old_vfront = vfront_work = f;
  }
  vfront_work = vfront;
  Vec3i N = sar12(vfront_work);
  const Vec3i V = -sk.up;
  const Vec3i U = gte_cross(V, N, 12);
  N = gte_cross(U, V, 12);
  Mat3 m;
  m.set_col(0, U);
  m.set_col(1, V);
  m.set_col(2, N);
  desired_quat = mat_to_quat(m);
  desired_quat = quat_mul_rev(desired_quat, quat_from_y(extra_yaw));
}

int32_t Camera::speed_lag_update(const CamSkater& sk) {
  if (sk.state == 0 || sk.state == 4) {
    for (int i = 5; i >= 1; --i) speed_buf[i] = speed_buf[i - 1];
    Vec3i d = sk.vel;
    if (vec_len_units(d) > 100) d = {100 << 12, 0, 0};
    speed_buf[0] = fast_sqrt(dot_q12(d, d)) << 6;
  }
  int32_t sum = 0;
  for (int i = 0; i < 6; ++i) sum += speed_buf[i];
  const int32_t avg = sum / 6;
  speed_mph = ((((avg / 34) * 60 / 2) * 3600) / 5278) >> 12;
  const int32_t lag = (active_cam_dist + speed_mph * 4 + prev_speed_lag_dist) >> 1;
  prev_speed_lag_dist = lag;
  return lag;
}

void Camera::follow_place_step(const CamSkater& sk, const CollisionWorld* w, int32_t normal_slerp) {
  old_pos = pos;
  prev_quat = quat;
  if (!tripod_is_skater) {
    const Vec3i N = calc_unit(focus_pos - tripod_pos);
    Vec3i V{0, 4096, 0};
    const Vec3i U = gte_cross(V, N, 12);
    V = gte_cross(N, U, 12);
    Mat3 m;
    m.set_col(0, U);
    m.set_col(1, V);
    m.set_col(2, N);
    const Quat target = mat_to_quat(m);
    if (new_focus) {
      quat = target;
      new_focus = false;
    } else {
      quat = quat_slerp(prev_quat, target, 2047);
    }
    pos = tripod_pos;
    real_cam_offset = {};
    vel = pos - old_pos;
    return;
  }
  const int32_t lag = speed_lag_update(sk);
  Vec3i v1{0, 0, -(lag << 12)};

  if (turn_delay_timer >= 4) {
    const Quat test_q = quat_mul_rev(desired_quat, quat_from_x(-450));
    const Vec3i dir = mat_mul_lv(quat_to_mat(test_q), {0, 0, -(active_cam_dist << 12)});
    Hit h;
    if (!(w && w->line(tripod_pos, tripod_pos + dir, Query::CameraCol, &h))) desired_quat = test_q;
  }

  if ((big_air && sk.doing_trick) || big_air_timer > 0) {
    collision_step(sk, w);
    if (big_air_timer == 0) big_air_mph = std::min(speed_mph, 30);
    int32_t temptime;
    if (big_air) {
      temptime = big_air_timer >= 7 ? 49 : big_air_timer * big_air_timer;
    } else {
      if (big_air_end_timer == 0) big_air_end_timer = std::min(big_air_timer, 7);
      temptime = big_air_end_timer * big_air_end_timer;
      if (--big_air_end_timer <= 0) {
        big_air_end_timer = 0;
        big_air_timer = -1;
      }
    }
    active_cam_offset.y += (temptime * 8000 * big_air_mph) / 30;
    v1.z += big_air_mph * 600 * temptime;
    quat = quat_slerp(prev_quat, desired_quat, 222);
    ++big_air_timer;
  } else {
    bool loosen_up = false;
    if (loose_cam_timer > 0) {
      loosen_up = true;
      --loose_cam_timer;
    }
    desired_quat = quat_mul_rev(desired_quat, quat_from_x(active_cam_pitch));
    collision_step(sk, w);
    if (sk.in_vert_air) {
      if (sk.state == 3) {
        loosen_up = true;
        loose_cam_timer = 20;
      } else if (sk.state == 1) {
        desired_quat = quat_mul_rev(desired_quat, quat_from_x(200));
      }
    }
    int32_t t = normal_slerp;
    if (in_pool_timer >= 2 && in_pool_timer < 20) t = 311;
    else if (loosen_up) t = (20 - loose_cam_timer) * 13 + 51;
    if (tick_timer < 12) prev_quat = quat = desired_quat;
    else quat = quat_slerp(prev_quat, desired_quat, t);
  }

  const Mat3 M = quat_to_mat(quat);
  const Vec3i v2 = mat_mul_lv(M, v1);
  real_cam_offset = mat_mul_lv(M, active_cam_offset);
  pos = tripod_pos + v2;
  vel = pos - old_pos;
}

// Camera rays report the distance rounded (the final >> 2 of the hit distance is `(x + 1) >> 2` here);
// this is what the worked examples of the spec require (ADR-020).
static int32_t cam_dist_of(const Hit& h) { return (h.dist_q2 + 1) >> 2; }

void Camera::collision_step(const CamSkater& sk, const CollisionWorld* w) {
  if (tick_timer < 13 || paused) return;
  const Mat3 M = quat_to_mat(desired_quat);
  const int32_t d = active_cam_dist << 12;
  const Vec3i v_left = mat_mul_lv(M, {-d, 0, 0});
  const Vec3i v_right = -v_left;
  const Vec3i v_back = mat_mul_lv(M, {0, 0, -d});
  const Vec3i v_down = mat_mul_lv(M, {0, d, 0});
  const Vec3i v_off = mat_mul_lv(M, {100 << 12, 0, 0});
  auto cast = [&](Vec3i a, Vec3i b, Query q, Hit* h) { return w && w->line(a, b, q, h); };

  auto side = [&](const Vec3i& vv, bool left) {
    if (col_ray_lr == 0) return;
    Vec3i a = pos, b;
    if ((col_cycle_count & 1) == 0) {
      b = pos + vv * 2;
    } else {
      a = tripod_pos;
      b = Vec3i{(tripod_pos.x + pos.x) >> 1, (tripod_pos.y + pos.y) >> 1, (tripod_pos.z + pos.z) >> 1} + vv * 2;
    }
    const int32_t max_len = active_cam_dist << 1;
    Hit h;
    int32_t ang = 0;
    prev_col_ang_buf[left ? 0 : 1] = col_ang_buf[left ? 0 : 1];
    if (cast(a, b, Query::CameraCol, &h) && cam_dist_of(h) < max_len) {
      const int32_t ratio = ((max_len - cam_dist_of(h)) << 12) / max_len;
      ang = (col_ang_lr * ((ratio * ratio) >> 12)) >> 12;
    }
    col_ang_buf[left ? 0 : 1] = left ? ang : -ang;
  };

  switch (col_check_index) {
    case 0: side(v_left, true); break;
    case 1: side(v_right, false); break;
    case 2: {
      Hit h;
      prev_col_ang_buf[2] = col_ang_buf[2];
      if (sk.state == 2) {
        if (cast(pos, pos + v_down * 2, Query::CameraCol, &h) && cam_dist_of(h) < 300) {
          const int32_t ratio = ((300 - cam_dist_of(h)) << 12) / 300;
          col_ang_buf[2] = (ratio * ratio) >> 15;
          down_hit_dist = cam_dist_of(h);
        } else {
          col_ang_buf[2] = 0;
          down_hit_dist = -1;
        }
      } else {
        if (cast(pos, pos + Vec3i{0, 3000 << 12, 0}, Query::CameraFloor, &h) && cam_dist_of(h) < 120) {
          const int32_t ratio = ((120 - cam_dist_of(h)) << 12) / 120;
          col_ang_buf[2] = (ratio * ratio) >> 15;
          down_hit_dist = cam_dist_of(h);
        } else {
          col_ang_buf[2] = 0;
          down_hit_dist = -1;
        }
      }
      break;
    }
    default: break;
  }
  if (++col_check_index >= 3) {
    col_check_index = 0;
    ++col_cycle_count;
  }

  // Back crossed rays run every tick.
  prev_col_ang_buf[3] = col_ang_buf[3];
  col_ang_buf[3] = 0;
  if (big_air_timer <= 0 && sk.state != 2 && sk.state != 4 && col_ray_back != 0) {
    Hit ha, hb;
    const bool a_hit = cast(tripod_pos + Vec3i{v_off.x / 2, v_off.y / 2, v_off.z / 2}, tripod_pos - v_off + v_back * 2, Query::CameraCol, &ha);
    const bool b_hit = cast(tripod_pos - Vec3i{v_off.x / 2, v_off.y / 2, v_off.z / 2}, tripod_pos + v_off + v_back * 2, Query::CameraCol, &hb);
    const int32_t max_len = active_cam_dist << 1;
    int32_t best = max_len;
    if (a_hit) best = std::min(best, cam_dist_of(ha));
    if (b_hit) best = std::min(best, cam_dist_of(hb));
    if (best < max_len) {
      const int32_t ratio = ((max_len - best) << 12) / max_len;
      const int32_t ang = (1384 * ((ratio * ratio) >> 12)) >> 12;
      col_ang_buf[3] = iabs(col_ang_buf[1]) > iabs(col_ang_buf[0]) ? -ang : ang;
    }
  }
  auto avg = [&](int i) { return (prev_col_ang_buf[i] + col_ang_buf[i]) >> 1; };
  if (avg(2) != 0) desired_quat = quat_mul_rev(desired_quat, quat_from_x(avg(2)));
  if (avg(0) != 0) desired_quat = quat_mul_rev(desired_quat, quat_from_y(avg(0)));
  if (avg(1) != 0) desired_quat = quat_mul_rev(desired_quat, quat_from_y(avg(1)));
  if (avg(3) != 0) desired_quat = quat_mul_std(desired_quat, quat_from_y(avg(3)));

  // Low-speed / stopped / bail orientation lock.
  if (stopped_quat_valid) {
    const int32_t dot_stop = iabs(dot_q12(mat_mul_lv(M, {0, 4096, 0}), mat_mul_lv(quat_to_mat(stopped_quat), {0, 0, 4096})));
    if (down_hit_dist < 0 || dot_stop >= 1901) stopped_quat_valid = false;
  }
  if (speed_mph < 4 || tripod_pos == old_tripod_pos || sk.bailing) {
    if (!stopped_quat_valid && down_hit_dist >= 0) {
      stopped_quat = quat_slerp(quat, desired_quat, 1536);
      stopped_quat_valid = true;
    }
    if (!run_ended && stopped_quat_valid) {
      if (avg(0) == 0 && avg(1) == 0 && avg(3) == 0) stopped_quat = quat_slerp(quat, desired_quat, 1511);
      desired_quat = stopped_quat;
      if (avg(3) == 0) {
        if (avg(1) != 0) desired_quat = quat_mul_rev(desired_quat, quat_from_y(avg(1)));
        else if (avg(0) != 0) desired_quat = quat_mul_rev(desired_quat, quat_from_y(avg(0)));
      }
    }
  } else {
    stopped_quat_valid = false;
    stopped_extra_yaw = 0;
  }
}

void Camera::publish(const CamSkater& sk) {
  if (sk.state == 5) {
    quat = wallride_saved_quat;
    render.pos = sar12(tripod_pos + wallride_saved_offset);
  } else {
    wallride_saved_quat = quat;
    wallride_saved_offset = (pos + real_cam_offset) - tripod_pos;
    render.pos = sar12(pos + real_cam_offset);
  }
  render.focus = sar12(focus_pos + active_cam_offset);
  render.transform = quat_to_mat(quat);
}

void Camera::reset_orientation(const CamSkater& sk) {
  const Vec3i f = shl12(-sk.front);
  vfront = old_vfront = vfront_work = f;
  tripod_pos = old_tripod_pos = sk.pos;
  follow_heading_step(sk, true);
  stopped_quat = prev_quat = quat = desired_quat;
  stopped_quat_valid = true;
  const Mat3 M = quat_to_mat(quat);
  (void)M;
  pos = tripod_pos;
  real_cam_offset = {};
  publish(sk);
}

void Camera::tick(const CamSkater& sk, const CollisionWorld* world, int32_t tick_counter) {
  smooth_anchors(sk);
  active_cam_dist = cam_dist;
  active_cam_pitch = cam_pitch;
  active_cam_offset = {0, cam_y_offset << 12, 0};
  if (paused) return;
  ++tick_timer;
  if (zoom_time > 0) {
    --zoom_time;
    zoom += zoom_inc;
  }
  calc_aim(pos, focus_pos, &aim_angles.x, &aim_angles.y);
  if (sk.air_ticks != 0 && tripod_y_damper != 0) {
    if (sk.vel.y < 0) ++jump_uptimer;
    else --jump_uptimer;
    jump_acc += ((-sk.vel.y) >> 12) * tripod_y_damper;
    if (jump_uptimer > 0) tripod_pos.y += jump_acc;
  } else {
    jump_acc = 0;
    jump_uptimer = 0;
  }
  if (pitch_damper != 0) {
    if (sk.vel.y < 0) active_cam_pitch -= pitch_damper;
    else if (sk.vel.y > 0) active_cam_pitch -= pitch_damper >> 1;
    active_cam_pitch &= 4095;
  }
  int32_t normal_slerp = 311;
  if (sk.bailing) normal_slerp = 311;
  else if (tripod_pos == old_tripod_pos || speed_mph < 4) normal_slerp = 151;
  else if (sk.state == 1) normal_slerp = tick_timer < 18 ? 311 : 151;
  switch (mode) {
    case kCamNormal: follow_heading_step(sk, true); break;
    case kCamNoBigAir: follow_heading_step(sk, false); break;
    default: break;
  }
  follow_place_step(sk, world, normal_slerp);
  calc_aim(pos, focus_pos, &aim_angles.x, &aim_angles.y);
  if (shake_amp.x != 0 || shake_amp.y != 0 || shake_amp.z != 0) {
    const int32_t ax = (shake_amp.x * sin_of(shake_speed.x * tick_counter)) / 4096;
    const int32_t ay = (shake_amp.y * sin_of(shake_speed.y * tick_counter)) / 4096;
    const int32_t az = (shake_amp.z * sin_of(shake_speed.z * tick_counter)) / 4096;
    quat = quat_mul_rev(quat_mul_rev(quat_mul_rev(quat_from_y(ay), quat), quat_from_x(ax)), quat_from_z(az));
    for (int i : {0, 1, 2}) {
      int32_t& a = shake_amp[i];
      const int32_t dcy = shake_decay[i];
      if (a > 0) a = std::max(0, a - dcy);
      else if (a < 0) a = std::min(0, a + dcy);
    }
  }
  publish(sk);
}

// ---------------------------------------------------------------------------------------------
// Fixed camera points

bool CameraPointSelector::select(Camera& cam, const CamSkater& sk, uint32_t vblank_clock, const CollisionWorld* world, Prng& rng) {
  if (points.empty()) return false;
  const Vec3i aim_origin = sk.pos + Vec3i{sk.up.x * 110, sk.up.y * 110, sk.up.z * 110};
  auto los_clear = [&](Vec3i target) {
    Hit h;
    return !(world && world->line(aim_origin, target, Query::Los, &h));
  };
  if (cur >= 0) {
    if (los_clear(cam.pos)) no_los_ticks = 0;
    else if (++no_los_ticks > 10) tabu = cur;
  }
  int32_t best = -1, second = -1, best_d = 0x7FFFFFFF, second_d = 0x7FFFFFFF;
  for (int32_t i = 0; i < static_cast<int32_t>(points.size()); ++i) {
    if (i == tabu) continue;
    const int32_t d = octant_dist(sk.pos, shl12(points[i].pos));
    if (d < best_d) {
      second = best;
      second_d = best_d;
      best = i;
      best_d = d;
    } else if (d < second_d) {
      second = i;
      second_d = d;
    }
  }
  int32_t chosen = -1, chosen_d = 0;
  if (best >= 0 && los_clear(shl12(points[best].pos))) {
    chosen = best;
    chosen_d = best_d;
  } else if (second >= 0 && los_clear(shl12(points[second].pos))) {
    chosen = second;
    chosen_d = second_d;
  }
  bool switched = false;
  if (chosen >= 0 && chosen_d <= 9000 && chosen != cur && (chosen != old || vblank_clock >= switch_vblank + 60)) {
    old = cur;
    cur = chosen;
    switch_vblank = vblank_clock;
    tabu = -1;
    no_los_ticks = 0;
    switched = true;
    if (static_cast<size_t>(chosen) >= flags.size()) flags.resize(chosen + 1, 0);
    int32_t& fl = flags[chosen];
    fl &= ~0xFF;
    if (chosen_d > 4000) fl |= (std::max(0, 10000 - chosen_d) / 200 + 10) & 0xFF;
    else fl |= ((rng.next(5) + 5) * 10) & 0xFF;
    const CamPoint& cp = points[chosen];
    if (cp.cam_type == 2) {
      cam.cmd_set_mode(kCamNormal);
      cam.focus_is_skater = true;
      cam.set_tripod_skater(sk);
      cam.extra_yaw = 0;
      struct P { int32_t dist, pitch, yoff, tan_half, yaw; };
      static const P presets[7] = {{510, 150, -164, 2410, 0}, {358, 150, -148, 2930, 0}, {258, 150, -116, 3410, 0}, {0, 0, 0, 0, 0},
                                   {510, 150, -164, 2410, 2048}, {358, 150, -148, 2930, 2048}, {258, 150, -116, 3410, 2048}};
      if (cp.cam_param >= 0 && cp.cam_param < 7 && cp.cam_param != 3) {
        const P& p = presets[cp.cam_param];
        cam.cam_dist = p.dist;
        cam.cam_pitch = p.pitch;
        cam.cam_y_offset = p.yoff;
        viewport.tan_half_h = p.tan_half;
        cam.extra_yaw = p.yaw;
      }
    } else if (cp.cam_type == 1) {
      cam.cmd_set_mode(kCamNoBigAir);
      cam.focus_is_skater = true;
      cam.set_tripod_pos(shl12(cp.pos));
    }
  }
  // Stationary cameras zoom with distance (every tick).
  if (cur >= 0 && points[cur].cam_type == 1) {
    int32_t dist = exact_dist(sk.pos, cam.tripod_pos);
    const int32_t fl = flags[cur];
    if (fl & 0x100) {
      const int32_t fog_dist = std::max(0, dist - 500);
      dist = std::clamp(dist, 450, 2400);
      fog_near = fog_dist + saved_fog_near;
      fog_far = fog_near + (saved_fog_far - saved_fog_near);
      viewport.tan_half_h = ((fl & 0xFF) * 34130) / dist;
    } else {
      viewport.tan_half_h = (256 - (fl & 0xFF)) * 10 + 300;
    }
  }
  return switched;
}

// ---------------------------------------------------------------------------------------------
// View / projection

ViewMatrices render_view_setup(const RenderCamera& rc, const Viewport& vp) {
  ViewMatrices vm;
  for (int r = 0; r < 3; ++r)
    for (int c = 0; c < 3; ++c) vm.render_inverse.m[r][c] = rc.transform.m[c][r];
  for (int j = 0; j < 3; ++j) {
    vm.view[0][j] = static_cast<int16_t>((vm.render_inverse.m[0][j] * vp.aspect_scale_y) >> 12);
    vm.view[1][j] = static_cast<int16_t>((vm.render_inverse.m[1][j] * vp.aspect_scale_x) >> 12);
    vm.view[2][j] = vm.render_inverse.m[2][j];
  }
  return vm;
}

bool project_vertex(const RenderCamera& rc, const Viewport& vp, const ViewMatrices& vm, Vec3i world, Vec3i* view, int32_t* sx, int32_t* sy) {
  const Vec3i rel = world - rc.pos;
  Vec3i v;
  for (int r = 0; r < 3; ++r) v[r] = (vm.view[r][0] * rel.x + vm.view[r][1] * rel.y + vm.view[r][2] * rel.z) >> 12;
  if (view) *view = v;
  if (v.z <= 0) return false;
  const int32_t ps = vp.proj_scale();
  *sx = ((vp.xL + vp.xR) >> 1) + (v.x * ps) / v.z;
  *sy = ((vp.yT + vp.yB) >> 1) + (v.y * ps) / v.z;
  return true;
}

}  // namespace thps::phys
