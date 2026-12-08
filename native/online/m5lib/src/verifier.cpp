// Venom Online M5: verification verdicts (see verifier.h).
#include "m5/verifier.h"

namespace venom::m5 {

Eligibility verifier_eligible(const gym::FoldState& st, const PubKey& me, const gym::Fight& f, uint64_t now) {
  if (me == f.a || me == f.b) return {false, "a fighter can't verify its own fight"};
  auto it = st.members.find(me);
  if (it == st.members.end() || it->second.banned || it->second.left) return {false, "not a member"};
  if (me == st.host_identity) return {true, "host"};
  if (now < it->second.join_ts + kVerifierTenureMs) return {false, "tenure below 30 days"};
  return {true, "tenure"};
}

bool verdict_pair_accepted(const gym::FoldState& st, const PubKey& x, const PubKey& y) {
  if (x == y) return false;
  auto mx = st.members.find(x), my = st.members.find(y);
  if (mx == st.members.end() || my == st.members.end()) return false;
  return mx->second.join_season != my->second.join_season || x == st.host_identity || y == st.host_identity;
}

std::vector<Candidate> verification_candidates(const gym::FoldState& st) {
  std::vector<Candidate> out;
  for (auto& kv : st.season.fights) {
    const gym::Fight& f = kv.second;
    for (auto& ak : f.attempts) {
      const gym::AttemptEvidence& ae = ak.second;
      const char* why = nullptr;
      if (ae.desync) why = "desync report";
      else if (!ae.claims.empty()) why = "disconnect claim";
      else if (!ae.pendings.empty()) why = "pending result";
      else if (ae.results.size() > 1) why = "disputed result";
      else if (ae.verdicts.size() == 1) why = "one verdict so far";
      if (f.status == gym::kDisputed && !why) why = "disputed result";
      if (why) out.push_back({f.id, ak.first, why});
    }
  }
  return out;
}

gym::MemberEvent make_verdict_event(const ICrypto& c, const KeyPair& device, const gym::DeviceCert& cert,
                                    const Hash32& gymid, const Hash32& fight, uint32_t attempt,
                                    const HarnessReport& h, uint64_t ts) {
  gym::MemberEvent e;
  e.gym = gymid;
  e.type = gym::EvType::Verdict;
  e.cert = cert;
  e.ts = ts;
  e.slot_id = fight;
  e.attempt = attempt;
  gym::VerdictP p;
  p.fight = fight;
  p.attempt = attempt;
  p.recording_hash = h.rec_hash;
  p.verdict = h.verdict == Verdict::Diverged ? 1 : 0;
  if (h.verdict == Verdict::Diverged) p.diverged = h.diverged;
  e.payload = gym::encode(p);
  gym::finalize_event(c, device, e);
  return e;
}

bool VerifierService::enqueue(const VerifyRequest& rq, const gym::FoldState& st, const PubKey& me, uint64_t now,
                              std::string* why) {
  auto refuse = [&](const char* w) {
    refused_++;
    if (why) *why = w;
    return false;
  };
  if (rq.source == VerifySource::Automatic) return refuse("verification only runs from an explicit action or the host's request");
  if (rq.source == VerifySource::HostRequest && rq.requested_by != st.host_identity)
    return refuse("host request not from the chain's host");
  if (rq.gym != st.gym) return refuse("another gym");
  auto fit = st.season.fights.find(rq.fight);
  if (fit == st.season.fights.end()) return refuse("fight not in the current season");
  const Eligibility e = verifier_eligible(st, me, fit->second, now);
  if (!e.ok) return refuse(e.why);
  if (done_.count({rq.fight, rq.attempt})) return refuse("already verified");
  for (auto& q : q_)
    if (q.fight == rq.fight && q.attempt == rq.attempt) return refuse("already queued");
  if (rq.recording.empty() || rq.recording.size() > kMaxRecordingBytes) return refuse("recording size");
  q_.push_back(rq);
  if (why) *why = e.why;
  return true;
}

int VerifierService::pump(const VerifierPolicy& pol, const KeyPair& device, const gym::DeviceCert& cert, uint64_t now,
                          std::vector<gym::MemberEvent>& out, HarnessReport* report) {
  if (q_.empty()) return 0;
  if (pol.user_playing || !pol.online) {
    deferred_++;
    return 0;
  }
  VerifyRequest rq = q_.front();
  q_.pop_front();
  done_.insert({rq.fight, rq.attempt});
  Recording rec;
  HarnessReport h;
  if (!decode_recording(rq.recording, rec)) {
    h.reason = "recording does not decode";
  } else if (rec.setup.fight != rq.fight || rec.setup.attempt != rq.attempt) {
    h.reason = "recording is for another fight";
  } else {
    h = run_harness(c_, rec, runner_);
  }
  if (report) *report = h;
  if (h.verdict == Verdict::Inconclusive) return 0;
  out.push_back(make_verdict_event(c_, device, cert, rq.gym, rq.fight, rq.attempt, h, now));
  return 1;
}

}  // namespace venom::m5
