// THPS sandbox viewer: loads a user-built .thpkg, builds the scene through the Rust C ABI and renders it with SDL3 + OpenGL ES 3.0.
//
//   thps_viewer <game.thpkg> [--level warehouse] [--skate [--skater 0..10] [--tables other.thpkg]] [--list-levels]
//               [--geometry a.psx].. [--library b.psx].. [--trg level_t.trg] [--restart name] [--overlay] [--fog] [--spawn]
//               [--screenshot out.png [--ticks N] [--hold up,jump,...]] [--width W] [--height H] [--cam x y z yaw_deg pitch_deg]
//               [--frames N] [--mute] [--no-help] [--text-hud] [--timer] [--wav out.wav] [--dump-frames DIR]
//               [--list-pads] [--list-experiments] [--experiment NAME]..
//
// Free-fly (no --skate): WASD move, Q/E down/up, Shift fast, Ctrl slow, mouse look, wheel speed, Esc quit.
// --skate: the skater is simulated at the original 30 Hz on the real collision mesh and rails. Arrows / WASD steer, Space or Enter ollie,
// Z grind, X flip, C grab, Q/E spin, R respawn, Tab camera, H hides the help, Esc quits. A gamepad adds to the keyboard.
// With --screenshot the run is headless: --ticks N simulates N ticks (--hold up,left,right,down,flip,grab,grind,jump scripts the input),
// then the chase camera is rendered to a PNG.
//
// Experiments (src/experiments/experiment_hook.h) are the extension point for forks: they are initialised after the level is loaded and
// called from the fixed-step loop and the frame loop below.
#include <SDL3/SDL_main.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <memory>
#include <set>
#include <string>
#include <vector>

#include "audio/audio_out.h"
#include "audio/mixer.h"
#include "camera.h"
#include "character.h"
#include "experiments/experiment_hook.h"
#include "gamepad.h"
#include "gl_context.h"
#include "hud_draw.h"
#include "png.h"
#include "renderer.h"
#include "scene.h"
#include "menu_flow.h"
#include "menu_screen.h"
#include "setup_screen.h"
#include "skate_session.h"

namespace phys = thps::phys;
namespace exper = thps::experiments;

