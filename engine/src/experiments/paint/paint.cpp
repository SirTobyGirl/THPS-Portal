// THPS-Paint, skeleton: registers the experiment, lays dabs along the skater's path on every fixed tick, draws the strokes as a coloured
// ribbon and shows how many dabs there are. See BRIEF.md for what is left. The ribbon is drawn without touching core files: the renderer's
// FxLine prisms (the same ones the particles use) are merged with the session's own and handed to Renderer::set_fx from render_overlay,
// which runs after the main loop set them and before the frame is drawn.
#include <cmath>
#include <string>
#include <vector>

#include "experiments/experiment_hook.h"
#include "experiments/paint/paint_trail.h"
#include "renderer.h"
#include "skate_session.h"

namespace {

class PaintExperiment : public thps::experiments::ExperimentHook {
 public:
  const char* name() const override { return "paint"; }

  void fixed_tick(const thps::experiments::Context& c, thps::phys::Input&) override {
    if (!c.session) return;  // a free-fly run (no --skate) has no skater
    const thps::Vec3 p = c.session->position();
    if (!trail_.dabs().empty()) {  // a respawn (R) teleports the skater: lift the brush instead of drawing a ribbon across the level
      const auto& l = trail_.dabs().back();
      const float dx = p.x - l.x, dy = p.y - l.y, dz = p.z - l.z;
      if (dx * dx + dy * dy + dz * dz > kTeleport * kTeleport) trail_.add(p.x, p.y, p.z, static_cast<uint32_t>(c.tick), false);
    }
    trail_.add(p.x, p.y, p.z, static_cast<uint32_t>(c.tick), true);
  }

  void render_overlay(const thps::experiments::Context& c, std::vector<std::string>& lines) override {
    lines.push_back("PAINT: " + std::to_string(trail_.size()) + " dabs");
    if (!c.session || !c.renderer) return;
    std::vector<thps::FxLine> fx = c.session->fx_lines();  // the particles the main loop already set: keep them
    const auto& d = trail_.dabs();
    for (size_t i = 1; i < d.size(); ++i) {
      if (d[i].stroke != d[i - 1].stroke) continue;
      thps::FxLine f;
      f.a = {d[i - 1].x, d[i - 1].y + kLift, d[i - 1].z};
      f.b = {d[i].x, d[i].y + kLift, d[i].z};
      for (int k = 0; k < 3; ++k) f.rgb[k] = thps::experiments::paint::kPalette[d[i].color][k] / 255.0f;
      f.width = kWidth;
      fx.push_back(f);
    }
    c.renderer->set_fx(std::move(fx));
  }

  void shutdown() override { trail_.clear(); }

 private:
  static constexpr float kTeleport = 400.0f;  // world units between two ticks that can only be a respawn
  static constexpr float kLift = 2.0f;        // the ribbon floats just above the ground so it does not z-fight with it
  static constexpr float kWidth = 3.0f;
  thps::experiments::paint::PaintTrail trail_;
};

THPS_REGISTER_EXPERIMENT(PaintExperiment)

}  // namespace
