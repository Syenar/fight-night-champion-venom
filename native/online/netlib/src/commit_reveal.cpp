#include "netlib/commit_reveal.h"

namespace venom::net {

Hash32 cr_commitment(const ICrypto& c, const Hash32& fight, uint32_t attempt, uint8_t side, uint32_t frame,
                     uint32_t input, const Hash32& nonce) {
  Writer w;
  w.h(fight);
  w.u32(attempt);
  w.u8(side);
  w.u32(frame);
  w.u32(input);
  w.h(nonce);
  return gym::hash_tagged(c, "venom.net.cr.v1", w.data());
}

Bytes encode_cr(const std::vector<CrCommitEntry>& commits, const std::vector<CrRevealEntry>& reveals) {
  Writer w;
  if (!commits.empty()) {
    w.u8(crmsg::Commit);
    w.u8(uint8_t(commits.size()));
    for (const auto& k : commits) {
      w.u32(k.frame);
      w.h(k.commit);
    }
  }
  if (!reveals.empty()) {
    w.u8(crmsg::Reveal);
    w.u8(uint8_t(reveals.size()));
    for (const auto& r : reveals) {
      w.u32(r.frame);
      w.u32(r.input);
      w.h(r.nonce);
    }
  }
  return w.take();
}

Bytes encode_raw_game(const Bytes& pkt) {
  Bytes b;
  b.reserve(pkt.size() + 1);
  b.push_back(crmsg::Raw);
  b.insert(b.end(), pkt.begin(), pkt.end());
  return b;
}

bool parse_game_payload(const uint8_t* p, size_t n, Bytes& raw, std::vector<CrCommitEntry>& commits,
                        std::vector<CrRevealEntry>& reveals) {
  raw.clear();
  commits.clear();
  reveals.clear();
  if (n == 0) return false;
  if (p[0] == crmsg::Raw) {
    raw.assign(p + 1, p + n);
    return true;
  }
  Reader r(p, n);
  bool any = false;
  if (r.remaining() && p[0] == crmsg::Commit) {
    r.u8();
    uint8_t cnt = r.u8();
    if (cnt == 0 || cnt > kCrMaxEntries) return false;
    for (uint8_t i = 0; i < cnt && r.ok(); ++i) {
      CrCommitEntry k;
      k.frame = r.u32();
      k.commit = r.h();
      commits.push_back(k);
    }
    any = true;
  }
  if (r.ok() && r.remaining()) {
    if (r.u8() != crmsg::Reveal) return false;
    uint8_t cnt = r.u8();
    if (cnt == 0 || cnt > kCrMaxEntries) return false;
    for (uint8_t i = 0; i < cnt && r.ok(); ++i) {
      CrRevealEntry e;
      e.frame = r.u32();
      e.input = r.u32();
      e.nonce = r.h();
      reveals.push_back(e);
    }
    any = true;
  }
  return any && r.finish();
}

void InputCommitReveal::submit(uint32_t frame, uint32_t input) {
  if (own_.count(frame)) return;
  CrRevealEntry e;
  e.frame = frame;
  e.input = input;
  e.nonce = rng_.h32();
  own_[frame] = e;
  CrCommitEntry k;
  k.frame = frame;
  k.commit = cr_commitment(t_.crypto(), fight_, attempt_, side_, frame, input, e.nonce);
  pending_commits_.push_back(k);
}

void InputCommitReveal::flush() {
  std::vector<CrRevealEntry> due;
  for (auto it = own_.begin(); it != own_.end() && due.size() < kCrMaxEntries;) {
    if (theirs_.count(it->first)) {  // reveal only once the counterpart's commit is held
      due.push_back(it->second);
      it = own_.erase(it);
    } else {
      ++it;
    }
  }
  std::vector<CrCommitEntry> commits;
  size_t take = pending_commits_.size() < kCrMaxEntries ? pending_commits_.size() : kCrMaxEntries;
  commits.assign(pending_commits_.begin(), pending_commits_.begin() + long(take));
  if (commits.empty() && due.empty()) return;
  if (!t_.send(conn_, Channel::Game, encode_cr(commits, due))) {
    for (const auto& r : due) own_[r.frame] = r;  // retry on the next flush
    return;
  }
  pending_commits_.erase(pending_commits_.begin(), pending_commits_.begin() + long(take));
  st_.commits_sent += uint32_t(commits.size());
  st_.reveals_sent += uint32_t(due.size());
}

void InputCommitReveal::on_event(const TunnelEvent& e) {
  if (e.type != TunnelEvent::Data || e.conn != conn_ || e.channel != Channel::Game) return;
  Bytes raw;
  std::vector<CrCommitEntry> commits;
  std::vector<CrRevealEntry> reveals;
  if (!parse_game_payload(e.data.data(), e.data.size(), raw, commits, reveals)) return;
  if (!e.data.empty() && e.data[0] == crmsg::Raw) {
    raw_.push_back(std::move(raw));
    return;
  }
  uint8_t their_side = uint8_t(side_ ^ 1);
  for (const auto& k : commits) {
    if (theirs_.count(k.frame) || revealed_.count(k.frame)) {
      st_.duplicate++;
      continue;
    }
    theirs_[k.frame] = k.commit;
    st_.commits_rx++;
  }
  for (const auto& r : reveals) {
    if (revealed_.count(r.frame)) {
      st_.duplicate++;
      continue;
    }
    auto it = theirs_.find(r.frame);
    if (it == theirs_.end()) {
      st_.early++;  // a reveal without its commit
      continue;
    }
    if (cr_commitment(t_.crypto(), fight_, attempt_, their_side, r.frame, r.input, r.nonce) != it->second) {
      st_.mismatch++;
      continue;
    }
    revealed_[r.frame] = r.input;
    st_.reveals_ok++;
  }
}

bool InputCommitReveal::input_for(uint32_t frame, uint32_t& input) const {
  auto it = revealed_.find(frame);
  if (it == revealed_.end()) return false;
  input = it->second;
  return true;
}

std::vector<Bytes> InputCommitReveal::take_raw() {
  std::vector<Bytes> v;
  v.swap(raw_);
  return v;
}

}  // namespace venom::net
