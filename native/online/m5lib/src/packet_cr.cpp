// Venom Online M5: commit-reveal on the live game datagrams over netlib's typed payloads (see packet_cr.h).
#include "m5/packet_cr.h"

#include "netlib/commit_reveal.h"

namespace venom::m5 {

Hash32 PacketCommitReveal::packet_hash(uint8_t side, const uint8_t* p, size_t n) const {
  Writer w;
  w.h(fight_);
  w.u8(side);
  w.raw(p, n);
  return gym::hash_tagged(c_, "venom.m5.pcr.v2", w.data());
}

void PacketCommitReveal::on_outgoing(const uint8_t* p, size_t n, uint64_t now) {
  Held h;
  h.seq = next_seq_++;
  h.data.assign(p, p + n);
  h.h = packet_hash(side_, p, n);
  h.t = now;
  h.committed = false;
  q_.push_back(std::move(h));
  while (q_.size() > 4096) q_.pop_front();
}

std::vector<Bytes> PacketCommitReveal::flush(uint64_t now) {
  std::vector<net::CrCommitEntry> commits;
  std::vector<net::CrRevealEntry> reveals;
  std::vector<Bytes> raws;
  // Datagram budget (netlib game channel: 150/s): reveals normally ride the next commit payload (one typed
  // payload + the RAW datagrams per frame). Reveals that became due between frames wait at most 12 ms.
  bool fresh = false;
  for (auto& h : q_) fresh |= !h.committed;
  const bool due = !q_.empty() && q_.front().committed && q_.front().seq <= peer_max_commit_;
  if (due && !due_since_) due_since_ = now ? now : 1;
  const bool hold_reveals = !fresh && due && now < due_since_ + 12 && now < q_.front().t + max_hold_;
  for (auto& h : q_)
    if (!h.committed && commits.size() < net::kCrMaxEntries) {
      commits.push_back({h.seq, net::cr_commitment(c_, fight_, attempt_, side_, h.seq, uint32_t(h.data.size()), h.h)});
      h.committed = true;
    }
  while (!hold_reveals && !q_.empty() && q_.front().committed && reveals.size() < net::kCrMaxEntries &&
         (q_.front().seq <= peer_max_commit_ || now >= q_.front().t + max_hold_)) {
    Held& h = q_.front();
    if (h.seq > peer_max_commit_) forced_++;
    reveals.push_back({h.seq, uint32_t(h.data.size()), h.h});
    raws.push_back(net::encode_raw_game(h.data));
    released_++;
    q_.pop_front();
  }
  if (!reveals.empty()) due_since_ = 0;
  std::vector<Bytes> out;
  if (!commits.empty() || !reveals.empty()) out.push_back(net::encode_cr(commits, reveals));
  for (auto& r : raws) out.push_back(std::move(r));
  return out;
}

bool PacketCommitReveal::on_payload(const uint8_t* p, size_t n, uint64_t now, std::vector<Bytes>& game) {
  Bytes raw;
  std::vector<net::CrCommitEntry> commits;
  std::vector<net::CrRevealEntry> reveals;
  if (!net::parse_game_payload(p, n, raw, commits, reveals)) return false;
  const uint8_t them = uint8_t(1 - side_);
  for (auto& c : commits) {
    if (theirs_.count(c.frame)) {
      if (theirs_[c.frame] != c.commit) duplicate_++;
      continue;
    }
    theirs_[c.frame] = c.commit;
    if (c.frame > peer_max_commit_) peer_max_commit_ = c.frame;
  }
  for (auto& r : reveals) {
    auto it = theirs_.find(r.frame);
    if (it == theirs_.end()) {
      early_++;
      continue;
    }
    if (revealed_.count(r.frame)) {
      duplicate_++;
      continue;
    }
    if (net::cr_commitment(c_, fight_, attempt_, them, r.frame, r.input, r.nonce) != it->second) {
      mismatch_++;
      continue;
    }
    revealed_[r.frame] = true;
    auto pit = pending_.find(r.nonce);
    if (pit != pending_.end()) pending_.erase(pit);  // the RAW overtook its reveal
    else allowed_[r.nonce]++;
  }
  if (!raw.empty()) {
    const Hash32 h = packet_hash(them, raw.data(), raw.size());
    auto it = allowed_.find(h);
    if (it != allowed_.end()) {
      if (--it->second == 0) allowed_.erase(it);
    } else {
      pending_[h] = now;
    }
    game.push_back(std::move(raw));
  }
  while (theirs_.size() > 8192) theirs_.erase(theirs_.begin());
  while (revealed_.size() > 8192) revealed_.erase(revealed_.begin());
  return true;
}

void PacketCommitReveal::tick(uint64_t now) {
  for (auto it = pending_.begin(); it != pending_.end();) {
    if (now >= it->second + 1000) {
      uncovered_++;
      it = pending_.erase(it);
    } else {
      ++it;
    }
  }
}

}  // namespace venom::m5
