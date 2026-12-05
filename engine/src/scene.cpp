#include "scene.h"

#include <cstdlib>
#include <cstring>

#include <cctype>

#include <cstdint>

namespace thps {

namespace {
std::string lower(std::string s) {
  for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return s;
}
}  // namespace

std::vector<std::string> Package::asset_names() const {
  size_t n = 0;
  const uint8_t* b = thps_package_asset_names(pkg_, &n);
  std::vector<std::string> out;
  for (size_t i = 0; i + 4 < n;) {
    const char* s = reinterpret_cast<const char*>(b + i + 4);
    const size_t len = std::strlen(s);
    out.emplace_back(s, len);
    i += 4 + len + 1;
  }
  return out;
}

std::vector<Package::SkaterInfo> Package::skater_roster() const {
  size_t n = 0;
  const uint8_t* b = thps_package_skater_roster(pkg_, &n);
  std::vector<SkaterInfo> out;
  const std::string all = b ? std::string(reinterpret_cast<const char*>(b), n) : std::string();
  for (size_t at = 0; at < all.size();) {
    size_t nl = all.find('\n', at);
    if (nl == std::string::npos) nl = all.size();
    const std::string line = all.substr(at, nl - at);
    at = nl + 1;
    const size_t tab = line.find('\t');
    if (tab == std::string::npos) continue;
    const size_t tab2 = line.find('\t', tab + 1);
    SkaterInfo info{line.substr(0, tab), line.substr(tab + 1, tab2 == std::string::npos ? std::string::npos : tab2 - tab - 1), {}};
    if (tab2 != std::string::npos)
      for (size_t q = tab2 + 1; q < line.size();) {
        size_t c = line.find(',', q);
        if (c == std::string::npos) c = line.size();
        info.stats.push_back(static_cast<uint8_t>(std::atoi(line.substr(q, c - q).c_str())));
        q = c + 1;
      }
    out.push_back(std::move(info));
  }
  return out;
}

bool Package::asset_bytes(const std::string& name, std::string* out) const {
  ThpsBlob* b = nullptr;
  if (thps_package_asset_copy(pkg_, name.c_str(), &b) != THPS_OK) return false;
  size_t n = 0;
  const uint8_t* p = thps_blob_data(b, &n);
  out->assign(reinterpret_cast<const char*>(p), n);
  thps_blob_free(b);
  return true;
}

std::vector<Package::LevelName> Package::level_names() const {
  size_t n = 0;
  const uint8_t* b = thps_package_career_tables(pkg_, &n);
  std::vector<LevelName> out;
  const std::string all = b ? std::string(reinterpret_cast<const char*>(b), n) : std::string();
  for (size_t at = 0; at < all.size();) {
    size_t nl = all.find('\n', at);
    if (nl == std::string::npos) nl = all.size();
    std::vector<std::string> f;
    for (size_t q = at; q <= nl;) {
      size_t t = all.find('\t', q);
      if (t == std::string::npos || t > nl) t = nl;
      f.push_back(all.substr(q, t - q));
      q = t + 1;
    }
    at = nl + 1;
    if (f.size() == 14 && f[0] == "L") {  // `L index name city is_competition trg ...`
      std::string trg = lower(f[5]);
      if (trg.size() > 4 && trg.compare(trg.size() - 4, 4, ".trg") == 0) trg.resize(trg.size() - 4);
      if (trg.size() > 2 && trg.compare(trg.size() - 2, 2, "_t") == 0) trg.resize(trg.size() - 2);
      out.push_back({trg, f[2]});
    }
  }
  return out;
}

std::string Package::asset_type(const std::string& name) const {
  size_t n = 0;
  const uint8_t* b = thps_package_asset_names(pkg_, &n);
  const std::string want = lower(name);
  for (size_t i = 0; i + 4 < n;) {
    const char* s = reinterpret_cast<const char*>(b + i + 4);
    const size_t len = std::strlen(s);
    if (lower(std::string(s, len)) == want) return std::string(reinterpret_cast<const char*>(b + i), 4);
    i += 4 + len + 1;
  }
  return {};
}

std::string last_ffi_error() {
  const size_t n = thps_last_error(nullptr, 0);
  std::string s(n + 1, '\0');
  thps_last_error(s.data(), s.size());
  s.resize(n);
  return s;
}

std::unique_ptr<Package> Package::open(const std::string& path, std::string* err) {
  ThpsPackage* p = nullptr;
  const int32_t rc = thps_package_open_file(path.c_str(), &p);
  if (rc != THPS_OK) {
    if (err) *err = "open '" + path + "' failed (" + std::to_string(rc) + "): " + last_ffi_error();
    return nullptr;
  }
  return std::unique_ptr<Package>(new Package(p));
}

Package::~Package() { thps_package_free(pkg_); }

std::unique_ptr<Scene> Scene::load(const Package& pkg, const std::vector<std::string>& geometry,
                                   const std::vector<std::string>& library, std::string* err) {
  std::vector<const char*> g, l;
  for (const auto& s : geometry) g.push_back(s.c_str());
  for (const auto& s : library) l.push_back(s.c_str());
  ThpsScene* s = nullptr;
  const int32_t rc = thps_scene_load(pkg.raw(), g.data(), g.size(), l.data(), l.size(), &s);
  if (rc != THPS_OK) {
    if (err) *err = "scene load failed (" + std::to_string(rc) + "): " + last_ffi_error();
    return nullptr;
  }
  return std::unique_ptr<Scene>(new Scene(s));
}

std::unique_ptr<Scene> Scene::load_level(const Package& pkg, const std::string& trg, const std::string& restart,
                                         const std::vector<std::string>& geometry,
                                         const std::vector<std::string>& library, std::string* err) {
  std::vector<const char*> g, l;
  for (const auto& s : geometry) g.push_back(s.c_str());
  for (const auto& s : library) l.push_back(s.c_str());
  ThpsScene* s = nullptr;
  const int32_t rc = thps_level_load(pkg.raw(), trg.c_str(), restart.empty() ? nullptr : restart.c_str(), g.data(),
                                     g.size(), l.data(), l.size(), &s);
  if (rc != THPS_OK) {
    if (err) *err = "level load failed (" + std::to_string(rc) + "): " + last_ffi_error();
    return nullptr;
  }
  return std::unique_ptr<Scene>(new Scene(s));
}

std::unique_ptr<Scene> Scene::load_character(const Package& pkg, const std::string& psx, std::string* err) {
  ThpsScene* s = nullptr;
  const int32_t rc = thps_character_load(pkg.raw(), psx.c_str(), &s);
  if (rc != THPS_OK) {
    if (err) *err = "character load failed (" + std::to_string(rc) + "): " + last_ffi_error();
    return nullptr;
  }
  return std::unique_ptr<Scene>(new Scene(s));
}

Scene::Scene(ThpsScene* s) : scene_(s) {
  thps_scene_info(scene_, &info_);
  size_t n = 0;
  const ThpsVertex* v = thps_scene_vertices(scene_, &n);
  vertices_ = std::span<const ThpsVertex>(v, n);
  const uint32_t* i = thps_scene_indices(scene_, &n);
  indices_ = std::span<const uint32_t>(i, n);
  const ThpsBatch* b = thps_scene_batches(scene_, &n);
  batches_ = std::span<const ThpsBatch>(b, n);
  thps_level_info(scene_, &level_);
  rails_ = std::span<const ThpsRail>(thps_level_rails(scene_, &n), n);
  rail_points_ = std::span<const ThpsVec3>(thps_level_rail_points(scene_, &n), n);
  props_ = std::span<const ThpsProp>(thps_level_props(scene_, &n), n);
  prop_col_ = std::span<const ThpsColFace>(thps_level_prop_collision(scene_, &n), n);
  pickups_ = std::span<const ThpsPickup>(thps_level_pickups(scene_, &n), n);
  glows_ = std::span<const ThpsGlow>(thps_level_glows(scene_, &n), n);
  emitters_ = std::span<const ThpsEmitter>(thps_level_emitters(scene_, &n), n);
  cam_points_ = std::span<const ThpsCamPoint>(thps_level_cam_points(scene_, &n), n);
  hidden_ = std::span<const uint32_t>(thps_level_hidden_models(scene_, &n), n);
  trigger_vis_ = std::span<const ThpsTriggerVis>(thps_level_trigger_vis(scene_, &n), n);
  trigger_kills_ = std::span<const ThpsTriggerKill>(thps_level_trigger_kills(scene_, &n), n);
  gap_polys_ = std::span<const ThpsGapPoly>(thps_level_gap_polys(scene_, &n), n);
  trigger_spawns_ = std::span<const ThpsTriggerSpawn>(thps_level_trigger_spawns(scene_, &n), n);
  trigger_props_ = std::span<const ThpsTriggerProp>(thps_level_trigger_props(scene_, &n), n);
  owners_ = std::span<const ThpsOwner>(thps_scene_owners(scene_, &n), n);
}

Scene::~Scene() { thps_scene_free(scene_); }

}  // namespace thps
