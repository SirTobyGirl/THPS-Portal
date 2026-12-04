#include "setup_flow.h"

#include <cstdio>

namespace thps {

bool SetupFlow::on_accept() {
  if (step_ != Step::Choose && step_ != Step::Failed) return false;
  step_ = Step::Picking;
  error_.clear();
  return true;
}

void SetupFlow::on_picked(bool uri_ok, const std::string& error) {
  if (step_ != Step::Picking) return;
  if (uri_ok) {
    step_ = Step::Building;
    elapsed_ = 0;
  } else if (error.empty()) {
    step_ = Step::Choose;  // cancelled
  } else {
    step_ = Step::Failed;
    error_ = error;
  }
}

void SetupFlow::on_build(Build state, const std::string& text, int elapsed_seconds) {
  if (step_ != Step::Building) return;
  elapsed_ = elapsed_seconds;
  if (state == Build::Done) {
    step_ = Step::Done;
  } else if (state == Build::Failed) {
    step_ = Step::Failed;
    error_ = text.empty() ? "The build failed." : text;
  }
}

std::string SetupFlow::clock(int seconds) {
  if (seconds < 0) seconds = 0;
  char b[32];
  std::snprintf(b, sizeof b, "%02d:%02d", seconds / 60, seconds % 60);
  return b;
}

std::vector<std::string> SetupFlow::wrap(const std::string& text, size_t columns) {
  std::vector<std::string> out;
  std::string line;
  size_t at = 0;
  while (at <= text.size()) {
    size_t sp = text.find(' ', at);
    if (sp == std::string::npos) sp = text.size();
    const std::string word = text.substr(at, sp - at);
    if (!line.empty() && line.size() + 1 + word.size() > columns) { out.push_back(line); line.clear(); }
    if (!word.empty()) line += (line.empty() ? "" : " ") + word;
    at = sp + 1;
  }
  if (!line.empty()) out.push_back(line);
  return out;
}

std::vector<std::string> SetupFlow::lines() const {
  std::vector<std::string> v;
  switch (step_) {
    case Step::Choose:
      v = {"THPS-PORTAL", "", "BUILD THE GAME FROM YOUR OWN DISC", "", "CHOOSE THE DISC IMAGE OF TONY HAWK'S PRO", "SKATER (THE FIRST ONE): THE .BIN FILE.", "IT STAYS ON YOUR DEVICE.", "", "A / TAP / ENTER: CHOOSE FILE"};
      break;
    case Step::Picking:
      v = {"THPS-PORTAL", "", "CHOOSING A FILE..."};
      break;
    case Step::Building:
      v = {"BUILDING THE GAME", "", "READING YOUR DISC...  " + clock(elapsed_), "", "THIS TAKES A FEW MINUTES.", "PLEASE KEEP THE SCREEN ON."};
      break;
    case Step::Done:
      v = {"READY", "", "STARTING THE GAME..."};
      break;
    case Step::Failed: {
      v = {"COULD NOT BUILD THE GAME", ""};
      std::string up = error_;
      for (char& c : up) if (c >= 'a' && c <= 'z') c = static_cast<char>(c - 'a' + 'A');
      for (const std::string& l : wrap(up, 40)) v.push_back(l);
      v.push_back("");
      v.push_back("A / TAP / ENTER: TRY AGAIN");
      break;
    }
  }
  return v;
}

}  // namespace thps