namespace {

constexpr float kPi = 3.14159265358979f;
constexpr float kFovY = 60.0f * kPi / 180.0f;
constexpr float kNear = 8.0f;      // model units (about 3 inches)
constexpr float kFar = 400000.0f;  // fog-free extended view distance
constexpr float kTick = 1.0f / 30.0f;

struct Options {
  std::string package;
  std::vector<std::string> geometry, library, experiments;
  std::string screenshot, trg, restart, level = "warehouse", tables, hold, wav, dump_dir;
  std::string menu_keys;   // --menu-keys up,down,accept,back,start: scripted menu input (tests, demos)
  bool menu = false;       // --menu: show the start menu even when a level was named
  bool menus = false;      // the menus (start, pause) are available: set for interactive runs
  std::string setup_disc;  // --setup-disc <image>: build the package (the positional argument names it) from this disc image first, showing the setup screen
  int width = 1280, height = 720;  // 16:9 widescreen
  bool has_cam = false;
  float cam[5] = {0, 0, 0, 0, 0};
  int frames = -1, ticks = 0, skater = 0;
  bool level_given = false;  // --level was passed (otherwise a missing default falls back to the first level)
  bool mute = false, text_hud = false, timer = false, overlay = false, fog = false, spawn = false, skate = false, fxdemo = false, no_help = false;
  bool list_pads = false, list_levels = false, list_experiments = false;
};

bool parse(int argc, char** argv, Options* o) {
  for (int i = 1; i < argc; ++i) {
    const std::string a = argv[i];
    auto need = [&](int n) { return i + n < argc; };
    if (a == "--level" && need(1)) { o->level = argv[++i]; o->level_given = true; }
    else if (a == "--geometry" && need(1)) o->geometry.push_back(argv[++i]);
    else if (a == "--library" && need(1)) o->library.push_back(argv[++i]);
    else if (a == "--trg" && need(1)) o->trg = argv[++i];
    else if (a == "--restart" && need(1)) o->restart = argv[++i];
    else if (a == "--screenshot" && need(1)) o->screenshot = argv[++i];
    else if (a == "--width" && need(1)) o->width = std::atoi(argv[++i]);
    else if (a == "--height" && need(1)) o->height = std::atoi(argv[++i]);
    else if (a == "--frames" && need(1)) o->frames = std::atoi(argv[++i]);
    else if (a == "--ticks" && need(1)) o->ticks = std::atoi(argv[++i]);
    else if (a == "--skater" && need(1)) o->skater = std::atoi(argv[++i]);
    else if (a == "--tables" && need(1)) o->tables = argv[++i];
    else if (a == "--hold" && need(1)) o->hold = argv[++i];
    else if (a == "--wav" && need(1)) o->wav = argv[++i];
    else if (a == "--dump-frames" && need(1)) o->dump_dir = argv[++i];
    else if (a == "--setup-disc" && need(1)) o->setup_disc = argv[++i];
    else if (a == "--experiment" && need(1)) o->experiments.push_back(argv[++i]);
    else if (a == "--menu") o->menu = o->skate = true;
    else if (a == "--menu-keys" && need(1)) o->menu_keys = argv[++i];
    else if (a == "--overlay") o->overlay = true;
    else if (a == "--fog") o->fog = true;
    else if (a == "--spawn") o->spawn = true;
    else if (a == "--skate") o->skate = true;
    else if (a == "--fx-demo") o->skate = o->fxdemo = true;
    else if (a == "--mute") o->mute = true;
    else if (a == "--no-help") o->no_help = true;
    else if (a == "--text-hud") o->text_hud = true;
    else if (a == "--timer") o->timer = true;
    else if (a == "--list-pads") o->list_pads = true;
    else if (a == "--list-levels") o->list_levels = true;
    else if (a == "--list-experiments") o->list_experiments = true;
    else if (a == "--cam" && need(5)) {
      for (float& c : o->cam) c = static_cast<float>(std::atof(argv[++i]));
      o->has_cam = true;
    } else if (a.rfind("--", 0) != 0 && o->package.empty()) o->package = a;
    else return false;
  }
  if (o->width <= 0 || o->height <= 0) return false;
  if (o->package.empty() && o->list_levels) return false;  // --list-levels needs a package
  return true;
}

std::string lower(std::string s) {
  for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return s;
}

bool ends_with(const std::string& s, const char* suf) {
  const size_t n = std::strlen(suf);
  return s.size() >= n && s.compare(s.size() - n, n, suf) == 0;
}

// Levels in a package by file-name convention: THPS 2-4 use `<level>_g.psx` (geometry), `_l.psx` (textures), `_o.psx` (objects) and `_t.trg`;
// THPS 1 uses `<level>.psx` with `_l`/`_o`.
std::vector<std::string> list_levels(const thps::Package& pkg) {
  std::vector<std::string> out;
  std::set<std::string> have;
  const auto names = pkg.asset_names();
  for (const auto& n : names) have.insert(lower(n));
  for (const auto& n : names) {
    const std::string l = lower(n);
    if (l.find('/') != std::string::npos || !ends_with(l, ".psx") || pkg.asset_type(l) != "PSX4") continue;
    const std::string stem = l.substr(0, l.size() - 4);
    if (ends_with(stem, "_g") && stem.size() > 2) out.push_back(stem.substr(0, stem.size() - 2));
    else if (have.count(stem + "_l.psx") && have.count(stem + "_t.trg")) out.push_back(stem);
  }
  std::sort(out.begin(), out.end());
  out.erase(std::unique(out.begin(), out.end()), out.end());
  return out;
}

// Fills geometry / library / trg from the level name when they were not given explicitly.
bool resolve_level(const thps::Package& pkg, Options* o, std::string* err) {
  if (!o->geometry.empty()) return true;
  std::string name = lower(o->level);
  if (name == "warehouse") name = "skware";  // THPS 1's (and THPS 2's) Warehouse
  auto is_psx = [&](const std::string& n) { return pkg.asset_type(n) == "PSX4"; };
  if (!o->level_given && !is_psx(name + "_g.psx") && !is_psx(name + ".psx")) {
    // The default (Warehouse) is not in this package: take the first level that has a decodable .TRG.
    const auto all = list_levels(pkg);
    for (const auto& l : all)
      if (pkg.asset_type(l + "_t.trg") == "TRG2") { name = l; break; }
    if (name == "skware" && !all.empty()) name = all.front();  // viewing only (no decodable .TRG)
    if (name == "skware") { *err = "no levels in this package"; return false; }
    std::printf("note: no Warehouse in this package, opening level '%s' (pick another with --level)\n", name.c_str());
    o->level = name;
  }
  if (is_psx(name + "_g.psx")) o->geometry = {name + "_g.psx"};
  else if (is_psx(name + ".psx")) o->geometry = {name + ".psx"};
  else {
    *err = "no level '" + o->level + "' in this package (try --list-levels)";
    return false;
  }
  if (o->library.empty()) {
    for (const char* suf : {"_l.psx", "_o.psx"})
      if (is_psx(name + suf)) o->library.push_back(name + suf);
  }
  if (o->trg.empty() && pkg.asset_type(name + "_t.trg") == "TRG2") o->trg = name + "_t.trg";
  return true;
}

struct Look {
  float clear[3] = {0.02f, 0.03f, 0.06f};
  thps::RenderSettings settings;
};

// Sky and fog from the level's environment commands: sky is 0x00RRGGBB (0xFFFFFFFF = no clear: keep the viewer's own dark blue), fade colour
// is 0x00BBGGRR with bit 31 = fade-to-colour off.
Look look_from(const ThpsLevelInfo& li, const Options& opt) {
  Look k;
  k.settings.overlay = opt.overlay;
  if (!li.has_start) return k;
  if (li.sky_color != 0xFFFFFFFFu) {
    k.clear[0] = static_cast<float>((li.sky_color >> 16) & 0xFF) / 255.0f;
    k.clear[1] = static_cast<float>((li.sky_color >> 8) & 0xFF) / 255.0f;
    k.clear[2] = static_cast<float>(li.sky_color & 0xFF) / 255.0f;
  }
  k.settings.fog = opt.fog;
  k.settings.fog_near = static_cast<float>(li.fog_near);
  k.settings.fog_far = static_cast<float>(li.fog_far);
  if ((li.fade_color & 0x80000000u) == 0) {
    k.settings.fog_rgb[0] = static_cast<float>(li.fade_color & 0xFF) / 255.0f;
    k.settings.fog_rgb[1] = static_cast<float>((li.fade_color >> 8) & 0xFF) / 255.0f;
    k.settings.fog_rgb[2] = static_cast<float>((li.fade_color >> 16) & 0xFF) / 255.0f;
  }
  return k;
}

void render_frame(thps::Renderer& r, const thps::FlyCamera& cam, const thps::CamView* game, int w, int h, const Look& look) {
  glViewport(0, 0, w, h);
  glClearColor(look.clear[0], look.clear[1], look.clear[2], 1.0f);
  glClearDepthf(1.0f);
  glDepthMask(GL_TRUE);
  glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
  const float aspect = static_cast<float>(w) / static_cast<float>(h);
  if (game) r.draw(thps::perspective(game->vfov, aspect, kNear, kFar) * game->view(), look.settings);
  else r.draw(thps::perspective(kFovY, aspect, kNear, kFar) * cam.view(), look.settings);
}

// Fatal problems are printed and also shown in a message box: the viewer is often started from a launcher without a terminal.
void report(const char* fmt, ...) {
  char msg[1024];
  va_list ap;
  va_start(ap, fmt);
  std::vsnprintf(msg, sizeof msg, fmt, ap);
  va_end(ap);
  std::fputs(msg, stderr);
  if (SDL_Init(SDL_INIT_VIDEO)) SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "THPS sandbox", msg, nullptr);
}

