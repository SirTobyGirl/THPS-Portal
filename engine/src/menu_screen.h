// The start menu screen and the input mapping shared with the in-game pause menu. Draws with the renderer's text panels.
#pragma once
#include <SDL3/SDL.h>

#include <string>
#include <vector>

#include "gl_context.h"
#include "menu_flow.h"

namespace thps {

// Keyboard, gamepad and touch to a menu navigation step. Keys: arrows / WASD, Enter / Space accept, Esc / Backspace / Android Back = Back. Pad: d-pad, left
// stick (edge), South = accept, East = back, Start = Start. Touch / mouse click: the top third of the window is Up, the bottom third Down, the middle Accept.
// `w` / `h` are the window size in pixels; `stick_armed` keeps a held stick from repeating (the caller owns it per menu).
MenuNav menu_nav_from_event(const SDL_Event& e, int w, int h, bool* stick_armed);

// Scripted menu input for tests and demos (`--menu-keys up,down,accept,back,start`): one step per frame in whichever menu is showing. While a script is
// set, every change of the menu text is also printed as `menu: <line>` lines.
struct MenuScript {
  std::vector<MenuNav> keys;
  size_t at = 0;
  bool done() const { return at >= keys.size(); }
};
extern MenuScript* g_menu_script;
std::vector<MenuNav> parse_menu_keys(const std::string& csv);
void log_menu_lines(const std::vector<std::string>& lines);  // prints them when a script is set

struct StartChoice {
  bool play = false;  // false: the player quit (or closed the window)
  std::string level;
};

// Runs the start menu until a level is chosen or the player quits. `open_on_levels` starts on the level list (after "Change level").
StartChoice run_start_menu(GlWindow& win, const std::vector<LevelEntry>& levels, bool open_on_levels, const std::string& current, int max_frames = -1);

}  // namespace thps
