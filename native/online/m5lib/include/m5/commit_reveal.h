// Venom Online M5: optional input commit-reveal (design v22, 6.6: "Optional input commit-reveal
// costs about one extra round trip"), behind a gym setting.
//
// Each side first sends C_f = H(fight, attempt, side, f, input_f, nonce_f) for frame f. It sends
// the reveal (input_f, nonce_f) only once it holds the counterpart's commit for frame f, so
// neither side can choose an input after seeing the other's. The reveal therefore reaches the
// counterpart about one RTT after the commit was sent, and the input delay has to grow by
// ceil(RTT / frame time) frames. A reveal that doesn't match its commit is a cheat flag.
#pragma once
#include <map>

#include "m5/replay.h"

namespace venom::m5 {

constexpr uint32_t kSettingCommitReveal = uint32_t(gym::Setting::CommitReveal);  // 9 (gymlib G-M5-2): 0 off, 1 on
constexpr uint32_t kSettingOpenGym = uint32_t(gym::Setting::OpenGym);            // 10 (G-M5-2): listing opt-in
constexpr uint32_t kFrameMs = 1000 / 60;      // 16 ms per 60 Hz simulation step (integer)

// Input delay with commit-reveal: base + ceil(rtt / frame time).
uint16_t commit_reveal_delay(uint16_t base_delay, uint32_t rtt_ms);

struct CrCommit {
  uint32_t frame = 0;
  Hash32 c;
};
struct CrReveal {
  uint32_t frame = 0;
  uint32_t input = 0;
  Hash32 nonce;
};

enum class CrErr : uint8_t { Ok = 0, NoCommit, Mismatch, Duplicate, Early };

class CommitReveal {
 public:
  CommitReveal(const ICrypto& c, const Hash32& fight, uint32_t attempt, uint8_t side, const Hash32& secret)
      : c_(c), fight_(fight), attempt_(attempt), side_(side), secret_(secret) {}
  // Own input for frame f: returns the commit to send.
  CrCommit commit(uint32_t frame, uint32_t input);
  // Counterpart's commit arrived.
  CrErr on_commit(const CrCommit& k);
  // Reveals that may be sent now (own frames whose counterpart commit is held). Each once.
  std::vector<CrReveal> due_reveals();
  // Counterpart's reveal: verified against its commit; on Ok, `input` is the counterpart's input.
  CrErr on_reveal(const CrReveal& r, uint32_t& input);
  uint32_t flags() const { return flags_; }

 private:
  Hash32 commitment(uint8_t side, uint32_t frame, uint32_t input, const Hash32& nonce) const;
  const ICrypto& c_;
  Hash32 fight_;
  uint32_t attempt_;
  uint8_t side_;
  Hash32 secret_;
  std::map<uint32_t, CrReveal> own_;      // committed, not yet revealed
  std::map<uint32_t, Hash32> theirs_;     // counterpart commits
  std::map<uint32_t, bool> revealed_in_;  // counterpart frames already revealed
  uint32_t flags_ = 0;
};

}  // namespace venom::m5
