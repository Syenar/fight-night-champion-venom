// The fold (5.2 State, 5.3 provisional view, 5.4 limits, 5.6 autopilot rules,
// 6.3/6.4 cheat guards). A pure function of the chain path: no clock, no I/O.
#pragma once
#include <map>
#include <set>
#include <utility>
#include <vector>

#include "gymlib/crypto.h"
#include "gymlib/model.h"
#include "gymlib/rules.h"

namespace venom::gym {

struct DeviceState {
  PubKey identity;
  PubKey install;
  uint64_t counter = 0;
  uint64_t next_seq = 0;
  uint64_t last_ts = 0;
  bool any_applied = false;
  std::map<uint64_t, Hash32> parked;  // seq -> event id
  std::set<uint64_t> skips;           // gap-skips ahead of next_seq
};

struct MemberInfo {
  uint8_t role = 0;  // Role
  uint64_t join_ts = 0;
  uint64_t join_index = 0;
  uint32_t join_season = 0;
  bool banned = false;
  bool left = false;
  bool has_ctr = false;
  uint64_t ctr = 0;
  PubKey ctr_install;
  uint32_t rate_tokens = kRatePerDay;
  uint64_t rate_day = 0;
  uint32_t last_active_season = 0;
  int32_t rating = kInitialRating;
  std::map<uint64_t, PubKey> contact_keys;  // epoch -> epoch public key (5.8 fallback)
  std::map<uint32_t, Hash32> seed_commits;  // season -> H(season, me, r) (backups)
  uint32_t news = 0;
  uint32_t redactions = 0;
};

struct ResultEv {
  uint8_t winner = 0, method = 0, round = 0;
  uint8_t weight_class = kWeightUnknown;
  uint16_t sa = 0, sb = 0;
  uint64_t ts = 0;
  uint64_t incl_index = 0;
  uint64_t incl_ts = 0;
};
struct ClaimEv {
  Hash32 ev;
  DisconnectClaimP claim;
  bool well_formed = false;
  uint64_t incl_index = 0;
};
struct PendingEv {
  Hash32 ev;
  bool self_refuting = false;
  uint64_t incl_index = 0;
};
struct VerdictEv {
  uint8_t verdict = 0;
  PubKey diverged;
  Hash32 rec;
  uint64_t incl_index = 0;
};
struct AttemptEvidence {
  std::map<Hash32, ResultEv> results;   // event id -> result
  std::map<PubKey, ClaimEv> claims;     // author -> lowest-hash disconnect claim
  std::map<PubKey, PendingEv> pendings; // author -> lowest-hash pending claim
  bool desync = false;
  uint64_t desync_index = 0;
  std::map<PubKey, VerdictEv> verdicts;  // verifier -> verdict
  bool ruled = false;
  RulingD ruling;
  bool auto_ruled = false;
  uint64_t dispute_since = 0;  // inclusion ts when results first conflicted
};

enum FightStatus : uint8_t {
  kOpen = 0,
  kReal = 1,
  kSimulated = 2,
  kForfeit = 3,
  kVoided = 4,    // void, awaiting a rescheduled attempt
  kDisputed = 5,  // void until ruled
  kCancelled = 6, // regular fight left unplayed when a GM ended the regular season early
};

struct Fight {
  Hash32 id;
  uint8_t stage = 0;  // 0 regular, 1 playoff
  uint32_t round = 0;
  uint32_t game = 0;
  PubKey a, b;
  uint64_t deadline = 0;
  std::map<uint32_t, AttemptEvidence> attempts;
  bool avail[2] = {false, false};
  bool seeded = false;  // first host entry timestamped after deadline + grace exists
  Hash32 seed_entry;
  uint64_t seed_index = 0;
  // computed by evaluation
  uint8_t status = kOpen;
  uint8_t winner = 0;  // 0 a, 1 b, 2 draw
  uint8_t method = 0;
  uint32_t final_attempt = 0;
  uint16_t score_a = 0, score_b = 0;  // points of the decided outcome (total-points series)
  bool cancelled = false;             // ended early by a manual GM action
  uint8_t weight_class = kWeightUnknown;  // of the counted real result (unknown for simulated / forfeit)
};

enum SeasonPhase : uint8_t { kNoSeason = 0, kRegular = 1, kPlayoffs = 2, kBreak = 3 };

struct Season {
  uint32_t number = 0;
  uint8_t phase = kNoSeason;
  uint8_t template_id = 0;
  uint64_t start_ts = 0;
  uint64_t close_ts = 0;
  uint64_t close_index = 0;
  uint64_t crown_ts = 0;
  Hash32 seed;
  bool seed_from_commit = false;
  std::vector<PubKey> roster;
  std::map<Hash32, Fight> fights;
  uint32_t playoff_round = 0;
  uint8_t total_points = 0;     // playoff format fixed at the closing entry
  uint32_t playoff_games = 1;
  std::vector<PubKey> bracket;  // current playoff round participants (zero = bye)
  PubKey champion;
  bool crowned = false;
  std::map<PubKey, int32_t> ratings;   // snapshot at season start
  std::map<PubKey, uint32_t> charges;  // computed: disconnect/desync/dispute charges
  Hash32 last_result;                  // last two-signed result included this season
};

struct SeasonSummary {
  uint32_t number = 0;
  PubKey champion;
  uint64_t start_ts = 0;
  uint64_t crown_ts = 0;
  uint32_t real = 0, simulated = 0, forfeits = 0;
};

struct RivalStats {
  uint32_t wins = 0, losses = 0, draws = 0;
};

struct Standing {
  PubKey id;
  int32_t points = 0;
  uint32_t wins = 0, losses = 0, draws = 0;
  uint32_t distinct_opponents = 0;
  uint32_t real_beaten_distinct = 0;
};

struct FoldState {
  Hash32 gym;
  Hash32 genesis_hash;
  uint64_t term = 1;
  PubKey host_identity;
  PubKey host_install;
  PubKey creator;  // zero after renounce
  std::vector<PubKey> backups;
  uint8_t template_id = 0;
  uint8_t contact_mode = 1;  // ContactKeyMode, fixed at genesis
  std::map<uint32_t, int64_t> settings;
  std::map<PubKey, MemberInfo> members;
  std::map<PubKey, PubKey> rotated;  // old identity -> new identity
  std::set<PubKey> ever_banned;
  std::map<PubKey, DeviceState> devices;
  std::map<Hash32, MemberEvent> parked_events;
  std::set<Hash32> included;
  uint64_t epoch = 1;
  uint64_t invites_revoked_before = 0;
  std::map<Hash32, uint32_t> invite_uses;
  uint64_t tip_index = 0;
  Hash32 tip_hash;
  uint64_t tip_ts = 0;
  EntryKind tip_kind = EntryKind::Genesis;
  Hash32 last_term_start;
  std::map<std::pair<uint32_t, PubKey>, Hash32> host_commits;
  Season season;
  std::vector<SeasonSummary> history;
  uint32_t checkpoint_mismatches = 0;
  uint64_t ignored_events = 0;
  uint64_t applied_events = 0;
  uint64_t rate_limited = 0;
  std::map<Hash32, RivalStats> rivals;  // rival gym -> stats (M5 data model)
  std::map<std::pair<Hash32, uint8_t>, RivalStats> rival_classes;  // (rival gym, weight class) -> stats
  std::set<std::pair<Hash32, Hash32>> rival_fights;  // (rival gym, fight) already counted
};

struct ApplyOptions {
  bool hypothetical = false;  // provisional view: no tip change, no seeding, no rate limits
};

class Fold {
 public:
  explicit Fold(const ICrypto& c) : c_(&c) {}
  // Initializes from a genesis entry (incl. re-found genesis).
  bool genesis(const Entry& g, const Hash32& h);
  void apply(const Entry& e, const Hash32& h, const ApplyOptions& opt = {});
  const FoldState& state() const { return st_; }
  FoldState& mutable_state() { return st_; }
  void set_state(const FoldState& s) { st_ = s; }

