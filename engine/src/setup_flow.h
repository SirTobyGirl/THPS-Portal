// The first-run setup screen's state machine (no SDL, no GL, no FFI): choose a disc image, build the game from it, show progress and errors.
// The glue that opens the file picker and runs the build is in setup_screen.cpp; this part only decides what is on screen, so it is tested headless.
#pragma once
#include <string>
#include <vector>

namespace thps {

class SetupFlow {
 public:
  enum class Step { Choose, Picking, Building, Done, Failed };
  enum class Build { Idle, Building, Done, Failed };  // what the build job reports (mirrors ThpsBuildStatus)

  Step step() const { return step_; }
  bool finished() const { return step_ == Step::Done; }

  // The player pressed A / tapped / pressed Enter. True: open the file picker now (from Choose, or Failed = try again).
  bool on_accept();
  // The picker came back. `uri_ok` = a file was chosen and the build was started; false with an empty `error` = cancelled (back to Choose);
  // false with a message = the file could not be opened or the build could not start.
  void on_picked(bool uri_ok, const std::string& error);
  // Without a picker (a disc given on the command line): the build was started directly.
  void on_started_without_picker() { step_ = Step::Building; elapsed_ = 0; }
  // Each frame while building: the job's state, its failure text, and the seconds since it started.
  void on_build(Build state, const std::string& text, int elapsed_seconds);

  // Text of the current screen, one entry per line (wrapped to 40 columns).
  std::vector<std::string> lines() const;
  const std::string& error() const { return error_; }

  static std::string clock(int seconds);  // "03:07"
  static std::vector<std::string> wrap(const std::string& text, size_t columns);

 private:
  Step step_ = Step::Choose;
  std::string error_;
  int elapsed_ = 0;
};

}  // namespace thps
