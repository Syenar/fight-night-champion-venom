#include "gymlib/policy.h"

#include <algorithm>

#include "gymlib/forkchoice.h"
#include "gymlib/validate.h"

namespace venom::gym {

namespace {
PubKey resolve_id(const FoldState& s, PubKey id) {
  for (int i = 0; i < 64; ++i) {
    auto it = s.rotated.find(id);
    if (it == s.rotated.end()) return id;
    id = it->second;
  }
  return id;
}
bool active(const FoldState& s, const PubKey& id) {
  auto it = s.members.find(id);
  return it != s.members.end() && !it->second.banned && !it->second.left;
}
bool join_admissible(const ICrypto& c, const FoldState& s, const MemberEvent& ev) {
  if (ev.type != EvType::Join) return false;
  JoinP j;
  if (!decode(ev.payload, j)) return false;
  PubKey inviter = resolve_id(s, j.invite.inviter);
  bool ok = inviter == s.host_identity || inviter == s.creator ||
            (active(s, inviter) && s.members.at(inviter).role == uint8_t(Role::GM));
  return ok && j.invite.created >= s.invites_revoked_before;
}
int64_t setting(const FoldState& st, Setting k, int64_t def) {
  auto it = st.settings.find(uint32_t(k));
  return it == st.settings.end() ? def : it->second;
}
}  // namespace

// ============================================================ pending store
PendingStore::Admit PendingStore::admit(const ICrypto& c, const FoldState& latest, const MemberEvent& ev,
                                        const Hash32& id, uint64_t local_now) {
  if (items_.count(id)) return Admit::Duplicate;
  if (latest.included.count(id)) return Admit::AlreadyIncluded;
  PubKey author = ev.cert.identity;
  bool rotated_ok = latest.rotated.count(author) && ev.has_cosig;
  if (rotated_ok) author = resolve_id(latest, author);
  if (ev.type == EvType::Join) {
    if (!join_admissible(c, latest, ev)) return Admit::NotMember;
    JoinP j;
    decode(ev.payload, j);
    Hash32 ih = invite_hash(c, j.invite);
    if (invite_joins_[ih] >= kJoinsPerInvite) return Admit::OverCap;
    invite_joins_[ih]++;
  } else {
    if (latest.rotated.count(ev.cert.identity) && !rotated_ok) return Admit::NotMember;
    if (!active(latest, author)) return Admit::NotMember;
  }
  // Schedule-bounded fight events (for a scheduled fight) are bounded by the
  // schedule, not by the daily cap, so a flood by the same author can never
  // push out a result: at most 2 per (author, type, fight, attempt).
  bool schedule_bounded = (ev.type == EvType::Result || ev.type == EvType::Availability ||
                           ev.type == EvType::DisconnectClaim || ev.type == EvType::DesyncReport ||
                           ev.type == EvType::Verdict) &&
                          latest.season.fights.count(ev.slot_id) > 0;
  if (schedule_bounded) {
    Writer kw;
    kw.h(author);
    kw.u8(uint8_t(ev.type));
    kw.h(ev.slot_id);
    kw.u32(ev.attempt);
    Hash32 sk = c.hash(kw.data());
    if (per_slot_[sk] >= 2) return Admit::OverCap;
    per_slot_[sk]++;
  } else {
    auto key = std::make_pair(author, local_now / kDay);
    if (per_author_day_[key] >= kPendingCapPerDay) return Admit::OverCap;  // drop the newest; sender retries
    per_author_day_[key]++;
  }
  items_[id] = ev;
  max_seen_ = std::max(max_seen_, items_.size());
  return Admit::Stored;
}

void PendingStore::prune_included(const FoldState& official) {
  for (auto it = items_.begin(); it != items_.end();) {
    if (official.included.count(it->first))
      it = items_.erase(it);
    else
      ++it;
  }
}

std::vector<MemberEvent> PendingStore::all() const {
  std::vector<MemberEvent> v;
  for (auto& kv : items_) v.push_back(kv.second);
  return v;
}

// ============================================================ gaps
std::set<MissingSeq> missing_ordered(const FoldState& st, const std::vector<MemberEvent>& extra) {
  std::map<PubKey, std::set<uint64_t>> have;
  std::map<PubKey, uint64_t> next;
  std::map<PubKey, std::set<uint64_t>> skips;
  for (auto& kv : st.devices) {
    next[kv.first] = kv.second.next_seq;
    for (auto& p : kv.second.parked) have[kv.first].insert(p.first);
    skips[kv.first] = kv.second.skips;
  }
  for (auto& e : extra) {
    if (!is_ordered(e.type)) continue;
    have[e.cert.device].insert(e.seq);
    if (!next.count(e.cert.device)) next[e.cert.device] = 0;
  }
  std::set<MissingSeq> out;
  for (auto& kv : have) {
    if (kv.second.empty()) continue;
    uint64_t n = next[kv.first];
    uint64_t top = *kv.second.rbegin();
    for (uint64_t s = n; s < top; ++s)
      if (!kv.second.count(s) && !skips[kv.first].count(s)) out.insert({kv.first, s});
  }
  return out;
}

// ============================================================ autopilot helpers
uint64_t regular_season_end(const FoldState& st) {
  const Template& t = template_by_id(st.season.template_id);
  return st.season.start_ts + uint64_t(t.reg_rounds) * t.reg_round_ms;
}

bool season_start_allowed(const FoldState& st, uint64_t now) {
  const Season& s = st.season;
  if (s.phase == kRegular || s.phase == kPlayoffs) return false;
  if (s.phase == kBreak && now < s.crown_ts + template_by_id(s.template_id).break_ms) return false;
  uint8_t tid = uint8_t(setting(st, Setting::Template, st.template_id));
  const Template& t = template_by_id(tid);
  uint32_t need = uint32_t(setting(st, Setting::MinMembers, t.min_members));
  uint32_t n = 0;
  for (auto& kv : st.members)
    if (!kv.second.banned && !kv.second.left && kv.second.last_active_season + 1 >= s.number + 1) n++;
  return n >= need && n >= 2;
}

bool heartbeat_due(const FoldState& official, uint64_t now) { return now >= official.tip_ts + 23 * kHour; }

bool seeding_due(const FoldState& official, uint64_t now) {
  for (auto& kv : official.season.fights)
    if (!kv.second.seeded && now > kv.second.deadline + kGrace) return true;
  return false;
}

// ============================================================ host batch
HostBatch build_host_batch(const ICrypto& c, const FoldState& st, const std::vector<MemberEvent>& candidates,
                           const HostContext& ctx) {
  HostBatch b;
  std::vector<MemberEvent> evs;
  std::set<Hash32> seen;
  for (auto& e : candidates) {
    Hash32 id = event_id(c, e);
    if (st.included.count(id) || seen.count(id)) continue;
    seen.insert(id);
    evs.push_back(e);
  }
  order_for_inclusion(c, st, evs);
  std::map<PubKey, std::pair<uint32_t, uint64_t>> tokens;  // author -> (tokens, day)
  std::set<MissingSeq> skip_now;
  for (auto& e : evs) {
    if (b.events.size() >= ctx.max_events) break;
    PubKey author = e.cert.identity;
    bool old_key = st.rotated.count(author) > 0;
    if (old_key && e.has_cosig && !is_ordered(e.type)) author = resolve_id(st, author);
    if (is_ordered(e.type)) {
      auto ds = st.devices.find(e.cert.device);
      uint64_t next = ds == st.devices.end() ? 0 : ds->second.next_seq;
      if (e.seq < next) continue;  // stale
      bool may_include = !old_key && (e.type == EvType::Join || active(st, author));
      if (e.type == EvType::Join && st.ever_banned.count(author)) may_include = false;
      if (may_include) {  // events the fold would ignore are not included (5.2)
        bool is_host = author == st.host_identity;
        bool is_gm = active(st, author) && st.members.at(author).role == uint8_t(Role::GM);
        switch (e.type) {
          case EvType::SetRole:
          case EvType::SetSetting:
          case EvType::SetBackups:
          case EvType::Unban:
            may_include = is_host;
            break;
          case EvType::Ban:
          case EvType::Manual:
            may_include = is_host || is_gm;
            break;
          case EvType::CreatorTransfer:
            may_include = author == st.creator;
            break;
          case EvType::Leave:
            may_include = !is_host;
            break;
          default:
            break;
        }
      }
      if (!may_include) {  // held but not includable: immediate gap-skip
        skip_now.insert({e.cert.device, e.seq});
        continue;
      }
      b.events.push_back(e);
      continue;
    }
    if ((old_key && !e.has_cosig) || !active(st, author)) continue;
    if (!rate_exempt(e.type)) {
      auto it = st.members.find(author);
      if (!tokens.count(author)) tokens[author] = {it->second.rate_tokens, it->second.rate_day};
      auto& tk = tokens[author];
      uint64_t day = ctx.now / kDay;
      if (day > tk.second) {
        uint64_t t = tk.first + (day - tk.second) * kRatePerDay;
        tk.first = uint32_t(t > kRateCap ? kRateCap : t);
        tk.second = day;
      }
      if (tk.first == 0) {
        b.dropped_rate++;
        continue;  // over the limit: not included
      }
      tk.first--;
    }
    b.events.push_back(e);
  }

  // Autopilot (5.6).
  const Season& s = st.season;
  bool autopilot = setting(st, Setting::Autopilot, 1) != 0;
  if (autopilot && season_start_allowed(st, ctx.now)) {
    SeasonStartD d;
    d.season = s.number + 1;
    d.has_reveal = ctx.has_reveal ? 1 : 0;
    d.reveal = ctx.reveal;
    b.decisions.push_back({DecType::SeasonStart, encode(d)});
  }
  if (ctx.want_commit) {
    SeedCommitP p;
    p.season = ctx.next_commit_season;
    p.commit = ctx.next_commit;
    b.decisions.push_back({DecType::SeedCommit, encode(p)});
  }
  bool close = autopilot && s.phase == kRegular && ctx.synced_all_reachable &&
               ctx.now >= regular_season_end(st) + kGrace + kClosingWait;
  // Gap-skips: immediate ones, missing ones after 48 h host-online time, all before closing.
  std::set<MissingSeq> missing = missing_ordered(st, b.events);
  for (auto& m : missing) {
    auto it = ctx.missing_online_ms.find(m);
    uint64_t online = it == ctx.missing_online_ms.end() ? 0 : it->second;
    if (close || online >= kGapSkipHostOnline) skip_now.insert(m);
  }
  for (auto& m : skip_now) {
    GapSkipD g;
    g.device = m.device;
    g.seq = m.seq;
    b.decisions.push_back({DecType::GapSkip, encode(g)});
    b.gap_skips++;
  }
  if (close) {
    CloseD d;
    d.season = s.number;
    b.decisions.push_back({DecType::RegularSeasonClose, encode(d)});
    b.closing = true;
  }
  // Checkpoint once per round boundary.
  if (s.phase == kRegular || s.phase == kPlayoffs) {
    bool boundary = false;
    for (auto& kv : s.fights)
      if (kv.second.deadline > ctx.last_checkpoint_ts && kv.second.deadline <= ctx.now) boundary = true;
    if (boundary) {
      CheckpointD cp;
      cp.state_hash = state_hash(c, st);
      b.decisions.insert(b.decisions.begin(), Decision{DecType::Checkpoint, encode(cp)});
    }
  }
  return b;
}

// ============================================================ re-found
std::vector<PubKey> refound_electorate(const FoldState& src, uint64_t now) {
  std::vector<PubKey> out;
  uint64_t period = takeover_period(src);
  uint32_t season = src.season.number;
  for (auto& kv : src.members) {
    const MemberInfo& m = kv.second;
    if (m.banned || m.left || kv.first == src.creator) continue;
    if (now < m.join_ts + period + 7 * kDay) continue;
    if (m.last_active_season + 1 < season) continue;
    out.push_back(kv.first);
  }
  return out;
}

static bool refound_core(const ICrypto& c, const FoldState& src, const Hash32& src_entry,
                         const std::vector<std::pair<DeviceCert, Sig>>& sigs, uint64_t now, PubKey& host,
                         std::vector<PubKey>& backups) {
  std::vector<PubKey> elect = refound_electorate(src, now);
  std::set<PubKey> eset(elect.begin(), elect.end());
  std::vector<std::pair<uint64_t, PubKey>> signers;
  std::set<PubKey> seen;
  for (auto& s : sigs) {
    const PubKey& id = s.first.identity;
    if (!eset.count(id) || seen.count(id)) continue;
    seen.insert(id);
    signers.push_back({src.members.at(id).join_ts, id});
  }
  if (signers.empty() || signers.size() * 2 <= elect.size()) return false;  // majority
  std::sort(signers.begin(), signers.end());
  host = signers[0].second;
  backups.clear();
  for (size_t i = 1; i < signers.size(); ++i) backups.push_back(signers[i].second);
  for (auto& s : sigs) {
    if (!seen.count(s.first.identity)) continue;
    if (!verify_device_cert(c, s.first)) return false;
    if (!c.verify(s.first.device, refound_message(c, src.gym, src_entry, host), s.second)) return false;
  }
  return true;
}

bool build_refound_genesis(ICrypto& c, const FoldState& src, const Hash32& src_entry,
                           const std::vector<RefoundSigner>& signers, const SecretKey& host_install_sk,
                           const InstallCert& host_install_cert, uint64_t now, Entry& out) {
  // Determine the new host first (most senior eligible signer), then collect signatures over it.
  std::vector<PubKey> elect = refound_electorate(src, now);
  std::set<PubKey> eset(elect.begin(), elect.end());
  PubKey host;
  uint64_t best = ~0ull;
  for (auto& s : signers) {
    if (!eset.count(s.cert.identity)) continue;
    uint64_t j = src.members.at(s.cert.identity).join_ts;
    if (j < best || (j == best && s.cert.identity < host)) {
      best = j;
      host = s.cert.identity;
    }
  }
  if (host.is_zero() || host_install_cert.identity != host) return false;
  GenesisP gp;
  gp.is_refound = 1;
  gp.source_gym = src.gym;
  gp.source_entry = src_entry;
  gp.creator = host;
  gp.template_id = src.template_id;
  gp.contact_mode = src.contact_mode;
  std::vector<std::pair<DeviceCert, Sig>> sigs;
  for (auto& s : signers) {
    Sig sg;
    c.sign(s.device_sk, refound_message(c, src.gym, src_entry, host), sg);
    sigs.push_back({s.cert, sg});
    gp.sigs.push_back({s.cert, sg});
  }
  PubKey h2;
  if (!refound_core(c, src, src_entry, sigs, now, h2, gp.backups) || h2 != host) return false;
  for (auto& kv : src.members) {
    if (kv.second.banned || kv.second.left || kv.first == src.creator) continue;
    RefoundMember m;
    m.identity = kv.first;
    m.role = kv.second.role;
    m.join_ts = kv.second.join_ts;
    m.rating = kv.second.rating;
    gp.members.push_back(m);
  }
  out = Entry{};
  out.term = 1;
  out.index = 0;
  out.ts = now;
  out.kind = EntryKind::Genesis;
  out.kind_payload = encode(gp);
  out.signer = host_install_cert;
  c.sign(host_install_sk, entry_hash(c, out), out.sig);
  return true;
}

bool verify_refound(const ICrypto& c, const Entry& g, const FoldState& src, uint64_t now) {
  GenesisP gp;
  if (g.kind != EntryKind::Genesis || !decode(g.kind_payload, gp) || !gp.is_refound) return false;
  if (gp.source_gym != src.gym) return false;
  std::vector<std::pair<DeviceCert, Sig>> sigs;
  for (auto& s : gp.sigs) sigs.push_back({s.cert, s.sig});
  PubKey host;
  std::vector<PubKey> backups;
  if (!refound_core(c, src, gp.source_entry, sigs, now, host, backups)) return false;
  if (host != gp.creator || host != g.signer.identity || backups != gp.backups) return false;
  // Imported members must match the source state minus the old creator.
  size_t n = 0;
  for (auto& kv : src.members)
    if (!kv.second.banned && !kv.second.left && kv.first != src.creator) n++;
  if (gp.members.size() != n) return false;
  for (auto& m : gp.members) {
    auto it = src.members.find(m.identity);
    if (it == src.members.end() || it->second.role != m.role || it->second.rating != m.rating) return false;
  }
  return true;
}

}  // namespace venom::gym
