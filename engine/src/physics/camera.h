// Follow camera, scripted camera control, fixed camera points and view/projection setup (clean-room,
// from the clean-room format spec, camera spec). Fixed point, one tick per logic tick, no dt_scale.
#pragma once
#include <cstdint>
#include <vector>

#include "collision.h"
#include "fixed.h"

namespace thps::phys {

// Unit quaternion in Q4.12 held in 32-bit ints; identity is (0, 0, 0, 4096).
struct Quat {
  int32_t x = 0, y = 0, z = 0, w = 4096;
  bool operator==(const Quat&) const = default;
};

int32_t gte_sqrt(int32_t n);
Quat quat_mul_std(const Quat& a, const Quat& b);  // Hamilton product a*b, delta in world axes
Quat quat_mul_rev(const Quat& a, const Quat& b);  // b*a: applies `b` in camera-local axes
Quat quat_from_x(int32_t ang);
Quat quat_from_y(int32_t ang);
Quat quat_from_z(int32_t ang);
Quat quat_norm(Quat q);
Mat3 quat_to_mat(const Quat& q);
Quat mat_to_quat(const Mat3& m);
Quat quat_slerp(Quat p, Quat q, int32_t t);
int32_t cordic_atan(int32_t a);
void calc_aim(Vec3i a, Vec3i b, int32_t* pitch, int32_t* yaw);
Vec3i vec_from_mag_dir(int32_t mag, int32_t pitch, int32_t yaw);
int32_t octant_dist(Vec3i a, Vec3i b);
int32_t exact_dist(Vec3i a, Vec3i b);
Vec3i calc_unit(Vec3i v);
Vec3i mat_mul_lv(const Mat3& m, Vec3i v);

// What the camera reads from the skater each tick.
struct CamSkater {
  Vec3i pos, vel;
  Vec3i front{0, 0, -4096}, up{0, -4096, 0};  // Q4.12; the skater travels along -front
  int32_t state = 0;                           // 0 ground, 1 air, 2 vert air, 3 vert transition, 4 rail, 5 wallride, 8 lip
  bool bailing = false, in_vert_air = false, doing_trick = false;
  int32_t air_ticks = 0;
};

enum CamMode : int32_t { kCamNormal = 1, kCamNoBigAir = 2, kCamCompIntro = 23 };

struct Viewport {
  int32_t xL = 0, xR = 512, yT = 0, yB = 240;
  int32_t near_z = 10, far_z = 8048;
  int32_t tan_half_h = 3413;
  int32_t aspect_scale_x = 4096, aspect_scale_y = 6553;
  void set_resolution(int32_t w, int32_t h);
  int32_t proj_scale() const;
};

struct RenderCamera {
  Vec3i pos, focus;  // whole world units
  Mat3 transform;    // columns U, V, N
};

class Camera {
 public:
  // Constructor rig = preset slot 2 {y_offset -140, pitch 118, dist 386} (read from the disc).
  void init(const CamSkater& sk, int32_t preset_dist = 386, int32_t preset_pitch = 118, int32_t preset_y_offset = -140);
  void tick(const CamSkater& sk, const CollisionWorld* world, int32_t tick_counter = 0);
  // Out-of-bounds respawn: snaps heading and orientation behind the skater.
  void reset_orientation(const CamSkater& sk);
  // 1P display rig after camera_tick: close (toggle 0) or far (toggle 1).
  void apply_display_rig();
  void shake(int32_t ax, int32_t ay, int32_t az);

  // Scripted commands (spec 4.2).
  void cmd_set_mode(int32_t m) { mode = m; }
  void cmd_focus_eq_tripod() { focus_is_skater = tripod_is_skater; }
  void cmd_set_zoom(int32_t zoom_v, int32_t ticks);
  void cmd_set_pitch_damp(int32_t v) { pitch_damper = v; }
  void cmd_set_y_damp(int32_t v) { tripod_y_damper = v; }
  void cmd_set_col_side(int32_t v) { col_ray_lr = v; }
  void cmd_set_col_back(int32_t v) { col_ray_back = v; }
  void cmd_set_col_ang_side(int32_t v) { col_ang_lr = v; }
  void cmd_set_col_ang_back(int32_t v) { col_ang_back = v; }
  // Switch to a stationary tripod at `p` (cam_type 1) or back to chasing the skater.
  void set_tripod_pos(Vec3i p);
  void set_tripod_skater(const CamSkater& sk);

