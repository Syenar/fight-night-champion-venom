// Canonical encodings and domain-separated hashes for the gym data model.
#include "gymlib/model.h"

namespace venom::gym {

bool is_known_type(uint8_t t) { return (t >= 1 && t <= 11) || (t >= 32 && t <= 41); }

bool requires_cosig(EvType t) {
  return t == EvType::Result || t == EvType::DesyncReport || t == EvType::RivalResult;
}

bool rate_exempt(EvType t) {
  switch (t) {
    case EvType::Result:
    case EvType::Availability:
    case EvType::DisconnectClaim:
    case EvType::Verdict:
    case EvType::DesyncReport:
    case EvType::RivalResult:
      return true;
    default:
      return is_ordered(t);  // governance events
  }
}

// ---------------------------------------------------------------- certs
static void enc_install_core(Writer& w, const InstallCert& c) {
  w.h(c.identity);
  w.h(c.install);
  w.u8(c.slot);
  w.u64(c.issued_ms);
}
void enc(Writer& w, const InstallCert& c) {
  enc_install_core(w, c);
  w.sig(c.sig);
}
bool dec(Reader& r, InstallCert& c) {
  c.identity = r.h();
  c.install = r.h();
  c.slot = r.u8();
  c.issued_ms = r.u64();
  c.sig = r.sig();
  return r.ok() && c.slot < 4;
}
static void enc_device_core(Writer& w, const DeviceCert& c) {
  w.h(c.identity);
  w.h(c.device);
  w.h(c.install);
  w.u64(c.issue_counter);
  w.u8(c.slot);
}
void enc(Writer& w, const DeviceCert& c) {
  enc_device_core(w, c);
  w.sig(c.sig);
}
bool dec(Reader& r, DeviceCert& c) {
  c.identity = r.h();
  c.device = r.h();
  c.install = r.h();
  c.issue_counter = r.u64();
  c.slot = r.u8();
  c.sig = r.sig();
  return r.ok() && c.slot < 4;
}

// ---------------------------------------------------------------- chunk/setup/invite
static void enc_chunk_core(Writer& w, const Chunk& c) {
  w.h(c.fight);
  w.u32(c.attempt);
  enc(w, c.cert);
  w.u32(c.index);
  w.u32(c.frame_last);
  w.u32(c.ack_frame);
  w.h(c.ack_chunk);
  w.h(c.prev);
  w.u8(c.round);
  w.u16(c.score[0]);
  w.u16(c.score[1]);
  w.u8(c.kd[0]);
  w.u8(c.kd[1]);
  w.u8(c.final_state);
}
void enc(Writer& w, const Chunk& c) {
  enc_chunk_core(w, c);
  w.sig(c.sig);
}
bool dec(Reader& r, Chunk& c) {
  c.fight = r.h();
  c.attempt = r.u32();
  dec(r, c.cert);
  c.index = r.u32();
  c.frame_last = r.u32();
  c.ack_frame = r.u32();
  c.ack_chunk = r.h();
  c.prev = r.h();
  c.round = r.u8();
  c.score[0] = r.u16();
  c.score[1] = r.u16();
  c.kd[0] = r.u8();
  c.kd[1] = r.u8();
  c.final_state = r.u8();
  c.sig = r.sig();
  return r.ok() && c.final_state <= 3;
}
static void enc_setup_core(Writer& w, const Setup& s) {
  w.h(s.fight);
  w.u32(s.attempt);
  w.h(s.a);
  w.h(s.b);
  w.h(s.sim_identity);
  w.u16(s.input_delay);
  w.u16(s.chunk_frames);
  w.u8(s.weight_class);
  enc(w, s.cert_a);
  enc(w, s.cert_b);
}
void enc(Writer& w, const Setup& s) {
  enc_setup_core(w, s);
  w.sig(s.sig_a);
  w.sig(s.sig_b);
}
bool dec(Reader& r, Setup& s) {
  s.fight = r.h();
  s.attempt = r.u32();
  s.a = r.h();
  s.b = r.h();
  s.sim_identity = r.h();
  s.input_delay = r.u16();
  s.chunk_frames = r.u16();
  s.weight_class = r.u8();
  dec(r, s.cert_a);
  dec(r, s.cert_b);
  s.sig_a = r.sig();
  s.sig_b = r.sig();
  return r.ok() && weight_class_valid(s.weight_class);
}
static void enc_invite_core(Writer& w, const Invite& i) {
  w.h(i.gym);
  w.h(i.inviter);
  w.h(i.handle_commit);
  w.u64(i.created);
  w.u64(i.expires);
  w.u8(i.is_public);
  enc(w, i.cert);
}
void enc(Writer& w, const Invite& i) {
  enc_invite_core(w, i);
  w.sig(i.sig);
}
bool dec(Reader& r, Invite& i) {
  i.gym = r.h();
  i.inviter = r.h();
  i.handle_commit = r.h();
  i.created = r.u64();
  i.expires = r.u64();
  i.is_public = r.u8();
  dec(r, i.cert);
  i.sig = r.sig();
  return r.ok() && i.is_public <= 1;
}

// ---------------------------------------------------------------- payload helpers
template <class F>
static Bytes build(F f) {
  Writer w;
  f(w);
  return w.take();
}
template <class F>
static bool parse(const Bytes& b, F f) {
  Reader r(b);
  f(r);
  return r.finish();
}
static void enc_hashes(Writer& w, const std::vector<Hash32>& v) {
  w.u32(uint32_t(v.size()));
  for (auto& h : v) w.h(h);
}
static void dec_hashes(Reader& r, std::vector<Hash32>& v) {
  uint32_t n = r.count(kMaxListLen);
  v.clear();
  for (uint32_t i = 0; i < n && r.ok(); ++i) v.push_back(r.h());
}

Bytes encode(const ResultP& v) {
  return build([&](Writer& w) {
    w.h(v.fight);
    w.u32(v.attempt);
    w.h(v.a);
    w.h(v.b);
    w.u8(v.winner);
    w.u8(v.method);
    w.u8(v.round);
    w.u16(v.score_a);
    w.u16(v.score_b);
    w.h(v.setup_hash);
    w.h(v.sim_identity);
    w.h(v.recording_hash);
    w.u8(v.weight_class);
  });
}
bool decode(const Bytes& b, ResultP& v) {
  bool ok = parse(b, [&](Reader& r) {
    v.fight = r.h();
    v.attempt = r.u32();
    v.a = r.h();
    v.b = r.h();
    v.winner = r.u8();
    v.method = r.u8();
    v.round = r.u8();
    v.score_a = r.u16();
    v.score_b = r.u16();
    v.setup_hash = r.h();
    v.sim_identity = r.h();
    v.recording_hash = r.h();
    v.weight_class = r.u8();
  });
  return ok && v.winner <= 2 && v.a < v.b && weight_class_valid(v.weight_class);
}
Bytes encode(const AvailabilityP& v) {
  return build([&](Writer& w) {
    w.h(v.fight);
    w.u32(v.round);
    w.u64(v.offered);
  });
}
bool decode(const Bytes& b, AvailabilityP& v) {
  return parse(b, [&](Reader& r) {
    v.fight = r.h();
    v.round = r.u32();
    v.offered = r.u64();
  });
}
Bytes encode(const PendingClaimP& v) {
  return build([&](Writer& w) {
    w.h(v.fight);
    w.u32(v.attempt);
    w.h(v.a);
    w.h(v.b);
    w.u8(v.claimed_winner);
    enc(w, v.own_final);
  });
}
bool decode(const Bytes& b, PendingClaimP& v) {
  bool ok = parse(b, [&](Reader& r) {
    v.fight = r.h();
    v.attempt = r.u32();
    v.a = r.h();
    v.b = r.h();
    v.claimed_winner = r.u8();
    dec(r, v.own_final);
  });
  return ok && v.claimed_winner <= 2;
}
Bytes encode(const DisconnectClaimP& v) {
  return build([&](Writer& w) {
    enc(w, v.setup);
    enc(w, v.counterpart_last);
    enc(w, v.own_last);
  });
}
bool decode(const Bytes& b, DisconnectClaimP& v) {
  return parse(b, [&](Reader& r) {
    dec(r, v.setup);
    dec(r, v.counterpart_last);
    dec(r, v.own_last);
  });
}
Bytes encode(const DesyncP& v) {
  return build([&](Writer& w) {
    w.h(v.fight);
    w.u32(v.attempt);
    w.u32(v.frame);
  });
}
bool decode(const Bytes& b, DesyncP& v) {
  return parse(b, [&](Reader& r) {
    v.fight = r.h();
    v.attempt = r.u32();
    v.frame = r.u32();
  });
}
Bytes encode(const VerdictP& v) {
  return build([&](Writer& w) {
    w.h(v.fight);
    w.u32(v.attempt);
    w.h(v.recording_hash);
    w.u8(v.verdict);
    w.h(v.diverged);
  });
}
bool decode(const Bytes& b, VerdictP& v) {
  bool ok = parse(b, [&](Reader& r) {
    v.fight = r.h();
    v.attempt = r.u32();
    v.recording_hash = r.h();
    v.verdict = r.u8();
    v.diverged = r.h();
  });
  return ok && v.verdict <= 1;
}
Bytes encode(const RedactionP& v) {
  return build([&](Writer& w) { enc_hashes(w, v.events); });
}
bool decode(const Bytes& b, RedactionP& v) {
  return parse(b, [&](Reader& r) { dec_hashes(r, v.events); });
}
Bytes encode(const ContactKeyP& v) {
  return build([&](Writer& w) {
    w.u64(v.epoch);
    w.h(v.key);
  });
}
bool decode(const Bytes& b, ContactKeyP& v) {
  return parse(b, [&](Reader& r) {
    v.epoch = r.u64();
    v.key = r.h();
  });
}
Bytes encode(const SeedCommitP& v) {
  return build([&](Writer& w) {
    w.u32(v.season);
    w.h(v.commit);
  });
}
bool decode(const Bytes& b, SeedCommitP& v) {
  return parse(b, [&](Reader& r) {
    v.season = r.u32();
    v.commit = r.h();
  });
}
Bytes encode(const NewsP& v) {
  return build([&](Writer& w) { w.u32(v.nonce); });
}
bool decode(const Bytes& b, NewsP& v) {
  return parse(b, [&](Reader& r) { v.nonce = r.u32(); });
}
Bytes encode(const RivalResultP& v) {
  return build([&](Writer& w) {
    w.h(v.rival_gym);
    w.h(v.fight);
    w.h(v.ours);
    w.h(v.theirs);
    w.u8(v.winner);
    w.u8(v.weight_class);
  });
}
bool decode(const Bytes& b, RivalResultP& v) {
  bool ok = parse(b, [&](Reader& r) {
    v.rival_gym = r.h();
    v.fight = r.h();
    v.ours = r.h();
    v.theirs = r.h();
    v.winner = r.u8();
    v.weight_class = r.u8();
  });
  return ok && v.winner <= 2 && weight_class_valid(v.weight_class);
}
Bytes encode(const JoinP& v) {
  return build([&](Writer& w) { enc(w, v.invite); });
}
bool decode(const Bytes& b, JoinP& v) {
  return parse(b, [&](Reader& r) { dec(r, v.invite); });
}
Bytes encode(const SetRoleP& v) {
  return build([&](Writer& w) {
    w.h(v.target);
    w.u8(v.role);
  });
}
bool decode(const Bytes& b, SetRoleP& v) {
  bool ok = parse(b, [&](Reader& r) {
    v.target = r.h();
    v.role = r.u8();
  });
  return ok && v.role <= 1;
}
Bytes encode(const SetSettingP& v) {
  return build([&](Writer& w) {
    w.u32(v.key);
    w.i64(v.value);
  });
}
bool decode(const Bytes& b, SetSettingP& v) {
  return parse(b, [&](Reader& r) {
    v.key = r.u32();
    v.value = r.i64();
  });
}
Bytes encode(const TargetP& v) {
  return build([&](Writer& w) { w.h(v.target); });
}
bool decode(const Bytes& b, TargetP& v) {
  return parse(b, [&](Reader& r) { v.target = r.h(); });
}
Bytes encode(const RotationP& v) {
  return build([&](Writer& w) {
    w.h(v.new_identity);
    w.sig(v.new_sig);
  });
}
bool decode(const Bytes& b, RotationP& v) {
  return parse(b, [&](Reader& r) {
    v.new_identity = r.h();
    v.new_sig = r.sig();
  });
}
Bytes encode(const CreatorTransferP& v) {
  return build([&](Writer& w) { w.h(v.new_creator); });
}
bool decode(const Bytes& b, CreatorTransferP& v) {
  return parse(b, [&](Reader& r) { v.new_creator = r.h(); });
}
Bytes encode(const SetBackupsP& v) {
  return build([&](Writer& w) { enc_hashes(w, v.backups); });
}
bool decode(const Bytes& b, SetBackupsP& v) {
  return parse(b, [&](Reader& r) { dec_hashes(r, v.backups); });
}
Bytes encode(const ManualP& v) {
  return build([&](Writer& w) {
    w.u8(v.action);
    w.i64(v.value);
  });
}
bool decode(const Bytes& b, ManualP& v) {
  return parse(b, [&](Reader& r) {
    v.action = r.u8();
    v.value = r.i64();
  });
}
Bytes encode(const GapSkipD& v) {
  return build([&](Writer& w) {
    w.h(v.device);
    w.u64(v.seq);
  });
}
bool decode(const Bytes& b, GapSkipD& v) {
  return parse(b, [&](Reader& r) {
    v.device = r.h();
    v.seq = r.u64();
  });
}
Bytes encode(const CheckpointD& v) {
  return build([&](Writer& w) { w.h(v.state_hash); });
}
bool decode(const Bytes& b, CheckpointD& v) {
  return parse(b, [&](Reader& r) { v.state_hash = r.h(); });
}
Bytes encode(const SeasonStartD& v) {
  return build([&](Writer& w) {
    w.u32(v.season);
    w.u8(v.has_reveal);
    w.h(v.reveal);
  });
}
bool decode(const Bytes& b, SeasonStartD& v) {
  return parse(b, [&](Reader& r) {
    v.season = r.u32();
    v.has_reveal = r.u8();
    v.reveal = r.h();
  });
}
Bytes encode(const CloseD& v) {
  return build([&](Writer& w) { w.u32(v.season); });
}
bool decode(const Bytes& b, CloseD& v) {
  return parse(b, [&](Reader& r) { v.season = r.u32(); });
}
Bytes encode(const RulingD& v) {
  return build([&](Writer& w) {
    w.h(v.fight);
    w.u32(v.attempt);
    w.u8(v.outcome);
    w.h(v.against);
  });
}
bool decode(const Bytes& b, RulingD& v) {
  bool ok = parse(b, [&](Reader& r) {
    v.fight = r.h();
    v.attempt = r.u32();
    v.outcome = r.u8();
    v.against = r.h();
  });
  return ok && v.outcome <= 3;
}
Bytes encode(const ReAdmitD& v) {
  return build([&](Writer& w) {
    w.h(v.old_identity);
    w.h(v.new_identity);
  });
}
bool decode(const Bytes& b, ReAdmitD& v) {
  return parse(b, [&](Reader& r) {
    v.old_identity = r.h();
    v.new_identity = r.h();
  });
}
Bytes encode(const EpochD& v) {
  return build([&](Writer& w) { w.u64(v.epoch); });
}
bool decode(const Bytes& b, EpochD& v) {
  return parse(b, [&](Reader& r) { v.epoch = r.u64(); });
}
Bytes encode(const GenesisP& v) {
  return build([&](Writer& w) {
    w.h(v.creator);
    w.u8(v.template_id);
    w.h(v.seed_commit);
    w.u32(v.nonce);
    w.u8(v.is_refound);
    w.h(v.source_gym);
    w.h(v.source_entry);
    w.u32(uint32_t(v.members.size()));
    for (auto& m : v.members) {
      w.h(m.identity);
      w.u8(m.role);
      w.u64(m.join_ts);
      w.i64(m.rating);
    }
    enc_hashes(w, v.backups);
    w.u32(uint32_t(v.sigs.size()));
    for (auto& s : v.sigs) {
      enc(w, s.cert);
      w.sig(s.sig);
    }
    w.u8(v.contact_mode);
  });
}
bool decode(const Bytes& b, GenesisP& v) {
  return parse(b, [&](Reader& r) {
    v.creator = r.h();
    v.template_id = r.u8();
    v.seed_commit = r.h();
    v.nonce = r.u32();
    v.is_refound = r.u8();
    v.source_gym = r.h();
    v.source_entry = r.h();
    uint32_t n = r.count(kMaxListLen);
    v.members.clear();
    for (uint32_t i = 0; i < n && r.ok(); ++i) {
      RefoundMember m;
      m.identity = r.h();
      m.role = r.u8();
      m.join_ts = r.u64();
      m.rating = int32_t(r.i64());
      v.members.push_back(m);
    }
    dec_hashes(r, v.backups);
    n = r.count(kMaxListLen);
    v.sigs.clear();
    for (uint32_t i = 0; i < n && r.ok(); ++i) {
      RefoundSig s;
      dec(r, s.cert);
      s.sig = r.sig();
      v.sigs.push_back(s);
    }
    v.contact_mode = r.u8();
    if (v.contact_mode > 1) r.fail();
  });
}
Bytes encode(const ReleaseP& v) {
  return build([&](Writer& w) {
    w.h(v.to_identity);
    enc(w, v.to_cert);
    w.sig(v.acceptance);
    w.u64(v.deadline);
    w.u8(v.rotation_release);
  });
}
bool decode(const Bytes& b, ReleaseP& v) {
  return parse(b, [&](Reader& r) {
    v.to_identity = r.h();
    dec(r, v.to_cert);
    v.acceptance = r.sig();
    v.deadline = r.u64();
    v.rotation_release = r.u8();
  });
}
static void enc_cosig_core(Writer& w, const Cosig& c) {
  enc(w, c.cert);
  w.h(c.latest_held);
  w.u64(c.latest_held_ts);
  w.u64(c.cts);
}
Bytes encode(const TermStartP& v) {
  return build([&](Writer& w) {
    w.u8(v.kind);
    w.h(v.claimant);
    w.u32(uint32_t(v.latest.size()));
    for (auto& e : v.latest) {
      w.u64(e.term);
      w.u64(e.index);
      w.h(e.hash);
    }
    w.u8(v.has_cosig);
    enc_cosig_core(w, v.cosig);
    w.sig(v.cosig.sig);
    w.u8(v.equivocation);
    w.h(v.eq_a);
    w.h(v.eq_b);
  });
}
bool decode(const Bytes& b, TermStartP& v) {
  bool ok = parse(b, [&](Reader& r) {
    v.kind = r.u8();
    v.claimant = r.h();
    uint32_t n = r.count(kMaxListLen);
    v.latest.clear();
    for (uint32_t i = 0; i < n && r.ok(); ++i) {
      EntryRef e;
      e.term = r.u64();
      e.index = r.u64();
      e.hash = r.h();
      v.latest.push_back(e);
    }
    v.has_cosig = r.u8();
    dec(r, v.cosig.cert);
    v.cosig.latest_held = r.h();
    v.cosig.latest_held_ts = r.u64();
    v.cosig.cts = r.u64();
    v.cosig.sig = r.sig();
    v.equivocation = r.u8();
    v.eq_a = r.h();
    v.eq_b = r.h();
  });
  return ok && v.kind <= uint8_t(TermKind::FallThrough);
}
Bytes encode(const TermConfirmedP& v) {
  return build([&](Writer& w) {
    w.h(v.claim);
    enc_hashes(w, v.refutations);
  });
}
bool decode(const Bytes& b, TermConfirmedP& v) {
  return parse(b, [&](Reader& r) {
    v.claim = r.h();
    dec_hashes(r, v.refutations);
  });
}

// ---------------------------------------------------------------- events
static void enc_event_core(Writer& w, const MemberEvent& e) {
  w.u16(e.version);
  w.h(e.gym);
  w.u8(uint8_t(e.type));
  enc(w, e.cert);
  w.u64(e.seq);
  w.u64(e.ts);
  w.h(e.slot_id);
  w.u32(e.attempt);
  w.bytes(e.payload);
  w.h(e.personal_hash[0]);
  w.h(e.personal_hash[1]);
}
static void enc_cosig_part(Writer& w, const MemberEvent& e) {
  w.boolean(e.has_cosig);
  if (e.has_cosig) {
    enc(w, e.co_cert);
    w.u64(e.co_ts);
  }
}
void enc_event(Writer& w, const MemberEvent& e) {
  enc_event_core(w, e);
  w.sig(e.sig);
  enc_cosig_part(w, e);
  if (e.has_cosig) w.sig(e.co_sig);
  for (int i = 0; i < 2; ++i) {
    w.boolean(e.redacted[i]);
    w.bytes(e.redacted[i] ? Bytes{} : e.personal[i]);
  }
}
bool dec_event(Reader& r, MemberEvent& e) {
  e.version = r.u16();
  e.gym = r.h();
  uint8_t t = r.u8();
  if (!is_known_type(t)) {
    r.fail();
    return false;
  }
  e.type = EvType(t);
  dec(r, e.cert);
  e.seq = r.u64();
  e.ts = r.u64();
  e.slot_id = r.h();
  e.attempt = r.u32();
  e.payload = r.bytes(uint32_t(kMaxEventBody));
  e.personal_hash[0] = r.h();
  e.personal_hash[1] = r.h();
  e.sig = r.sig();
  e.has_cosig = r.boolean();
  if (e.has_cosig) {
    dec(r, e.co_cert);
    e.co_ts = r.u64();
    e.co_sig = r.sig();
  }
  for (int i = 0; i < 2; ++i) {
    e.redacted[i] = r.boolean();
    e.personal[i] = r.bytes(uint32_t(kMaxEventBody));
  }
  return r.ok();
}
Bytes encode_event(const MemberEvent& e) {
  Writer w;
  enc_event(w, e);
  return w.take();
}
bool decode_event(const Bytes& b, MemberEvent& e) {
  Reader r(b);
  dec_event(r, e);
  return r.finish();
}

// ---------------------------------------------------------------- entries
static void enc_entry_header(Writer& w, const Entry& e) {
  w.u16(e.version);
  w.h(e.gym);
  w.u64(e.term);
  w.u64(e.index);
  w.h(e.prev);
  w.u64(e.ts);
  w.u8(uint8_t(e.kind));
}
Bytes encode_entry(const Entry& e) {
  Writer w;
  enc_entry_header(w, e);
  w.u32(uint32_t(e.events.size()));
  for (auto& ev : e.events) enc_event(w, ev);
  w.u32(uint32_t(e.decisions.size()));
  for (auto& d : e.decisions) {
    w.u8(uint8_t(d.type));
    w.bytes(d.payload);
  }
  w.bytes(e.kind_payload);
  enc(w, e.signer);
  w.sig(e.sig);
  return w.take();
}
bool decode_entry(const Bytes& b, Entry& e) {
  Reader r(b);
  e.version = r.u16();
  e.gym = r.h();
  e.term = r.u64();
  e.index = r.u64();
  e.prev = r.h();
  e.ts = r.u64();
  uint8_t k = r.u8();
  if (k > uint8_t(EntryKind::TermConfirmed)) return false;
  e.kind = EntryKind(k);
  uint32_t n = r.count(kMaxEventsPerEntry);
  e.events.clear();
  for (uint32_t i = 0; i < n && r.ok(); ++i) {
    MemberEvent ev;
    if (!dec_event(r, ev)) return false;
    e.events.push_back(std::move(ev));
  }
  n = r.count(kMaxDecisionsPerEntry);
  e.decisions.clear();
  for (uint32_t i = 0; i < n && r.ok(); ++i) {
    Decision d;
    uint8_t t = r.u8();
    if (t < 1 || t > 9) return false;
    d.type = DecType(t);
    d.payload = r.bytes(64 * 1024);
    e.decisions.push_back(std::move(d));
  }
  e.kind_payload = r.bytes(256 * 1024);
  dec(r, e.signer);
  e.sig = r.sig();
  return r.finish();
}
Bytes encode_witness(const Witness& x) {
  Writer w;
  w.h(x.entry);
  enc(w, x.cert);
  w.u64(x.wts);
  w.sig(x.sig);
  return w.take();
}
bool decode_witness(const Bytes& b, Witness& x) {
  Reader r(b);
  x.entry = r.h();
  dec(r, x.cert);
  x.wts = r.u64();
  x.sig = r.sig();
  return r.finish();
}

// ---------------------------------------------------------------- hashes
template <class F>
static Hash32 th(const ICrypto& c, const char* tag, F f) {
  Writer w;
  f(w);
  return hash_tagged(c, tag, w.data());
}

Hash32 install_cert_hash(const ICrypto& c, const InstallCert& x) {
  return th(c, "venom.gym.installcert.v1", [&](Writer& w) { enc_install_core(w, x); });
}
Hash32 device_cert_hash(const ICrypto& c, const DeviceCert& x) {
  return th(c, "venom.gym.devicecert.v1", [&](Writer& w) { enc_device_core(w, x); });
}
Hash32 event_core_hash(const ICrypto& c, const MemberEvent& e) {
  return th(c, "venom.gym.event.v1", [&](Writer& w) { enc_event_core(w, e); });
}
Hash32 event_cosig_hash(const ICrypto& c, const MemberEvent& e) {
  return th(c, "venom.gym.event.cosig.v1", [&](Writer& w) {
    w.h(event_core_hash(c, e));
    enc_cosig_part(w, e);
  });
}
Hash32 event_id(const ICrypto& c, const MemberEvent& e) {
  return th(c, "venom.gym.event.id.v1", [&](Writer& w) {
    w.h(event_core_hash(c, e));
    enc_cosig_part(w, e);
  });
}
Hash32 entry_hash(const ICrypto& c, const Entry& e) {
  return th(c, "venom.gym.entry.v1", [&](Writer& w) {
    enc_entry_header(w, e);
    w.u32(uint32_t(e.events.size()));
    for (auto& ev : e.events) w.h(event_id(c, ev));
    w.u32(uint32_t(e.decisions.size()));
    for (auto& d : e.decisions) {
      w.u8(uint8_t(d.type));
      w.bytes(d.payload);
    }
    w.bytes(e.kind_payload);
    enc(w, e.signer);
  });
}
Hash32 witness_hash(const ICrypto& c, const Witness& x) {
  return th(c, "venom.gym.witness.v1", [&](Writer& w) {
    w.h(x.entry);
    enc(w, x.cert);
    w.u64(x.wts);
  });
}
Hash32 witness_id(const ICrypto& c, const Witness& x) {
  return th(c, "venom.gym.witness.id.v1", [&](Writer& w) {
    w.h(witness_hash(c, x));
    w.sig(x.sig);
  });
}
Hash32 chunk_hash(const ICrypto& c, const Chunk& k) {
  return th(c, "venom.gym.chunk.v1", [&](Writer& w) { enc_chunk_core(w, k); });
}
Hash32 setup_hash(const ICrypto& c, const Setup& s) {
  return th(c, "venom.gym.setup.v1", [&](Writer& w) { enc_setup_core(w, s); });
}
Hash32 invite_hash(const ICrypto& c, const Invite& i) {
  return th(c, "venom.gym.invite.v1", [&](Writer& w) { enc_invite_core(w, i); });
}
Hash32 rotation_message(const ICrypto& c, const Hash32& gym, const PubKey& o, const PubKey& n) {
  return th(c, "venom.gym.rotation.v1", [&](Writer& w) {
    w.h(gym);
    w.h(o);
    w.h(n);
  });
}
Hash32 acceptance_message(const ICrypto& c, const Hash32& gym, uint64_t term, const Hash32& prev,
                          const PubKey& to_install) {
  return th(c, "venom.gym.release.accept.v1", [&](Writer& w) {
    w.h(gym);
    w.u64(term);
    w.h(prev);
    w.h(to_install);
  });
}
Hash32 cosig_message(const ICrypto& c, const Hash32& gym, uint64_t term, const PubKey& claimant,
                     const Hash32& ref, const Cosig& cs) {
  return th(c, "venom.gym.claim.cosig.v1", [&](Writer& w) {
    w.h(gym);
    w.u64(term);
    w.h(claimant);
    w.h(ref);
    enc_cosig_core(w, cs);
  });
}
Hash32 refound_message(const ICrypto& c, const Hash32& sg, const Hash32& se, const PubKey& nh) {
  return th(c, "venom.gym.refound.v1", [&](Writer& w) {
    w.h(sg);
    w.h(se);
    w.h(nh);
  });
}
Hash32 personal_blob_hash(const ICrypto& c, const Bytes& blob) {
  return hash_tagged(c, "venom.gym.personal.v1", blob);
}
Hash32 seed_commitment(const ICrypto& c, uint32_t season, const PubKey& who, const Hash32& r) {
  return th(c, "venom.gym.seedcommit.v1", [&](Writer& w) {
    w.u32(season);
    w.h(who);
    w.h(r);
  });
}

}  // namespace venom::gym
