// Input commit-reveal message types on the game channel (M5 request N-M5-2;
// design 6.6 "optional input commit-reveal costs about one extra round trip").
//
// When commit-reveal is on for a fight, every game-channel payload is typed:
//   0x00 RAW     the game's own packet, unchanged after the type byte
//   0xC0 COMMIT  u8 n (1..16), n x { u32 frame, h32 commit }
//   0xC1 REVEAL  u8 n (1..16), n x { u32 frame, u32 input, h32 nonce }
// A COMMIT section and a REVEAL section may share one payload (COMMIT first),
// so one packet per simulation step carries both. With commit-reveal off the
// game channel stays raw (M3 behaviour).
//
// commit = H("venom.net.cr.v1" || fight || attempt || side || frame || input || nonce).
// A side reveals frame f only once it holds the counterpart's commit for f.
// Flags: a reveal without a prior commit (Early), a reveal that does not match
// its commit (Mismatch), a second commit or reveal for a frame (Duplicate).
#pragma once
#include <map>
#include <vector>

#include "netlib/tunnel.h"

namespace venom::net {

namespace crmsg {
constexpr uint8_t Raw = 0x00, Commit = 0xC0, Reveal = 0xC1;
}
constexpr size_t kCrMaxEntries = 16;

struct CrCommitEntry {
  uint32_t frame = 0;
  Hash32 commit;
};
struct CrRevealEntry {
  uint32_t frame = 0;
  uint32_t input = 0;
  Hash32 nonce;
};

Hash32 cr_commitment(const ICrypto& c, const Hash32& fight, uint32_t attempt, uint8_t side, uint32_t frame,
                     uint32_t input, const Hash32& nonce);
// Encodes a typed game payload (either list may be empty, not both).
Bytes encode_cr(const std::vector<CrCommitEntry>& commits, const std::vector<CrRevealEntry>& reveals);
Bytes encode_raw_game(const Bytes& game_packet);
// Strict parse of a typed game payload. RAW fills `raw`; COMMIT/REVEAL fill the lists.
bool parse_game_payload(const uint8_t* p, size_t n, Bytes& raw, std::vector<CrCommitEntry>& commits,
                        std::vector<CrRevealEntry>& reveals);

enum class CrFlag : uint8_t { Early = 0, Mismatch, Duplicate };

struct CrStats {
  uint32_t commits_sent = 0, reveals_sent = 0, commits_rx = 0, reveals_ok = 0;
  uint32_t early = 0, mismatch = 0, duplicate = 0;
  uint32_t flags() const { return early + mismatch + duplicate; }
};

// One side of a commit-reveal fight over a MatchedOpponent session.
class InputCommitReveal {
 public:
  InputCommitReveal(Tunnel& t, ConnId conn, IRandom& rng, const Hash32& fight, uint32_t attempt, uint8_t my_side)
      : t_(t), conn_(conn), rng_(rng), fight_(fight), attempt_(attempt), side_(my_side) {}
  // Own input for a frame: commit now (sent on the next flush).
  void submit(uint32_t frame, uint32_t input);
  // Feed game-channel Data events of this connection.
  void on_event(const TunnelEvent& e);
  // Sends pending commits and due reveals in one payload (call once per step).
  void flush();
  // Counterpart inputs revealed and verified, by frame.
  bool input_for(uint32_t frame, uint32_t& input) const;
  // Game packets received as RAW while commit-reveal was on.
  std::vector<Bytes> take_raw();
  const CrStats& stats() const { return st_; }

 private:
  Tunnel& t_;
  ConnId conn_;
  IRandom& rng_;
  Hash32 fight_;
  uint32_t attempt_;
  uint8_t side_;
  std::map<uint32_t, CrRevealEntry> own_;        // committed, waiting to reveal
  std::vector<CrCommitEntry> pending_commits_;   // not yet sent
  std::map<uint32_t, Hash32> theirs_;            // counterpart commits
  std::map<uint32_t, uint32_t> revealed_;        // counterpart inputs (verified)
  std::vector<Bytes> raw_;
  CrStats st_;
};

}  // namespace venom::net
