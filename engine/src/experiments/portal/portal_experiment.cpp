// THPS + Portals: the in-level Blue / Orange pair as an experiment. F fires an orb along the skater's heading; it sticks to a wall and opens it,
// the second shot places the partner, and the skater (and the chase camera) pass through with their momentum and combo kept. The portals show
// the other side live (offscreen views, clip plane in the level shader). Level-to-level doors are not part of this experiment: they need a
// pool of loaded scenes in the main loop, which the sandbox does not have.
//
// The rules live in portal.{h,cpp} (pure logic, tested headless); drawing lives in portal_render.{h,cpp}; this file is the glue.
#include <SDL3/SDL.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#include "experiments/experiment_hook.h"
#include "experiments/portal/portal.h"
#include "experiments/portal/portal_render.h"
#include "renderer.h"
#include "scene.h"
#include "skate_session.h"

namespace {

using thps::phys::P3;
using thps::phys::PortalId;

constexpr float kNear = 8.0f, kFar = 400000.0f;  // the main loop's projection planes
constexpr int kSparkTicks = 8, kStreakTicks = 5;

P3 ref_point(const thps::SkateSession& s) {
  P3 p = thps::phys::to_p3(s.skater().s.pos);
  p.y += thps::phys::kPortalRefLift;
  return p;
}

P3 heading_p3(const thps::SkateSession& s) {
  const thps::Vec3 h = s.heading();
  return thps::phys::unit({h.x, 0, h.z});
}

// ---- carrying the skater's chase camera through a portal (the skater himself: phys::xf_skater) ----
// The camera's quaternions turn about the vertical with the same sense as the physics yaw: pick the sign of the brad angle by checking that
// quat_from_y(a) carries the skater's front column the way the portal transform does.
int32_t yaw_brads(const thps::phys::Xf& x) { return static_cast<int32_t>(std::lround(std::atan2(x.s, x.c) * 4096.0 / 6.283185307179586)); }

thps::phys::Quat rotate_quat(const thps::phys::Quat& q, const thps::phys::Xf& x) {
  namespace phys = thps::phys;
  const int32_t a = yaw_brads(x);
  const phys::Vec3i want = phys::xf_vec(x, phys::Vec3i{0, 0, 4096});
  int best_sign = 1;
  int64_t best = INT64_MAX;
  for (int sign : {1, -1}) {
    const phys::Vec3i got = phys::quat_to_mat(phys::quat_from_y(sign * a)).col(2);
    const int64_t d = int64_t(got.x - want.x) * (got.x - want.x) + int64_t(got.z - want.z) * (got.z - want.z);
    if (d < best) { best = d; best_sign = sign; }
  }
  return phys::quat_norm(phys::quat_mul_std(phys::quat_from_y(best_sign * a), q));  // the delta applied in world axes, delta first
}

thps::phys::Vec3i whole_point(const thps::phys::Xf& x, thps::phys::Vec3i w) {
  const thps::phys::Vec3i q = thps::phys::xf_point(x, {w.x * 4096, w.y * 4096, w.z * 4096});
  return {static_cast<int32_t>(std::lround(q.x / 4096.0)), static_cast<int32_t>(std::lround(q.y / 4096.0)), static_cast<int32_t>(std::lround(q.z / 4096.0))};
}

void apply_portal(thps::SkateSession& session, const thps::phys::Xf& x) {
  namespace phys = thps::phys;
  phys::xf_skater(session.mutable_skater().s, x);
  phys::Camera& c = session.mutable_camera();
  for (phys::Vec3i* p : {&c.pos, &c.old_pos, &c.tripod_pos, &c.old_tripod_pos, &c.focus_pos, &c.old_focus_pos}) *p = phys::xf_point(x, *p);
  for (phys::Vec3i* v : {&c.vel, &c.real_cam_offset, &c.vfront, &c.old_vfront, &c.vfront_work, &c.active_cam_offset, &c.wallride_saved_offset}) *v = phys::xf_vec(x, *v);
  c.quat = rotate_quat(c.quat, x);
  c.prev_quat = rotate_quat(c.prev_quat, x);
  c.desired_quat = rotate_quat(c.desired_quat, x);
  c.wallride_saved_quat = rotate_quat(c.wallride_saved_quat, x);
  c.stopped_quat = rotate_quat(c.stopped_quat, x);
  c.aim_angles.y = (c.aim_angles.y + yaw_brads(x)) & 0xFFF;
  c.render.pos = whole_point(x, c.render.pos);
  c.render.focus = whole_point(x, c.render.focus);
  c.render.transform = phys::xf_mat3(x, c.render.transform);
  // No floor under the exit (a portal on a wall high above the ground): free fall, not a ground state with nothing to stand on.
  auto& s = session.mutable_skater().s;
  if (s.state == phys::kOnRail || s.state == phys::kWallride) s.state = phys::kInAir;
  phys::Hit h;
  const bool floor = session.world().line(s.pos, s.pos + phys::Vec3i{0, 80 * 4096, 0}, phys::Query::Skater, &h);
  if (!floor && (s.state == phys::kGround || s.state == phys::kStopped)) {
    s.state = phys::kInAir;
    s.air_start_clock = session.skater().sim_clock;
  }
  s.old_state = s.state;
}

class PortalExperiment : public thps::experiments::ExperimentHook {
 public:
  const char* name() const override { return "portal"; }

