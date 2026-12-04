// Line-versus-face query used by every skater probe (spec section 6.1). Faces are static world
// geometry baked to whole-unit world coordinates by the Rust side (thps_collision_*).
#pragma once
#include <cstdint>
#include <utility>
#include <vector>

#include "fixed.h"

namespace thps::phys {

struct Face {
  int32_t v[4][3];     // whole world units; quad winds (v0, v1, v3, v2)
  bool triangle = false;
  int16_t n[3];        // Q4.12 face normal
  uint16_t flags = 0;  // word 0
  uint32_t tag = 0;    // checksum of the owning model (0: none): hides objects, names trigger regions
  uint16_t flags2 = 0; // 0x0001 non-collidable, 0x0002 trigger, 0x0040 air, 0x0080 no-wallride,
                       // 0x0100 non-skateable, 0x1E00 terrain
};

struct Hit {
  Vec3i point;           // Q20.12
  Vec3i normal;          // Q4.12, widened
  int32_t dist = 0;      // whole units from the segment start
  int32_t dist_q2 = 0;   // the same distance with two fractional bits (before the final >> 2)
  uint16_t flags = 0;
  uint16_t flags2 = 0;
  bool air() const { return (flags2 & 0x0040) != 0; }
  bool skateable() const { return (flags2 & 0x0100) == 0; }
  bool wallride() const { return (flags2 & 0x0080) == 0; }
  int terrain() const { return (flags2 & 0x1E00) >> 9; }
};

// Which faces a query may hit. Skater and bullet queries are the skater's own (spec 2B 6.1); the camera
// kinds additionally skip faces flagged non-collidable (0x0020), and `CameraCol` only sees faces that
// carry the camera-collidable bit (0x0010); line-of-sight queries skip glass-like faces (0x0040).
enum class Query { Skater, Bullet, CameraFloor, CameraCol, Los };

// A rectangular cut-out in a wall (portals, ADR-085): wall faces whose hit point lies inside it do not block. Y-up whole units.
struct Aperture {
  double cx = 0, cy = 0, cz = 0;  // centre
  double nx = 0, nz = 1;          // horizontal facing of the wall plane
  double half_w = 0, half_h = 0;
};

class CollisionWorld {
 public:
  void set_apertures(std::vector<Aperture> a) { apertures_ = std::move(a); }
  const std::vector<Aperture>& apertures() const { return apertures_; }
  void set_faces(std::vector<Face> f);
  const std::vector<Face>& faces() const { return faces_; }
  // Objects whose model checksum is listed are not collidable (hidden by trigger commands, 1P bits 0x41).
  void set_hidden(std::vector<uint32_t> sorted_tags) { hidden_ = std::move(sorted_tags); }
  void hide(uint32_t tag, bool hidden);
  bool is_hidden(uint32_t tag) const;
  // Checksums of the trigger faces (flags2 bit 0x0002) crossed by the segment; each tag once.
  void trigger_hits(Vec3i start, Vec3i end, std::vector<uint32_t>* tags) const;
  // `bullet` ignores invisible air-extension faces (re-query while airborne).
  bool line(Vec3i start, Vec3i end, bool bullet, Hit* out) const { return line(start, end, bullet ? Query::Bullet : Query::Skater, out); }
  bool line(Vec3i start, Vec3i end, Query kind, Hit* out) const;

 private:
  std::vector<Face> faces_;
  std::vector<int32_t> bb_;  // 6 ints per face: min xyz, max xyz
  std::vector<uint32_t> hidden_;
  std::vector<Aperture> apertures_;
  bool in_aperture(const Face& f, double t_num, double t_den, const int64_t l0[3], const int64_t d[3]) const;
};

}  // namespace thps::phys
