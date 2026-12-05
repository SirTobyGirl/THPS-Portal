// RAII wrappers over the Rust C ABI (thps_ffi.h).
#pragma once
#include <memory>
#include <span>
#include <string>
#include <vector>

#include "thps_ffi.h"

namespace thps {

class Package {
 public:
  static std::unique_ptr<Package> open(const std::string& path, std::string* err);
  ~Package();
  Package(const Package&) = delete;
  Package& operator=(const Package&) = delete;
  uint32_t game_id() const { return thps_package_game_id(pkg_); }
  uint32_t asset_count() const { return thps_package_asset_count(pkg_); }
  const ThpsPackage* raw() const { return pkg_; }
  // Asset FourCC ("PSX4", "TRG2", "BLOB", ...) of `name` (case-insensitive), or an empty string.
  std::string asset_type(const std::string& name) const;
  // Every asset path in the package, in package order.
  std::vector<std::string> asset_names() const;
  // The skaters this game offers, read from its executable: display name and model id (`<model>.psx`).
  struct SkaterInfo { std::string name, model; std::vector<uint8_t> stats; };  // stats: THPS 2/4 records' twelve stat bytes, empty for THPS 1
  std::vector<SkaterInfo> skater_roster() const;
  // The level names of THPS 1's own tables (read from the disc's executable when the package was built): `trg` is the level's file stem lower-cased
  // without its `_t` ("skware"), `name` what the game calls it ("Warehouse"). Empty for other games.
  struct LevelName { std::string trg, name; };
  std::vector<LevelName> level_names() const;
  // The bytes of one asset (empty and false when it is not there).
  bool asset_bytes(const std::string& name, std::string* out) const;

 private:
  explicit Package(ThpsPackage* p) : pkg_(p) {}
  ThpsPackage* pkg_;
};

class Scene {
 public:
  static std::unique_ptr<Scene> load(const Package& pkg, const std::vector<std::string>& geometry,
                                     const std::vector<std::string>& library, std::string* err);
  // Like load(), plus the level's `.TRG` (props in the scene, rails/spawn/environment as data).
  // `restart` (may be empty) overrides the restart node chosen by the level's own start-up list.
  static std::unique_ptr<Scene> load_level(const Package& pkg, const std::string& trg, const std::string& restart,
                                           const std::vector<std::string>& geometry,
                                           const std::vector<std::string>& library, std::string* err);
  // A character `.PSX` (e.g. "hawk.psx", "spidey.psx"): rest mesh in bone-local space (ThpsVertex::part
  // names the bone), skeleton and decoded animations.
  static std::unique_ptr<Scene> load_character(const Package& pkg, const std::string& psx, std::string* err);
  // 12 for matrix characters (pre-composed 3x3 + translation per bone), 6 for Euler/pivot ones.
  uint32_t stride() const { return thps_character_stride(scene_); }
  uint32_t bone_count() const { uint32_t b = 0, a = 0; thps_character_counts(scene_, &b, &a); return b; }
  uint32_t anim_count() const { uint32_t b = 0, a = 0; thps_character_counts(scene_, &b, &a); return a; }
  std::span<const uint16_t> bone_parents() const { size_t n = 0; const uint16_t* p = thps_character_parents(scene_, &n); return {p, n}; }
  // Frames x bones x 6 i16 (rot xyz, pivot xyz); valid until the next call. Empty on error.
  std::span<const int16_t> animation(uint32_t id, uint32_t* frames) {
    const int16_t* p = thps_character_anim(scene_, id, frames);
    return p ? std::span<const int16_t>(p, static_cast<size_t>(*frames) * bone_count() * thps_character_stride(scene_)) : std::span<const int16_t>();
  }
  ~Scene();
  Scene(const Scene&) = delete;
  Scene& operator=(const Scene&) = delete;

  const ThpsSceneInfo& info() const { return info_; }
  std::span<const ThpsVertex> vertices() const { return vertices_; }
  std::span<const uint32_t> indices() const { return indices_; }
  std::span<const ThpsBatch> batches() const { return batches_; }
  bool texture(uint32_t index, ThpsTextureView* out) const { return thps_scene_texture(scene_, index, out) == THPS_OK; }

  // Level data (all empty unless loaded with load_level). Positions are world space, Y-up.
  const ThpsLevelInfo& level() const { return level_; }
  std::span<const ThpsRail> rails() const { return rails_; }
  std::span<const ThpsVec3> rail_points() const { return rail_points_; }
  std::span<const ThpsProp> props() const { return props_; }
  std::span<const ThpsColFace> prop_collision() const { return prop_col_; }
  std::span<const ThpsPickup> pickups() const { return pickups_; }
  std::span<const ThpsGlow> glows() const { return glows_; }
  std::span<const ThpsEmitter> emitters() const { return emitters_; }
  std::span<const ThpsCamPoint> cam_points() const { return cam_points_; }
  // Model checksums hidden (not drawn, not collidable) by the level start-up pulse.
  std::span<const uint32_t> hidden_models() const { return hidden_; }
  // Visibility commands of the level's trigger regions.
  std::span<const ThpsTriggerVis> trigger_vis() const { return trigger_vis_; }
  // SEND_KILL_LOUDLY of the trigger regions (glass panes, bouncy props) and GAP_POLY_HIT polygons.
  std::span<const ThpsTriggerKill> trigger_kills() const { return trigger_kills_; }
  std::span<const ThpsGapPoly> gap_polys() const { return gap_polys_; }
  // Pickups created by crossing a trigger region (its pulse chain reaches them; ADR-079).
  std::span<const ThpsTriggerSpawn> trigger_spawns() const { return trigger_spawns_; }
  std::span<const ThpsTriggerProp> trigger_props() const { return trigger_props_; }
  // Owner of each run of vertices: `ThpsVertex::part - 1` indexes this list (kind 0: geometry object keyed by
  // its model checksum, kind 1: .TRG prop keyed by its node).
  std::span<const ThpsOwner> owners() const { return owners_; }

 private:
  explicit Scene(ThpsScene* s);
  ThpsScene* scene_;
  ThpsSceneInfo info_{};
  std::span<const ThpsVertex> vertices_;
  std::span<const uint32_t> indices_;
  std::span<const ThpsBatch> batches_;
  ThpsLevelInfo level_{};
  std::span<const ThpsRail> rails_;
  std::span<const ThpsVec3> rail_points_;
  std::span<const ThpsProp> props_;
  std::span<const ThpsColFace> prop_col_;
  std::span<const ThpsPickup> pickups_;
  std::span<const ThpsGlow> glows_;
  std::span<const ThpsEmitter> emitters_;
  std::span<const ThpsCamPoint> cam_points_;
  std::span<const uint32_t> hidden_;
  std::span<const ThpsTriggerVis> trigger_vis_;
  std::span<const ThpsTriggerKill> trigger_kills_;
  std::span<const ThpsGapPoly> gap_polys_;
  std::span<const ThpsTriggerSpawn> trigger_spawns_;
  std::span<const ThpsTriggerProp> trigger_props_;
  std::span<const ThpsOwner> owners_;
};

std::string last_ffi_error();

}  // namespace thps
