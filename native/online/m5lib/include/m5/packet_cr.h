// Venom Online M5: input commit-reveal on the live game datagrams (vudp layer), behind gym setting 9,
// on netlib's typed game-channel payloads (N-M5-2: 0x00 RAW, 0xC0 COMMIT, 0xC1 REVEAL).
//
// The game's datagrams are opaque, so an outgoing datagram p becomes "frame" s = its sequence number and
// is committed as netlib's commitment with input = |p| and nonce = H(fight, side, p):
//   1. at once: COMMIT {s, cr_commitment(fight, attempt, side, s, |p|, H(p))};
//   2. once the counterpart's commit for s (or a later one) is held, which is about one RTT after our commit:
//      REVEAL {s, |p|, H(p)} and then RAW p.
// A COMMIT and REVEAL section share one payload, so each send carries at most one typed payload plus the
// RAW datagrams released. The receiver checks each REVEAL against its COMMIT (netlib's flags: Early,
// Mismatch, Duplicate) and each RAW against the revealed hashes; a RAW that no reveal covers within 1 s
// is flagged too. RAW datagrams are always delivered to the game (a flag is evidence, not a block).
// A datagram is released after `max_hold` when the counterpart has gone quiet (fight end).
#pragma once
#include <deque>
#include <map>

#include "m5/replay.h"

namespace venom::m5 {

class PacketCommitReveal {
 public:
  PacketCommitReveal(const ICrypto& c, const Hash32& fight, uint32_t attempt, uint8_t side, uint64_t max_hold_ms = 500)
      : c_(c), fight_(fight), attempt_(attempt), side_(side), max_hold_(max_hold_ms) {}
  // Own outgoing game datagram: queued (committed on the next flush).
  void on_outgoing(const uint8_t* p, size_t n, uint64_t now);
  // Typed payloads to send now, in order (a COMMIT/REVEAL payload first, then RAW payloads).
  std::vector<Bytes> flush(uint64_t now);
  // A typed payload from the counterpart; RAW game datagrams are appended to `game` for delivery.
  // Returns false for a payload that doesn't parse (dropped).
  bool on_payload(const uint8_t* p, size_t n, uint64_t now, std::vector<Bytes>& game);
  void tick(uint64_t now);
  uint32_t flags() const { return early_ + mismatch_ + duplicate_ + uncovered_; }
  uint32_t early() const { return early_; }
  uint32_t mismatch() const { return mismatch_; }
  uint32_t uncovered() const { return uncovered_; }
  uint32_t released() const { return released_; }
  uint32_t forced() const { return forced_; }
  size_t held() const { return q_.size(); }

 private:
  Hash32 packet_hash(uint8_t side, const uint8_t* p, size_t n) const;
  const ICrypto& c_;
  Hash32 fight_;
  uint32_t attempt_;
  uint8_t side_;
  uint64_t max_hold_;
  struct Held {
    uint32_t seq;
    Bytes data;
    Hash32 h;
    uint64_t t;
    bool committed;
  };
  std::deque<Held> q_;
  uint32_t next_seq_ = 1, peer_max_commit_ = 0;
  uint64_t due_since_ = 0;  // when the oldest held datagram became revealable
  std::map<uint32_t, Hash32> theirs_;                 // counterpart commits by frame (seq)
  std::map<uint32_t, bool> revealed_;                 // counterpart frames revealed
  std::map<Hash32, uint32_t> allowed_;                // revealed datagram hashes not yet seen as RAW
  std::map<Hash32, uint64_t> pending_;                // RAW seen before its reveal
  uint32_t early_ = 0, mismatch_ = 0, duplicate_ = 0, uncovered_ = 0, released_ = 0, forced_ = 0;
};

}  // namespace venom::m5
