#include "gymlib/forkchoice.h"

#include <algorithm>

#include "gymlib/validate.h"

namespace venom::gym {

namespace {
const std::vector<Witness> kNoWitnesses;
const std::vector<Hash32> kNoChildren;
}  // namespace

// ============================================================ evidence
bool Evidence::add_entry(const ICrypto& c, const Entry& e, Hash32* id) {
  if (validate_entry(c, e) != VErr::Ok) return false;
  Hash32 h = entry_hash(c, e);
  if (id) *id = h;
  if (entries_.count(h)) return true;
  if (e.kind == EntryKind::Genesis) {
    if (has_genesis() && genesis_ != h) return false;  // another gym
    genesis_ = h;
  } else {
    if (!has_genesis() || e.gym != genesis_) return false;
  }
  entries_[h] = e;
  if (e.kind != EntryKind::Genesis) children_[e.prev].push_back(h);
  by_signer_[{e.term, e.signer.install}][e.index].insert(h);
  if (e.kind == EntryKind::TermStart) term_starts_[e.term].push_back(h);
  version_++;
  return true;
}

bool Evidence::add_witness(const ICrypto& c, const Witness& w, Hash32* id) {
  if (validate_witness(c, w) != VErr::Ok) return false;
  Hash32 wid = witness_id(c, w);
  if (id) *id = wid;
  if (witness_ids_.count(wid)) return true;
  witness_ids_.insert(wid);
  witness_by_id_[wid] = w;
  witnesses_[w.entry].push_back(w);
  version_++;
  return true;
}

std::vector<Hash32> Evidence::redact_event(const ICrypto& c, const Hash32& event, const PubKey& who) {
  std::vector<Hash32> changed;
  for (auto& kv : entries_) {
    bool ch = false;
    for (auto& e : kv.second.events) {
      if (event_id(c, e) != event) continue;
      int party = e.cert.identity == who ? 0 : (e.has_cosig && e.co_cert.identity == who) ? 1 : -1;
      if (party < 0 || e.redacted[party]) continue;
      e.personal[party].clear();
      e.redacted[party] = true;
      ch = true;
    }
    if (ch) changed.push_back(kv.first);
  }
  return changed;
}

Hash32 Evidence::term_root(const Hash32& entry) const {
  Hash32 h = entry;
  for (size_t guard = 0; guard < entries_.size() + 1; ++guard) {
    const Entry* e = this->entry(h);
    if (!e || e->kind == EntryKind::Genesis || e->kind == EntryKind::TermStart) return h;
    const Entry* p = this->entry(e->prev);
    if (!p || p->term != e->term) return h;  // earliest held entry of this term on this chain
    h = e->prev;
  }
  return h;
}

bool Evidence::equivocated(uint64_t term, const PubKey& install, const Hash32& root, uint64_t* idx, Hash32* a,
                           Hash32* b) const {
  auto it = by_signer_.find({term, install});
  if (it == by_signer_.end()) return false;
  for (auto& kv : it->second) {
    if (kv.second.size() < 2) continue;
    std::vector<Hash32> same;
    for (auto& h : kv.second)
      if (term_root(h) == root) same.push_back(h);
    if (same.size() >= 2) {
      if (idx) *idx = kv.first;
      if (a) *a = same[0];
      if (b) *b = same[1];
      return true;
    }
  }
  return false;
}

size_t Evidence::equivocation_slots() const {
  size_t n = 0;
  for (auto& kv : by_signer_)
    for (auto& ix : kv.second) {
      if (ix.second.size() < 2) continue;
      std::map<Hash32, int> per_root;
      for (auto& h : ix.second) per_root[term_root(h)]++;
      for (auto& pr : per_root)
        if (pr.second >= 2) n++;
    }
  return n;
}

const std::vector<Witness>& Evidence::witnesses_of(const Hash32& entry) const {
  auto it = witnesses_.find(entry);
  return it == witnesses_.end() ? kNoWitnesses : it->second;
}
const std::vector<Hash32>& Evidence::children_of(const Hash32& entry) const {
  auto it = children_.find(entry);
  return it == children_.end() ? kNoChildren : it->second;
}

// ============================================================ rules
static PubKey resolve_id(const FoldState& s, PubKey id) {
  for (int i = 0; i < 64; ++i) {
    auto it = s.rotated.find(id);
    if (it == s.rotated.end()) return id;
    id = it->second;
  }
  return id;
}
static bool active(const FoldState& s, const PubKey& id) {
  auto it = s.members.find(id);
  return it != s.members.end() && !it->second.banned && !it->second.left;
}

uint64_t takeover_period(const FoldState& s) {
  uint8_t tid = s.template_id;
  auto it = s.settings.find(uint32_t(Setting::Template));
  if (it != s.settings.end()) tid = uint8_t(it->second);
  return template_by_id(tid).takeover_ms;
}

int backup_rank(const FoldState& s, const PubKey& who) {
  for (size_t i = 0; i < s.backups.size(); ++i)
    if (s.backups[i] == who) return int(i);
  return -1;
}

int fallthrough_rank(const FoldState& s, const PubKey& who) {
  std::vector<std::pair<std::pair<int, uint64_t>, PubKey>> order;
  for (auto& kv : s.members) {
    if (!active(s, kv.first) || kv.first == s.host_identity) continue;
    if (backup_rank(s, kv.first) >= 0) continue;
    int cls = kv.second.role == uint8_t(Role::GM) ? 0 : 1;
    order.push_back({{cls, kv.second.join_ts}, kv.first});
  }
  std::sort(order.begin(), order.end());
  for (size_t i = 0; i < order.size(); ++i)
    if (order[i].second == who) return int(i);
  return -1;
}

uint64_t refutation_silence(const FoldState& s, TermKind kind, bool cosigned) {
  switch (kind) {
    case TermKind::SelfClaim: return kSelfClaimSilence;
    case TermKind::CreatorReclaim: return 0;
    case TermKind::Release: return 0;
    case TermKind::Backup:
    case TermKind::FallThrough: return takeover_period(s) * (cosigned ? 1 : 2);
  }
  return 0;
}

uint64_t required_silence(const FoldState& s, TermKind kind, const PubKey& who, bool cosigned) {
  uint64_t base = refutation_silence(s, kind, cosigned);
  if (kind == TermKind::Backup) {
    int r = backup_rank(s, who);
    return base + uint64_t(r < 0 ? 0 : r) * kDay;
  }
  if (kind == TermKind::FallThrough) {
    int r = fallthrough_rank(s, who);
    return base + uint64_t(s.backups.size() + uint64_t(r < 0 ? 0 : r)) * kDay;
  }
  return base;
}

bool cosigner_eligible(const FoldState& s, const PubKey& cosigner, const PubKey& claimant, uint64_t claim_ts,
                       uint64_t cosigner_latest_ts) {
  if (cosigner == claimant || !active(s, cosigner) || cosigner == s.host_identity) return false;
  uint64_t period = takeover_period(s);
  const MemberInfo& m = s.members.at(cosigner);
  if (claim_ts < m.join_ts + period + 7 * kDay) return false;  // tenure >= period + 7 d
  return cosigner_latest_ts + period <= claim_ts;              // holds no host entry for the period
}

// ============================================================ resolution
namespace {

struct Walker {
  const ICrypto& c;
  const Evidence& ev;
  Resolution& out;
  const ChainBase* base = nullptr;