// The controller used for skating: the first gamepad SDL reports, opened as it appears and closed when it goes away.
struct PadReader {
  SDL_Gamepad* pad = nullptr;
  SDL_JoystickID id = 0;
  ~PadReader() { if (pad) SDL_CloseGamepad(pad); }
  void open_id(SDL_JoystickID jid) {
    if (pad) return;
    pad = SDL_OpenGamepad(jid);
    if (pad) {
      id = jid;
      std::printf("gamepad: %s\n", SDL_GetGamepadName(pad) ? SDL_GetGamepadName(pad) : "?");
    }
  }
  void open_first() {
    int n = 0;
    SDL_JoystickID* ids = SDL_GetGamepads(&n);
    if (ids && n > 0) open_id(ids[0]);
    SDL_free(ids);
  }
  void on_event(const SDL_Event& e) {
    if (e.type == SDL_EVENT_GAMEPAD_ADDED) open_id(e.gdevice.which);
    else if (e.type == SDL_EVENT_GAMEPAD_REMOVED && pad && e.gdevice.which == id) {
      SDL_CloseGamepad(pad);
      pad = nullptr;
      std::printf("gamepad: disconnected\n");
      open_first();
    }
  }
  bool snapshot(thps::PadSnapshot* s) const {
    if (!pad) return false;
    auto b = [&](SDL_GamepadButton k) { return SDL_GetGamepadButton(pad, k); };
    s->dpad_up = b(SDL_GAMEPAD_BUTTON_DPAD_UP); s->dpad_down = b(SDL_GAMEPAD_BUTTON_DPAD_DOWN);
    s->dpad_left = b(SDL_GAMEPAD_BUTTON_DPAD_LEFT); s->dpad_right = b(SDL_GAMEPAD_BUTTON_DPAD_RIGHT);
    s->south = b(SDL_GAMEPAD_BUTTON_SOUTH); s->west = b(SDL_GAMEPAD_BUTTON_WEST);
    s->east = b(SDL_GAMEPAD_BUTTON_EAST); s->north = b(SDL_GAMEPAD_BUTTON_NORTH);
    s->l1 = b(SDL_GAMEPAD_BUTTON_LEFT_SHOULDER); s->r1 = b(SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER);
    s->l3 = b(SDL_GAMEPAD_BUTTON_LEFT_STICK); s->r3 = b(SDL_GAMEPAD_BUTTON_RIGHT_STICK);
    s->left_x = SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_LEFTX);
    s->left_y = SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_LEFTY);
    s->l2 = SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_LEFT_TRIGGER);
    s->r2 = SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER);
    return true;
  }
};

// 16-bit stereo 44.1 kHz WAV.
bool write_wav(const std::string& path, const std::vector<int16_t>& pcm) {
  FILE* f = std::fopen(path.c_str(), "wb");
  if (!f) return false;
  const uint32_t bytes = static_cast<uint32_t>(pcm.size() * 2), rate = 44100, byte_rate = rate * 4, riff = 36 + bytes, fmt = 16;
  const uint16_t pcm_tag = 1, ch = 2, align = 4, bits = 16;
  std::fwrite("RIFF", 1, 4, f); std::fwrite(&riff, 4, 1, f); std::fwrite("WAVEfmt ", 1, 8, f); std::fwrite(&fmt, 4, 1, f);
  std::fwrite(&pcm_tag, 2, 1, f); std::fwrite(&ch, 2, 1, f); std::fwrite(&rate, 4, 1, f); std::fwrite(&byte_rate, 4, 1, f);
  std::fwrite(&align, 2, 1, f); std::fwrite(&bits, 2, 1, f); std::fwrite("data", 1, 4, f); std::fwrite(&bytes, 4, 1, f);
  std::fwrite(pcm.data(), 2, pcm.size(), f);
  std::fclose(f);
  return true;
}

// How a level run ended: leave the program, back to the start menu, or straight into another level (chosen from the pause menu).
struct RunExit {
  int code = 0;
  enum Next { Quit, Menu, Play } next = Quit;
  std::string level;
};

// The file stem of the level `opt` names ("warehouse" is the stem "skware").
std::string level_stem(const Options& o) {
  const std::string n = lower(o.level);
  return n == "warehouse" ? "skware" : n;
}

// The levels a package can play (those with a decodable .TRG), in the game's own order when its tables are there, with the game's own names.
std::vector<thps::LevelEntry> level_entries(const std::string& package) {
  std::string err;
  auto pkg = thps::Package::open(package, &err);
  std::vector<thps::LevelEntry> out;
  if (!pkg) return out;
  std::set<std::string> playable;
  for (const auto& l : list_levels(*pkg))
    if (pkg->asset_type(l + "_t.trg") == "TRG2") playable.insert(l);
  for (const auto& n : pkg->level_names()) {
    if (!playable.count(n.trg)) continue;
    out.push_back({n.trg, n.name.empty() ? n.trg : n.name});
    playable.erase(n.trg);
  }
  for (const auto& l : playable) out.push_back({l, l});  // levels the tables do not name
  return out;
}

