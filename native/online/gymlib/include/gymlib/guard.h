// Host write guard (5.2): pure decision functions. The node gathers the
// inputs (storage, its own slot item, member reports) and acts on the result.
#pragma once
#include <vector>

#include "gymlib/bytes.h"

namespace venom::gym {

struct MemberReport {
  PubKey member;
  uint64_t index = 0;  // latest host index the member holds
  Hash32 hash;         // entry hash at that index
};

struct GuardInputs {
  uint64_t local_index = 0;  // user data: latest written entry
  Hash32 local_hash;
  bool has_copy = false;     // separate host-index copy present
  uint64_t copy_index = 0;
  bool slot_found = false;   // own contact-slot item read before republishing
  bool slot_expired = true;
  uint64_t slot_index = 0;
  Hash32 slot_hash;
  std::vector<MemberReport> reports;
};

enum class GuardAction : uint8_t {
  Confirmed,        // may write
  RestoreDetected,  // stop, catch up from members, then continue or self-claim
  PushToMember,     // member holds an older entry: push stored entries, then it confirms
  Wait,             // "waiting to confirm gym state"
};

struct GuardDecision {
  GuardAction action = GuardAction::Wait;
  PubKey member;
  const char* reason = "";
};

const char* guard_action_name(GuardAction a);
GuardDecision decide_write_guard(const GuardInputs& in);

// After a restore-detected installation caught up from members.
enum class AfterCatchUp : uint8_t { Continue, SelfClaim, NotHost };
AfterCatchUp after_catch_up(bool install_is_terms, bool identity_is_host);

// The separate index copy is updated only after the first member acknowledges
// an entry (so an unpublished entry can never strand a restore).
inline uint64_t index_copy_after_ack(uint64_t copy, uint64_t acked) { return acked > copy ? acked : copy; }

// Bounded sync (every reachable member, up to 24 h): if nothing higher than
// the highest acknowledged entry is found, continue from there.
inline bool bounded_sync_may_continue(uint64_t highest_acked, uint64_t highest_found, uint64_t sync_elapsed_ms,
                                      bool all_reachable_synced, uint64_t bound_ms) {
  return highest_found <= highest_acked && (all_reachable_synced || sync_elapsed_ms >= bound_ms);
}

}  // namespace venom::gym
