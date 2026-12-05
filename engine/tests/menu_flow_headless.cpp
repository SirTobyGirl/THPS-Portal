// The start menu and the pause menu: navigation, the level list (cursor, scrolling, the playing marker) and what each choice returns. No disc, no window.
#include <cstdio>
#include <string>
#include <vector>

#include "menu_flow.h"

static int g_fail = 0;
#define CHECK(c) do { if (!(c)) { ++g_fail; std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

static bool has(const std::vector<std::string>& v, const std::string& needle) {
  for (const auto& l : v) if (l.find(needle) != std::string::npos) return true;
  return false;
}

int main() {
  using thps::MenuFlow;
  using thps::MenuNav;
  using R = MenuFlow::Result;
  std::vector<thps::LevelEntry> levels;
  for (int i = 0; i < 12; ++i) levels.push_back({"lv" + std::to_string(i), "Level " + std::to_string(i)});

  {  // start menu: PLAY opens the list, a level is chosen
    MenuFlow m(levels, false);
    CHECK(m.screen() == MenuFlow::Screen::Main && has(m.lines(), "THPS-PORTAL") && has(m.lines(), "> PLAY"));
    CHECK(m.handle(MenuNav::Back).kind == R::None);  // nothing to go back to
    CHECK(m.handle(MenuNav::Accept).kind == R::None && m.screen() == MenuFlow::Screen::Levels);
    CHECK(has(m.lines(), "> LEVEL 0") && has(m.lines(), "MORE"));
    m.handle(MenuNav::Down); m.handle(MenuNav::Down);
    const R r = m.handle(MenuNav::Accept);
    CHECK(r.kind == R::Play && r.level == "lv2");
  }
  {  // scrolling: nine rows visible, the cursor stays in view, wrap-around jumps to the other end
    MenuFlow m(levels, false);
    m.handle(MenuNav::Accept);
    for (int i = 0; i < 11; ++i) m.handle(MenuNav::Down);
    CHECK(m.cursor() == 11 && has(m.lines(), "> LEVEL 11") && !has(m.lines(), "LEVEL 0\n"));
    CHECK(!has(m.lines(), "LEVEL 1") || has(m.lines(), "LEVEL 11"));
    m.handle(MenuNav::Down);
    CHECK(m.cursor() == 0 && has(m.lines(), "> LEVEL 0"));
    m.handle(MenuNav::Up);
    CHECK(m.cursor() == 11 && has(m.lines(), "> LEVEL 11"));
    CHECK(m.handle(MenuNav::Back).kind == R::None && m.screen() == MenuFlow::Screen::Main && has(m.lines(), "> PLAY"));
  }
  {  // help screen and quit
    MenuFlow m(levels, false);
    m.handle(MenuNav::Down);
    CHECK(m.handle(MenuNav::Accept).kind == R::None && m.screen() == MenuFlow::Screen::Help && has(m.lines(), "FIRE A PORTAL"));
    CHECK(m.handle(MenuNav::Back).kind == R::None && m.screen() == MenuFlow::Screen::Main && has(m.lines(), "> HOW TO PLAY"));
    m.handle(MenuNav::Down);
    CHECK(m.handle(MenuNav::Accept).kind == R::Quit);
  }
  {  // pause menu: resume / restart / main menu / quit, Back and Start resume, Change Level starts on the playing level and returns to the pause menu on Back
    MenuFlow m(levels, true, "lv7");
    CHECK(m.screen() == MenuFlow::Screen::Pause && has(m.lines(), "PAUSED") && has(m.lines(), "> RESUME"));
    CHECK(m.handle(MenuNav::Back).kind == R::Resume);
    CHECK(m.handle(MenuNav::Start).kind == R::Resume);
    CHECK(m.handle(MenuNav::Accept).kind == R::Resume);
    m.handle(MenuNav::Down);
    CHECK(m.handle(MenuNav::Accept).kind == R::Restart);
    m.handle(MenuNav::Down);
    CHECK(m.handle(MenuNav::Accept).kind == R::None && m.screen() == MenuFlow::Screen::Levels);
    CHECK(m.cursor() == 7 && has(m.lines(), "> LEVEL 7") && has(m.lines(), "(PLAYING)"));
    CHECK(m.handle(MenuNav::Start).kind == R::None);
    CHECK(m.handle(MenuNav::Back).kind == R::None && m.screen() == MenuFlow::Screen::Pause && has(m.lines(), "> CHANGE LEVEL"));
    m.handle(MenuNav::Accept);
    m.handle(MenuNav::Up);
    const R r = m.handle(MenuNav::Accept);
    CHECK(r.kind == R::Play && r.level == "lv6");
    MenuFlow q(levels, true, "lv1");
    for (int i = 0; i < 4; ++i) q.handle(MenuNav::Down);
    CHECK(q.handle(MenuNav::Accept).kind == R::MainMenu);
    q.handle(MenuNav::Down);
    CHECK(q.handle(MenuNav::Accept).kind == R::Quit);
  }
  {  // opening straight on the list (after "Change level" / a finished run) and an empty package
    MenuFlow m(levels, false, "lv3", true);
    CHECK(m.screen() == MenuFlow::Screen::Levels && m.cursor() == 3);
    CHECK(m.handle(MenuNav::Back).kind == R::None && m.screen() == MenuFlow::Screen::Main && has(m.lines(), "> PLAY"));
    MenuFlow e({}, false);
    e.handle(MenuNav::Accept);
    CHECK(has(e.lines(), "NO LEVELS") && e.handle(MenuNav::Accept).kind == R::None && e.handle(MenuNav::Down).kind == R::None);
  }
  std::printf(g_fail ? "FAILED %d\n" : "menu flow checks passed\n", g_fail);
  return g_fail ? 1 : 0;
}