// Loads the chosen level and runs it until the player leaves (or renders the headless --screenshot run). Returns the process exit code.
RunExit run(thps::GlWindow& win, Options opt, const std::vector<thps::LevelEntry>& levels) {
  std::string err;
  auto pkg = thps::Package::open(opt.package, &err);
  if (!pkg) { report("%s\n", err.c_str()); return RunExit{1, RunExit::Quit, {}}; }
  if (!resolve_level(*pkg, &opt, &err)) { report("%s\n", err.c_str()); return RunExit{1, RunExit::Quit, {}}; }
  std::unique_ptr<thps::Scene> scene = opt.trg.empty() ? thps::Scene::load(*pkg, opt.geometry, opt.library, &err)
                                                       : thps::Scene::load_level(*pkg, opt.trg, opt.restart, opt.geometry, opt.library, &err);
  if (!scene) { report("%s\n", err.c_str()); return RunExit{1, RunExit::Quit, {}}; }
  const ThpsSceneInfo& si = scene->info();
  const ThpsLevelInfo& li = scene->level();
  std::printf("scene: %u vertices, %u batches, %u textures, %u objects drawn, %u unresolved faces\n", si.vertex_count, si.batch_count, si.texture_count,
              si.objects_drawn, si.unresolved_faces);
  if (!opt.trg.empty()) {
    std::printf("level: %u props drawn (%u unresolved, %u hidden), %zu rails (%zu points), %zu pickups, %zu glows, %zu emitters\n", li.props_drawn,
                li.props_unresolved, li.props_hidden, scene->rails().size(), scene->rail_points().size(), scene->pickups().size(), scene->glows().size(),
                scene->emitters().size());
    if (li.has_start)
      std::printf("spawn: (%.0f %.0f %.0f) facing yaw %u | fog %u..%u shift %d | sky 0x%08X fade 0x%08X | sort bias %d/%d\n", li.start_pos[0], li.start_pos[1],
                  li.start_pos[2], li.start_yaw, li.fog_near, li.fog_far, li.fog_shift, li.sky_color, li.fade_color, li.sort_bias_1, li.sort_bias_2);
    else
      std::printf("spawn: none (no restart node resolved)\n");
  }
  const Look look = look_from(li, opt);
  std::printf("bounds: (%.0f %.0f %.0f) .. (%.0f %.0f %.0f)\n", si.bounds_min[0], si.bounds_min[1], si.bounds_min[2], si.bounds_max[0], si.bounds_max[1],
              si.bounds_max[2]);

  const bool shot = !opt.screenshot.empty();
  thps::Renderer renderer;
  thps::Renderer* rp = &renderer;
  if (!rp->init(&err) || !rp->upload(*scene, &err)) { report("renderer: %s\n", err.c_str()); return RunExit{1, RunExit::Quit, {}}; }

  const thps::Vec3 bmin{si.bounds_min[0], si.bounds_min[1], si.bounds_min[2]};
  const thps::Vec3 bmax{si.bounds_max[0], si.bounds_max[1], si.bounds_max[2]};
  const thps::Vec3 center = (bmin + bmax) * 0.5f;
  const thps::Vec3 extent = bmax - bmin;
  const float diag = std::sqrt(thps::dot(extent, extent));
  thps::FlyCamera cam;
  thps::CamView game_view;
  bool use_game_view = false;
  cam.pos = {center.x, center.y + extent.y * 0.25f, center.z};
  if (opt.spawn && li.has_start) {
    const float fx = li.start_front_xz[0], fz = li.start_front_xz[1];
    cam.pos = {li.start_pos[0] - fx * 450.0f, li.start_pos[1] + 280.0f, li.start_pos[2] - fz * 450.0f};
    cam.yaw = std::atan2(fx, fz);
    cam.pitch = -8.0f * kPi / 180.0f;
  }
  if (opt.has_cam) {
    cam.pos = {opt.cam[0], opt.cam[1], opt.cam[2]};
    cam.yaw = opt.cam[3] * kPi / 180.0f;
    cam.pitch = opt.cam[4] * kPi / 180.0f;
  }

  // ---- the skater ----
  std::unique_ptr<thps::SkateSession> skate;
  std::unique_ptr<thps::Package> tables_pkg;
  std::unique_ptr<thps::HudAssets> hud_assets;
  std::unique_ptr<thps::audio::SfxBank> sfx_bank;
  std::unique_ptr<thps::audio::Mixer> mixer;
  thps::audio::AudioOut audio_out;
  thps::HudCanvas hud_canvas;
  std::vector<std::string> help_lines;
  bool help_shown = !opt.no_help;
  std::unique_ptr<thps::Package> body_pkg_holder;
  std::unique_ptr<thps::Character> body;
  uint32_t skater_frame = 0;
  if (opt.skate) {
    if (opt.trg.empty()) { report("--skate needs a level with a .TRG (try --level warehouse)\n"); return RunExit{1, RunExit::Quit, {}}; }
    if (!opt.tables.empty()) {  // skater tables, sounds and HUD fonts of another package (THPS 1's, for a level of a later game)
      tables_pkg = thps::Package::open(opt.tables, &err);
      if (!tables_pkg) { report("--tables: %s\n", err.c_str()); return RunExit{1, RunExit::Quit, {}}; }
    }
    const thps::Package& tp = tables_pkg ? *tables_pkg : *pkg;
    skate = std::make_unique<thps::SkateSession>();
    if (!skate->init(*pkg, *scene, opt.geometry, "hawk.psx", opt.skater, &err, tables_pkg.get())) {  // (hawk.psx: only the animation frame counts)
      report("skate: %s\n", err.c_str());
      return RunExit{1, RunExit::Quit, {}};
    }
    if (opt.fxdemo) skate->set_fx_demo(true);
    if (opt.timer) skate->set_timer_visible(true);
    if (!opt.mute) {  // effects: the tables and banks of the THPS 1 package
      std::string aerr;
      sfx_bank = thps::audio::SfxBank::load(tp, tables_pkg ? std::string() : opt.trg, &aerr);
      if (sfx_bank) {
        mixer = std::make_unique<thps::audio::Mixer>(sfx_bank.get(), 12);
        skate->set_sound(mixer.get(), sfx_bank->level_id);
      } else {
        std::printf("sound: unavailable (%s)\n", aerr.c_str());
      }
    }
    if (!opt.text_hud) {
      hud_assets = std::make_unique<thps::HudAssets>();
      std::string herr;
      if (!hud_assets->load(tp, &herr)) {
        std::printf("hud: bitmap HUD unavailable (%s); using the text panel\n", herr.c_str());
        hud_assets.reset();
      }
    }
    help_lines = {"ARROWS / WASD  MOVE", "SPACE / ENTER  JUMP", "Z GRIND   X FLIP   C GRAB", "Q / E  SPIN", "R RESTART  TAB CAMERA", "H HIDE HELP   ESC / START MENU",
                  "PAD: X JUMP SQ FLIP O GRAB TRI GRIND", "PAD: L1/R1 SPIN"};
    rp->set_overlay_text(opt.no_help ? std::vector<std::string>{} : help_lines, 2, 0);
    std::printf("skate: skater %d, 30 Hz fixed step\n", opt.skater);

    // The skater's own model: the chosen skater's from the roster of the package that holds the tables, else Tony Hawk's.
    std::string model;
    const auto roster = tp.skater_roster();
    if (opt.skater >= 0 && static_cast<size_t>(opt.skater) < roster.size()) model = roster[static_cast<size_t>(opt.skater)].model;
    if (model.empty()) model = "hawk";
    const std::string file = model + ".psx";
    const thps::Package* bp = pkg.get();
    if (pkg->asset_type(file) != "PSX4" && tables_pkg) bp = tables_pkg.get();
    body = thps::Character::load(*bp, file, &err);
    if (body && rp->upload_character(body->mesh(), &err) && body->set_animation(0)) {
      std::printf("skater model: %s\n", file.c_str());
    } else {
      std::printf("skater model: %s unavailable (%s); drawing the marker only\n", file.c_str(), err.c_str());
      body.reset();
    }
  }

  // ---- experiments ----
  exper::Host experiments;
  experiments.create(opt.experiments);
  exper::Context ctx;
  ctx.session = skate.get();
  ctx.renderer = rp;
  ctx.package = pkg.get();
  ctx.scene = scene.get();
  ctx.viewport_w = opt.width;
  ctx.viewport_h = opt.height;
  if (!experiments.init(ctx, &err)) { report("%s\n", err.c_str()); return RunExit{1, RunExit::Quit, {}}; }
  if (experiments.size() > 0) std::printf("experiments: %zu active\n", experiments.size());

  // ---- per-frame state pushed to the renderer ----
  std::vector<std::string> last_hud, last_exp;
  auto animate = [&]() {  // the skater's own animation id and frame drive his model
    if (!skate || !body) return;
    const auto& st = skate->skater().s;
    body->set_animation(static_cast<uint32_t>(st.anim_id));
    skater_frame = static_cast<uint32_t>(st.anim_frame >> 16);
  };
  auto pose_body = [&]() {
    if (!skate || !body) return;
    thps::Vec3 p = skate->position();
    const thps::Vec3 h = skate->heading();
    const float yaw = kPi + std::atan2(h.x, h.z);  // the model faces his travel direction after a half turn
    const float flip = static_cast<float>(skate->skater().s.flip_angle & 4095) * 6.2831853f / 4096.0f;
    // The body follows the skater's own basis (up and front), so it leans with a ramp and rides the wall; the heading yaw is the fallback.
    float bm[9];
    if (skate->body_matrix(bm)) rp->set_character_vertices(body->skin_oriented(skater_frame, p, bm, 1.0f, flip));
    else rp->set_character_vertices(body->skin(skater_frame, p, yaw, 1.0f, flip));
  };
  auto update_hud = [&]() {
    if (!skate) return;
    if (hud_assets) {  // retail-style bitmap HUD at 512x240
      hud_canvas.clear();
      thps::draw_hud(hud_canvas, *hud_assets, skate->hud_data(), skate->hud_state());
      rp->set_hud_image(hud_canvas.data());
      return;
    }
    auto lines = skate->hud_lines();
    if (lines != last_hud) { rp->set_overlay_text(lines, 2, 1); last_hud = std::move(lines); }
  };
  auto sync_frame = [&](int w, int h) {  // everything the renderer needs for one frame, from the current state
    if (!skate) return;
    ctx.viewport_w = w;
    ctx.viewport_h = h;
    game_view = skate->camera_view();
    use_game_view = true;
    rp->set_skater(skate->position(), skate->heading(), skate->skater().s.state == phys::kOnRail);
    rp->set_pickups(skate->pickup_positions());
    rp->set_fx(skate->fx_lines());
    if (skate->objects_dirty()) rp->update_level_vertices(skate->object_vertices());
    pose_body();
    update_hud();
    auto exp_lines = experiments.render_overlay(ctx);
    if (exp_lines != last_exp) { rp->set_overlay_text(exp_lines, 2, 3); last_exp = std::move(exp_lines); }
  };
  auto step = [&](phys::Input in) {  // one fixed 30 Hz logic tick
    experiments.fixed_tick(ctx, in);
    skate->tick(in);
    ++ctx.tick;
    experiments.after_tick(ctx);
    animate();
  };

  // ---- headless run: simulate --ticks, render once, write the PNG ----
  if (shot) {
    if (skate) {
      phys::Input in;
      auto has = [&](const char* tok) { return opt.hold.find(tok) != std::string::npos; };
      in.up = has("up");
      in.left = has("left");
      in.right = has("right");
      in.down = has("down");
      in.flip = has("flip");
      in.grab = has("grab");
      in.grind = has("grind");
      std::vector<int16_t> wav;  // --wav: 44100 / 30 = 1470 frames of the mixer per logic tick
      thps::OffscreenTarget dump_target;
      int dump_n = 0;
      if (has("special")) skate->charge_special();
      for (int t = 0; t < opt.ticks; ++t) {
        in.ollie = has("jump") && t % 40 == 0;  // tap every 40 ticks
        step(in);
        if (!opt.dump_dir.empty()) {  // every tick's frame, for demo videos
          if (!dump_target.fbo && !dump_target.create(opt.width, opt.height, &err)) { report("%s\n", err.c_str()); return RunExit{1, RunExit::Quit, {}}; }
          sync_frame(opt.width, opt.height);
          glBindFramebuffer(GL_FRAMEBUFFER, dump_target.fbo);
          render_frame(*rp, cam, &game_view, opt.width, opt.height, look);
          char name[512];
          std::snprintf(name, sizeof name, "%s/f%04d.png", opt.dump_dir.c_str(), dump_n++);
          thps::write_png(name, dump_target.read_rgba_top_first(), opt.width, opt.height);
        }
        if (!opt.wav.empty() && mixer) {
          const size_t at = wav.size();
          wav.resize(at + 1470 * 2);
          mixer->render(wav.data() + at, 1470);
        }
      }
      if (!opt.wav.empty()) {
        if (!mixer) std::printf("--wav needs sound (not --mute, and a THPS 1 package for the tables)\n");
        else if (write_wav(opt.wav, wav)) std::printf("wrote %s (%.1f s of audio)\n", opt.wav.c_str(), static_cast<double>(wav.size()) / 2 / 44100);
      }
      sync_frame(opt.width, opt.height);
      const auto& st = skate->skater().s;
      std::printf("skater after %d ticks: %s, pos (%d %d %d), speed %d u/t\n", opt.ticks, skate->state_name(), st.pos.x >> 12, -(st.pos.y >> 12), st.pos.z >> 12,
                  phys::vec_speed(st.vel) >> 12);
    }
    thps::OffscreenTarget target;
    if (!target.create(opt.width, opt.height, &err)) { report("%s\n", err.c_str()); return RunExit{1, RunExit::Quit, {}}; }
    glBindFramebuffer(GL_FRAMEBUFFER, target.fbo);
    render_frame(*rp, cam, use_game_view ? &game_view : nullptr, opt.width, opt.height, look);
    const GLenum gl = glGetError();
    if (gl != GL_NO_ERROR) { report("GL error 0x%x\n", gl); return RunExit{1, RunExit::Quit, {}}; }
    const std::vector<uint8_t> px = target.read_rgba_top_first();
    int clr[3];
    for (int c = 0; c < 3; ++c) clr[c] = static_cast<int>(std::lround(look.clear[c] * 255.0f));
    size_t drawn = 0;
    for (size_t i = 0; i + 3 < px.size(); i += 4)
      if (std::abs(px[i] - clr[0]) > 2 || std::abs(px[i + 1] - clr[1]) > 2 || std::abs(px[i + 2] - clr[2]) > 2) ++drawn;
    std::printf("coverage: %.3f\n", static_cast<double>(drawn) / static_cast<double>(px.size() / 4));
    if (!thps::write_png(opt.screenshot, px, opt.width, opt.height)) { report("failed to write %s\n", opt.screenshot.c_str()); return RunExit{1, RunExit::Quit, {}}; }
    std::printf("wrote %s (%dx%d)\n", opt.screenshot.c_str(), opt.width, opt.height);
    target.destroy();
    experiments.shutdown();
    rp->release();
    return RunExit{};
  }

  // ---- interactive loop ----
  if (mixer) {
    std::string aerr;
    if (!audio_out.open(mixer.get(), &aerr)) std::printf("sound: no audio device (%s)\n", aerr.c_str());
  }
  SDL_SetWindowRelativeMouseMode(win.window, !skate);
  SDL_GL_SetSwapInterval(1);
  float speed = diag / 10.0f;
  bool running = true;
  int frame = 0;
  Uint64 last = SDL_GetTicksNS();
  float title_accum = 0, sim_accum = 0;
  int title_frames = 0;
  PadReader padr;
  padr.open_first();
  RunExit exit_info;
  std::unique_ptr<thps::MenuFlow> pause;  // the pause menu while it is open: the world stands still under it
  bool stick_armed = true;
  auto close_pause = [&]() {
    pause.reset();
    rp->set_overlay_text({}, 3, 2);
    last = SDL_GetTicksNS();
    sim_accum = 0;
  };
  auto handle_pause = [&](thps::MenuNav nav) {
    const thps::MenuFlow::Result res = pause->handle(nav);
    using K = thps::MenuFlow::Result;
    if (res.kind == K::Resume) close_pause();
    else if (res.kind == K::Restart) { skate->respawn(); close_pause(); }
    else if (res.kind == K::MainMenu) { exit_info.next = RunExit::Menu; running = false; }
    else if (res.kind == K::Quit) running = false;
    else if (res.kind == K::Play) { exit_info.next = RunExit::Play; exit_info.level = res.level; running = false; }
    else { rp->set_overlay_text(pause->lines(), 3, 2); thps::log_menu_lines(pause->lines()); }
  };
  auto open_pause = [&]() {
    pause = std::make_unique<thps::MenuFlow>(levels, true, level_stem(opt));
    stick_armed = true;
    rp->set_overlay_text(pause->lines(), 3, 2);
    thps::log_menu_lines(pause->lines());
  };
  while (running) {
    if (skate && opt.menus && thps::g_menu_script && !thps::g_menu_script->done()) {  // scripted menu input, one step per frame
      const thps::MenuNav nav = thps::g_menu_script->keys[thps::g_menu_script->at++];
      if (pause) handle_pause(nav);
      else if (nav == thps::MenuNav::Start || nav == thps::MenuNav::Back) open_pause();
    }
    int ww = 0, wh = 0;
    SDL_GetWindowSize(win.window, &ww, &wh);
    SDL_Event e;
    while (SDL_PollEvent(&e)) {
      padr.on_event(e);
      if (skate && opt.menus && e.type != SDL_EVENT_QUIT) {
        if (pause) {  // every event goes to the menu while it is open
          const thps::MenuNav nav = thps::menu_nav_from_event(e, ww, wh, &stick_armed);
          if (nav != thps::MenuNav::None) handle_pause(nav);
          continue;
        }
        const bool open = (e.type == SDL_EVENT_KEY_DOWN && !e.key.repeat && (e.key.key == SDLK_ESCAPE || e.key.key == SDLK_AC_BACK)) ||
                          (e.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN && e.gbutton.button == SDL_GAMEPAD_BUTTON_START);
        if (open) {
          open_pause();
          continue;
        }
      }
      if (e.type == SDL_EVENT_QUIT) running = false;
      else if (e.type == SDL_EVENT_KEY_DOWN && e.key.key == SDLK_ESCAPE) running = false;
      else if (e.type == SDL_EVENT_KEY_DOWN && e.key.key == SDLK_H && skate) {
        help_shown = !help_shown;
        rp->set_overlay_text(help_shown ? help_lines : std::vector<std::string>{}, 2, 0);
      }
      else if (e.type == SDL_EVENT_KEY_DOWN && e.key.key == SDLK_R && skate) skate->respawn();
      else if (e.type == SDL_EVENT_KEY_DOWN && e.key.key == SDLK_TAB && skate) skate->toggle_camera();
      else if (e.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN && skate && e.gbutton.button == SDL_GAMEPAD_BUTTON_BACK) skate->toggle_camera();
      else if (e.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN && skate && e.gbutton.button == SDL_GAMEPAD_BUTTON_TOUCHPAD) skate->respawn();
      else if (e.type == SDL_EVENT_MOUSE_MOTION && !skate) cam.look(e.motion.xrel * 0.0025f, -e.motion.yrel * 0.0025f);
      else if (e.type == SDL_EVENT_MOUSE_WHEEL) speed = std::max(diag / 400.0f, speed * (e.wheel.y > 0 ? 1.25f : 0.8f));
    }
    const Uint64 now = SDL_GetTicksNS();
    const float dt = static_cast<float>(now - last) * 1e-9f;
    last = now;
    const bool* keys = SDL_GetKeyboardState(nullptr);
    int w = 0, h = 0;
    SDL_GetWindowSizeInPixels(win.window, &w, &h);
    if (skate && pause) {
      // paused: the world stands still under the menu (the last frame stays on screen)
    } else if (skate) {
      sim_accum += dt;
      phys::Input in;
      in.left = keys[SDL_SCANCODE_LEFT] || keys[SDL_SCANCODE_A];
      in.right = keys[SDL_SCANCODE_RIGHT] || keys[SDL_SCANCODE_D];
      in.up = keys[SDL_SCANCODE_UP] || keys[SDL_SCANCODE_W];
      in.down = keys[SDL_SCANCODE_DOWN] || keys[SDL_SCANCODE_S];
      in.ollie = keys[SDL_SCANCODE_SPACE] || keys[SDL_SCANCODE_RETURN];
      in.grind = keys[SDL_SCANCODE_Z];
      in.flip = keys[SDL_SCANCODE_X];
      in.grab = keys[SDL_SCANCODE_C];
      in.hold_spin_l = keys[SDL_SCANCODE_Q];
      in.hold_spin_r = keys[SDL_SCANCODE_E];
      {  // the gamepad adds to the keyboard: buttons are ORed, the stick wins when it is moved
        thps::PadSnapshot ps;
        phys::Input pin;
        if (padr.snapshot(&ps) && thps::pad_to_input(ps, &pin)) {
          in.left |= pin.left; in.right |= pin.right; in.up |= pin.up; in.down |= pin.down;
          in.ollie |= pin.ollie; in.flip |= pin.flip; in.grab |= pin.grab; in.grind |= pin.grind;
          in.hold_spin_l |= pin.hold_spin_l; in.hold_spin_r |= pin.hold_spin_r;
          if (pin.analog_x != 0) in.analog_x = pin.analog_x;
          if (pin.analog_y != 0) in.analog_y = pin.analog_y;
        }
      }
      int steps = 0;
      while (sim_accum >= kTick && steps < 4) {
        step(in);
        sim_accum -= kTick;
        ++steps;
      }
      if (steps == 4) sim_accum = 0;
      if (w > 0 && h > 0) sync_frame(w, h);
    } else {
      const float mx = (keys[SDL_SCANCODE_D] ? 1.f : 0.f) - (keys[SDL_SCANCODE_A] ? 1.f : 0.f);
      const float mz = (keys[SDL_SCANCODE_W] ? 1.f : 0.f) - (keys[SDL_SCANCODE_S] ? 1.f : 0.f);
      const float my = (keys[SDL_SCANCODE_E] ? 1.f : 0.f) - (keys[SDL_SCANCODE_Q] ? 1.f : 0.f);
      const float mult = keys[SDL_SCANCODE_LSHIFT] ? 4.f : (keys[SDL_SCANCODE_LCTRL] ? 0.25f : 1.f);
      cam.move(mx, my, mz, speed * mult, dt);
    }
    if (w > 0 && h > 0) render_frame(*rp, cam, use_game_view ? &game_view : nullptr, w, h, look);
    SDL_GL_SwapWindow(win.window);

    title_accum += dt;
    ++title_frames;
    if (title_accum >= 0.5f) {
      char title[160];
      if (skate) {
        std::snprintf(title, sizeof title, "THPS sandbox - skate | %.0f fps | %s | score %d", title_frames / title_accum, skate->state_name(), skate->scoring().total_score);
      } else {
        std::snprintf(title, sizeof title, "THPS sandbox - viewer | %.0f fps | pos %.0f %.0f %.0f", title_frames / title_accum, cam.pos.x, cam.pos.y, cam.pos.z);
      }
      SDL_SetWindowTitle(win.window, title);
      title_accum = 0;
      title_frames = 0;
    }
    if (opt.frames >= 0 && ++frame >= opt.frames) running = false;
  }
  experiments.shutdown();
  rp->release();
  return exit_info;
}
}  // namespace

