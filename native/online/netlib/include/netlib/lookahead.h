// Input deadlines and lookahead flagging (6.6): fixed input-delay frames and
// a per-frame deadline. A peer is flagged when more than 20% of its inputs
// arrive in the last 10% of the window, or later than its one-way latency
// allows.
//
// Model (integer microseconds): frame f is simulated locally at
// deadline(f) = t0 + f * frame_us and needs the peer's input for f by then.
// The peer produced that input at its frame f - delay, so the window is
// [deadline(f) - delay * frame_us, deadline(f)]. An honest input arrives at
// about open(f) + one-way latency.
#pragma once
#include <cstdint>
#include <deque>

namespace venom::net {

struct LookaheadConfig {
  uint32_t frame_us = 16667;   // 60 Hz simulation
  uint16_t input_delay = 4;    // frames
  uint32_t sample = 300;       // sliding sample of the last N inputs (5 s)
  uint32_t min_samples = 120;  // no verdict before 2 s of inputs
  uint32_t late_pct = 20;      // "more than 20%"
  uint32_t tail_pct = 10;      // "the last 10% of the window"
  uint32_t jitter_us = 4000;   // allowance on top of the one-way latency
};

struct LookaheadStats {
  uint32_t samples = 0, in_tail = 0, beyond_latency = 0, missed = 0;
  bool tail_rule_applies = true;
};

class LookaheadMonitor {
 public:
  LookaheadMonitor(const LookaheadConfig& cfg, uint64_t t0_us) : cfg_(cfg), t0_(t0_us) {}
  void set_one_way_latency_us(uint32_t owl) { owl_ = owl; }
  uint64_t deadline_us(uint32_t frame) const { return t0_ + uint64_t(frame) * cfg_.frame_us; }
  uint64_t window_us() const { return uint64_t(cfg_.input_delay) * cfg_.frame_us; }
  // Records the arrival of the peer's input for `frame`. Returns false when
  // the input missed its deadline (the simulation had to wait).
  bool on_input(uint32_t frame, uint64_t arrival_us);
  bool flagged() const;
  LookaheadStats stats() const;

 private:
  struct Rec {
    bool tail, beyond, missed;
  };
  LookaheadConfig cfg_;
  uint64_t t0_;
  uint32_t owl_ = 0;
  std::deque<Rec> recs_;
};

}  // namespace venom::net