 private:
  PubKey resolve(PubKey id) const;
  bool active_member(const PubKey& id) const;
  void apply_event(const MemberEvent& ev, const Hash32& id, const Entry& e, const ApplyOptions& opt);
  void apply_ordered(const MemberEvent& ev, const Hash32& id, const Entry& e, const ApplyOptions& opt);
  void exec_ordered(const MemberEvent& ev, const Entry& e, const ApplyOptions& opt);
  void drain(const PubKey& device, const Entry& e, const ApplyOptions& opt);
  void apply_independent(const MemberEvent& ev, const Hash32& id, const Entry& e, const ApplyOptions& opt);
  void apply_decision(const Decision& d, const Entry& e, const Hash32& h);
  bool rate_ok(MemberInfo& m, uint64_t ts, const ApplyOptions& opt);
  void start_season(const SeasonStartD& d, const Entry& e);
  void close_season(const Entry& e);
  void time_hooks(const Entry& e, const Hash32& h);
  void manual_action(const ManualP& p, const Entry& e);
  void make_playoff_round(uint64_t base_ts);
  void resolve_playoff_round(const Entry& e);
  void crown(const PubKey& champ, uint64_t ts);
  uint8_t effective_template() const;

  const ICrypto* c_;
  FoldState st_;
  Hash32 cur_entry_;  // hash of the entry being applied (manual actions seed with it)
};

// Re-evaluates all fight outcomes of the current season (pure, idempotent).
void evaluate_season(const ICrypto& c, FoldState& st);
std::vector<Standing> standings(const FoldState& st);
// Weight-class league table: only fights whose counted result has class `wc`.
std::vector<Standing> standings_for_class(const FoldState& st, uint8_t wc);
// Canonical state hash (checkpoints, convergence checks).
Hash32 state_hash(const ICrypto& c, const FoldState& st);
// Deterministic inclusion order (5.3 catch-up): ordered events by device
// sequence, then independent events by deadline round then event hash.
void order_for_inclusion(const ICrypto& c, const FoldState& st, std::vector<MemberEvent>& evs);
// Provisional view (5.3): official state plus pending events as a
// hypothetical next host entry timestamped `now`.
FoldState provisional_view(const ICrypto& c, const FoldState& official, const std::vector<MemberEvent>& pending,
                           uint64_t now);

enum class FightView : uint8_t { Open, Real, Simulated, Forfeit, Voided, Disputed, ToBeSimulated };
FightView fight_view(const Fight& f, uint64_t now);
// Parked ordered events: device -> next expected sequence ("waiting on #n").
std::map<PubKey, uint64_t> waiting_on(const FoldState& st);

}  // namespace venom::gym