int main(int argc, char** argv) {
  Options opt;
#if defined(__ANDROID__)
  // No command line on a phone: play the Warehouse from `thps1.thpkg` in the app's own files folder (Android/data/<package>/files).
  if (argc <= 1) {
    const char* dir = SDL_GetAndroidExternalStoragePath();
    opt.package = std::string(dir ? dir : "") + "/thps1.thpkg";
    opt.skate = true;  // a missing package is handled below by the first-run setup screen (choose the disc, build the game)
  }
#endif
  if (!parse(argc, argv, &opt) || (opt.package.empty() && !opt.list_pads && !opt.list_experiments)) {
    report("usage: %s <game.thpkg> [--level NAME | --list-levels] [--skate [--skater N] [--tables thps1.thpkg]] [--geometry a.psx].. [--library b.psx].. "
           "[--trg level_t.trg] [--overlay] [--fog] [--spawn] [--screenshot out.png [--ticks N] [--hold up,jump,..]] [--width W] [--height H] "
           "[--cam x y z yaw pitch] [--frames N] [--mute] [--no-help] [--text-hud] [--timer] [--wav out.wav] [--dump-frames DIR] [--list-pads] "
           "[--list-experiments] [--experiment NAME]..\nBuild a package from your own disc first: thps-extract pack <disc image> -o game.thpkg\n",
           argv[0]);
    return 2;
  }
  if (opt.list_experiments) {
    const auto names = exper::Host::registered_names();
    std::printf("experiments: %zu registered\n", names.size());
    for (const auto& n : names) std::printf("  %s\n", n.c_str());
    return 0;
  }
  std::string err;
  SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");  // a pad keeps working when the window is not focused
  SDL_InitSubSystem(SDL_INIT_GAMEPAD);                           // optional: without it the game is keyboard-only
  if (opt.list_pads) {
    for (int k = 0; k < 20; ++k) { SDL_PumpEvents(); SDL_Delay(25); }  // give Bluetooth pads a moment to report
    int n = 0;
    SDL_JoystickID* ids = SDL_GetGamepads(&n);
    std::printf("gamepads: %d\n", n);
    for (int k = 0; k < n; ++k) {
      const char* name = SDL_GetGamepadNameForID(ids[k]);
      std::printf("  %d: %s\n", k, name ? name : "?");
    }
    SDL_free(ids);
    return 0;
  }
  if (opt.list_levels) {
    auto pkg = thps::Package::open(opt.package, &err);
    if (!pkg) { report("%s\n", err.c_str()); return 1; }
    for (const auto& l : list_levels(*pkg)) std::printf("%s\n", l.c_str());
    return 0;
  }
  thps::GlWindow win;
  if (!win.create("THPS sandbox", opt.width, opt.height, !opt.screenshot.empty(), &err)) {
    report("%s\n", err.c_str());
    return 1;
  }
  {  // First run (or --setup-disc): build the package from the player's own disc image before starting the game.
    bool need_setup = !opt.setup_disc.empty();
#if defined(__ANDROID__)
    std::error_code ec;
    need_setup = need_setup || !std::filesystem::exists(opt.package, ec);
#endif
    if (need_setup && !opt.screenshot.empty()) {
      report("--setup-disc is for the interactive viewer, not --screenshot runs\n");
      win.destroy();
      return 1;
    }
    if (need_setup && !thps::run_first_run_setup(win, opt.package, opt.setup_disc, &err)) {
      if (!err.empty()) report("%s\n", err.c_str());
      win.destroy();
      return 1;
    }
  }
  // Menus: the start menu (when --skate is given without a level, or with --menu) and the pause menu in game. Headless runs never show them.
  opt.menus = opt.screenshot.empty();
  thps::MenuScript script;
  if (!opt.menu_keys.empty()) {
    script.keys = thps::parse_menu_keys(opt.menu_keys);
    thps::g_menu_script = &script;
  }
  std::vector<thps::LevelEntry> levels;
  if (opt.menus && opt.skate) levels = level_entries(opt.package);
  bool show_menu = opt.menus && opt.skate && ((!opt.level_given && opt.geometry.empty()) || opt.menu);
  int code = 0;
  for (;;) {
    if (show_menu) {
      const thps::StartChoice c = thps::run_start_menu(win, levels, false, level_stem(opt), opt.frames);
      if (!c.play) break;
      opt.level = c.level;
      opt.level_given = true;
    }
    const RunExit r = run(win, opt, levels);
    code = r.code;
    if (r.code != 0 || r.next == RunExit::Quit) break;
    if (r.next == RunExit::Play) {  // a level chosen from the pause menu: straight into it
      opt.level = r.level;
      show_menu = false;
    } else {
      show_menu = true;  // back to the start menu
    }
    opt.level_given = true;
    opt.geometry.clear();
    opt.library.clear();
    opt.trg.clear();
    opt.restart.clear();
  }
  win.destroy();
  return code;
}