  bool init(const thps::experiments::Context& c, std::string* err) override {
    if (!c.session) return true;  // a free-fly run has no skater: the experiment sleeps
    if (!renderer_.init(err)) return false;
    ready_ = true;
    // THPS_PORTAL_FIRE=3,33,60 fires at those logic ticks (headless runs and demo captures: the keyboard is not there).
    if (const char* e = std::getenv("THPS_PORTAL_FIRE"))
      for (const char* p = e; *p;) {
        char* end = nullptr;
        const long t = std::strtol(p, &end, 10);
        if (end == p) break;
        if (t >= 0) auto_fire_.push_back(static_cast<uint64_t>(t));
        p = *end == ',' ? end + 1 : end;
      }
    c.renderer->set_post_scene([this](const thps::Mat4& vp) { renderer_.draw_quads(set_, kScene, cam_, vp, w_, h_); });
    return true;
  }

  void fixed_tick(const thps::experiments::Context& c, thps::phys::Input&) override {
    if (!ready_) return;
    prev_ = ref_point(*c.session);
    if (std::find(auto_fire_.begin(), auto_fire_.end(), c.tick) != auto_fire_.end()) fire_request_ = true;
    // Fire: F on the keyboard, the right trigger (R2) on a gamepad, a tap on Android (touch is mapped to the left mouse button). Edge detected:
    // one orb per press.
    const bool* keys = SDL_GetKeyboardState(nullptr);
    bool f = keys && keys[SDL_SCANCODE_F];
    if (pad_ && !SDL_GamepadConnected(pad_)) { SDL_CloseGamepad(pad_); pad_ = nullptr; }
    if (!pad_ && c.tick % 30 == 0) {
      int n = 0;
      SDL_JoystickID* ids = SDL_GetGamepads(&n);
      if (ids && n > 0) pad_ = SDL_OpenGamepad(ids[0]);  // the same pad the main loop uses: SDL shares one handle
      SDL_free(ids);
    }
    if (pad_ && SDL_GetGamepadAxis(pad_, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER) > 8000) f = true;
#if defined(__ANDROID__)
    if (SDL_GetMouseState(nullptr, nullptr) & SDL_BUTTON_LMASK) f = true;
#endif
    if (f && !f_down_) fire_ = true;
    f_down_ = f;
  }

  void after_tick(const thps::experiments::Context& c) override {
    if (!ready_) return;
    thps::SkateSession& s = *c.session;
    set_.next_tick();
    P3 from{};
    if (fire_ || fire_request_) {
      from = ref_point(s) + heading_p3(s) * 24.0;
      set_.fire(kScene, from, heading_p3(s));
    }
    fire_ = fire_request_ = false;
    set_.step_orb(kScene, s.world());  // hitscan: the shot is resolved in this tick
    bool placed = false;
    for (const thps::phys::PortalEvent& e : set_.events) {
      if (e.kind == thps::phys::PortalEvent::Placed || e.kind == thps::phys::PortalEvent::Fizzled) streaks_.push_back({from, e.where, e.id, kStreakTicks});
      if (e.kind == thps::phys::PortalEvent::Fizzled) add_sparks(e.id, e.where);
      if (e.kind == thps::phys::PortalEvent::Placed) placed = true;
      if (e.kind == thps::phys::PortalEvent::Placed) std::printf("portal: %s placed at (%.0f %.0f %.0f)\n", thps::phys::portal_name(e.id), e.where.x, e.where.y, e.where.z);
      else if (e.kind == thps::phys::PortalEvent::Fizzled) std::printf("portal: %s orb fizzled (%s)\n", thps::phys::portal_name(e.id), e.why);
    }
    set_.events.clear();
    if (placed) s.mutable_world().set_apertures(set_.apertures(kScene));
    for (Spark& sp : streaks_) --sp.ttl;
    std::erase_if(streaks_, [](const Spark& sp) { return sp.ttl <= 0; });
    thps::phys::Crossing cx;
    if (set_.find_crossing(kScene, prev_, ref_point(s), &cx)) cross(s, cx);
  }

