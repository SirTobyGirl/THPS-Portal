#include "menu_screen.h"

#include <cmath>
#include <cstdio>

#include "renderer.h"

namespace thps {

MenuScript* g_menu_script = nullptr;

std::vector<MenuNav> parse_menu_keys(const std::string& csv) {
  std::vector<MenuNav> v;
  for (size_t at = 0; at <= csv.size();) {
    size_t c = csv.find(',', at);
    if (c == std::string::npos) c = csv.size();
    const std::string t = csv.substr(at, c - at);
    if (t == "up") v.push_back(MenuNav::Up);
    else if (t == "down") v.push_back(MenuNav::Down);
    else if (t == "accept") v.push_back(MenuNav::Accept);
    else if (t == "back") v.push_back(MenuNav::Back);
    else if (t == "start") v.push_back(MenuNav::Start);
    at = c + 1;
  }
  return v;
}

void log_menu_lines(const std::vector<std::string>& lines) {
  if (!g_menu_script) return;
  for (const auto& l : lines) std::printf("menu: %s\n", l.c_str());
  std::printf("menu: ----\n");
}

MenuNav menu_nav_from_event(const SDL_Event& e, int w, int h, bool* stick_armed) {
  switch (e.type) {
    case SDL_EVENT_KEY_DOWN: {
      if (e.key.repeat && e.key.key != SDLK_UP && e.key.key != SDLK_DOWN && e.key.key != SDLK_W && e.key.key != SDLK_S) return MenuNav::None;
      switch (e.key.key) {
        case SDLK_UP: case SDLK_W: return MenuNav::Up;
        case SDLK_DOWN: case SDLK_S: return MenuNav::Down;
        case SDLK_RETURN: case SDLK_KP_ENTER: case SDLK_SPACE: return MenuNav::Accept;
        case SDLK_ESCAPE: case SDLK_BACKSPACE: case SDLK_AC_BACK: return MenuNav::Back;
        default: return MenuNav::None;
      }
    }
    case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
      switch (e.gbutton.button) {
        case SDL_GAMEPAD_BUTTON_DPAD_UP: return MenuNav::Up;
        case SDL_GAMEPAD_BUTTON_DPAD_DOWN: return MenuNav::Down;
        case SDL_GAMEPAD_BUTTON_SOUTH: return MenuNav::Accept;
        case SDL_GAMEPAD_BUTTON_EAST: return MenuNav::Back;
        case SDL_GAMEPAD_BUTTON_START: return MenuNav::Start;
        default: return MenuNav::None;
      }
    case SDL_EVENT_GAMEPAD_AXIS_MOTION:
      if (e.gaxis.axis == SDL_GAMEPAD_AXIS_LEFTY) {
        const bool pushed = std::abs(e.gaxis.value) > 16000;
        if (!pushed) { if (stick_armed) *stick_armed = true; return MenuNav::None; }
        if (stick_armed && !*stick_armed) return MenuNav::None;
        if (stick_armed) *stick_armed = false;
        return e.gaxis.value < 0 ? MenuNav::Up : MenuNav::Down;
      }
      return MenuNav::None;
    case SDL_EVENT_MOUSE_BUTTON_DOWN: {  // a tap on a touch screen arrives as a left click
      if (h <= 0) return MenuNav::Accept;
      (void)w;
      const float rel = e.button.y / static_cast<float>(h);  // window coordinates; the caller passes the window size in the same units
      return rel < 1.0f / 3.0f ? MenuNav::Up : (rel > 2.0f / 3.0f ? MenuNav::Down : MenuNav::Accept);
    }
    default:
      return MenuNav::None;
  }
}

StartChoice run_start_menu(GlWindow& win, const std::vector<LevelEntry>& levels, bool open_on_levels, const std::string& current, int max_frames) {
  StartChoice out;
  Renderer r;
  std::string err;
  if (!r.init(&err)) return out;
  SDL_SetWindowRelativeMouseMode(win.window, false);
  SDL_GL_SetSwapInterval(1);
  MenuFlow menu(levels, false, current, open_on_levels);
  std::vector<std::string> shown;
  bool stick_armed = true, done = false;
  int frames = 0;
  while (!done) {
    if (max_frames >= 0 && ++frames > max_frames) break;
    if (g_menu_script && !g_menu_script->done()) {  // scripted input: one step per frame
      const MenuFlow::Result res = menu.handle(g_menu_script->keys[g_menu_script->at++]);
      if (res.kind == MenuFlow::Result::Play) { out.play = true; out.level = res.level; break; }
      if (res.kind == MenuFlow::Result::Quit) break;
    }
    int ww = 0, wh = 0;
    SDL_GetWindowSize(win.window, &ww, &wh);
    SDL_Event e;
    while (SDL_PollEvent(&e)) {
      if (e.type == SDL_EVENT_QUIT) { done = true; break; }
      const MenuFlow::Result res = menu.handle(menu_nav_from_event(e, ww, wh, &stick_armed));
      if (res.kind == MenuFlow::Result::Play) { out.play = true; out.level = res.level; done = true; break; }
      if (res.kind == MenuFlow::Result::Quit) { done = true; break; }
    }
    const auto lines = menu.lines();
    if (lines != shown) { r.set_overlay_text(lines, 3, 2); shown = lines; log_menu_lines(lines); }
    int w = 0, h = 0;
    SDL_GetWindowSizeInPixels(win.window, &w, &h);
    glViewport(0, 0, w, h);
    glClearColor(0.02f, 0.03f, 0.08f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    r.draw_overlays_only();
    SDL_GL_SwapWindow(win.window);
    SDL_Delay(16);
  }
  r.release();
  return out;
}

}  // namespace thps
