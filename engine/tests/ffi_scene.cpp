// Tier 2: C++ <-> Rust scene FFI validation (layout, ownership, error and null handling).
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>

#include "thps_ffi.h"

static int fails = 0;
#define CHECK(c) do { if (!(c)) { std::fprintf(stderr, "FAIL %s:%d %s\n", __FILE__, __LINE__, #c); ++fails; } } while (0)

static_assert(sizeof(ThpsVertex) == 28, "vertex size");
static_assert(offsetof(ThpsVertex, uv) == 12 && offsetof(ThpsVertex, rgba) == 20, "vertex offsets");
static_assert(sizeof(ThpsBatch) == 16, "batch size");
static_assert(offsetof(ThpsBatch, texture) == 8 && offsetof(ThpsBatch, blend) == 12, "batch offsets");
static_assert(sizeof(ThpsSceneInfo) == 6 * 4 + 6 * 4, "info size");
static_assert(sizeof(ThpsVec3) == 12, "vec3 size");
static_assert(sizeof(ThpsRail) == 20 && offsetof(ThpsRail, trick_target) == 16, "rail layout");
static_assert(sizeof(ThpsProp) == 36 && offsetof(ThpsProp, pos) == 8 && offsetof(ThpsProp, angles) == 20 &&
                  offsetof(ThpsProp, bouncy) == 26 && offsetof(ThpsProp, pending) == 28 && offsetof(ThpsProp, model_index) == 32,
              "prop layout");
static_assert(sizeof(ThpsPickup) == 20, "pickup layout");
static_assert(sizeof(ThpsEmitter) == 20, "emitter layout");
static_assert(sizeof(ThpsGlow) == 32, "glow layout");
static_assert(sizeof(ThpsRecInfo) == 24, "replay info layout");
static_assert(sizeof(ThpsCamPoint) == 24 && offsetof(ThpsCamPoint, pos) == 4 && offsetof(ThpsCamPoint, cam_type) == 16, "camera point layout");
static_assert(sizeof(ThpsCamPreset) == 12, "camera preset layout");
static_assert(sizeof(ThpsRecFrame) == 44 && offsetof(ThpsRecFrame, euler) == 12 && offsetof(ThpsRecFrame, state) == 32 &&
                  offsetof(ThpsRecFrame, trick_ob) == 40,
              "replay frame layout");

