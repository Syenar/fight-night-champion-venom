// Fork choice, terms and claim finality (5.7). A pure function of the
// evidence set (entries, witness countersignatures): the same for every
// member and for newcomers. No clock is read: challenge windows are evaluated
// from timestamps carried by the evidence (claim, witness, confirmation).
#pragma once
#include <map>
#include <set>
#include <string>
#include <vector>

#include "gymlib/fold.h"
#include "gymlib/model.h"
#include "gymlib/snapshot.h"

namespace venom::gym {

class Evidence {
 public:
  // Structural validation happens here; invalid items are rejected.
  bool add_entry(const ICrypto& c, const Entry& e, Hash32* id = nullptr);
  bool add_witness(const ICrypto& c, const Witness& w, Hash32* id = nullptr);
  bool has(const Hash32& h) const { return entries_.count(h) || witness_ids_.count(h); }

  const std::map<Hash32, Entry>& entries() const { return entries_; }
  const std::vector<Witness>& witnesses_of(const Hash32& entry) const;
  const std::vector<Hash32>& children_of(const Hash32& entry) const;
  const Hash32& genesis() const { return genesis_; }
  bool has_genesis() const { return !genesis_.is_zero(); }
  const Entry* entry(const Hash32& h) const {
    auto it = entries_.find(h);
    return it == entries_.end() ? nullptr : &it->second;
  }
  // (term, install) -> index -> entry hashes (equivocation detection)
  const std::map<std::pair<uint64_t, PubKey>, std::map<uint64_t, std::set<Hash32>>>& by_signer() const {
    return by_signer_;
  }
  const std::map<uint64_t, std::vector<Hash32>>& term_starts() const { return term_starts_; }
  // Term branch root of an entry: its term-start (or genesis) entry, found by
  // walking `prev` within the same term; if an ancestor is missing, the
  // earliest held ancestor of that term. Equivocation is judged per branch.
  Hash32 term_root(const Hash32& entry) const;
  // Two different entries with the same (term, index), signed by `install`,
  // on the branch rooted at `root`. Returns the lowest such index.
  bool equivocated(uint64_t term, const PubKey& install, const Hash32& root, uint64_t* idx = nullptr,
                   Hash32* a = nullptr, Hash32* b = nullptr) const;
  // Number of (term, install, branch, index) slots signed twice (diagnostics/tests).
  size_t equivocation_slots() const;
  size_t witness_count() const { return witness_ids_.size(); }
  const std::set<Hash32>& witness_ids() const { return witness_ids_; }
  // Honest-client redaction (5.9): strips the personal blob of `party` (0
  // author, 1 cosigner) from every stored copy of the event. Entry and event
  // IDs commit only to the blob hash, so the evidence stays valid.
  std::vector<Hash32> redact_event(const ICrypto& c, const Hash32& event, const PubKey& who);
  const Witness* witness(const Hash32& id) const {
    auto it = witness_by_id_.find(id);
    return it == witness_by_id_.end() ? nullptr : &it->second;
  }
  uint64_t version() const { return version_; }

 private:
  std::map<Hash32, Entry> entries_;
  std::map<Hash32, std::vector<Witness>> witnesses_;
  std::set<Hash32> witness_ids_;
  std::map<Hash32, Witness> witness_by_id_;
  std::map<Hash32, std::vector<Hash32>> children_;
  std::map<std::pair<uint64_t, PubKey>, std::map<uint64_t, std::set<Hash32>>> by_signer_;
  std::map<uint64_t, std::vector<Hash32>> term_starts_;  // term -> term-start entries
  Hash32 genesis_;
  uint64_t version_ = 0;
};

struct ClaimInfo {
  Hash32 entry;
  uint64_t term = 0;
  TermKind kind = TermKind::Backup;
  PubKey claimant;
  uint64_t ts = 0;
  Hash32 ref;
  bool valid = false;
  bool equivocation = false;
  bool refuted = false;
  bool confirmed = false;
  int rank_class = 9;
  uint32_t subrank = 0;
  std::string why;  // reason when invalid / refuted
};

struct TermRecord {
  uint64_t term = 0;
  PubKey host_identity;
  PubKey install;
  Hash32 start_entry;
  TermKind kind = TermKind::Release;
  bool genesis = false;
  bool equivocated = false;
  uint64_t eq_index = 0;
};

struct Resolution {
  bool ok = false;
  std::vector<Hash32> path;  // winning branch from genesis
  FoldState state;           // official state
  std::vector<TermRecord> terms;
  std::vector<ClaimInfo> claims;
  bool has_pending = false;  // a windowed claim leads but is not yet confirmed
  ClaimInfo pending;
  bool current_equivocated = false;  // the current term's key signed two entries at one index
  uint64_t current_eq_index = 0;
  Hash32 eq_a, eq_b;
  bool open_release = false;  // tip is a release with no effective term-start yet
};

// Silence and rank rules (5.7), shared by the fork choice and claimants.
uint64_t takeover_period(const FoldState& s);
// Fall-through order: longest-tenured GMs, then members; -1 if not eligible.
int fallthrough_rank(const FoldState& s, const PubKey& who);
int backup_rank(const FoldState& s, const PubKey& who);
// Required silence before `kind` may claim (rank delays included).
uint64_t required_silence(const FoldState& s, TermKind kind, const PubKey& who, bool cosigned);
// Silence period used for refutation (without rank delays).
uint64_t refutation_silence(const FoldState& s, TermKind kind, bool cosigned);
bool cosigner_eligible(const FoldState& s, const PubKey& cosigner, const PubKey& claimant, uint64_t claim_ts,
                       uint64_t cosigner_latest_ts);

// `base` (optional): start from a verified checkpoint snapshot instead of genesis.
Resolution resolve_chain(const ICrypto& c, const Evidence& ev, const ChainBase* base = nullptr);

}  // namespace venom::gym