  void render_overlay(const thps::experiments::Context& c, std::vector<std::string>& lines) override {
    if (!ready_) return;
    lines.push_back("PORTALS: F / PAD R2 / TAP FIRES");
    lines.push_back("  ORANGE FIRST, THEN BLUE");
    lines.push_back(std::string("  BLUE ") + (set_.get(PortalId::Blue).live ? "OPEN" : "-") + "  ORANGE " + (set_.get(PortalId::Orange).live ? "OPEN" : "-") + "  CROSSINGS " + std::to_string(crossings_));
    w_ = c.viewport_w;
    h_ = c.viewport_h;
    cam_ = c.session->camera_view();
    // The offscreen views of every visible linked portal, before the main pass (the bound framebuffer and viewport are restored).
    const thps::Mat4 proj = thps::perspective(cam_.vfov, static_cast<float>(w_) / static_cast<float>(h_), kNear, kFar);
    const ThpsLevelInfo& li = c.scene->level();
    renderer_.render_views(set_, kScene, cam_, proj, w_, h_, [&](int, thps::PortalRenderer::SceneView* out) {
      out->gpu = c.renderer;
      if (li.has_start && li.sky_color != 0xFFFFFFFFu) {  // the level's sky colour, as the main pass clears with
        out->clear[0] = static_cast<float>((li.sky_color >> 16) & 0xFF) / 255.0f;
        out->clear[1] = static_cast<float>((li.sky_color >> 8) & 0xFF) / 255.0f;
        out->clear[2] = static_cast<float>(li.sky_color & 0xFF) / 255.0f;
      }
      return true;
    });
    // The orb's streak and the fizzle sparks join the particles the main loop already set.
    std::vector<thps::FxLine> fx = c.session->fx_lines();
    for (const Spark& sp : streaks_) {
      thps::FxLine l;
      l.a = {static_cast<float>(sp.a.x), static_cast<float>(sp.a.y), static_cast<float>(sp.a.z)};
      l.b = {static_cast<float>(sp.b.x), static_cast<float>(sp.b.y), static_cast<float>(sp.b.z)};
      thps::phys::portal_rgb(sp.color, l.rgb);
      l.width = 1.6f;
      fx.push_back(l);
    }
    c.renderer->set_fx(std::move(fx));
  }

  void shutdown() override {
    if (pad_) SDL_CloseGamepad(pad_);
    pad_ = nullptr;
    renderer_.release();
    ready_ = false;
  }

 private:
  static constexpr int kScene = 0;  // the one scene of a sandbox run
  struct Spark { P3 a, b; PortalId color; int ttl; };

  void cross(thps::SkateSession& s, const thps::phys::Crossing& cx) {
    const int32_t speed_before = thps::phys::vec_speed(s.skater().s.vel) >> 12;
    apply_portal(s, cx.xf);
    // Out of the exit plane along its normal (the swept test fires with the skater up to a tick past the entry plane).
    auto& st = s.mutable_skater().s;
    const P3 p = thps::phys::to_p3(st.pos);
    const double side = cx.exit_portal.side(p);
    if (side < thps::phys::kExitEpsilon) {
      st.pos = thps::phys::from_p3(p + cx.exit_portal.normal * (thps::phys::kExitEpsilon - side));
      st.old_pos = st.prev_old_pos = st.pos;
    }
    set_.orb.live = false;
    set_.commit_crossing();
    ++crossings_;
    s.mutable_world().set_apertures(set_.apertures(kScene));
    std::printf("portal: crossed %s (speed %d -> %d u/t)\n", thps::phys::portal_name(cx.entry_id), speed_before, thps::phys::vec_speed(st.vel) >> 12);
  }

  void add_sparks(PortalId color, P3 at) {
    auto rnd = [&]() { rng_ = rng_ * 1664525u + 1013904223u; return static_cast<double>((rng_ >> 8) & 0xFFFF) / 65535.0 * 2.0 - 1.0; };
    for (int i = 0; i < 14; ++i) {
      const P3 d = thps::phys::unit({rnd(), rnd() * 0.8 + 0.2, rnd()});
      streaks_.push_back({at, at + d * (14.0 + 18.0 * std::fabs(rnd())), color, kSparkTicks});
    }
  }

  thps::phys::PortalSet set_;
  thps::PortalRenderer renderer_;
  thps::CamView cam_;
  int w_ = 1, h_ = 1;
  bool ready_ = false, f_down_ = false, fire_ = false, fire_request_ = false;
  P3 prev_;
  std::vector<Spark> streaks_;
  uint32_t rng_ = 12345;
  std::vector<uint64_t> auto_fire_;
  SDL_Gamepad* pad_ = nullptr;
  int crossings_ = 0;
};

THPS_REGISTER_EXPERIMENT(PortalExperiment)

}  // namespace
