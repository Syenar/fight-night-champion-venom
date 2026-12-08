// Venom Online M5 / U9: the game's own gym simulation used for presentation only.
//
// The game simulates unplayed gym games client-side (GymGameSimulation sub_82D31C28 runs a
// FightSimLogic object, then sends ClubSeason.submitScores with SIMU = 1; M4 findings 2). Venom
// keeps those results as display-only "presentation results": shown on the local screens next to
// the fold's own simulated result (gymlib simulate_fight), never turned into member events, never
// submitted, never read by the fold. This module is the only place that stores them, and it has
// no path to the gym node.
#pragma once
#include <map>
#include <string>

#include "gymlib/fold.h"

namespace venom::m5 {

struct PresentationResult {
  gym::Hash32 fight;
  uint8_t winner = 0;  // 0 a, 1 b, 2 draw, as the game's FightSimLogic reported it (WLT)
  uint16_t score_a = 0, score_b = 0;
  uint64_t at = 0;
};

class PresentationStore {
 public:
  // From [A] submitScores with SIMU = 1. Keeps at most one per fight (the latest).
  void record(const PresentationResult& r);
  // What the screens may show for a fight: the fold's decided result if there is one, otherwise
  // the presentation result marked "game preview".
  struct Shown {
    bool from_fold = false;
    bool preview = false;
    uint8_t winner = 0;
    uint16_t score_a = 0, score_b = 0;
  };
  Shown shown(const gym::FoldState& st, const gym::Hash32& fight) const;
  size_t size() const { return m_.size(); }

 private:
  std::map<gym::Hash32, PresentationResult> m_;
};

}  // namespace venom::m5
