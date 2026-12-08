// Host and member policies as pure functions: the pending store with the
// receiver-local cap (5.2), host inclusion with gap-skips (5.2, 5.3), the
// autopilot schedule (5.6), heartbeats (5.7).
#pragma once
#include <map>
#include <set>
#include <vector>

#include "gymlib/fold.h"

namespace venom::gym {

class PendingStore {
 public:
  enum class Admit : uint8_t { Stored, Duplicate, NotMember, OverCap, AlreadyIncluded };
  // `latest` is the latest chain state the receiver holds; `local_now` is the
  // receiver's own clock (the cap is per receiver-local UTC day).
  Admit admit(const ICrypto& c, const FoldState& latest, const MemberEvent& ev, const Hash32& id, uint64_t local_now);
  void prune_included(const FoldState& official);
  std::vector<MemberEvent> all() const;
  const std::map<Hash32, MemberEvent>& items() const { return items_; }
  size_t size() const { return items_.size(); }
  size_t max_size_seen() const { return max_seen_; }
  bool contains(const Hash32& id) const { return items_.count(id) > 0; }

 private:
  std::map<Hash32, MemberEvent> items_;
  std::map<std::pair<PubKey, uint64_t>, uint32_t> per_author_day_;
  std::map<Hash32, uint32_t> invite_joins_;
  std::map<Hash32, uint32_t> per_slot_;
  size_t max_seen_ = 0;
};

struct MissingSeq {
  PubKey device;
  uint64_t seq = 0;
  bool operator<(const MissingSeq& o) const { return device != o.device ? device < o.device : seq < o.seq; }
};
// Ordered sequence numbers that block parked events (after `extra` would be included).
std::set<MissingSeq> missing_ordered(const FoldState& st, const std::vector<MemberEvent>& extra);

struct HostContext {
  uint64_t now = 0;
  bool synced_all_reachable = false;           // closing-entry precondition (5.6.5)
  std::map<MissingSeq, uint64_t> missing_online_ms;  // host-online time each gap has been missing
  bool has_reveal = false;                     // r for the next season (committed earlier)
  Hash32 reveal;
  bool want_commit = false;                    // commit for next season (in the previous season's final entry)
  Hash32 next_commit;
  uint32_t next_commit_season = 0;
  uint64_t last_checkpoint_ts = 0;
  uint32_t max_events = 400;
};

struct HostBatch {
  std::vector<MemberEvent> events;
  std::vector<Decision> decisions;
  bool closing = false;
  uint32_t dropped_rate = 0;
  uint32_t gap_skips = 0;
};

// Builds the next host entry contents from candidate events (pending plus
// re-included losing-branch events) and the autopilot schedule.
HostBatch build_host_batch(const ICrypto& c, const FoldState& official, const std::vector<MemberEvent>& candidates,
                           const HostContext& ctx);
bool heartbeat_due(const FoldState& official, uint64_t now);
// A host entry is due to seed simulations / resolve a playoff round: some fight
// is past deadline + grace without its seeding entry (5.6.4).
bool seeding_due(const FoldState& official, uint64_t now);
// Regular-season end (deadline of the last round) and closing eligibility.
uint64_t regular_season_end(const FoldState& st);
bool season_start_allowed(const FoldState& st, uint64_t now);

// ---------------------------------------------------------------- re-found (5.7)
struct RefoundSigner {
  SecretKey device_sk;
  DeviceCert cert;
};
// Members eligible to sign a re-found: tenured (>= takeover period + 7 d of
// included membership) and active in the current or previous season, minus
// the old creator.
std::vector<PubKey> refound_electorate(const FoldState& src, uint64_t now);
// Builds a re-found genesis importing the source state (members, roles,
// ratings) minus the old creator. New host = most senior signer; backups =
// the other signers by tenure. Fails without a majority of the electorate.
bool build_refound_genesis(ICrypto& c, const FoldState& src, const Hash32& src_entry,
                           const std::vector<RefoundSigner>& signers, const SecretKey& host_install_sk,
                           const InstallCert& host_install_cert, uint64_t now, Entry& out);
// Verifies a re-found genesis against the source state both sides hold.
bool verify_refound(const ICrypto& c, const Entry& genesis, const FoldState& src, uint64_t now);

}  // namespace venom::gym
