// The experiment hook wiring (no disc, no GL): registration, the `--experiment` filter, and the order of init / fixed_tick / render_overlay / shutdown.
#include <cstdio>
#include <string>
#include <vector>

#include "experiments/experiment_hook.h"

static int g_fail = 0;
#define CHECK(c) do { if (!(c)) { ++g_fail; std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

static std::vector<std::string> g_log;

namespace {
class Alpha : public thps::experiments::ExperimentHook {
 public:
  const char* name() const override { return "alpha"; }
  bool init(const thps::experiments::Context&, std::string*) override { g_log.push_back("alpha.init"); return true; }
  void fixed_tick(const thps::experiments::Context& c, thps::phys::Input& in) override { g_log.push_back("alpha.tick"); in.ollie = true; (void)c; }
  void after_tick(const thps::experiments::Context&) override { g_log.push_back("alpha.after"); }
  void render_overlay(const thps::experiments::Context&, std::vector<std::string>& lines) override { lines.push_back("ALPHA"); }
  void shutdown() override { g_log.push_back("alpha.shutdown"); }
};
class Beta : public thps::experiments::ExperimentHook {
 public:
  const char* name() const override { return "beta"; }
  bool init(const thps::experiments::Context&, std::string* err) override { if (err) *err = "no luck"; return false; }
  void shutdown() override { g_log.push_back("beta.shutdown"); }
};
THPS_REGISTER_EXPERIMENT(Alpha)
THPS_REGISTER_EXPERIMENT(Beta)
}  // namespace

int main() {
  using namespace thps::experiments;
  CHECK(Host::registered_names() == (std::vector<std::string>{"alpha", "beta"}));

  Context ctx;
  {  // only "alpha": runs in order, edits the input, adds overlay lines
    Host h;
    h.create({"alpha"});
    CHECK(h.size() == 1);
    std::string err;
    CHECK(h.init(ctx, &err));
    thps::phys::Input in;
    h.fixed_tick(ctx, in);
    h.after_tick(ctx);
    CHECK(in.ollie);
    CHECK(h.render_overlay(ctx) == std::vector<std::string>{"ALPHA"});
    h.shutdown();
    CHECK(g_log == (std::vector<std::string>{"alpha.init", "alpha.tick", "alpha.after", "alpha.shutdown"}));
  }
  {  // all of them: beta's init failure is reported with its name and stops the run
    Host h;
    h.create();
    CHECK(h.size() == 2);
    std::string err;
    CHECK(!h.init(ctx, &err));
    CHECK(err == "experiment 'beta': no luck");
    h.shutdown();
  }
  {  // nothing registered by name: every call is a no-op
    Host h;
    h.create({"nope"});
    CHECK(h.size() == 0);
    thps::phys::Input in;
    h.fixed_tick(ctx, in);
    CHECK(!in.ollie && h.render_overlay(ctx).empty());
  }
  std::printf(g_fail ? "FAILED %d\n" : "experiment hook checks passed\n", g_fail);
  return g_fail ? 1 : 0;
}
