// The start menu and the in-game pause menu as a state machine (no SDL, no GL): what is on screen and what a press does. The glue that reads the
// keyboard, gamepad and touch and draws the text is in menu_screen.cpp and main.cpp, so every transition is tested headless.
#pragma once
#include <string>
#include <vector>

namespace thps {

struct LevelEntry {
  std::string stem;     // the level's file stem, e.g. "skware": what --level takes
  std::string display;  // its name from the disc's own tables ("Warehouse"), or the stem when the disc has none
};

enum class MenuNav { None, Up, Down, Accept, Back, Start };

class MenuFlow {
 public:
  enum class Screen { Main, Levels, Help, Pause };

  struct Result {
    enum Kind { None, Play, Resume, Restart, MainMenu, Quit } kind = None;
    std::string level;  // Play: the chosen level's stem
  };

  // `in_game`: the pause menu (Resume, Restart, Change Level ...) instead of the start menu. `current` marks the level being played.
  MenuFlow(std::vector<LevelEntry> levels, bool in_game, std::string current = {}, bool open_on_levels = false);

  Result handle(MenuNav n);
  Screen screen() const { return screen_; }
  int cursor() const { return cursor_; }
  // Text of the current screen, one entry per line.
  std::vector<std::string> lines() const;

  static constexpr int kVisibleLevels = 9;

 private:
  std::vector<std::string> items() const;  // the item labels of the Main / Pause screens
  void enter(Screen s);
  std::vector<LevelEntry> levels_;
  bool in_game_;
  std::string current_;
  Screen screen_ = Screen::Main;
  int cursor_ = 0;
  int top_ = 0;  // first visible level row
  int saved_cursor_ = 0;
};

}  // namespace thps
