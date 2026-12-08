// Venom Online M5: verification verdicts (design v22, 6.5).
//
// A verifier runs the M5a harness on a disputed or pending recording and signs a Verdict member
// event. It runs only from an explicit ONLINE / GYM action of the user or a request by the gym's
// host, and never while the user is playing. The fold (gymlib) accepts a "diverged" verdict when
// two verifiers that are not the fighters match, both with >= 30 days' tenure and joined in
// different seasons (or one of them is the host); the fold never runs the simulation.
#pragma once
#include <deque>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "gymlib/fold.h"
#include "m5/replay.h"

namespace venom::m5 {

constexpr uint64_t kVerifierTenureMs = 30ull * gym::kDay;  // = gymlib fold kVerifierTenure

enum class VerifySource : uint8_t { ExplicitAction = 1, HostRequest = 2, Automatic = 3 };

struct VerifyRequest {
  Hash32 gym;
  Hash32 fight;
  uint32_t attempt = 0;
  Bytes recording;  // encode_recording()
  VerifySource source = VerifySource::ExplicitAction;
  PubKey requested_by;  // HostRequest: must be the chain's host identity
};

struct Eligibility {
  bool ok = false;
  const char* why = "";
};
// Mirrors the fold's own acceptance (fighter, membership, tenure / host); the season rule is a
// pair rule and is reported by verdict_pair_accepted().
Eligibility verifier_eligible(const gym::FoldState& st, const PubKey& me, const gym::Fight& f, uint64_t now);
bool verdict_pair_accepted(const gym::FoldState& st, const PubKey& x, const PubKey& y);

struct Candidate {
  Hash32 fight;
  uint32_t attempt = 0;
  const char* why = "";
};
// Attempts worth verifying in the current season: disputed results, desync reports, pending or
// disconnect claims, and results whose recordings were questioned by a single verdict.
std::vector<Candidate> verification_candidates(const gym::FoldState& st);

gym::MemberEvent make_verdict_event(const ICrypto& c, const KeyPair& device, const gym::DeviceCert& cert,
                                    const Hash32& gym, const Hash32& fight, uint32_t attempt,
                                    const HarnessReport& h, uint64_t ts);

struct VerifierPolicy {
  bool user_playing = false;  // a fight or any game screen other than the menus is active
  bool online = true;
};

class VerifierService {
 public:
  VerifierService(const ICrypto& c, IReplayRunner& runner) : c_(c), runner_(runner) {}
  // Queues a request. Refuses automatic sources, host requests not from the chain's host, a
  // verifier that is ineligible for the fight, and duplicates.
  bool enqueue(const VerifyRequest& rq, const gym::FoldState& st, const PubKey& me, uint64_t now, std::string* why);
  // Runs at most one queued job if the policy allows it; signs a verdict unless inconclusive.
  // Returns the number of verdict events produced (0 or 1).
  int pump(const VerifierPolicy& pol, const KeyPair& device, const gym::DeviceCert& cert, uint64_t now,
           std::vector<gym::MemberEvent>& out, HarnessReport* report = nullptr);
  size_t queued() const { return q_.size(); }
  uint32_t refused() const { return refused_; }
  uint32_t deferred() const { return deferred_; }

 private:
  const ICrypto& c_;
  IReplayRunner& runner_;
  std::deque<VerifyRequest> q_;
  std::set<std::pair<Hash32, uint32_t>> done_;
  uint32_t refused_ = 0, deferred_ = 0;
};

}  // namespace venom::m5