int main(int argc, char** argv) {
  if (argc < 2) {
    std::fprintf(stderr, "usage: ffi_scene <fixture.thpkg>\n");
    return 2;
  }
  CHECK(thps_ffi_abi_version() == THPS_FFI_ABI_VERSION);

  ThpsPackage* pkg = nullptr;
  CHECK(thps_package_open_file(argv[1], &pkg) == THPS_OK && pkg);
  CHECK(thps_package_game_id(pkg) == 1);
  CHECK(thps_package_asset_count(pkg) == 3);  // test.psx + test_t.trg + NAME

  const char* geo[] = {"test.psx"};
  ThpsScene* sc = nullptr;
  CHECK(thps_scene_load(pkg, geo, 1, nullptr, 0, &sc) == THPS_OK && sc);
  ThpsSceneInfo info{};
  CHECK(thps_scene_info(sc, &info) == THPS_OK);
  CHECK(info.vertex_count == 3 && info.index_count == 3 && info.batch_count == 1 && info.texture_count == 1);
  CHECK(info.unresolved_faces == 0 && info.objects_drawn == 1);

  size_t n = 0;
  const ThpsVertex* v = thps_scene_vertices(sc, &n);
  CHECK(v && n == 3);
  const uint32_t* idx = thps_scene_indices(sc, &n);
  CHECK(idx && n == 3 && idx[0] == 0 && idx[1] == 1 && idx[2] == 2);
  const ThpsBatch* b = thps_scene_batches(sc, &n);
  CHECK(b && n == 1 && b[0].texture == 0 && b[0].blend == THPS_BLEND_OPAQUE && b[0].index_count == 3);
  ThpsTextureView tv{};
  CHECK(thps_scene_texture(sc, 0, &tv) == THPS_OK && tv.width == 8 && tv.height == 2 && tv.rgba_len == 64 && tv.rgba);
  CHECK(thps_scene_texture(sc, 1, &tv) == THPS_ERR_INDEX);
  // Palette index 5 is magenta -> transparent texel (alpha 0) at x = 5, y = 0.
  CHECK(thps_scene_texture(sc, 0, &tv) == THPS_OK && tv.rgba[5 * 4 + 3] == 0);

  // Level load: props placed from the .TRG, rails/spawn/environment as data.
  const char* trg = "test_t.trg";
  ThpsScene* lv = nullptr;
  CHECK(thps_level_load(pkg, trg, nullptr, geo, 1, geo, 1, &lv) == THPS_OK && lv);
  ThpsLevelInfo li{};
  CHECK(thps_level_info(lv, &li) == THPS_OK && li.has_start == 1);
  CHECK(li.start_pos[0] == 100.0f && li.start_pos[1] == 50.0f && li.start_pos[2] == 200.0f && li.start_yaw == 1);
  CHECK(li.fog_near == 20000 && li.fog_far == 20512 && li.fog_shift == 3 && li.sky_color == 0x00FF8040u);
  CHECK(li.props_drawn == 1 && li.props_unresolved == 0);
  const ThpsProp* props = thps_level_props(lv, &n);
  CHECK(props && n == 1 && props[0].node == 3 && props[0].bouncy == 5 && props[0].model_index == 0);
  const ThpsRail* rails = thps_level_rails(lv, &n);
  CHECK(rails && n == 2 && rails[0].start_node == 4 && rails[0].surface == 1 && rails[0].point_count == 3 &&
        rails[0].trick_target == 7);
  const ThpsVec3* rp = thps_level_rail_points(lv, &n);
  CHECK(rp && n == 4 && rp[1].x == 100.0f && rp[3].z == 100.0f);
  CHECK(thps_level_pickups(lv, &n) && n == 1);
  thps_level_cam_points(lv, &n);
  CHECK(n == 0);  // the synthetic level has no camera points
  CHECK(thps_scene_info(lv, &info) == THPS_OK && info.vertex_count == 6);  // world object + 1 prop
  ThpsScene* none = reinterpret_cast<ThpsScene*>(0x1);
  CHECK(thps_level_load(pkg, "missing_t.trg", nullptr, geo, 1, geo, 1, &none) == THPS_ERR_NOT_FOUND && none == nullptr);
  CHECK(thps_level_load(pkg, nullptr, nullptr, geo, 1, geo, 1, &none) == THPS_ERR_NULL);
  CHECK(thps_level_props(nullptr, &n) == nullptr && n == 0);
  thps_level_info(sc, &li);  // plain scene: empty level data
  thps_level_rails(sc, &n);
  CHECK(li.has_start == 0 && n == 0);
  thps_scene_free(lv);

  // Error paths and last-error text.
  const char* missing[] = {"nope.psx"};
  ThpsScene* bad = reinterpret_cast<ThpsScene*>(0x1);
  CHECK(thps_scene_load(pkg, missing, 1, nullptr, 0, &bad) == THPS_ERR_NOT_FOUND);
  CHECK(bad == nullptr);
  char msg[128] = {0};
  CHECK(thps_last_error(msg, sizeof msg) > 0 && std::strstr(msg, "nope.psx") != nullptr);
  ThpsPackage* bp = reinterpret_cast<ThpsPackage*>(0x1);
  CHECK(thps_package_open_file("/nonexistent/file.thpkg", &bp) == THPS_ERR_IO && bp == nullptr);

  // Null handling.
  CHECK(thps_package_open_file(nullptr, &bp) == THPS_ERR_NULL);
  CHECK(thps_scene_load(nullptr, geo, 1, nullptr, 0, &bad) == THPS_ERR_NULL);
  CHECK(thps_scene_info(nullptr, &info) == THPS_ERR_NULL);
  CHECK(thps_scene_vertices(nullptr, &n) == nullptr && n == 0);
  thps_scene_free(nullptr);
  thps_package_free(nullptr);

  thps_scene_free(sc);
  thps_package_free(pkg);
  std::puts(fails ? "ffi_scene FAILED" : "ffi_scene OK");
  return fails ? 1 : 0;
}
