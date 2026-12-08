#include "gymlib/snapshot.h"

namespace venom::gym {

namespace {
constexpr uint32_t kMaxN = 1u << 22;

void enc_ruling(Writer& w, const RulingD& r) {
  w.h(r.fight);
  w.u32(r.attempt);
  w.u8(r.outcome);
  w.h(r.against);
}
void dec_ruling(Reader& r, RulingD& x) {
  x.fight = r.h();
  x.attempt = r.u32();
  x.outcome = r.u8();
  x.against = r.h();
}

void enc_fight(Writer& w, const Fight& f) {
  w.h(f.id);
  w.u8(f.stage);
  w.u32(f.round);
  w.u32(f.game);
  w.h(f.a);
  w.h(f.b);
  w.u64(f.deadline);
  w.u32(uint32_t(f.attempts.size()));
  for (auto& ak : f.attempts) {
    const AttemptEvidence& ae = ak.second;
    w.u32(ak.first);
    w.u32(uint32_t(ae.results.size()));
    for (auto& kv : ae.results) {
      const ResultEv& x = kv.second;
      w.h(kv.first);
      w.u8(x.winner);
      w.u8(x.method);
      w.u8(x.round);
      w.u16(x.sa);
      w.u16(x.sb);
      w.u8(x.weight_class);
      w.u64(x.ts);
      w.u64(x.incl_index);
      w.u64(x.incl_ts);
    }
    w.u32(uint32_t(ae.claims.size()));
    for (auto& kv : ae.claims) {
      w.h(kv.first);
      w.h(kv.second.ev);
      w.bytes(encode(kv.second.claim));
      w.boolean(kv.second.well_formed);
      w.u64(kv.second.incl_index);
    }
    w.u32(uint32_t(ae.pendings.size()));
    for (auto& kv : ae.pendings) {
      w.h(kv.first);
      w.h(kv.second.ev);
      w.boolean(kv.second.self_refuting);
      w.u64(kv.second.incl_index);
    }
    w.boolean(ae.desync);
    w.u64(ae.desync_index);
    w.u32(uint32_t(ae.verdicts.size()));
    for (auto& kv : ae.verdicts) {
      w.h(kv.first);
      w.u8(kv.second.verdict);
      w.h(kv.second.diverged);
      w.h(kv.second.rec);
      w.u64(kv.second.incl_index);
    }
    w.boolean(ae.ruled);
    enc_ruling(w, ae.ruling);
    w.boolean(ae.auto_ruled);
    w.u64(ae.dispute_since);
  }
  w.boolean(f.avail[0]);
  w.boolean(f.avail[1]);
  w.boolean(f.seeded);
  w.h(f.seed_entry);
  w.u64(f.seed_index);
  w.u8(f.status);
  w.u8(f.winner);
  w.u8(f.method);
  w.u32(f.final_attempt);
  w.u16(f.score_a);
  w.u16(f.score_b);
  w.boolean(f.cancelled);
  w.u8(f.weight_class);
}

bool dec_fight(Reader& r, Fight& f) {
  f.id = r.h();
  f.stage = r.u8();
  f.round = r.u32();
  f.game = r.u32();
  f.a = r.h();
  f.b = r.h();
  f.deadline = r.u64();
  uint32_t na = r.count(kMaxN);
  for (uint32_t i = 0; i < na && r.ok(); ++i) {
    uint32_t att = r.u32();
    AttemptEvidence& ae = f.attempts[att];
    uint32_t n = r.count(kMaxN);
    for (uint32_t j = 0; j < n && r.ok(); ++j) {
      Hash32 id = r.h();
      ResultEv& x = ae.results[id];
      x.winner = r.u8();
      x.method = r.u8();
      x.round = r.u8();
      x.sa = r.u16();
      x.sb = r.u16();
      x.weight_class = r.u8();
      x.ts = r.u64();
      x.incl_index = r.u64();
      x.incl_ts = r.u64();
    }
    n = r.count(kMaxN);
    for (uint32_t j = 0; j < n && r.ok(); ++j) {
      PubKey who = r.h();
      ClaimEv& ce = ae.claims[who];
      ce.ev = r.h();
      if (!decode(r.bytes(1u << 20), ce.claim)) r.fail();
      ce.well_formed = r.boolean();
      ce.incl_index = r.u64();
    }
    n = r.count(kMaxN);
    for (uint32_t j = 0; j < n && r.ok(); ++j) {
      PubKey who = r.h();
      PendingEv& pe = ae.pendings[who];
      pe.ev = r.h();
      pe.self_refuting = r.boolean();
      pe.incl_index = r.u64();
    }
    ae.desync = r.boolean();
    ae.desync_index = r.u64();
    n = r.count(kMaxN);
    for (uint32_t j = 0; j < n && r.ok(); ++j) {
      PubKey who = r.h();
      VerdictEv& ve = ae.verdicts[who];
      ve.verdict = r.u8();
      ve.diverged = r.h();
      ve.rec = r.h();
      ve.incl_index = r.u64();
    }
    ae.ruled = r.boolean();
    dec_ruling(r, ae.ruling);
    ae.auto_ruled = r.boolean();
    ae.dispute_since = r.u64();
  }
  f.avail[0] = r.boolean();
  f.avail[1] = r.boolean();
  f.seeded = r.boolean();
  f.seed_entry = r.h();
  f.seed_index = r.u64();
  f.status = r.u8();
  f.winner = r.u8();
  f.method = r.u8();
  f.final_attempt = r.u32();
  f.score_a = r.u16();
  f.score_b = r.u16();
  f.cancelled = r.boolean();
  f.weight_class = r.u8();
  return r.ok();
}
}  // namespace

Bytes encode_state(const FoldState& st) {
  Writer w;
  w.u16(1);  // snapshot format version
  w.h(st.gym);
  w.h(st.genesis_hash);
  w.u64(st.term);
  w.h(st.host_identity);
  w.h(st.host_install);
  w.h(st.creator);
  w.u32(uint32_t(st.backups.size()));
  for (auto& b : st.backups) w.h(b);
  w.u8(st.template_id);
  w.u8(st.contact_mode);
  w.u32(uint32_t(st.settings.size()));
  for (auto& kv : st.settings) {
    w.u32(kv.first);
    w.i64(kv.second);
  }
  w.u32(uint32_t(st.members.size()));
  for (auto& kv : st.members) {
    const MemberInfo& m = kv.second;
    w.h(kv.first);
    w.u8(m.role);
    w.u64(m.join_ts);
    w.u64(m.join_index);
    w.u32(m.join_season);
    w.boolean(m.banned);
    w.boolean(m.left);
    w.boolean(m.has_ctr);
    w.u64(m.ctr);
    w.h(m.ctr_install);
    w.u32(m.rate_tokens);
    w.u64(m.rate_day);
    w.u32(m.last_active_season);
    w.i64(m.rating);
    w.u32(uint32_t(m.contact_keys.size()));
    for (auto& ck : m.contact_keys) {
      w.u64(ck.first);
      w.h(ck.second);
    }
    w.u32(uint32_t(m.seed_commits.size()));
    for (auto& sc : m.seed_commits) {
      w.u32(sc.first);
      w.h(sc.second);
    }
    w.u32(m.news);
    w.u32(m.redactions);
  }
  w.u32(uint32_t(st.rotated.size()));
  for (auto& kv : st.rotated) {
    w.h(kv.first);
    w.h(kv.second);
  }
  w.u32(uint32_t(st.ever_banned.size()));
  for (auto& b : st.ever_banned) w.h(b);
  w.u32(uint32_t(st.devices.size()));
  for (auto& kv : st.devices) {
    const DeviceState& d = kv.second;
    w.h(kv.first);
    w.h(d.identity);
    w.h(d.install);
    w.u64(d.counter);
    w.u64(d.next_seq);
    w.u64(d.last_ts);
    w.boolean(d.any_applied);
    w.u32(uint32_t(d.parked.size()));
    for (auto& p : d.parked) {
      w.u64(p.first);
      w.h(p.second);
    }
    w.u32(uint32_t(d.skips.size()));
    for (auto s : d.skips) w.u64(s);
  }
  w.u32(uint32_t(st.parked_events.size()));
  for (auto& kv : st.parked_events) {
    w.h(kv.first);
    w.bytes(encode_event(kv.second));
  }
  w.u32(uint32_t(st.included.size()));
  for (auto& h : st.included) w.h(h);
  w.u64(st.epoch);
  w.u64(st.invites_revoked_before);
  w.u32(uint32_t(st.invite_uses.size()));
  for (auto& kv : st.invite_uses) {
    w.h(kv.first);
    w.u32(kv.second);
  }
  w.u64(st.tip_index);
  w.h(st.tip_hash);
  w.u64(st.tip_ts);
  w.u8(uint8_t(st.tip_kind));
  w.h(st.last_term_start);
  w.u32(uint32_t(st.host_commits.size()));
  for (auto& kv : st.host_commits) {
    w.u32(kv.first.first);
    w.h(kv.first.second);
    w.h(kv.second);
  }
  const Season& s = st.season;
  w.u32(s.number);
  w.u8(s.phase);
  w.u8(s.template_id);
  w.u64(s.start_ts);
  w.u64(s.close_ts);
  w.u64(s.close_index);
  w.u64(s.crown_ts);
  w.h(s.seed);
  w.boolean(s.seed_from_commit);
  w.u32(uint32_t(s.roster.size()));
  for (auto& x : s.roster) w.h(x);
  w.u32(uint32_t(s.fights.size()));
  for (auto& kv : s.fights) enc_fight(w, kv.second);
  w.u32(s.playoff_round);
  w.u8(s.total_points);
  w.u32(s.playoff_games);
  w.u32(uint32_t(s.bracket.size()));
  for (auto& x : s.bracket) w.h(x);
  w.h(s.champion);
  w.boolean(s.crowned);
  w.u32(uint32_t(s.ratings.size()));
  for (auto& kv : s.ratings) {
    w.h(kv.first);
    w.i64(kv.second);
  }
  w.u32(uint32_t(s.charges.size()));
  for (auto& kv : s.charges) {
    w.h(kv.first);
    w.u32(kv.second);
  }
  w.h(s.last_result);
  w.u32(uint32_t(st.history.size()));
  for (auto& h : st.history) {
    w.u32(h.number);
    w.h(h.champion);
    w.u64(h.start_ts);
    w.u64(h.crown_ts);
    w.u32(h.real);
    w.u32(h.simulated);
    w.u32(h.forfeits);
  }
  w.u32(st.checkpoint_mismatches);
  w.u64(st.ignored_events);
  w.u64(st.applied_events);
  w.u64(st.rate_limited);
  w.u32(uint32_t(st.rival_fights.size()));
  for (auto& rf : st.rival_fights) {
    w.h(rf.first);
    w.h(rf.second);
  }
  w.u32(uint32_t(st.rival_classes.size()));
  for (auto& kv : st.rival_classes) {
    w.h(kv.first.first);
    w.u8(kv.first.second);
    w.u32(kv.second.wins);
    w.u32(kv.second.losses);
    w.u32(kv.second.draws);
  }
  w.u32(uint32_t(st.rivals.size()));
  for (auto& kv : st.rivals) {
    w.h(kv.first);
    w.u32(kv.second.wins);
    w.u32(kv.second.losses);
    w.u32(kv.second.draws);
  }
  return w.take();
}

bool decode_state(const Bytes& b, FoldState& st) {
  st = FoldState{};
  Reader r(b);
  if (r.u16() != 1) return false;
  st.gym = r.h();
  st.genesis_hash = r.h();
  st.term = r.u64();
  st.host_identity = r.h();
  st.host_install = r.h();
  st.creator = r.h();
  uint32_t n = r.count(kMaxN);
  for (uint32_t i = 0; i < n && r.ok(); ++i) st.backups.push_back(r.h());
  st.template_id = r.u8();
  st.contact_mode = r.u8();
  n = r.count(kMaxN);
  for (uint32_t i = 0; i < n && r.ok(); ++i) {
    uint32_t k = r.u32();
    st.settings[k] = r.i64();
  }
  n = r.count(kMaxN);
  for (uint32_t i = 0; i < n && r.ok(); ++i) {
    PubKey id = r.h();
    MemberInfo& m = st.members[id];
    m.role = r.u8();
    m.join_ts = r.u64();
    m.join_index = r.u64();
    m.join_season = r.u32();
    m.banned = r.boolean();
    m.left = r.boolean();
    m.has_ctr = r.boolean();
    m.ctr = r.u64();
    m.ctr_install = r.h();
    m.rate_tokens = r.u32();
    m.rate_day = r.u64();
    m.last_active_season = r.u32();
    m.rating = int32_t(r.i64());
    uint32_t c = r.count(kMaxN);
    for (uint32_t j = 0; j < c && r.ok(); ++j) {
      uint64_t e = r.u64();
      m.contact_keys[e] = r.h();
    }
    c = r.count(kMaxN);
    for (uint32_t j = 0; j < c && r.ok(); ++j) {
      uint32_t s = r.u32();
      m.seed_commits[s] = r.h();
    }
    m.news = r.u32();
    m.redactions = r.u32();
  }
  n = r.count(kMaxN);
  for (uint32_t i = 0; i < n && r.ok(); ++i) {
    PubKey o = r.h();
    st.rotated[o] = r.h();
  }
  n = r.count(kMaxN);
  for (uint32_t i = 0; i < n && r.ok(); ++i) st.ever_banned.insert(r.h());
  n = r.count(kMaxN);
  for (uint32_t i = 0; i < n && r.ok(); ++i) {
    PubKey dev = r.h();
    DeviceState& d = st.devices[dev];
    d.identity = r.h();
    d.install = r.h();
    d.counter = r.u64();
    d.next_seq = r.u64();
    d.last_ts = r.u64();
    d.any_applied = r.boolean();
    uint32_t c = r.count(kMaxN);
    for (uint32_t j = 0; j < c && r.ok(); ++j) {
      uint64_t s = r.u64();
      d.parked[s] = r.h();
    }
    c = r.count(kMaxN);
    for (uint32_t j = 0; j < c && r.ok(); ++j) d.skips.insert(r.u64());
  }
  n = r.count(kMaxN);
  for (uint32_t i = 0; i < n && r.ok(); ++i) {
    Hash32 id = r.h();
    MemberEvent e;
    if (!decode_event(r.bytes(1u << 20), e)) return false;
    st.parked_events[id] = e;
  }
  n = r.count(kMaxN);
  for (uint32_t i = 0; i < n && r.ok(); ++i) st.included.insert(r.h());
  st.epoch = r.u64();
  st.invites_revoked_before = r.u64();
  n = r.count(kMaxN);
  for (uint32_t i = 0; i < n && r.ok(); ++i) {
    Hash32 h = r.h();
    st.invite_uses[h] = r.u32();
  }
  st.tip_index = r.u64();
  st.tip_hash = r.h();
  st.tip_ts = r.u64();
  uint8_t tk = r.u8();
  if (tk > uint8_t(EntryKind::TermConfirmed)) return false;
  st.tip_kind = EntryKind(tk);
  st.last_term_start = r.h();
  n = r.count(kMaxN);
  for (uint32_t i = 0; i < n && r.ok(); ++i) {
    uint32_t s = r.u32();
    PubKey who = r.h();
    st.host_commits[{s, who}] = r.h();
  }
  Season& s = st.season;
  s.number = r.u32();
  s.phase = r.u8();
  s.template_id = r.u8();
  s.start_ts = r.u64();
  s.close_ts = r.u64();
  s.close_index = r.u64();
  s.crown_ts = r.u64();
  s.seed = r.h();
  s.seed_from_commit = r.boolean();
  n = r.count(kMaxN);
  for (uint32_t i = 0; i < n && r.ok(); ++i) s.roster.push_back(r.h());
  n = r.count(kMaxN);
  for (uint32_t i = 0; i < n && r.ok(); ++i) {
    Fight f;
    if (!dec_fight(r, f)) return false;
    s.fights[f.id] = f;
  }
  s.playoff_round = r.u32();
  s.total_points = r.u8();
  s.playoff_games = r.u32();
  n = r.count(kMaxN);
  for (uint32_t i = 0; i < n && r.ok(); ++i) s.bracket.push_back(r.h());
  s.champion = r.h();
  s.crowned = r.boolean();
  n = r.count(kMaxN);
  for (uint32_t i = 0; i < n && r.ok(); ++i) {
    PubKey id = r.h();
    s.ratings[id] = int32_t(r.i64());
  }
  n = r.count(kMaxN);
  for (uint32_t i = 0; i < n && r.ok(); ++i) {
    PubKey id = r.h();
    s.charges[id] = r.u32();
  }
  s.last_result = r.h();
  n = r.count(kMaxN);
  for (uint32_t i = 0; i < n && r.ok(); ++i) {
    SeasonSummary h;
    h.number = r.u32();
    h.champion = r.h();
    h.start_ts = r.u64();
    h.crown_ts = r.u64();
    h.real = r.u32();
    h.simulated = r.u32();
    h.forfeits = r.u32();
    st.history.push_back(h);
  }
  st.checkpoint_mismatches = r.u32();
  st.ignored_events = r.u64();
  st.applied_events = r.u64();
  st.rate_limited = r.u64();
  n = r.count(kMaxN);
  for (uint32_t i = 0; i < n && r.ok(); ++i) {
    Hash32 g = r.h();
    Hash32 f = r.h();
    st.rival_fights.insert({g, f});
  }
  n = r.count(kMaxN);
  for (uint32_t i = 0; i < n && r.ok(); ++i) {
    Hash32 g = r.h();
    uint8_t wc = r.u8();
    RivalStats& rc = st.rival_classes[{g, wc}];
    rc.wins = r.u32();
    rc.losses = r.u32();
    rc.draws = r.u32();
  }
  n = r.count(kMaxN);
  for (uint32_t i = 0; i < n && r.ok(); ++i) {
    Hash32 g = r.h();
    RivalStats& rs = st.rivals[g];
    rs.wins = r.u32();
    rs.losses = r.u32();
    rs.draws = r.u32();
  }
  return r.finish();
}

bool verify_snapshot(const ICrypto& c, const Entry& checkpoint, const Hash32& checkpoint_hash,
                     const FoldState& snapshot) {
  if (snapshot.tip_hash != checkpoint.prev) return false;
  (void)checkpoint_hash;
  Hash32 h = state_hash(c, snapshot);
  for (auto& d : checkpoint.decisions) {
    if (d.type != DecType::Checkpoint) continue;
    CheckpointD cp;
    if (decode(d.payload, cp) && cp.state_hash == h) return true;
  }
  return false;
}

}  // namespace venom::gym
