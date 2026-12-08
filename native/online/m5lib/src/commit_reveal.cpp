// Venom Online M5: input commit-reveal (see commit_reveal.h).
#include "m5/commit_reveal.h"

#include "netlib/commit_reveal.h"

namespace venom::m5 {

uint16_t commit_reveal_delay(uint16_t base_delay, uint32_t rtt_ms) {
  const uint32_t extra = (rtt_ms + kFrameMs - 1) / kFrameMs;
  const uint32_t d = uint32_t(base_delay) + extra;
  return uint16_t(d > 0xFFFF ? 0xFFFF : d);
}

// netlib N-M5-2: H("venom.net.cr.v1" || fight || attempt || side || frame || input || nonce).
Hash32 CommitReveal::commitment(uint8_t side, uint32_t frame, uint32_t input, const Hash32& nonce) const {
  return net::cr_commitment(c_, fight_, attempt_, side, frame, input, nonce);
}

CrCommit CommitReveal::commit(uint32_t frame, uint32_t input) {
  Writer w;
  w.h(secret_);
  w.h(fight_);
  w.u32(attempt_);
  w.u32(frame);
  const Hash32 nonce = gym::hash_tagged(c_, "venom.m5.cr.nonce.v1", w.data());
  own_[frame] = {frame, input, nonce};
  return {frame, commitment(side_, frame, input, nonce)};
}

CrErr CommitReveal::on_commit(const CrCommit& k) {
  if (theirs_.count(k.frame)) {
    if (theirs_[k.frame] != k.c) flags_++;
    return CrErr::Duplicate;
  }
  theirs_[k.frame] = k.c;
  return CrErr::Ok;
}

std::vector<CrReveal> CommitReveal::due_reveals() {
  std::vector<CrReveal> out;
  for (auto it = own_.begin(); it != own_.end();) {
    if (theirs_.count(it->first)) {
      out.push_back(it->second);
      it = own_.erase(it);
    } else {
      ++it;
    }
  }
  return out;
}

CrErr CommitReveal::on_reveal(const CrReveal& r, uint32_t& input) {
  auto it = theirs_.find(r.frame);
  if (it == theirs_.end()) {
    flags_++;  // a reveal before its commit defeats the scheme
    return CrErr::NoCommit;
  }
  if (revealed_in_.count(r.frame)) return CrErr::Duplicate;
  if (commitment(uint8_t(1 - side_), r.frame, r.input, r.nonce) != it->second) {
    flags_++;
    return CrErr::Mismatch;
  }
  revealed_in_[r.frame] = true;
  input = r.input;
  return CrErr::Ok;
}

}  // namespace venom::m5
