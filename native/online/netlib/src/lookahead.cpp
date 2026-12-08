#include "netlib/lookahead.h"

namespace venom::net {

bool LookaheadMonitor::on_input(uint32_t frame, uint64_t arrival) {
  uint64_t dl = deadline_us(frame);
  uint64_t w = window_us();
  uint64_t open = dl > w ? dl - w : 0;
  uint64_t tail_start = dl - w * cfg_.tail_pct / 100;
  Rec r;
  r.missed = arrival > dl;
  r.tail = arrival >= tail_start;
  r.beyond = arrival > open + owl_ + cfg_.jitter_us;
  recs_.push_back(r);
  while (recs_.size() > cfg_.sample) recs_.pop_front();
  return !r.missed;
}

LookaheadStats LookaheadMonitor::stats() const {
  LookaheadStats s;
  for (const Rec& r : recs_) {
    s.samples++;
    s.in_tail += r.tail;
    s.beyond_latency += r.beyond;
    s.missed += r.missed;
  }
  // The tail rule is only meaningful when an honest input is expected to
  // arrive before the tail: open + latency + jitter < tail start.
  uint64_t w = window_us();
  s.tail_rule_applies = uint64_t(owl_) + cfg_.jitter_us < w - w * cfg_.tail_pct / 100;
  return s;
}

bool LookaheadMonitor::flagged() const {
  LookaheadStats s = stats();
  if (s.samples < cfg_.min_samples) return false;
  bool tail = s.tail_rule_applies && uint64_t(s.in_tail) * 100 > uint64_t(cfg_.late_pct) * s.samples;
  bool beyond = uint64_t(s.beyond_latency) * 100 > uint64_t(cfg_.late_pct) * s.samples;
  return tail || beyond;
}

}  // namespace venom::net
