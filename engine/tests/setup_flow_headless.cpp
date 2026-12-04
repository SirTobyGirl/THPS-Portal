// The first-run setup screen's state machine: what is shown at each step, and how picker / build results move it. No disc, no window.
#include <cstdio>
#include <string>
#include <vector>

#include "setup_flow.h"

static int g_fail = 0;
#define CHECK(c) do { if (!(c)) { ++g_fail; std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

static bool has(const std::vector<std::string>& v, const std::string& needle) {
  for (const auto& l : v) if (l.find(needle) != std::string::npos) return true;
  return false;
}

int main() {
  using thps::SetupFlow;
  using B = SetupFlow::Build;
  {  // the happy path: choose, pick, build, done
    SetupFlow f;
    CHECK(f.step() == SetupFlow::Step::Choose && has(f.lines(), "CHOOSE FILE") && has(f.lines(), ".BIN"));
    f.on_picked(true, "");
    CHECK(f.step() == SetupFlow::Step::Choose);
  }
  {
    SetupFlow f;
    CHECK(f.on_accept() && f.step() == SetupFlow::Step::Picking);
    CHECK(!f.on_accept());
    f.on_picked(true, "");
    CHECK(f.step() == SetupFlow::Step::Building && has(f.lines(), "00:00"));
    f.on_build(B::Building, "", 187);
    CHECK(f.step() == SetupFlow::Step::Building && has(f.lines(), "03:07") && has(f.lines(), "SCREEN ON"));
    CHECK(!f.on_accept());
    f.on_build(B::Done, "", 190);
    CHECK(f.finished() && has(f.lines(), "READY"));
  }
  {  // cancelling the picker goes back; a picker error and a failed build show their text and allow another try
    SetupFlow f;
    f.on_accept(); f.on_picked(false, "");
    CHECK(f.step() == SetupFlow::Step::Choose);
    f.on_accept(); f.on_picked(false, "The file could not be opened.");
    CHECK(f.step() == SetupFlow::Step::Failed && has(f.lines(), "THE FILE COULD NOT BE OPENED") && has(f.lines(), "TRY AGAIN"));
    CHECK(f.on_accept() && f.step() == SetupFlow::Step::Picking);
    f.on_picked(true, "");
    f.on_build(B::Failed, "That is Tony Hawk's Pro Skater 2. Choose the disc image of the first Tony Hawk's Pro Skater (THPS 1).", 12);
    CHECK(f.step() == SetupFlow::Step::Failed && has(f.lines(), "PRO SKATER 2") && f.error().find("THPS 1") != std::string::npos);
    for (const auto& l : f.lines()) CHECK(l.size() <= 42);
    f.on_build(B::Done, "", 20);
    CHECK(f.step() == SetupFlow::Step::Failed);
    CHECK(f.on_accept());
  }
  {  // a disc given on the command line skips the picker
    SetupFlow f;
    f.on_started_without_picker();
    CHECK(f.step() == SetupFlow::Step::Building);
    f.on_build(B::Failed, "", 3);
    CHECK(has(f.lines(), "THE BUILD FAILED"));
  }
  CHECK(SetupFlow::clock(0) == "00:00" && SetupFlow::clock(59) == "00:59" && SetupFlow::clock(600) == "10:00" && SetupFlow::clock(-5) == "00:00");
  CHECK(SetupFlow::wrap("aaa bbb ccc", 7) == (std::vector<std::string>{"aaa bbb", "ccc"}));
  CHECK(SetupFlow::wrap("", 10).empty());
  CHECK(SetupFlow::wrap("averyveryverylongwordwithoutspaces", 10).size() == 1);
  std::printf(g_fail ? "FAILED %d\n" : "setup flow checks passed\n", g_fail);
  return g_fail ? 1 : 0;
}
