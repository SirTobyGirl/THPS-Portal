// GLES 3.0 portal rendering (experimental, ADR-085). A pool of four half-resolution offscreen targets (colour + depth), one per
// visible portal of the active scene: each is filled by drawing the *partner's* scene from the camera moved through the pair
// (M = T_B R180 T_A^-1), clipped behind the exit portal by the level shader's `u_clip_plane` discard (never the clip-distance built-ins).
// The main pass then draws each portal as an elliptical quad that samples its target in screen space, with a glowing rim.
// Recursion is one level deep: inside a portal view other portals are solid glowing ovals, never nested targets.
#pragma once
#include <GLES3/gl3.h>

#include <functional>
#include <string>
#include <vector>

#include "camera_view.h"
#include "vmath.h"
#include "experiments/portal/portal.h"
#include "renderer.h"

namespace thps {

class PortalRenderer {
 public:
  static constexpr int kMaxViews = 5;  // two player portals and the level's three doors
  ~PortalRenderer() { release(); }
  struct SceneView {
    Renderer* gpu = nullptr;
    float clear[3] = {0.02f, 0.03f, 0.06f};
    RenderSettings settings;
  };
  using Lookup = std::function<bool(int scene_id, SceneView* out)>;

  bool init(std::string* err);
  void release();
  // Fills one target per visible, linked portal of `active_scene` (before the main pass; restores the bound framebuffer and
  // viewport). `proj` is the main projection. Returns how many views were rendered.
  int render_views(const phys::PortalSet& ps, int active_scene, const CamView& cam, const Mat4& proj, int vp_w, int vp_h, const Lookup& look);
  // The main pass: portal quads (sampling the targets), unlinked portals as solid ovals, the orb. Call from the renderer's
  // post-scene hook so they sit after the level and before the HUD.
  void draw_quads(const phys::PortalSet& ps, int active_scene, const CamView& cam, const Mat4& view_proj, int vp_w, int vp_h);

  // Inspection (tests): which portals got a view in the last render_views, and the recess used for the last quad.
  const std::vector<phys::PortalId>& visible() const { return visible_ids_; }
  const std::vector<int>& visible_uids() const { return visible_uids_; }
  static float recess_for(const phys::Portal& p, double camera_side);
  bool targets_complete() const;
  // The bitmap label texture of a door's destination text (cached per string); 0 when text rendering is unavailable.
  GLuint label_texture(const std::string& text, int* w, int* h);

 private:
  struct Target { GLuint fbo = 0, color = 0, depth = 0; int w = 0, h = 0; };
  bool ensure_target(Target& t, int w, int h);
  void draw_oval(const Mat4& mvp, phys::P3 center, phys::P3 ax, phys::P3 ay, const float rgb[3], int mode, GLuint tex, int vp_w, int vp_h);
  void draw_solid_set(const phys::PortalSet& ps, int scene_id, int exclude, const Mat4& mvp, const CamView& cam, int vp_w, int vp_h);
  GLuint program_ = 0, vao_ = 0;
  GLint u_mvp_ = -1, u_center_ = -1, u_ax_ = -1, u_ay_ = -1, u_tex_ = -1, u_vp_ = -1, u_color_ = -1, u_mode_ = -1;
  Target targets_[kMaxViews];
  std::vector<int> slot_of_;  // per portal uid: the target holding its view, or -1
  std::vector<phys::PortalId> visible_ids_;
  std::vector<int> visible_uids_;
  struct Label { std::string text; GLuint tex = 0; int w = 0, h = 0; };
  std::vector<Label> labels_;
  void draw_labels(const phys::PortalSet& ps, int scene_id, int exclude, const Mat4& mvp, const CamView& cam, int vp_w, int vp_h);
  static bool in_frustum(const phys::Portal& p, const CamView& cam, const Mat4& proj);
};

}  // namespace thps
