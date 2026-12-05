#include "menu_flow.h"

#include <algorithm>
#include <cctype>

namespace thps {

namespace {
std::string upper(std::string s) {
  for (char& c : s) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
  return s;
}
}  // namespace

MenuFlow::MenuFlow(std::vector<LevelEntry> levels, bool in_game, std::string current, bool open_on_levels)
    : levels_(std::move(levels)), in_game_(in_game), current_(std::move(current)) {
  screen_ = in_game_ ? Screen::Pause : Screen::Main;
  if (open_on_levels) {
    saved_cursor_ = in_game_ ? 2 : 0;  // Back returns to the PLAY / CHANGE LEVEL item
    enter(Screen::Levels);
  }
}

std::vector<std::string> MenuFlow::items() const {
  if (in_game_) return {"RESUME", "RESTART", "CHANGE LEVEL", "HOW TO PLAY", "MAIN MENU", "QUIT"};
  return {"PLAY", "HOW TO PLAY", "QUIT"};
}

void MenuFlow::enter(Screen s) {
  if (s == Screen::Levels) {
    // The cursor starts on the level being played, else on the first one.
    cursor_ = 0;
    for (size_t i = 0; i < levels_.size(); ++i)
      if (levels_[i].stem == current_) cursor_ = static_cast<int>(i);
    top_ = std::max(0, std::min(cursor_ - kVisibleLevels / 2, static_cast<int>(levels_.size()) - kVisibleLevels));
  }
  screen_ = s;
}

MenuFlow::Result MenuFlow::handle(MenuNav n) {
  Result r;
  const Screen home = in_game_ ? Screen::Pause : Screen::Main;
  if (n == MenuNav::None) return r;
  if (n == MenuNav::Start) {  // the pad's Start button closes the pause menu
    if (in_game_ && screen_ == Screen::Pause) r.kind = Result::Resume;
    return r;
  }
  switch (screen_) {
    case Screen::Main:
    case Screen::Pause: {
      const int count = static_cast<int>(items().size());
      if (n == MenuNav::Up) cursor_ = (cursor_ + count - 1) % count;
      else if (n == MenuNav::Down) cursor_ = (cursor_ + 1) % count;
      else if (n == MenuNav::Back) {
        if (in_game_) r.kind = Result::Resume;
      } else if (n == MenuNav::Accept) {
        const std::string item = items()[static_cast<size_t>(cursor_)];
        saved_cursor_ = cursor_;
        if (item == "PLAY" || item == "CHANGE LEVEL") enter(Screen::Levels);
        else if (item == "HOW TO PLAY") enter(Screen::Help);
        else if (item == "RESUME") r.kind = Result::Resume;
        else if (item == "RESTART") r.kind = Result::Restart;
        else if (item == "MAIN MENU") r.kind = Result::MainMenu;
        else if (item == "QUIT") r.kind = Result::Quit;
      }
      break;
    }
    case Screen::Levels: {
      const int count = static_cast<int>(levels_.size());
      if (n == MenuNav::Back) { screen_ = home; cursor_ = saved_cursor_; break; }
      if (count == 0) break;
      if (n == MenuNav::Up) cursor_ = (cursor_ + count - 1) % count;
      else if (n == MenuNav::Down) cursor_ = (cursor_ + 1) % count;
      else if (n == MenuNav::Accept) {
        r.kind = Result::Play;
        r.level = levels_[static_cast<size_t>(cursor_)].stem;
        break;
      }
      if (cursor_ < top_) top_ = cursor_;
      if (cursor_ >= top_ + kVisibleLevels) top_ = cursor_ - kVisibleLevels + 1;
      if (cursor_ == count - 1 && n == MenuNav::Up) top_ = std::max(0, count - kVisibleLevels);  // wrapped to the end
      if (cursor_ == 0 && n == MenuNav::Down) top_ = 0;                                          // wrapped to the start
      break;
    }
    case Screen::Help:
      if (n == MenuNav::Back || n == MenuNav::Accept) { screen_ = home; cursor_ = saved_cursor_; }
      break;
  }
  return r;
}

std::vector<std::string> MenuFlow::lines() const {
  std::vector<std::string> v;
  switch (screen_) {
    case Screen::Main:
    case Screen::Pause: {
      v = {in_game_ ? "PAUSED" : "THPS-PORTAL", ""};
      const auto it = items();
      for (size_t i = 0; i < it.size(); ++i) v.push_back(std::string(static_cast<int>(i) == cursor_ ? "> " : "  ") + it[i]);
      v.push_back("");
      v.push_back("UP/DOWN CHOOSE  ENTER / A SELECT");
      if (in_game_) v.push_back("ESC / START: RESUME");
      break;
    }
    case Screen::Levels: {
      v = {"CHOOSE A LEVEL", ""};
      const int count = static_cast<int>(levels_.size());
      if (count == 0) v.push_back("NO LEVELS IN THIS PACKAGE");
      v.push_back(top_ > 0 ? "      ^ MORE ^" : "");
      for (int i = top_; i < std::min(count, top_ + kVisibleLevels); ++i) {
        const LevelEntry& l = levels_[static_cast<size_t>(i)];
        std::string row = std::string(i == cursor_ ? "> " : "  ") + upper(l.display);
        if (l.stem == current_ && in_game_) row += "  (PLAYING)";
        v.push_back(row);
      }
      v.push_back(top_ + kVisibleLevels < count ? "      v MORE v" : "");
      v.push_back("");
      v.push_back("ENTER / A: PLAY   ESC / B: BACK");
      break;
    }
    case Screen::Help:
      v = {"HOW TO PLAY",
           "",
           "ARROWS / WASD   STEER",
           "SPACE / ENTER   OLLIE (HOLD, RELEASE)",
           "Z GRIND   X FLIP   C GRAB",
           "Q / E   SPIN",
           "F   FIRE A PORTAL (ORANGE, THEN BLUE)",
           "R   RESTART    TAB   CAMERA",
           "ESC   MENU",
           "",
           "GAMEPAD: CROSS OLLIE  SQUARE FLIP",
           "CIRCLE GRAB  TRIANGLE GRIND",
           "L1 / R1 SPIN   R2 FIRES A PORTAL",
           "START   MENU",
           "",
           "PORTALS STICK TO FLAT WALLS ONLY.",
           "",
           "ENTER / A / ESC: BACK"};
      break;
  }
  return v;
}

}  // namespace thps