  // Witness by a current member (resolved identity) other than `exclude_identity`
  // and whose installation differs from `exclude_install`, with wts < deadline.
  bool witnessed(const FoldState& s, const Hash32& entry, uint64_t deadline, const PubKey* exclude_identity,
                 const PubKey* exclude_install) const {
    for (const Witness& w : ev.witnesses_of(entry)) {
      if (w.wts >= deadline) continue;
      PubKey id = resolve_id(s, w.cert.identity);
      if (!active(s, id)) continue;
      if (exclude_identity && id == *exclude_identity) continue;
      if (exclude_install && w.cert.install == *exclude_install) continue;
      return true;
    }
    return false;
  }


  ClaimInfo evaluate(const Hash32& ch, const Entry& C, const FoldState& S, const Entry& P, uint64_t term,
                     const PubKey& install, bool term_eq, uint64_t eq_index) const {
    ClaimInfo ci;
    ci.entry = ch;
    ci.term = C.term;
    ci.ts = C.ts;
    ci.ref = C.prev;
    TermStartP t;
    if (!decode(C.kind_payload, t)) {
      ci.why = "payload";
      return ci;
    }
    ci.kind = TermKind(t.kind);
    ci.claimant = resolve_id(S, t.claimant);
    if (C.term != term + 1 || C.index != P.index + 1) {
      ci.why = "term/index";
      return ci;
    }
    // Sync before claiming: the claim must reference the highest-term entry its writer received.
    bool listed = false;
    for (auto& r : t.latest) {
      if (r.term > P.term) {
        ci.why = "stale-reference";
        return ci;
      }
      if (r.term == P.term && r.hash == C.prev) listed = true;
    }
    if (!listed) {
      ci.why = "reference-not-listed";
      return ci;
    }
    if (!active(S, ci.claimant)) {
      ci.why = "not-member";
      return ci;
    }
    ci.equivocation = t.equivocation && term_eq && P.index < eq_index;
    if (t.equivocation && !ci.equivocation) {
      ci.why = "equivocation-proof-invalid";
      return ci;
    }
    bool cosigned = false;
    if (t.has_cosig) {
      PubKey cs = resolve_id(S, t.cosig.cert.identity);
      cosigned = cosigner_eligible(S, cs, ci.claimant, C.ts, t.cosig.latest_held_ts);
    }
    switch (ci.kind) {
      case TermKind::Release: {
        ci.rank_class = 0;  // special-cased in selection
        if (P.kind != EntryKind::Release) {
          ci.why = "no-release";
          return ci;
        }
        ReleaseP r;
        decode(P.kind_payload, r);
        if (resolve_id(S, r.to_identity) != ci.claimant || r.to_cert.install != C.signer.install) {
          ci.why = "release-mismatch";
          return ci;
        }
        if (!witnessed(S, ch, r.deadline, nullptr, &C.signer.install)) {
          ci.why = "not-witnessed-before-deadline";
          return ci;
        }
        ci.valid = true;
        ci.confirmed = true;
        return ci;
      }
      case TermKind::SelfClaim:
        ci.rank_class = 1;
        if (ci.claimant != S.host_identity || C.signer.install == S.host_install) {
          ci.why = "self-claim-identity";
          return ci;
        }
        break;
      case TermKind::CreatorReclaim:
        ci.rank_class = 0;
        if (S.creator.is_zero() || ci.claimant != S.creator) {
          ci.why = "not-creator";
          return ci;
        }
        break;
      case TermKind::Backup: {
        ci.rank_class = 2;
        int r = backup_rank(S, ci.claimant);
        if (r < 0) {
          ci.why = "not-backup";
          return ci;
        }
        ci.subrank = uint32_t(r);
        break;
      }
      case TermKind::FallThrough: {
        ci.rank_class = 3;
        int r = fallthrough_rank(S, ci.claimant);
        if (r < 0) {
          ci.why = "not-fallthrough";
          return ci;
        }
        ci.subrank = uint32_t(r);
        break;
      }
    }
    if (!ci.equivocation) {
      uint64_t need = required_silence(S, ci.kind, ci.claimant, cosigned);
      if (C.ts < P.ts + need) {
        ci.why = "silence";
        return ci;
      }
      // Refutation: a witnessed old-term host entry inside the claimed silence period.
      uint64_t window_end = C.ts + kChallengeWindow;
      if (ci.kind == TermKind::CreatorReclaim) {
        for (auto& kv : ev.entries()) {
          const Entry& E = kv.second;
          if (E.term != term || E.signer.install != install || E.index <= P.index) continue;
          bool transfer = false;
          for (auto& me : E.events)
            if (me.type == EvType::CreatorTransfer && resolve_id(S, me.cert.identity) == ci.claimant) transfer = true;
          if (transfer && witnessed(S, kv.first, window_end, &S.host_identity, nullptr)) {
            ci.refuted = true;
            ci.why = "creator-transferred";
          }
        }
      } else {
        uint64_t sil = refutation_silence(S, ci.kind, cosigned);
        uint64_t lo = C.ts > sil ? C.ts - sil : 0;
        for (auto& kv : ev.entries()) {
          const Entry& E = kv.second;
          if (E.term != term || E.signer.install != install || E.index <= P.index) continue;
          if (E.ts < lo || E.ts > C.ts) continue;
          if (witnessed(S, kv.first, window_end, &S.host_identity, nullptr)) {
            ci.refuted = true;
            ci.why = "witnessed-refutation";
            break;
          }
        }
      }
    }
    ci.valid = true;
    if (ci.equivocation || ci.kind == TermKind::SelfClaim) {  // Venom r78: a self-claim needs no window
      ci.confirmed = true;
    } else {
      for (const Hash32& kh : ev.children_of(ch)) {
        const Entry* K = ev.entry(kh);
        if (K && K->kind == EntryKind::TermConfirmed && K->signer.install == C.signer.install &&
            K->term == C.term && K->index == C.index + 1 && K->ts >= C.ts + kChallengeWindow)
          ci.confirmed = true;
      }
    }
    return ci;
  }

