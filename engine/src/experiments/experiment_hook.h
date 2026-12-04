// Experiment hooks: the one extension point for forks of this sandbox.
//
// Make a folder src/experiments/<name>/, put a .cpp in it that derives from ExperimentHook and registers it with THPS_REGISTER_EXPERIMENT.
// CMake compiles every src/experiments/<name>/*.cpp into the viewer (and every <name>/tests/*_headless.cpp into a ctest), and the main loop
// calls the hooks, so no core engine file has to change:
//
//   // src/experiments/low_gravity/low_gravity.cpp
//   #include "experiments/experiment_hook.h"
//   namespace {
//   class LowGravity : public thps::experiments::ExperimentHook {
//    public:
//     const char* name() const override { return "low_gravity"; }
//     void fixed_tick(const thps::experiments::Context& c, thps::phys::Input&) override { /* c.session->mutable_skater() ... */ }
//     void render_overlay(const thps::experiments::Context& c, std::vector<std::string>& lines) override { lines.push_back("LOW GRAVITY"); }
//   };
//   THPS_REGISTER_EXPERIMENT(LowGravity)
//   }
//
// (after_tick was added for the portal experiment; hooks that do not need it ignore it.)
// Order of calls: init (once, after the level and skater are loaded), then per 30 Hz logic tick fixed_tick (before the skater steps;
// `input` may be edited) and after_tick (after he stepped), per rendered frame render_overlay (lines go to the top-right text panel; the Renderer is in the context for
// anything fancier), and shutdown (once, on the way out). All hooks run in registration order; `--experiment NAME` (repeatable) enables
// only the named ones, `--list-experiments` prints what is registered. Hooks must stay deterministic if a fork wants replays to match.
#pragma once
#include <algorithm>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "physics/skater.h"

namespace thps {
class Package;
class Renderer;
class Scene;
class SkateSession;
}  // namespace thps

namespace thps::experiments {

// What a hook can see and touch. Pointers are valid from init() until shutdown().
struct Context {
  SkateSession* session = nullptr;
  Renderer* renderer = nullptr;
  const Package* package = nullptr;
  const Scene* scene = nullptr;
  int viewport_w = 0, viewport_h = 0;
  uint64_t tick = 0;  // fixed ticks since the run started (not reset by R / respawn)
};

class ExperimentHook {
 public:
  virtual ~ExperimentHook() = default;
  virtual const char* name() const = 0;
  virtual bool init(const Context&, std::string* /*err*/) { return true; }  // false: the viewer reports the error and exits
  virtual void fixed_tick(const Context&, phys::Input&) {}
  // Once per logic tick, after the skater stepped (and after the main loop updated animation): the place to react to where he ended up.
  virtual void after_tick(const Context&) {}
  virtual void render_overlay(const Context&, std::vector<std::string>& /*lines*/) {}
  virtual void shutdown() {}
};

using Factory = std::function<std::unique_ptr<ExperimentHook>()>;

inline std::vector<Factory>& registry() {
  static std::vector<Factory> r;
  return r;
}

struct Registrar {
  explicit Registrar(Factory f) { registry().push_back(std::move(f)); }
};

#define THPS_REGISTER_EXPERIMENT(Type) \
  static const ::thps::experiments::Registrar thps_experiment_registrar_##Type{[] { return std::unique_ptr<::thps::experiments::ExperimentHook>(new Type()); }};

// Owns the hooks of one run and drives them from the main loop. With no experiments registered every call does nothing.
class Host {
 public:
  // Instantiates the registered hooks; `only` (when not empty) keeps the ones with those names.
  void create(const std::vector<std::string>& only = {}) {
    for (const Factory& f : registry()) {
      std::unique_ptr<ExperimentHook> h = f();
      if (!only.empty() && std::find(only.begin(), only.end(), std::string(h->name())) == only.end()) continue;
      hooks_.push_back(std::move(h));
    }
  }
  bool init(const Context& c, std::string* err) {
    for (auto& h : hooks_) {
      std::string e;
      if (!h->init(c, &e)) {
        if (err) *err = std::string("experiment '") + h->name() + "': " + e;
        return false;
      }
    }
    return true;
  }
  void fixed_tick(const Context& c, phys::Input& in) { for (auto& h : hooks_) h->fixed_tick(c, in); }
  void after_tick(const Context& c) { for (auto& h : hooks_) h->after_tick(c); }
  std::vector<std::string> render_overlay(const Context& c) {
    std::vector<std::string> lines;
    for (auto& h : hooks_) h->render_overlay(c, lines);
    return lines;
  }
  void shutdown() {
    for (auto it = hooks_.rbegin(); it != hooks_.rend(); ++it) (*it)->shutdown();
    hooks_.clear();
  }
  size_t size() const { return hooks_.size(); }
  static std::vector<std::string> registered_names() {
    std::vector<std::string> n;
    for (const Factory& f : registry()) n.push_back(f()->name());
    return n;
  }

 private:
  std::vector<std::unique_ptr<ExperimentHook>> hooks_;
};

}  // namespace thps::experiments