  // ---- state (spec section 1.1) ----
  Vec3i pos, old_pos, vel, real_cam_offset;
  Vec3i aim_angles;  // x = pitch, y = yaw
  Quat quat, prev_quat, desired_quat;
  bool tripod_is_skater = true, focus_is_skater = true, calc_tripod = true, calc_focus = true, new_focus = false;
  Vec3i tripod_pos, old_tripod_pos, focus_pos, old_focus_pos;
  int32_t mode = kCamNormal;
  Vec3i vfront, old_vfront, vfront_work;
  int32_t extra_yaw = 0, tick_timer = 0;
  int32_t speed_buf[6] = {0, 0, 0, 0, 0, 0};
  int32_t speed_mph = 0, prev_speed_lag_dist = 0;
  bool big_air = false;
  int32_t big_air_timer = 0, big_air_end_timer = 0, big_air_mph = 0, in_pool_timer = 0, turn_delay_timer = 0, loose_cam_timer = 0;
  Quat wallride_saved_quat;
  Vec3i wallride_saved_offset;
  Quat stopped_quat;
  bool stopped_quat_valid = false;
  int32_t stopped_extra_yaw = 0;
  int32_t col_ray_lr = 400, col_ray_back = 400, col_ang_lr = 512, col_ang_back = 512;
  int32_t col_check_index = 0, col_cycle_count = 0;
  int32_t col_ang_buf[5] = {0, 0, 0, 0, 0}, prev_col_ang_buf[5] = {0, 0, 0, 0, 0};
  int32_t down_hit_dist = 0;
  int32_t zoom = 256, zoom_inc = 0, zoom_time = 0;
  int32_t pitch_damper = 0, tripod_y_damper = 0, jump_acc = 0, jump_uptimer = 0;
  Vec3i shake_amp, shake_decay{3, 0, 3}, shake_speed{600, 0, 600};
  int32_t cam_dist = 386, cam_pitch = 118, cam_y_offset = -140;
  int32_t active_cam_dist = 386, active_cam_pitch = 118;
  Vec3i active_cam_offset;
  int32_t close_cam_toggle = 0;
  bool paused = false, run_ended = false;
  RenderCamera render;

 private:
  void smooth_anchors(const CamSkater& sk);
  void follow_heading_step(const CamSkater& sk, bool allow_big_air);
  void follow_place_step(const CamSkater& sk, const CollisionWorld* w, int32_t normal_slerp);
  void collision_step(const CamSkater& sk, const CollisionWorld* w);
  void publish(const CamSkater& sk);
  int32_t speed_lag_update(const CamSkater& sk);
};

// ---- fixed camera points (replay / attract mode) ----
struct CamPoint {
  Vec3i pos;  // whole world units
  int32_t cam_type = 2, cam_param = 2;
};

class CameraPointSelector {
 public:
  std::vector<CamPoint> points;       // up to 70
  std::vector<int32_t> flags;         // per point: low byte zoom weight, bit 0x100 dynamic zoom (copy of the disc table)
  int32_t cur = -1, old = -1, tabu = -1, no_los_ticks = 0;
  uint32_t switch_vblank = 0;
  int32_t saved_fog_near = 6000, saved_fog_far = 8048;
  int32_t fog_near = 6000, fog_far = 8048;
  Viewport viewport;

  void reset() { cur = old = tabu = -1; no_los_ticks = 0; switch_vblank = 0; }
  // One replay playback tick: picks/keeps a camera point and configures the camera for it. Returns true
  // when it switched.
  bool select(Camera& cam, const CamSkater& sk, uint32_t vblank_clock, const CollisionWorld* world, Prng& rng);
};

// ---- view / projection ----
struct ViewMatrices {
  Mat3 render_inverse;  // rows U^T, V^T, N^T
  int16_t view[3][3];   // aspect-scaled
};
ViewMatrices render_view_setup(const RenderCamera& rc, const Viewport& vp);
// World vertex (whole units) -> view-space (vx, vy, vz) and screen (sx, sy); false when behind the camera.
bool project_vertex(const RenderCamera& rc, const Viewport& vp, const ViewMatrices& vm, Vec3i world, Vec3i* view, int32_t* sx, int32_t* sy);

}  // namespace thps::phys