  static bool better(const ClaimInfo& x, const ClaimInfo& y) {
    if (x.rank_class != y.rank_class) return x.rank_class < y.rank_class;
    if (x.subrank != y.subrank) return x.subrank < y.subrank;
    return x.entry < y.entry;
  }

  void run() {
    Fold fold(c);
    uint64_t term = 1;
    PubKey install;
    if (base) {
      // Start at a verified checkpoint entry (newcomer bootstrap).
      const Entry* b = ev.entry(base->entry);
      if (!b || b->term != base->state.term || b->signer.install != base->state.host_install ||
          b->prev != base->state.tip_hash)
        return;
      fold.set_state(base->state);
      fold.apply(*b, base->entry);
      out.path.push_back(base->entry);
      term = b->term;
      install = b->signer.install;
      TermRecord tr;
      tr.term = term;
      tr.host_identity = base->state.host_identity;
      tr.install = install;
      tr.start_entry = base->entry;
      tr.genesis = true;  // the base stands in for the chain before it
      out.terms.push_back(tr);
    } else {
      const Entry* g = ev.entry(ev.genesis());
      if (!g) return;
      if (!fold.genesis(*g, ev.genesis())) return;
      out.path.push_back(ev.genesis());
      install = g->signer.install;
      TermRecord tr;
      tr.term = 1;
      tr.host_identity = g->signer.identity;
      tr.install = install;
      tr.start_entry = ev.genesis();
      tr.genesis = true;
      out.terms.push_back(tr);
    }
    size_t term_begin = 0;  // path position where the current term starts

    for (int guard = 0; guard < 100000; ++guard) {
      uint64_t eq_index = ~0ull;
      Hash32 ea, eb;
      // Equivocation is judged on the current term's branch only: entries a
      // refuted (or otherwise losing) claim of the same installation wrote
      // for this term number are a different branch.
      bool term_eq = ev.equivocated(term, install, ev.term_root(out.terms.back().start_entry), &eq_index, &ea, &eb);
      // References of candidate term-starts for term + 1 (to snapshot fold states).
      std::set<Hash32> refs;
      auto ts_it = ev.term_starts().find(term + 1);
      if (ts_it != ev.term_starts().end())
        for (auto& h : ts_it->second) refs.insert(ev.entry(h)->prev);
      std::map<Hash32, FoldState> snaps;
      std::map<Hash32, size_t> pos;
      for (size_t i = term_begin; i < out.path.size(); ++i) pos[out.path[i]] = i;
      if (refs.count(out.path.back())) snaps[out.path.back()] = fold.state();
      // Extend within the term.
      for (;;) {
        const Hash32 cur = out.path.back();
        const Entry* ce = ev.entry(cur);
        const Hash32* next = nullptr;
        for (const Hash32& kh : ev.children_of(cur)) {
          const Entry* k = ev.entry(kh);
          if (k->term != term || k->signer.install != install || k->index != ce->index + 1) continue;
          if (term_eq && k->index >= eq_index) continue;
          if (k->kind == EntryKind::Genesis || k->kind == EntryKind::TermStart) continue;
          if (k->kind == EntryKind::TermConfirmed) continue;  // only directly after its claim
          if (ce->kind == EntryKind::Release) {
            ReleaseP r;
            decode(ce->kind_payload, r);
            if (k->kind != EntryKind::ReleaseCancel || k->ts < r.deadline) continue;
          } else if (k->kind == EntryKind::ReleaseCancel) {
            continue;
          }
          if (!next || kh < *next) next = &kh;
        }
        if (!next) break;
        Hash32 nh = *next;
        fold.apply(*ev.entry(nh), nh);
        out.path.push_back(nh);
        pos[nh] = out.path.size() - 1;
        if (refs.count(nh)) snaps[nh] = fold.state();
      }
      // Evaluate candidate term-starts for term + 1.
      std::vector<ClaimInfo> cands;
      if (ts_it != ev.term_starts().end()) {
        for (const Hash32& h : ts_it->second) {
          const Entry& C = *ev.entry(h);
          auto pi = pos.find(C.prev);
          if (pi == pos.end()) {
            ClaimInfo ci;
            ci.entry = h;
            ci.term = C.term;
            ci.ts = C.ts;
            ci.why = "reference-off-branch";
            out.claims.push_back(ci);
            continue;
          }
          const FoldState& S = snaps.count(C.prev) ? snaps[C.prev] : fold.state();
          ClaimInfo ci = evaluate(h, C, S, *ev.entry(C.prev), term, install, term_eq, eq_index);
          out.claims.push_back(ci);
          if (ci.valid && !ci.refuted) cands.push_back(ci);
        }
      }
      // Selection.
      const ClaimInfo* winner = nullptr;
      std::vector<const ClaimInfo*> eqs, windowed, releases;
      for (auto& ci : cands) {
        if (ci.kind == TermKind::Release)
          releases.push_back(&ci);
        else if (ci.equivocation)
          eqs.push_back(&ci);
        else
          windowed.push_back(&ci);
      }
      if (!eqs.empty()) {
        for (auto* ci : eqs)
          if (!winner || better(*ci, *winner)) winner = ci;
        for (auto* ci : windowed)
          if (ci->confirmed && better(*ci, *winner)) winner = ci;
      } else {
        std::sort(windowed.begin(), windowed.end(), [](const ClaimInfo* x, const ClaimInfo* y) {
          if (x->ts != y->ts) return x->ts < y->ts;
          return x->entry < y->entry;
        });
        const ClaimInfo* cand = nullptr;
        for (auto* ci : windowed) {
          if (!cand) {
            cand = ci;
          } else if (ci->ts < cand->ts + kChallengeWindow && better(*ci, *cand)) {
            cand = ci;
          }
        }
        const ClaimInfo* rel = nullptr;
        for (auto* ci : releases)
          if (!rel || ci->entry < rel->entry) rel = ci;
        if (rel && cand) {
          if (cand->kind == TermKind::CreatorReclaim) {
            winner = cand;
          } else {
            const Entry& C = *ev.entry(rel->entry);
            const Entry& R = *ev.entry(C.prev);
            const FoldState& S = snaps.count(C.prev) ? snaps[C.prev] : fold.state();
            bool rel_witnessed = witnessed(S, C.prev, cand->ts + kChallengeWindow, nullptr, &R.signer.install);
            winner = rel_witnessed ? rel : cand;
          }
        } else {
          winner = rel ? rel : cand;
        }
      }
      if (term_eq) {
        out.current_equivocated = true;
        out.current_eq_index = eq_index;
        out.eq_a = ea;
        out.eq_b = eb;
      }
      if (!winner) break;
      if (!winner->confirmed) {
        out.has_pending = true;
        out.pending = *winner;
        break;
      }
      // Switch to term + 1: truncate to the claim's reference, apply the term-start.
      const Entry& C = *ev.entry(winner->entry);
      size_t p = pos[C.prev];
      if (p + 1 < out.path.size()) {
        out.path.resize(p + 1);
        fold.set_state(snaps[C.prev]);
      }
      fold.apply(C, winner->entry);
      out.path.push_back(winner->entry);
      if (winner->kind != TermKind::Release && !winner->equivocation) {
        for (const Hash32& kh : ev.children_of(winner->entry)) {
          const Entry* K = ev.entry(kh);
          if (K->kind == EntryKind::TermConfirmed && K->signer.install == C.signer.install &&
              K->index == C.index + 1 && K->ts >= C.ts + kChallengeWindow) {
            fold.apply(*K, kh);
            out.path.push_back(kh);
            break;
          }
        }
      }
      out.current_equivocated = false;
      term = C.term;
      install = C.signer.install;
      term_begin = out.path.size() - 1;
      TermRecord tr;
      tr.term = term;
      tr.host_identity = winner->claimant;
      tr.install = install;
      tr.start_entry = winner->entry;
      tr.kind = winner->kind;
      out.terms.push_back(tr);
    }
    const Entry* tip = ev.entry(out.path.back());
    out.open_release = tip && tip->kind == EntryKind::Release;
    out.state = fold.state();
    out.ok = true;
  }
};

}  // namespace

Resolution resolve_chain(const ICrypto& c, const Evidence& ev, const ChainBase* base) {
  Resolution r;
  Walker w{c, ev, r, base};
  w.run();
  return r;
}

}  // namespace venom::gym
