#include "gymlib/fold.h"

#include <algorithm>

#include "gymlib/validate.h"

namespace venom::gym {

namespace {
constexpr uint64_t kNoCutoff = ~0ull;
constexpr uint64_t kVerifierTenure = 30 * kDay;

int64_t setting(const FoldState& st, Setting k, int64_t def) {
  auto it = st.settings.find(uint32_t(k));
  return it == st.settings.end() ? def : it->second;
}
}  // namespace

// ============================================================ helpers
PubKey Fold::resolve(PubKey id) const {
  for (int i = 0; i < 64; ++i) {
    auto it = st_.rotated.find(id);
    if (it == st_.rotated.end()) return id;
    id = it->second;
  }
  return id;
}

bool Fold::active_member(const PubKey& id) const {
  auto it = st_.members.find(id);
  return it != st_.members.end() && !it->second.banned && !it->second.left;
}

uint8_t Fold::effective_template() const {
  return uint8_t(setting(st_, Setting::Template, st_.template_id));
}

bool Fold::rate_ok(MemberInfo& m, uint64_t ts, const ApplyOptions& opt) {
  if (opt.hypothetical) return true;  // rate limits never decide a provisional result
  uint64_t day = ts / kDay;
  if (day > m.rate_day) {
    uint64_t add = (day - m.rate_day) * kRatePerDay;
    uint64_t t = m.rate_tokens + add;
    m.rate_tokens = uint32_t(t > kRateCap ? kRateCap : t);
    m.rate_day = day;
  }
  if (m.rate_tokens == 0) return false;
  m.rate_tokens--;
  return true;
}

// ============================================================ genesis
bool Fold::genesis(const Entry& g, const Hash32& h) {
  GenesisP gp;
  if (g.kind != EntryKind::Genesis || !decode(g.kind_payload, gp)) return false;
  st_ = FoldState{};
  st_.gym = h;
  st_.genesis_hash = h;
  st_.term = 1;
  st_.host_identity = g.signer.identity;
  st_.host_install = g.signer.install;
  st_.creator = gp.creator;
  st_.template_id = gp.template_id;
  st_.contact_mode = gp.contact_mode;
  st_.tip_index = 0;
  st_.tip_hash = h;
  st_.tip_ts = g.ts;
  st_.tip_kind = EntryKind::Genesis;
  st_.last_term_start = h;
  st_.host_commits[{1, g.signer.identity}] = gp.seed_commit;
  auto add = [&](const PubKey& id, uint8_t role, uint64_t join_ts, int32_t rating) {
    MemberInfo m;
    m.role = role;
    m.join_ts = join_ts;
    m.join_index = 0;
    m.rate_day = g.ts / kDay;
    m.rating = rating;
    st_.members[id] = m;
  };
  if (gp.is_refound) {
    for (auto& m : gp.members) add(m.identity, m.role, m.join_ts, m.rating);
    st_.backups = gp.backups;
  }
  if (!st_.members.count(g.signer.identity)) add(g.signer.identity, uint8_t(Role::GM), g.ts, kInitialRating);
  st_.members[g.signer.identity].role = uint8_t(Role::GM);
  if (!gp.creator.is_zero() && !st_.members.count(gp.creator)) add(gp.creator, uint8_t(Role::GM), g.ts, kInitialRating);
  return true;
}

// ============================================================ entries
void Fold::manual_action(const ManualP& p, const Entry& e) {
  Season& s = st_.season;
  switch (ManualAction(p.action)) {
    case ManualAction::StartSeason: {
      if (s.phase == kRegular || s.phase == kPlayoffs) return;
      SeasonStartD d;
      d.season = s.number + 1;
      d.has_reveal = 0;  // manual start: the stated fallback seed
      uint64_t crown = s.crown_ts;
      if (s.phase == kBreak) s.crown_ts = 0;  // a manual start skips the break wait
      start_season(d, e);
      if (st_.season.number != d.season) st_.season.crown_ts = crown;  // not started: restore
      return;
    }
    case ManualAction::EndRegularSeason: {
      if (s.phase != kRegular) return;
      for (auto& kv : s.fights) {
        Fight& f = kv.second;
        if (f.stage == 0 && !f.seeded) f.cancelled = true;  // unplayed: neither simulated nor counted
      }
      close_season(e);
      return;
    }
    case ManualAction::EndPlayoffRound: {
      if (s.phase != kPlayoffs || s.crowned) return;
      for (auto& kv : s.fights) {
        Fight& f = kv.second;
        if (f.stage == 1 && f.round == s.playoff_round && !f.seeded) {
          f.seeded = true;  // decided now: real result if in, else no-show / simulation seeded by this entry
          f.seed_entry = cur_entry_;
          f.seed_index = e.index;
        }
      }
      evaluate_season(*c_, st_);
      resolve_playoff_round(e);
      return;
    }
    case ManualAction::EndSeason: {
      if (s.phase == kRegular) {
        for (auto& kv : s.fights)
          if (kv.second.stage == 0 && !kv.second.seeded) kv.second.cancelled = true;
        s.close_ts = e.ts;
        s.close_index = e.index;
        s.phase = kPlayoffs;
      }
      if (s.phase != kPlayoffs || s.crowned) return;
      evaluate_season(*c_, st_);
      std::vector<Standing> table = standings(st_);
      crown(table.empty() ? PubKey{} : table[0].id, e.ts);
      return;
    }
    default:
      return;
  }
}

void Fold::apply(const Entry& e, const Hash32& h, const ApplyOptions& opt) {
  cur_entry_ = h;
  if (!opt.hypothetical) {
    for (auto& d : e.decisions) {
      if (d.type != DecType::Checkpoint) continue;
      CheckpointD cp;
      if (decode(d.payload, cp) && cp.state_hash != state_hash(*c_, st_)) st_.checkpoint_mismatches++;
    }
    st_.tip_index = e.index;
    st_.tip_hash = h;
    st_.tip_ts = e.ts;
    st_.tip_kind = e.kind;
  }
  if (e.kind == EntryKind::TermStart && !opt.hypothetical) {
    TermStartP t;
    if (decode(e.kind_payload, t)) {
      PubKey old = st_.host_identity;
      st_.term = e.term;
      st_.host_identity = resolve(t.claimant);
      st_.host_install = e.signer.install;
      st_.last_term_start = h;
      if (old != st_.host_identity && st_.members.count(old)) st_.members[old].role = uint8_t(Role::GM);
      if (st_.members.count(st_.host_identity)) st_.members[st_.host_identity].role = uint8_t(Role::GM);
      // the new host leaves the backup list
      st_.backups.erase(std::remove(st_.backups.begin(), st_.backups.end(), st_.host_identity), st_.backups.end());
    }
  }
  for (auto& ev : e.events) apply_event(ev, event_id(*c_, ev), e, opt);
  if (!opt.hypothetical)
    for (auto& d : e.decisions) apply_decision(d, e, h);
  if (!opt.hypothetical) time_hooks(e, h);
  evaluate_season(*c_, st_);
}

void Fold::apply_event(const MemberEvent& ev, const Hash32& id, const Entry& e, const ApplyOptions& opt) {
  if (st_.included.count(id)) return;  // duplicate inclusion (e.g. re-inclusion)
  st_.included.insert(id);
  if (is_ordered(ev.type))
    apply_ordered(ev, id, e, opt);
  else
    apply_independent(ev, id, e, opt);
}

// ============================================================ ordered events
void Fold::apply_ordered(const MemberEvent& ev, const Hash32& id, const Entry& e, const ApplyOptions& opt) {
  auto it = st_.devices.find(ev.cert.device);
  if (it == st_.devices.end()) {
    DeviceState ds;
    ds.identity = ev.cert.identity;
    ds.install = ev.cert.install;
    ds.counter = ev.cert.issue_counter;
    it = st_.devices.emplace(ev.cert.device, ds).first;
  }
  DeviceState& ds = it->second;
  if (ev.seq < ds.next_seq) {
    st_.ignored_events++;
    return;
  }
  if (ev.seq > ds.next_seq) {
    auto p = ds.parked.find(ev.seq);
    if (p == ds.parked.end() || id < p->second) {
      if (p != ds.parked.end()) st_.parked_events.erase(p->second);
      ds.parked[ev.seq] = id;
      st_.parked_events[id] = ev;
    }
    return;
  }
  exec_ordered(ev, e, opt);
  st_.devices[ev.cert.device].next_seq++;
  drain(ev.cert.device, e, opt);
}

void Fold::drain(const PubKey& device, const Entry& e, const ApplyOptions& opt) {
  for (;;) {
    DeviceState& ds = st_.devices[device];
    uint64_t n = ds.next_seq;
    if (ds.skips.count(n)) {
      ds.skips.erase(n);
      auto p = ds.parked.find(n);
      if (p != ds.parked.end()) {
        st_.parked_events.erase(p->second);
        ds.parked.erase(p);
        st_.ignored_events++;
      }
      ds.next_seq++;
      continue;
    }
    auto p = ds.parked.find(n);
    if (p == ds.parked.end()) break;
    MemberEvent ev = st_.parked_events[p->second];
    st_.parked_events.erase(p->second);
    ds.parked.erase(p);
    exec_ordered(ev, e, opt);
    st_.devices[device].next_seq++;
  }
}

void Fold::exec_ordered(const MemberEvent& ev, const Entry& e, const ApplyOptions& opt) {
  DeviceState& ds = st_.devices[ev.cert.device];
  if (ds.any_applied && ev.ts < ds.last_ts) {  // timestamp lower than predecessor: ignored
    st_.ignored_events++;
    return;
  }
  ds.any_applied = true;
  ds.last_ts = ev.ts;
  const PubKey author = ev.cert.identity;
  if (st_.rotated.count(author)) {  // single-signed old-key event after rotation
    st_.ignored_events++;
    return;
  }
  uint64_t incl_ts = opt.hypothetical ? e.ts : e.ts;

  if (ev.type == EvType::Join) {
    JoinP j;
    decode(ev.payload, j);
    const Invite& inv = j.invite;
    PubKey inviter = resolve(inv.inviter);
    bool inviter_ok = inviter == st_.host_identity || inviter == st_.creator ||
                      (active_member(inviter) && st_.members[inviter].role == uint8_t(Role::GM));
    Hash32 ih = invite_hash(*c_, inv);
    bool ok = inviter_ok && !st_.members.count(author) && !st_.ever_banned.count(author) &&
              inv.created >= st_.invites_revoked_before && ev.ts <= inv.expires &&
              st_.invite_uses[ih] < kJoinsPerInvite;
    if (!ok) {
      st_.ignored_events++;
      return;
    }
    st_.invite_uses[ih]++;
    MemberInfo m;
    m.join_ts = incl_ts;
    m.join_index = e.index;
    m.join_season = st_.season.number;
    m.last_active_season = st_.season.number;
    m.rate_day = incl_ts / kDay;
    m.has_ctr = true;
    m.ctr = ev.cert.issue_counter;
    m.ctr_install = ev.cert.install;
    st_.members[author] = m;
    st_.applied_events++;
    return;
  }

  if (!active_member(author)) {
    st_.ignored_events++;
    return;
  }
  MemberInfo& m = st_.members[author];
  // Cross-device order: (issue counter, installation key).
  if (m.has_ctr) {
    if (ev.cert.issue_counter < m.ctr || (ev.cert.issue_counter == m.ctr && ev.cert.install < m.ctr_install)) {
      st_.ignored_events++;
      return;
    }
  }
  m.has_ctr = true;
  m.ctr = ev.cert.issue_counter;
  m.ctr_install = ev.cert.install;
  m.last_active_season = st_.season.number;
  const bool is_host = author == st_.host_identity;
  const bool is_gm = m.role == uint8_t(Role::GM);
  bool applied = false;

  switch (ev.type) {
    case EvType::SetRole: {
      SetRoleP p;
      decode(ev.payload, p);
      PubKey t = resolve(p.target);
      if (is_host && active_member(t) && t != st_.host_identity) {
        st_.members[t].role = p.role;
        applied = true;
      }
      break;
    }
    case EvType::SetSetting: {
      SetSettingP p;
      decode(ev.payload, p);
      if (is_host) {
        st_.settings[p.key] = p.value;
        applied = true;
      }
      break;
    }
    case EvType::Ban: {
      TargetP p;
      decode(ev.payload, p);
      PubKey t = resolve(p.target);
      if (!active_member(t) || t == st_.host_identity || t == author) break;
      if (t == st_.creator && author != st_.creator) break;  // creator protection (5.7)
      bool target_gm = st_.members[t].role == uint8_t(Role::GM);
      if (is_host || (is_gm && !target_gm)) {
        st_.members[t].banned = true;
        st_.members[t].role = uint8_t(Role::Member);
        st_.ever_banned.insert(t);
        st_.backups.erase(std::remove(st_.backups.begin(), st_.backups.end(), t), st_.backups.end());
        applied = true;
      }
      break;
    }
    case EvType::Unban: {
      TargetP p;
      decode(ev.payload, p);
      PubKey t = resolve(p.target);
      auto it = st_.members.find(t);
      if (is_host && it != st_.members.end() && it->second.banned) {
        it->second.banned = false;
        st_.ever_banned.erase(t);
        applied = true;
      }
      break;
    }
    case EvType::Leave: {
      if (!is_host) {
        m.left = true;
        st_.backups.erase(std::remove(st_.backups.begin(), st_.backups.end(), author), st_.backups.end());
        applied = true;
      }
      break;
    }
    case EvType::IdentityRotation: {
      RotationP p;
      decode(ev.payload, p);
      if (st_.members.count(p.new_identity) || st_.rotated.count(p.new_identity)) break;
      MemberInfo moved = m;
      moved.has_ctr = false;  // new identity starts a fresh counter space
      st_.members.erase(author);
      st_.members[p.new_identity] = moved;
      st_.rotated[author] = p.new_identity;
      if (st_.host_identity == author) st_.host_identity = p.new_identity;
      if (st_.creator == author) st_.creator = p.new_identity;
      for (auto& b : st_.backups)
        if (b == author) b = p.new_identity;
      applied = true;
      break;
    }
    case EvType::CreatorTransfer: {
      CreatorTransferP p;
      decode(ev.payload, p);
      if (author == st_.creator && (p.new_creator.is_zero() || active_member(resolve(p.new_creator)))) {
        st_.creator = p.new_creator.is_zero() ? PubKey{} : resolve(p.new_creator);
        applied = true;
      }
      break;
    }
    case EvType::SetBackups: {
      SetBackupsP p;
      decode(ev.payload, p);
      if (!is_host) break;
      std::vector<PubKey> list;
      bool ok = true;
      for (auto& b : p.backups) {
        PubKey r = resolve(b);
        if (!active_member(r) || r == st_.host_identity || std::find(list.begin(), list.end(), r) != list.end()) {
          ok = false;
          break;
        }
        list.push_back(r);
      }
      if (ok) {
        st_.backups = list;
        applied = true;
      }
      break;
    }
    case EvType::Manual: {
      ManualP p;
      decode(ev.payload, p);
      if (is_host || is_gm) {
        if (p.action == uint8_t(ManualAction::SetAutopilot))
          st_.settings[uint32_t(Setting::Autopilot)] = p.value;
        else if (!opt.hypothetical)
          manual_action(p, e);
        applied = true;
      }
      break;
    }
    default:
      break;
  }
  if (applied)
    st_.applied_events++;
  else
    st_.ignored_events++;
}

// ============================================================ independent events
void Fold::apply_independent(const MemberEvent& ev, const Hash32& id, const Entry& e, const ApplyOptions& opt) {
  PubKey author = ev.cert.identity;
  if (st_.rotated.count(author)) {
    if (!ev.has_cosig) {  // single-signed old-key event after rotation: ignored
      st_.ignored_events++;
      return;
    }
    author = resolve(author);
  }
  if (!active_member(author)) {
    st_.ignored_events++;
    return;
  }
  MemberInfo& m = st_.members[author];
  if (!rate_exempt(ev.type) && !rate_ok(m, e.ts, opt)) {
    st_.rate_limited++;
    st_.ignored_events++;
    return;
  }
  m.last_active_season = st_.season.number;
  PubKey co = ev.has_cosig ? resolve(ev.co_cert.identity) : PubKey{};
  Season& s = st_.season;
  auto fit = s.fights.find(ev.slot_id);
  Fight* f = fit == s.fights.end() ? nullptr : &fit->second;
  // Fighters are resolved through identity rotations / re-admits.
  PubKey fa = f ? resolve(f->a) : PubKey{}, fb = f ? resolve(f->b) : PubKey{};
  auto fighter_side = [&](const PubKey& who) -> int { return !f ? -1 : who == fa ? 0 : who == fb ? 1 : -1; };
  auto is_pair = [&](const PubKey& x, const PubKey& y) { return f && ((x == fa && y == fb) || (x == fb && y == fa)); };
  bool applied = false;

  switch (ev.type) {
    case EvType::Result: {
      ResultP r;
      decode(ev.payload, r);
      if (!is_pair(author, co)) break;
      ResultEv re;
      // r.a/r.b are the signing identities in order; map the winner onto the fight's a/b.
      bool flipped = resolve(r.a) != fa;
      re.winner = r.winner == 2 ? 2 : uint8_t(flipped ? 1 - r.winner : r.winner);
      re.method = r.method;
      re.round = r.round;
      re.sa = flipped ? r.score_b : r.score_a;
      re.sb = flipped ? r.score_a : r.score_b;
      re.weight_class = r.weight_class;
      // League split: a result counts only with a known weight class.
      if (setting(st_, Setting::WeightClassSplit, 0) == 1 && r.weight_class == kWeightUnknown) break;
      re.ts = ev.ts;
      re.incl_index = e.index;
      re.incl_ts = e.ts;
      AttemptEvidence& ae = f->attempts[ev.attempt];
      // detect a conflicting outcome (dispute) for this attempt
      for (auto& kv : ae.results) {
        const ResultEv& o = kv.second;
        if ((o.winner != re.winner || o.sa != re.sa || o.sb != re.sb || o.method != re.method ||
             o.weight_class != re.weight_class) &&
            ae.dispute_since == 0)
          ae.dispute_since = e.ts;
      }
      ae.results[id] = re;
      if (st_.members.count(co)) st_.members[co].last_active_season = s.number;
      s.last_result = id;
      applied = true;
      break;
    }
    case EvType::Availability: {
      AvailabilityP p;
      decode(ev.payload, p);
      int side = fighter_side(author);
      if (side < 0 || f->stage != 0 || p.round != f->round) break;
      bool in_time = e.ts < f->deadline;  // included by the host before the round deadline
      bool countersigned = ev.has_cosig && co != author && active_member(co) && ev.co_ts < f->deadline;
      if (in_time || countersigned) f->avail[side] = true;
      applied = true;
      break;
    }
    case EvType::PendingClaim: {
      PendingClaimP p;
      decode(ev.payload, p);
      if (fighter_side(author) < 0 || p.fight != ev.slot_id) break;
      AttemptEvidence& ae = f->attempts[ev.attempt];
      auto it = ae.pendings.find(author);
      if (it == ae.pendings.end() || id < it->second.ev) {
        PendingEv pe;
        pe.ev = id;
        pe.self_refuting = pending_claim_self_refuting(*c_, p, author);
        pe.incl_index = e.index;
        ae.pendings[author] = pe;
      }
      applied = true;
      break;
    }
    case EvType::DisconnectClaim: {
      DisconnectClaimP p;
      decode(ev.payload, p);
      if (fighter_side(author) < 0) break;
      AttemptEvidence& ae = f->attempts[ev.attempt];
      auto it = ae.claims.find(author);
      if (it == ae.claims.end() || id < it->second.ev) {
        ClaimEv ce;
        ce.ev = id;
        ce.claim = p;
        ce.well_formed = disconnect_claim_well_formed(*c_, p, author, f->id, ev.attempt);
        ce.incl_index = e.index;
        ae.claims[author] = ce;
      }
      applied = true;
      break;
    }
    case EvType::DesyncReport: {
      if (!is_pair(author, co)) break;
      AttemptEvidence& ae = f->attempts[ev.attempt];
      if (!ae.desync) {
        ae.desync = true;
        ae.desync_index = e.index;
      }
      applied = true;
      break;
    }
    case EvType::Verdict: {
      VerdictP p;
      decode(ev.payload, p);
      if (!f || fighter_side(author) >= 0) break;
      bool tenure_ok = e.ts >= m.join_ts + kVerifierTenure || author == st_.host_identity;
      if (!tenure_ok) break;
      VerdictEv ve;
      ve.verdict = p.verdict;
      ve.diverged = resolve(p.diverged);
      ve.rec = p.recording_hash;
      ve.incl_index = e.index;
      f->attempts[ev.attempt].verdicts[author] = ve;
      applied = true;
      break;
    }
    case EvType::Redaction: {
      RedactionP p;
      decode(ev.payload, p);
      m.redactions += uint32_t(p.events.size());
      applied = true;
      break;
    }
    case EvType::ContactKey: {
      ContactKeyP p;
      decode(ev.payload, p);
      if (!m.contact_keys.count(p.epoch)) m.contact_keys[p.epoch] = p.key;
      applied = true;
      break;
    }
    case EvType::BackupSeedCommit: {
      SeedCommitP p;
      decode(ev.payload, p);
      if (!m.seed_commits.count(p.season)) m.seed_commits[p.season] = p.commit;
      applied = true;
      break;
    }
    case EvType::News:
      m.news++;
      applied = true;
      break;
    case EvType::RivalResult: {
      // The cosigner is a member of the rival gym (not of this gym).
      RivalResultP p;
      decode(ev.payload, p);
      // ours = the author (our member), theirs = the cosigner (rival member);
      // one result per (rival gym, fight).
      if (!ev.has_cosig || p.ours != ev.cert.identity || p.theirs != ev.co_cert.identity || p.rival_gym == st_.gym)
        break;
      if (!st_.rival_fights.insert({p.rival_gym, p.fight}).second) break;
      RivalStats& rs = st_.rivals[p.rival_gym];
      RivalStats& rc = st_.rival_classes[{p.rival_gym, p.weight_class}];
      if (p.winner == 0) rs.wins++, rc.wins++;
      else if (p.winner == 1) rs.losses++, rc.losses++;
      else rs.draws++, rc.draws++;
      applied = true;
      break;
    }
    default:
      break;
  }
  if (applied)
    st_.applied_events++;
  else
    st_.ignored_events++;
}

// ============================================================ host decisions
void Fold::apply_decision(const Decision& d, const Entry& e, const Hash32& h) {
  (void)h;
  switch (d.type) {
    case DecType::GapSkip: {
      GapSkipD g;
      decode(d.payload, g);
      DeviceState& ds = st_.devices[g.device];
      if (g.seq < ds.next_seq) break;
      if (g.seq == ds.next_seq) {
        auto p = ds.parked.find(g.seq);
        if (p != ds.parked.end()) {
          st_.parked_events.erase(p->second);
          ds.parked.erase(p);
        }
        ds.next_seq++;
        drain(g.device, e, ApplyOptions{});
      } else {
        ds.skips.insert(g.seq);
      }
      break;
    }
    case DecType::Checkpoint:
      break;  // verified before applying the entry
    case DecType::SeedCommit: {
      SeedCommitP p;
      decode(d.payload, p);
      st_.host_commits[{p.season, st_.host_identity}] = p.commit;
      break;
    }
    case DecType::SeasonStart: {
      SeasonStartD p;
      decode(d.payload, p);
      start_season(p, e);
      break;
    }
    case DecType::RegularSeasonClose: {
      CloseD p;
      decode(d.payload, p);
      const Template& t = template_by_id(st_.season.template_id);
      uint64_t reg_end = st_.season.start_ts + uint64_t(t.reg_rounds) * t.reg_round_ms;
      if (st_.season.phase == kRegular && p.season == st_.season.number && e.ts >= reg_end + kGrace + kClosingWait)
        close_season(e);
      break;
    }
    case DecType::DisputeRuling: {
      RulingD r;
      decode(d.payload, r);
      auto it = st_.season.fights.find(r.fight);
      if (it == st_.season.fights.end()) break;
      AttemptEvidence& ae = it->second.attempts[r.attempt];
      ae.ruled = true;
      ae.ruling = r;
      ae.ruling.against = resolve(r.against);
      break;
    }
    case DecType::ReAdmit: {
      ReAdmitD r;
      decode(d.payload, r);
      PubKey o = resolve(r.old_identity);
      if (!st_.members.count(o) || st_.members.count(r.new_identity) || st_.rotated.count(r.new_identity)) break;
      if (o == st_.host_identity) break;
      MemberInfo moved = st_.members[o];
      moved.has_ctr = false;
      moved.banned = false;
      st_.members.erase(o);
      st_.members[r.new_identity] = moved;
      st_.rotated[o] = r.new_identity;
      if (st_.creator == o) st_.creator = r.new_identity;
      for (auto& b : st_.backups)
        if (b == o) b = r.new_identity;
      break;
    }
    case DecType::EpochRotate: {
      EpochD p;
      decode(d.payload, p);
      if (p.epoch == st_.epoch + 1) st_.epoch = p.epoch;
      break;
    }
    case DecType::RevokeInvites:
      st_.invites_revoked_before = e.ts;
      break;
  }
}

// ============================================================ seasons
void Fold::start_season(const SeasonStartD& d, const Entry& e) {
  Season& s = st_.season;
  if (d.season != s.number + 1) return;
  if (s.phase == kRegular || s.phase == kPlayoffs) return;
  uint8_t tid = effective_template();
  const Template& t = template_by_id(tid);
  if (s.phase == kBreak) {
    const Template& pt = template_by_id(s.template_id);
    if (e.ts < s.crown_ts + pt.break_ms) return;
  }
  std::vector<PubKey> roster;
  for (auto& kv : st_.members) {
    const MemberInfo& m = kv.second;
    if (m.banned || m.left) continue;
    if (m.last_active_season + 1 < d.season) continue;  // inactive: missed a season
    roster.push_back(kv.first);
  }
  uint32_t min_members = uint32_t(setting(st_, Setting::MinMembers, t.min_members));
  if (roster.size() < min_members || roster.size() < 2) return;

  // Seed (5.6.2, 5.7 seed continuity).
  Hash32 anchor = s.number == 0 ? st_.genesis_hash : s.last_result;
  Hash32 seed;
  bool from_commit = false;
  if (d.has_reveal) {
    Hash32 expect = seed_commitment(*c_, d.season, st_.host_identity, d.reveal);
    auto it = st_.host_commits.find({d.season, st_.host_identity});
    bool match = it != st_.host_commits.end() && it->second == expect;
    if (!match) {
      auto mi = st_.members.find(st_.host_identity);
      if (mi != st_.members.end()) {
        auto ci = mi->second.seed_commits.find(d.season);
        match = ci != mi->second.seed_commits.end() && ci->second == expect;
      }
    }
    if (match) {
      seed = season_seed(*c_, d.reveal, anchor);
      from_commit = true;
    }
  }
  if (!from_commit) seed = fallback_seed(*c_, st_.last_term_start, s.last_result);

  Hash32 carry_last = s.last_result;
  Season ns;
  ns.number = d.season;
  ns.phase = kRegular;
  ns.template_id = tid;
  ns.start_ts = e.ts;
  ns.seed = seed;
  ns.seed_from_commit = from_commit;
  ns.last_result = carry_last;
  for (auto& id : roster) ns.ratings[id] = st_.members[id].rating;
  // Roster order derived from the seed.
  std::vector<std::pair<Hash32, PubKey>> order;
  for (auto& id : roster) {
    Writer w;
    w.h(seed);
    w.h(id);
    order.push_back({hash_tagged(*c_, "venom.gym.roster.v1", w.data()), id});
  }
  std::sort(order.begin(), order.end());
  for (auto& p : order) ns.roster.push_back(p.second);
  // Circle-method round robin.
  std::vector<PubKey> ring = ns.roster;
  if (ring.size() % 2) ring.push_back(PubKey{});  // bye
  size_t n = ring.size();
  for (uint32_t r = 0; r < t.reg_rounds; ++r) {
    std::vector<PubKey> cur(n);
    uint32_t rot = r % uint32_t(n - 1);
    cur[0] = ring[0];
    for (size_t i = 1; i < n; ++i) cur[i] = ring[1 + (i - 1 + rot) % (n - 1)];
    for (size_t i = 0; i < n / 2; ++i) {
      const PubKey& x = cur[i];
      const PubKey& y = cur[n - 1 - i];
      if (x.is_zero() || y.is_zero()) continue;
      Fight f;
      order_pair(x, y, f.a, f.b);
      f.stage = 0;
      f.round = r;
      f.game = 0;
      f.deadline = e.ts + uint64_t(r + 1) * t.reg_round_ms;
      f.id = fight_id(*c_, st_.gym, ns.number, 0, r, 0, f.a, f.b);
      ns.fights[f.id] = f;
    }
  }
  for (auto& kv : st_.members) kv.second.last_active_season = std::max(kv.second.last_active_season, uint32_t(0));
  st_.season = ns;
}

void Fold::close_season(const Entry& e) {
  Season& s = st_.season;
  evaluate_season(*c_, st_);
  s.close_ts = e.ts;
  s.close_index = e.index;
  s.phase = kPlayoffs;
  evaluate_season(*c_, st_);
  std::vector<Standing> table = standings(st_);
  const Template& t = template_by_id(s.template_id);
  uint32_t need = s.roster.size() < 4 ? uint32_t(s.roster.size() - 1) : 3;
  std::vector<PubKey> qualified, others;
  for (auto& row : table) (row.distinct_opponents >= need ? qualified : others).push_back(row.id);
  std::vector<PubKey> bracket;
  for (auto& q : qualified)
    if (bracket.size() < t.bracket) bracket.push_back(q);
  for (auto& o : others)
    if (bracket.size() < t.bracket) bracket.push_back(o);
  size_t real = bracket.size();
  while (bracket.size() < t.bracket) bracket.push_back(PubKey{});
  if (real < 2) {
    crown(table.empty() ? PubKey{} : table[0].id, e.ts);
    return;
  }
  s.bracket = bracket;
  s.playoff_round = 0;
  s.total_points = setting(st_, Setting::PlayoffFormat, 0) == 1 ? 1 : 0;
  int64_t games = setting(st_, Setting::PlayoffGames, 0);
  s.playoff_games = games > 0 && games <= 15 ? uint32_t(games) : t.best_of;
  make_playoff_round(s.close_ts);
}

void Fold::make_playoff_round(uint64_t base_ts) {
  Season& s = st_.season;
  const Template& t = template_by_id(s.template_id);
  size_t n = s.bracket.size();
  for (size_t i = 0; i < n / 2; ++i) {
    const PubKey& x = s.bracket[i];
    const PubKey& y = s.bracket[n - 1 - i];
    if (x.is_zero() || y.is_zero()) continue;
    for (uint32_t g = 0; g < s.playoff_games; ++g) {
      Fight f;
      order_pair(x, y, f.a, f.b);
      f.stage = 1;
      f.round = s.playoff_round;
      f.game = g;
      f.deadline = base_ts + uint64_t(s.playoff_round + 1) * t.playoff_round_ms;
      f.id = fight_id(*c_, st_.gym, s.number, 1, s.playoff_round, g, f.a, f.b);
      s.fights[f.id] = f;
    }
  }
}

void Fold::resolve_playoff_round(const Entry& e) {
  Season& s = st_.season;
  size_t n = s.bracket.size();
  std::vector<PubKey> winners;
  for (size_t i = 0; i < n / 2; ++i) {
    const PubKey& x = s.bracket[i];  // higher seed
    const PubKey& y = s.bracket[n - 1 - i];
    if (x.is_zero() || y.is_zero()) {
      winners.push_back(x.is_zero() ? y : x);
      continue;
    }
    // Best-of-N: games won. N-game total points: points summed over the games
    // (simulated games score their simulated points, a no-show scores 0).
    // Ties go to the higher seed.
    int64_t wx = 0, wy = 0;
    for (auto& kv : s.fights) {
      const Fight& f = kv.second;
      if (f.stage != 1 || f.round != s.playoff_round) continue;
      if (!((f.a == x && f.b == y) || (f.a == y && f.b == x))) continue;
      if (f.status != kReal && f.status != kSimulated && f.status != kForfeit) continue;
      if (s.total_points) {
        wx += f.a == x ? f.score_a : f.score_b;
        wy += f.a == x ? f.score_b : f.score_a;
        continue;
      }
      if (f.winner == 2) continue;
      const PubKey& w = f.winner == 0 ? f.a : f.b;
      (w == x ? wx : wy)++;
    }
    winners.push_back(wy > wx ? y : x);
  }
  if (winners.size() <= 1) {
    crown(winners.empty() ? PubKey{} : winners[0], e.ts);
    return;
  }
  s.bracket = winners;
  s.playoff_round++;
  make_playoff_round(s.close_ts);
}

void Fold::crown(const PubKey& champ, uint64_t ts) {
  Season& s = st_.season;
  s.champion = champ;
  s.crowned = true;
  s.crown_ts = ts;
  s.phase = kBreak;
  SeasonSummary sum;
  sum.number = s.number;
  sum.champion = champ;
  sum.start_ts = s.start_ts;
  sum.crown_ts = ts;
  // Rating update over all decided fights in deterministic order.
  std::vector<const Fight*> fs;
  for (auto& kv : s.fights) fs.push_back(&kv.second);
  std::sort(fs.begin(), fs.end(), [](const Fight* x, const Fight* y) {
    if (x->stage != y->stage) return x->stage < y->stage;
    if (x->round != y->round) return x->round < y->round;
    if (x->game != y->game) return x->game < y->game;
    return x->id < y->id;
  });
  for (const Fight* f : fs) {
    if (f->status == kReal) sum.real++;
    if (f->status == kSimulated) sum.simulated++;
    if (f->status == kForfeit) sum.forfeits++;
    if (f->status != kReal && f->status != kSimulated && f->status != kForfeit) continue;
    auto ia = st_.members.find(f->a);
    auto ib = st_.members.find(f->b);
    if (ia == st_.members.end() || ib == st_.members.end()) continue;
    elo_update(ia->second.rating, ib->second.rating, f->winner);
  }
  st_.history.push_back(sum);
}

void Fold::time_hooks(const Entry& e, const Hash32& h) {
  Season& s = st_.season;
  for (auto& kv : s.fights) {
    Fight& f = kv.second;
    if (!f.seeded && !f.cancelled && e.ts > f.deadline + kGrace) {
      f.seeded = true;
      f.seed_entry = h;
      f.seed_index = e.index;
    }
    for (auto& ak : f.attempts) {
      AttemptEvidence& ae = ak.second;
      if (ae.dispute_since && !ae.ruled && !ae.auto_ruled && e.ts >= ae.dispute_since + kDisputeAutoRule)
        ae.auto_ruled = true;
    }
  }
  evaluate_season(*c_, st_);
  if (s.phase == kPlayoffs && !s.crowned) {
    bool any = false, all_seeded = true;
    for (auto& kv : s.fights) {
      const Fight& f = kv.second;
      if (f.stage != 1 || f.round != s.playoff_round) continue;
      any = true;
      if (!f.seeded) all_seeded = false;
    }
    if (!any || all_seeded) resolve_playoff_round(e);
  }
}

// ============================================================ evaluation
namespace {
struct Charges {
  std::map<PubKey, uint32_t> count;
  std::map<std::pair<PubKey, PubKey>, uint32_t> level;
  uint32_t threshold = 3;
  // returns true when this charge pushes the member above the threshold
  bool charge(const PubKey& p) { return ++count[p] > threshold; }
};

enum class AttRes { None, Final, Continue, Disputed };

AttRes eval_attempt(const ICrypto& c, const FoldState& st, Fight& f, uint32_t att, const AttemptEvidence& ae,
                    uint64_t cutoff, Charges& ch) {
  auto fin = [&](uint8_t status, uint8_t winner) {
    f.status = status;
    f.winner = winner;
    f.final_attempt = att;
    return AttRes::Final;
  };
  auto forfeit = [&](int loser) {
    f.score_a = loser == 0 ? 0 : kForfeitWinPoints;  // the no-show scores 0
    f.score_b = loser == 0 ? kForfeitWinPoints : 0;
    return fin(kForfeit, uint8_t(loser == 0 ? 1 : 0));
  };
  bool any = false;
  // Verdicts (6.5): two eligible verifiers that match.
  {
    std::map<std::pair<Hash32, PubKey>, std::vector<PubKey>> groups;
    for (auto& kv : ae.verdicts) {
      if (kv.second.incl_index > cutoff || kv.second.verdict != 1) continue;
      groups[{kv.second.rec, kv.second.diverged}].push_back(kv.first);
    }
    for (auto& g : groups) {
      const auto& vs = g.second;
      bool accepted = false;
      for (size_t i = 0; i < vs.size() && !accepted; ++i)
        for (size_t j = i + 1; j < vs.size() && !accepted; ++j) {
          auto mi = st.members.find(vs[i]);
          auto mj = st.members.find(vs[j]);
          if (mi == st.members.end() || mj == st.members.end()) continue;
          bool diff_season = mi->second.join_season != mj->second.join_season;
          bool host = vs[i] == st.host_identity || vs[j] == st.host_identity;
          if (diff_season || host) accepted = true;
        }
      if (accepted) {
        const PubKey& x = g.first.second;
        int side = x == f.a ? 0 : x == f.b ? 1 : -1;
        if (side >= 0) {
          if (ch.charge(x)) return forfeit(side);
          return AttRes::Continue;
        }
      }
    }
  }
  if (ae.desync && ae.desync_index <= cutoff) {
    bool oa = ch.charge(f.a), ob = ch.charge(f.b);
    if (oa && !ob) return forfeit(0);
    if (ob && !oa) return forfeit(1);
    return AttRes::Continue;
  }
  // Two-signed results.
  std::vector<const ResultEv*> rs;
  for (auto& kv : ae.results)
    if (kv.second.incl_index <= cutoff && kv.second.ts <= f.deadline + kGrace) rs.push_back(&kv.second);
  auto same = [](const ResultEv* x, const ResultEv* y) {
    return x->winner == y->winner && x->sa == y->sa && x->sb == y->sb && x->method == y->method &&
           x->weight_class == y->weight_class;  // a class mismatch is a dispute
  };
  bool conflict = false;
  for (size_t i = 1; i < rs.size(); ++i)
    if (!same(rs[0], rs[i])) conflict = true;
  std::vector<DisconnectClaimP> wf;
  std::vector<PubKey> wf_who;
  for (auto& kv : ae.claims) {
    if (kv.second.incl_index > cutoff) continue;
    any = true;
    if (kv.second.well_formed) {
      wf.push_back(kv.second.claim);
      wf_who.push_back(kv.first);
    }
  }
  if (!rs.empty() && !conflict) {
    f.method = rs[0]->method;
    f.score_a = rs[0]->sa;
    f.score_b = rs[0]->sb;
    f.weight_class = rs[0]->weight_class;
    return fin(kReal, rs[0]->winner);
  }
  if (conflict) {
    if (ae.ruled) {
      if (!ae.ruling.against.is_zero()) ch.charge(ae.ruling.against);
      if (ae.ruling.outcome <= 2) {
        for (const ResultEv* x : rs)
          if (x->winner == ae.ruling.outcome) {
            f.score_a = x->sa;
            f.score_b = x->sb;
          }
        return fin(kReal, ae.ruling.outcome);
      }
      return AttRes::Continue;
    }
    if (ae.auto_ruled) {
      if (!wf.empty()) {
        DcOutcome o = evaluate_disconnect(c, wf, wf_who);
        if (o == DcOutcome::ForfeitA || o == DcOutcome::SelfRefutingA) return forfeit(0);
        if (o == DcOutcome::ForfeitB || o == DcOutcome::SelfRefutingB) return forfeit(1);
      }
      return AttRes::Continue;  // default ruling: void, charged to nobody
    }
    return AttRes::Disputed;
  }
  // Pending claims: self-refuting ones forfeit the claimant.
  for (auto& kv : ae.pendings) {
    if (kv.second.incl_index > cutoff) continue;
    if (kv.second.self_refuting) {
      int side = kv.first == f.a ? 0 : 1;
      return forfeit(side);
    }
  }
  // Disconnect claims.
  for (auto& kv : ae.claims) {
    if (kv.second.incl_index > cutoff || kv.second.well_formed) continue;
    ch.charge(kv.first);  // claim without co-signed setup / counterpart chunk: dispute charge
  }
  if (!wf.empty()) {
    DcOutcome o = evaluate_disconnect(c, wf, wf_who);
    switch (o) {
      case DcOutcome::ForfeitA:
      case DcOutcome::SelfRefutingA:
        return forfeit(0);
      case DcOutcome::ForfeitB:
      case DcOutcome::SelfRefutingB:
        return forfeit(1);
      case DcOutcome::VoidChargeA:
        if (ch.charge(f.a)) return forfeit(0);
        return AttRes::Continue;
      case DcOutcome::VoidChargeB:
        if (ch.charge(f.b)) return forfeit(1);
        return AttRes::Continue;
      case DcOutcome::VoidLevelTie: {
        uint32_t n = ++ch.level[{f.a, f.b}];
        if (n >= 3) {
          bool oa = ch.charge(f.a), ob = ch.charge(f.b);
          if (oa && !ob) return forfeit(0);
          if (ob && !oa) return forfeit(1);
        }
        return AttRes::Continue;
      }
      case DcOutcome::Invalid:
        break;
    }
  }
  return any ? AttRes::Continue : AttRes::None;
}
}  // namespace

void evaluate_season(const ICrypto& c, FoldState& st) {
  Season& s = st.season;
  if (s.phase == kNoSeason) return;
  Charges ch;
  ch.threshold = uint32_t(setting(st, Setting::DisconnectThreshold, 3));
  std::vector<Fight*> fs;
  for (auto& kv : s.fights) fs.push_back(&kv.second);
  std::sort(fs.begin(), fs.end(), [](const Fight* x, const Fight* y) {
    if (x->stage != y->stage) return x->stage < y->stage;
    if (x->round != y->round) return x->round < y->round;
    if (x->game != y->game) return x->game < y->game;
    return x->id < y->id;
  });
  bool closed = s.phase == kPlayoffs || s.phase == kBreak;
  for (Fight* f : fs) {
    f->status = kOpen;
    f->winner = 0;
    f->method = 0;
    f->final_attempt = 0;
    f->score_a = f->score_b = 0;
    f->weight_class = kWeightUnknown;
    uint64_t cutoff = kNoCutoff;
    if (f->stage == 0 && closed) cutoff = s.close_index;
    if (f->stage == 1 && f->seeded) cutoff = f->seed_index;
    bool final = false, disputed = false, voided = false;
    for (auto& ak : f->attempts) {
      AttRes r = eval_attempt(c, st, *f, ak.first, ak.second, cutoff, ch);
      if (r == AttRes::Final) {
        final = true;
        break;
      }
      if (r == AttRes::Disputed) {
        disputed = true;
        continue;
      }
      if (r == AttRes::Continue) {
        voided = true;
        continue;
      }
      break;  // None: unresolved at this attempt
    }
    if (final) continue;
    if (f->cancelled) {
      f->status = kCancelled;
      continue;
    }
    if (disputed) {
      f->status = kDisputed;
      continue;
    }
    if (f->seeded) {
      if (f->avail[0] != f->avail[1]) {
        f->status = kForfeit;
        f->winner = f->avail[0] ? 0 : 1;  // the no-show loses and scores 0
        f->score_a = f->avail[0] ? kForfeitWinPoints : 0;
        f->score_b = f->avail[0] ? 0 : kForfeitWinPoints;
      } else {
        SimOutcome so;
        int32_t ra = s.ratings.count(f->a) ? s.ratings[f->a] : kInitialRating;
        int32_t rb = s.ratings.count(f->b) ? s.ratings[f->b] : kInitialRating;
        simulate_fight(c, kSimVersion, fight_sim_seed(c, s.seed, f->id, f->seed_entry), ra, rb, so);
        f->status = kSimulated;
        f->winner = so.winner;
        f->method = so.method;
        f->score_a = so.score_a;
        f->score_b = so.score_b;
      }
      continue;
    }
    f->status = voided ? kVoided : kOpen;
  }
  s.charges = ch.count;
}

static std::vector<Standing> standings_core(const FoldState& st, int wc_filter);
std::vector<Standing> standings(const FoldState& st) { return standings_core(st, -1); }
std::vector<Standing> standings_for_class(const FoldState& st, uint8_t wc) { return standings_core(st, wc); }

static std::vector<Standing> standings_core(const FoldState& st, int wc_filter) {
  const Season& s = st.season;
  std::map<PubKey, Standing> rows;
  std::map<PubKey, std::set<PubKey>> opps, beaten;
  for (auto& id : s.roster) rows[id].id = id;
  for (auto& kv : s.fights) {
    const Fight& f = kv.second;
    if (f.stage != 0) continue;
    if (f.status != kReal && f.status != kSimulated && f.status != kForfeit) continue;
    if (wc_filter >= 0 && f.weight_class != uint8_t(wc_filter)) continue;
    if (!rows.count(f.a) || !rows.count(f.b)) continue;
    opps[f.a].insert(f.b);
    opps[f.b].insert(f.a);
    if (f.winner == 2) {
      rows[f.a].points += 1;
      rows[f.b].points += 1;
      rows[f.a].draws++;
      rows[f.b].draws++;
      continue;
    }
    const PubKey& w = f.winner == 0 ? f.a : f.b;
    const PubKey& l = f.winner == 0 ? f.b : f.a;
    rows[w].points += 2;
    rows[w].wins++;
    rows[l].losses++;
    if (f.status == kReal) beaten[w].insert(l);
  }
  std::vector<Standing> out;
  for (auto& kv : rows) {
    Standing r = kv.second;
    r.distinct_opponents = uint32_t(opps[kv.first].size());
    r.real_beaten_distinct = uint32_t(beaten[kv.first].size());
    out.push_back(r);
  }
  std::sort(out.begin(), out.end(), [](const Standing& x, const Standing& y) {
    if (x.points != y.points) return x.points > y.points;
    if (x.real_beaten_distinct != y.real_beaten_distinct) return x.real_beaten_distinct > y.real_beaten_distinct;
    return x.id < y.id;
  });
  return out;
}

// ============================================================ state hash
namespace {
void ser_member_event_ref(Writer& w, const ICrypto& c, const MemberEvent& e) { w.h(event_id(c, e)); }
}  // namespace

Hash32 state_hash(const ICrypto& c, const FoldState& st) {
  Writer w;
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
  for (auto& kv : st.parked_events) ser_member_event_ref(w, c, kv.second);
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
  for (auto& r : s.roster) w.h(r);
  w.u32(uint32_t(s.fights.size()));
  for (auto& kv : s.fights) {
    const Fight& f = kv.second;
    w.h(f.id);
    w.u8(f.stage);
    w.u32(f.round);
    w.u32(f.game);
    w.h(f.a);
    w.h(f.b);
    w.u64(f.deadline);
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
    w.u32(uint32_t(f.attempts.size()));
    for (auto& ak : f.attempts) {
      const AttemptEvidence& ae = ak.second;
      w.u32(ak.first);
      w.u32(uint32_t(ae.results.size()));
      for (auto& r : ae.results) {
        w.h(r.first);
        w.u64(r.second.incl_index);
      }
      w.u32(uint32_t(ae.claims.size()));
      for (auto& r : ae.claims) {
        w.h(r.first);
        w.h(r.second.ev);
      }
      w.u32(uint32_t(ae.pendings.size()));
      for (auto& r : ae.pendings) {
        w.h(r.first);
        w.h(r.second.ev);
      }
      w.boolean(ae.desync);
      w.u32(uint32_t(ae.verdicts.size()));
      for (auto& r : ae.verdicts) {
        w.h(r.first);
        w.u8(r.second.verdict);
      }
      w.boolean(ae.ruled);
      w.u8(ae.ruling.outcome);
      w.h(ae.ruling.against);
      w.boolean(ae.auto_ruled);
      w.u64(ae.dispute_since);
    }
  }
  w.u32(s.playoff_round);
  w.u8(s.total_points);
  w.u32(s.playoff_games);
  w.u32(uint32_t(s.bracket.size()));
  for (auto& b : s.bracket) w.h(b);
  w.h(s.champion);
  w.boolean(s.crowned);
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
  return hash_tagged(c, "venom.gym.state.v1", w.data());
}

// ============================================================ inclusion order, provisional view
void order_for_inclusion(const ICrypto& c, const FoldState& st, std::vector<MemberEvent>& evs) {
  struct Key {
    int cls;
    uint64_t a;
    PubKey b;
    uint64_t c2;
    Hash32 h;
  };
  std::vector<std::pair<Key, MemberEvent>> v;
  for (auto& e : evs) {
    Key k;
    k.h = event_id(c, e);
    if (is_ordered(e.type)) {
      k.cls = 0;
      k.a = e.cert.issue_counter;
      k.b = e.cert.install;
      k.c2 = e.seq;
    } else {
      k.cls = 1;
      auto it = st.season.fights.find(e.slot_id);
      uint64_t round = ~0ull;
      if (it != st.season.fights.end()) round = (uint64_t(it->second.stage) << 32) | it->second.round;
      k.a = round;
      k.c2 = 0;
    }
    v.push_back({k, e});
  }
  std::sort(v.begin(), v.end(), [](const auto& x, const auto& y) {
    const Key& p = x.first;
    const Key& q = y.first;
    if (p.cls != q.cls) return p.cls < q.cls;
    if (p.a != q.a) return p.a < q.a;
    if (p.b != q.b) return p.b < q.b;
    if (p.c2 != q.c2) return p.c2 < q.c2;
    return p.h < q.h;
  });
  evs.clear();
  for (auto& p : v) evs.push_back(std::move(p.second));
}

FoldState provisional_view(const ICrypto& c, const FoldState& official, const std::vector<MemberEvent>& pending,
                           uint64_t now) {
  if (pending.empty()) return official;
  Fold f(c);
  f.set_state(official);
  Entry hyp;
  hyp.gym = official.gym;
  hyp.term = official.term;
  hyp.index = official.tip_index + 1;
  hyp.ts = now;
  hyp.kind = EntryKind::Normal;
  hyp.events = pending;
  order_for_inclusion(c, official, hyp.events);
  ApplyOptions o;
  o.hypothetical = true;
  f.apply(hyp, Hash32{}, o);
  return f.state();
}

FightView fight_view(const Fight& f, uint64_t now) {
  switch (f.status) {
    case kReal: return FightView::Real;
    case kSimulated: return FightView::Simulated;
    case kForfeit: return FightView::Forfeit;
    case kDisputed: return FightView::Disputed;
    case kVoided:
    case kOpen:
      if (now > f.deadline + kGrace && !f.seeded) return FightView::ToBeSimulated;
      return f.status == kVoided ? FightView::Voided : FightView::Open;
  }
  return FightView::Open;
}

std::map<PubKey, uint64_t> waiting_on(const FoldState& st) {
  std::map<PubKey, uint64_t> out;
  for (auto& kv : st.devices)
    if (!kv.second.parked.empty()) out[kv.first] = kv.second.next_seq;
  return out;
}

}  // namespace venom::gym
