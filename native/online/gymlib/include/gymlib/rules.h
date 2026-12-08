// Pure rule functions: templates (5.5), seeds and simulated results (5.6),
// disconnect / dispute rules (6.3, 6.4). Integer arithmetic only, so every
// member computes bit-identical results.
#pragma once
#include <vector>

#include "gymlib/crypto.h"
#include "gymlib/model.h"

namespace venom::gym {

// ---------------------------------------------------------------- templates
enum class TemplateId : uint8_t { Casual = 0, Short = 1, Hardcore = 2, Custom = 3 };
struct Template {
  uint8_t id = 0;
  const char* name = "";
  uint32_t reg_rounds = 0;
  uint64_t reg_round_ms = 0;
  uint32_t bracket = 0;         // playoff bracket size (power of two)
  uint32_t playoff_rounds = 0;  // log2(bracket)
  uint64_t playoff_round_ms = 0;
  uint32_t best_of = 1;
  uint64_t break_ms = 0;
  uint32_t min_members = 2;
  uint64_t takeover_ms = 7 * kDay;  // 5.7 takeover period
};
// Returns the template for an id; unknown ids map to Casual. Custom uses the
// Casual parameters in M4a (the game's ClubSeason mapping is M4).
const Template& template_by_id(uint8_t id);
// Table "Total (min)" of 5.5: regular + closing gap (grace + 24 h) + playoffs + break.
uint64_t template_total_min_ms(const Template& t);
uint64_t closing_gap_min_ms();

// ---------------------------------------------------------------- seeds
Hash32 season_seed(const ICrypto& c, const Hash32& r, const Hash32& anchor);  // H(r || anchor)
Hash32 fallback_seed(const ICrypto& c, const Hash32& term_start, const Hash32& last_result);
Hash32 fight_sim_seed(const ICrypto& c, const Hash32& season_seed, const Hash32& fight_id,
                      const Hash32& seeding_entry);
Hash32 fight_id(const ICrypto& c, const Hash32& gym, uint32_t season, uint8_t stage, uint32_t round,
                uint32_t game, const PubKey& a, const PubKey& b);

// ---------------------------------------------------------------- simulated results
constexpr uint32_t kSimVersion = 1;
struct SimOutcome {
  uint8_t winner = 0;  // 0 a, 1 b, 2 draw
  uint8_t method = 0;  // 0 decision, 1 KO, 2 TKO
  uint8_t round = 12;
  uint16_t score_a = 0, score_b = 0;
};
// Expected score of a vs b in permille (linear Elo approximation, clamped).
int32_t expected_permille(int32_t ra, int32_t rb);
// Pure, versioned, rating-based simulated result (5.6.4).
bool simulate_fight(const ICrypto& c, uint32_t version, const Hash32& seed, int32_t ra, int32_t rb,
                    SimOutcome& out);
void elo_update(int32_t& ra, int32_t& rb, uint8_t winner);

// ---------------------------------------------------------------- disconnects (6.3)
enum class DcOutcome : uint8_t {
  Invalid = 0,     // missing co-signed setup / counterpart chunk: claimant charged a dispute
  ForfeitA,        // fighter a loses by forfeit
  ForfeitB,
  VoidChargeA,     // void + reschedule, disconnect charged to a
  VoidChargeB,
  VoidLevelTie,    // void + reschedule, charged to both (level tie)
  SelfRefutingA,   // claim contradicts a's own signed final outcome: a forfeits
  SelfRefutingB,
};
const char* dc_name(DcOutcome o);

struct StopInfo {
  uint32_t stop[2] = {0, 0};
  uint32_t band = 0;
  int behind = -1;  // -1 level, 0 a behind, 1 b behind
};

// Checks the claim's structure: co-signed setup for (fight, attempt), the
// counterpart's chunk signed by the counterpart, the claimant's own chunk.
bool disconnect_claim_well_formed(const ICrypto& c, const DisconnectClaimP& d, const PubKey& claimant,
                                  const Hash32& fight, uint32_t attempt);
// "Behind" (6.3): more knockdowns suffered, else lower running score, according
// to the state signed by the judged side's counterpart.
int behind_side(const Chunk& signed_by_a, const Chunk& signed_by_b);
// Evaluates one or more well-formed claims for the same (fight, attempt). The
// latest chunk per side (highest index) across all claims is used.
DcOutcome evaluate_disconnect(const ICrypto& c, const std::vector<DisconnectClaimP>& claims,
                              const std::vector<PubKey>& claimants, StopInfo* info = nullptr);
// Pending-claim self-refutation (6.4): claimed winner contradicts the
// claimant's own signed final-chunk outcome.
bool pending_claim_self_refuting(const ICrypto& c, const PendingClaimP& p, const PubKey& claimant);

}  // namespace venom::gym
