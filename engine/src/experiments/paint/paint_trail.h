// THPS-Paint core logic (no GL, no SDL, no disc): a bounded, deterministic trail of paint dabs laid along the skater's path.
// The skeleton records the dabs; drawing them is the open job in BRIEF.md.
#pragma once
#include <cstddef>
#include <cstdint>
#include <deque>

namespace thps::experiments::paint {

struct Dab {
  float x = 0, y = 0, z = 0;  // Y-up world units, the skater's position when the dab was laid
  uint8_t color = 0;          // index into kPalette
  uint32_t tick = 0;          // fixed logic tick of the dab
  uint32_t stroke = 0;        // dabs of one stroke are joined; a lifted brush (or a respawn) starts a new stroke
};

// Eight flat colours, RGB 0..255 (strict, no per-vertex tricks needed): the trail cycles through them every `kDabsPerColor` dabs.
inline constexpr uint8_t kPalette[8][3] = {{255, 64, 64}, {255, 160, 32}, {255, 232, 48}, {64, 220, 96}, {48, 200, 255}, {80, 96, 255}, {176, 80, 255}, {255, 96, 200}};
inline constexpr int kDabsPerColor = 24;

class PaintTrail {
 public:
  // `capacity` dabs are kept (the oldest fall off); a new dab needs the skater to have moved at least `spacing` world units since the last one.
  explicit PaintTrail(size_t capacity = 4096, float spacing = 24.0f) : capacity_(capacity ? capacity : 1), spacing2_(spacing * spacing) {}

  // Lays a dab at (x, y, z) when `painting` and far enough from the last dab. Returns true when one was added. Deterministic: the same
  // sequence of calls gives the same trail.
  bool add(float x, float y, float z, uint32_t tick, bool painting = true) {
    if (!painting) { lifted_ = true; return false; }
    if (!dabs_.empty() && !lifted_) {
      const Dab& l = dabs_.back();
      const float dx = x - l.x, dy = y - l.y, dz = z - l.z;
      if (dx * dx + dy * dy + dz * dz < spacing2_) return false;
    }
    if (lifted_ && !dabs_.empty()) ++stroke_;
    lifted_ = false;
    Dab d;
    d.x = x; d.y = y; d.z = z; d.tick = tick; d.stroke = stroke_;
    d.color = static_cast<uint8_t>((total_ / kDabsPerColor) % 8);
    ++total_;
    dabs_.push_back(d);
    if (dabs_.size() > capacity_) dabs_.pop_front();
    return true;
  }
  void clear() { dabs_.clear(); lifted_ = true; }  // `total_` keeps counting so colours do not restart
  const std::deque<Dab>& dabs() const { return dabs_; }
  size_t size() const { return dabs_.size(); }
  uint64_t total_laid() const { return total_; }

 private:
  size_t capacity_;
  float spacing2_;
  std::deque<Dab> dabs_;
  uint64_t total_ = 0;
  uint32_t stroke_ = 0;
  bool lifted_ = true;  // the brush was lifted (or never down): the next dab starts a new stroke
};

}  // namespace thps::experiments::paint
