#include "setup_screen.h"

#include <SDL3/SDL.h>

#include <atomic>
#include <chrono>
#include <cstdio>
#include <mutex>

#if defined(__ANDROID__)
#include <jni.h>
#endif

#include "renderer.h"
#include "setup_flow.h"
#include "thps_ffi.h"

namespace thps {

namespace {

// The file picker's answer, written by SDL's dialog callback (possibly another thread) and read by the screen loop.
struct PickResult {
  std::mutex m;
  bool ready = false, ok = false;
  std::string uri, error;
};
PickResult g_pick;

void SDLCALL on_file_dialog(void*, const char* const* files, int) {
  std::lock_guard<std::mutex> lk(g_pick.m);
  g_pick.ready = true;
  g_pick.ok = files && files[0];
  g_pick.uri = g_pick.ok ? files[0] : std::string();
  g_pick.error = files ? std::string() : std::string(SDL_GetError());  // null list = the dialog failed; an empty list = cancelled
}

#if defined(__ANDROID__)
// PortalActivity.openDiscFd(uri): opens the picked document and detaches its file descriptor (the build job owns and closes it).
int android_open_fd(const std::string& uri) {
  JNIEnv* env = static_cast<JNIEnv*>(SDL_GetAndroidJNIEnv());
  jobject activity = static_cast<jobject>(SDL_GetAndroidActivity());
  if (!env || !activity) return -1;
  jclass cls = env->GetObjectClass(activity);
  jmethodID m = cls ? env->GetStaticMethodID(cls, "openDiscFd", "(Ljava/lang/String;)I") : nullptr;
  if (!m) { env->ExceptionClear(); return -1; }
  jstring s = env->NewStringUTF(uri.c_str());
  const jint fd = env->CallStaticIntMethod(cls, m, s);
  if (env->ExceptionCheck()) { env->ExceptionClear(); return -1; }
  env->DeleteLocalRef(s);
  env->DeleteLocalRef(cls);
  return fd;
}
#endif

SetupFlow::Build to_build(uint32_t s) {
  switch (s) {
    case THPS_BUILD_BUILDING: return SetupFlow::Build::Building;
    case THPS_BUILD_DONE: return SetupFlow::Build::Done;
    case THPS_BUILD_FAILED: return SetupFlow::Build::Failed;
    default: return SetupFlow::Build::Idle;
  }
}

}  // namespace

bool run_first_run_setup(GlWindow& win, const std::string& out_package, const std::string& disc_path, std::string* err) {
  Renderer r;
  if (!r.init(err)) return false;
  SDL_SetWindowRelativeMouseMode(win.window, false);
  SDL_GL_SetSwapInterval(1);
  SDL_DisableScreenSaver();  // a build takes minutes: do not let the screen sleep

  SetupFlow flow;
  std::chrono::steady_clock::time_point started;
  auto start_clock = [&] { started = std::chrono::steady_clock::now(); };
  if (!disc_path.empty()) {  // no picker: build from this path now
    const int rc = thps_build_start_path(disc_path.c_str(), out_package.c_str());
    if (rc != THPS_OK) {
      if (err) *err = "cannot start the build from " + disc_path;
      SDL_EnableScreenSaver();
      r.release();
      return false;
    }
    flow.on_accept();
    flow.on_picked(true, "");
    start_clock();
  }
  std::vector<std::string> shown;
  bool quit = false;
  while (!quit && !flow.finished()) {
    bool accept = false;
    SDL_Event e;
    while (SDL_PollEvent(&e)) {
      if (e.type == SDL_EVENT_QUIT) quit = true;
      else if (e.type == SDL_EVENT_KEY_DOWN && !e.key.repeat && (e.key.key == SDLK_RETURN || e.key.key == SDLK_SPACE || e.key.key == SDLK_KP_ENTER)) accept = true;
      else if (e.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN && e.gbutton.button == SDL_GAMEPAD_BUTTON_SOUTH) accept = true;
      else if (e.type == SDL_EVENT_MOUSE_BUTTON_DOWN || e.type == SDL_EVENT_FINGER_DOWN) accept = true;
      else if (e.type == SDL_EVENT_KEY_DOWN && e.key.key == SDLK_ESCAPE) quit = true;
    }
    if (accept && flow.on_accept()) {
      {
        std::lock_guard<std::mutex> lk(g_pick.m);
        g_pick.ready = g_pick.ok = false;
        g_pick.uri.clear();
        g_pick.error.clear();
      }
      SDL_ShowOpenFileDialog(on_file_dialog, nullptr, win.window, nullptr, 0, nullptr, false);  // no type filter: a .bin has no reliable mime type
    }
    if (flow.step() == SetupFlow::Step::Picking) {
      bool ready, ok;
      std::string uri, perr;
      {
        std::lock_guard<std::mutex> lk(g_pick.m);
        ready = g_pick.ready; ok = g_pick.ok; uri = g_pick.uri; perr = g_pick.error;
      }
      if (ready) {
        if (!ok) {
          flow.on_picked(false, perr);
        } else {
#if defined(__ANDROID__)
          const int fd = android_open_fd(uri);
          const int rc = fd >= 0 ? thps_build_start_fd(fd, out_package.c_str()) : THPS_ERR_IO;
          if (rc == THPS_OK) { flow.on_picked(true, ""); start_clock(); }
          else flow.on_picked(false, fd < 0 ? "The file could not be opened." : "A build is already running.");
#else
          flow.on_picked(false, "No file picker on this platform: pass --setup-disc <image>.");
#endif
        }
      }
    }
    if (flow.step() == SetupFlow::Step::Building) {
      ThpsBuildStatus st{};
      char text[512] = {0};
      thps_build_status(&st, text, sizeof text);
      const int secs = static_cast<int>(std::chrono::duration_cast<std::chrono::seconds>(std::chrono::steady_clock::now() - started).count());
      flow.on_build(to_build(st.state), text, secs);
    }
    const auto lines = flow.lines();
    if (lines != shown) { r.set_overlay_text(lines, 3, 2); shown = lines; }
    int w = 0, h = 0;
    SDL_GetWindowSizeInPixels(win.window, &w, &h);
    glViewport(0, 0, w, h);
    glClearColor(0.02f, 0.03f, 0.08f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    r.draw_overlays_only();
    SDL_GL_SwapWindow(win.window);
    SDL_Delay(16);
  }
  if (flow.finished()) {  // show "ready" for a moment
    r.set_overlay_text(flow.lines(), 3, 2);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    r.draw_overlays_only();
    SDL_GL_SwapWindow(win.window);
    SDL_Delay(600);
  }
  SDL_EnableScreenSaver();
  r.release();
  if (quit && !flow.finished()) {
    if (err) *err = "closed before the game was built";
    return false;
  }
  return true;
}

}  // namespace thps
