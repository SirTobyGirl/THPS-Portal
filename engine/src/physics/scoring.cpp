#include "scoring.h"

#include <algorithm>

namespace thps::phys {

int32_t Scoring::repeat_score(int32_t slot, int32_t base) const {
  if (slot < 0 || slot >= kSlots) return base;
  const int32_t c = run_trick_count[slot];
  return c <= 1 ? base : c == 2 ? base * 75 / 100 : c == 3 ? base / 2 : c == 4 ? base / 4 : base / 10;
}

int32_t Scoring::award(int32_t slot, int32_t base_score) {
  if (slot < 0 || slot >= kSlots) return 0;
  int32_t pts;
  if (base_score < 0) {
    pts = -base_score;
  } else {
    ++run_trick_count[slot];
    ++combo_trick_count[slot];
    pts = repeat_score(slot, base_score);
    has_scored_trick = true;
  }
  if (queue_count == 0 && landed_bank > 0) {  // a new trick flushes the previous landing at once
    total_score += landed_bank;
    landed_bank = 0;
    landed_hold_timer = 0;
  }
  if (queue_count < 19) ++queue_count;
  queue[queue_count - 1] = {slot, pts};
  combo_active = true;
  return pts;
}

void Scoring::hold_bonus(int32_t delta) {
  if (queue_count > 0) queue[queue_count - 1].points += delta;
}

void Scoring::add_spin(int32_t brads, bool no_spin_score) {
  spin_tally += brads;
  while (spin_tally >= 2048 || spin_tally <= -2048) {
    spin_tally += spin_tally > 0 ? -2048 : 2048;
    if (!no_spin_score) ++num_180_spins;
  }
}

int32_t Scoring::unmultiplied_sum() const {
  int32_t sum = 0;
  for (int i = 0; i < queue_count; ++i) sum += queue[i].points;
  return sum;
}

int32_t Scoring::combo_score_of(int32_t sum, int32_t n, int32_t s) {
  const int32_t half = s < 3 ? 2 * n + s : 2 * n + 2 * s - 2;
  return (sum * half) >> 1;
}

LandResult Scoring::land(bool from_vert, bool no_spin_score) {
  if (!no_spin_score && std::abs(spin_tally) > 1500) ++num_180_spins;
  bool cancelled = false;
  if (num_180_spins == 1 && from_vert) {
    num_180_spins = 0;
    cancelled = true;
  }
  if (!has_scored_trick && num_180_spins > 0 && !cancelled) award(74, -(50 * std::min(num_180_spins, 7)));
  LandResult r;
  r.entries = queue_count;
  const int32_t sum = unmultiplied_sum();
  r.combo_score = combo_score_of(sum, queue_count, num_180_spins);
  r.speed_bonus = std::min(20, sum / 100);
  landed_bank += r.combo_score;
  landed_hold_timer = 40;  // the combo readout holds for 40 frames before it rolls into the total
  if (has_scored_trick) {
    if (special_active_timer == 0) {
      special_meter += r.combo_score;
      if (special_meter >= kSpecialThreshold) {
        special_meter = 0;
        special_active_timer = kSpecialTime;
      }
    } else {
      special_active_timer = std::min(kSpecialTime, special_active_timer + r.combo_score / 5);
    }
  }
  queue_count = 0;
  combo_active = false;
  has_scored_trick = false;
  for (int32_t& c : combo_trick_count) c = 0;
  num_180_spins = 0;
  spin_tally = 0;
  return r;
}

void Scoring::bail() {
  queue_count = 0;
  combo_active = false;
  has_scored_trick = false;
  for (int i = 0; i < kSlots; ++i) {
    run_trick_count[i] -= combo_trick_count[i];
    combo_trick_count[i] = 0;
  }
  num_180_spins = 0;
  spin_tally = 0;
  special_meter = 0;
  special_active_timer = 0;
}

void Scoring::tick() {
  if (special_meter > 0) special_meter = std::max(0, special_meter - 2);
  if (special_active_timer > 0) special_active_timer = std::max(0, special_active_timer - 2);
}

void Scoring::roll_total() {
  if (landed_hold_timer > 0) {
    --landed_hold_timer;
    return;
  }
  const int32_t step = landed_bank > 10000 ? 250 : landed_bank > 2000 ? 100 : landed_bank > 25 ? 25 : landed_bank;
  total_score += step;
  landed_bank -= step;
}

}  // namespace thps::phys
