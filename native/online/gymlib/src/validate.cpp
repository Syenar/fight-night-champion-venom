#include "gymlib/validate.h"

namespace venom::gym {

const char* verr_name(VErr e) {
  switch (e) {
    case VErr::Ok: return "ok";
    case VErr::Version: return "version";
    case VErr::Gym: return "gym";
    case VErr::Type: return "type";
    case VErr::Size: return "size";
    case VErr::Cert: return "cert";
    case VErr::Sig: return "sig";
    case VErr::Cosig: return "cosig";
    case VErr::Payload: return "payload";
    case VErr::Personal: return "personal";
    case VErr::Kind: return "kind";
    case VErr::Shape: return "shape";
  }
  return "?";
}

bool verify_install_cert(const ICrypto& c, const InstallCert& x) {
  return x.slot < 4 && c.verify(x.identity, install_cert_hash(c, x), x.sig);
}
bool verify_device_cert(const ICrypto& c, const DeviceCert& x) {
  return x.slot < 4 && c.verify(x.identity, device_cert_hash(c, x), x.sig);
}
bool verify_chunk(const ICrypto& c, const Chunk& k) {
  return verify_device_cert(c, k.cert) && c.verify(k.cert.device, chunk_hash(c, k), k.sig);
}
bool verify_setup(const ICrypto& c, const Setup& s) {
  if (!(s.a < s.b)) return false;
  if (s.cert_a.identity != s.a || s.cert_b.identity != s.b) return false;
  if (!verify_device_cert(c, s.cert_a) || !verify_device_cert(c, s.cert_b)) return false;
  Hash32 h = setup_hash(c, s);
  return c.verify(s.cert_a.device, h, s.sig_a) && c.verify(s.cert_b.device, h, s.sig_b);
}
bool verify_invite(const ICrypto& c, const Invite& i) {
  return i.cert.identity == i.inviter && verify_device_cert(c, i.cert) &&
         c.verify(i.cert.device, invite_hash(c, i), i.sig);
}

bool payload_valid(EvType t, const Bytes& p) {
  switch (t) {
    case EvType::Result: { ResultP v; return decode(p, v); }
    case EvType::Availability: { AvailabilityP v; return decode(p, v); }
    case EvType::PendingClaim: { PendingClaimP v; return decode(p, v); }
    case EvType::DisconnectClaim: { DisconnectClaimP v; return decode(p, v); }
    case EvType::Verdict: { VerdictP v; return decode(p, v); }
    case EvType::Redaction: { RedactionP v; return decode(p, v); }
    case EvType::ContactKey: { ContactKeyP v; return decode(p, v); }
    case EvType::BackupSeedCommit: { SeedCommitP v; return decode(p, v); }
    case EvType::News: { NewsP v; return decode(p, v); }
    case EvType::RivalResult: { RivalResultP v; return decode(p, v); }
    case EvType::DesyncReport: { DesyncP v; return decode(p, v); }
    case EvType::Join: { JoinP v; return decode(p, v); }
    case EvType::SetRole: { SetRoleP v; return decode(p, v); }
    case EvType::SetSetting: { SetSettingP v; return decode(p, v); }
    case EvType::Ban:
    case EvType::Unban: { TargetP v; return decode(p, v); }
    case EvType::IdentityRotation: { RotationP v; return decode(p, v); }
    case EvType::CreatorTransfer: { CreatorTransferP v; return decode(p, v); }
    case EvType::SetBackups: { SetBackupsP v; return decode(p, v); }
    case EvType::Leave: return p.empty();
    case EvType::Manual: { ManualP v; return decode(p, v); }
  }
  return false;
}

bool decision_valid(DecType t, const Bytes& p) {
  switch (t) {
    case DecType::GapSkip: { GapSkipD v; return decode(p, v); }
    case DecType::Checkpoint: { CheckpointD v; return decode(p, v); }
    case DecType::SeedCommit: { SeedCommitP v; return decode(p, v); }
    case DecType::SeasonStart: { SeasonStartD v; return decode(p, v); }
    case DecType::RegularSeasonClose: { CloseD v; return decode(p, v); }
    case DecType::DisputeRuling: { RulingD v; return decode(p, v); }
    case DecType::ReAdmit: { ReAdmitD v; return decode(p, v); }
    case DecType::EpochRotate: { EpochD v; return decode(p, v); }
    case DecType::RevokeInvites: return p.empty();
  }
  return false;
}

VErr validate_event(const ICrypto& c, const Hash32& gym, const MemberEvent& e) {
  if (e.version != kProtocolVersion) return VErr::Version;
  if (e.gym != gym) return VErr::Gym;
  if (!is_known_type(uint8_t(e.type))) return VErr::Type;
  if (!is_ordered(e.type) && e.seq != 0) return VErr::Shape;
  size_t size = e.payload.size() + e.personal[0].size() + e.personal[1].size();
  if (size > kMaxEventBody) return VErr::Size;
  if (!verify_device_cert(c, e.cert)) return VErr::Cert;
  if (!c.verify(e.cert.device, event_core_hash(c, e), e.sig)) return VErr::Sig;
  if (requires_cosig(e.type) && !e.has_cosig) return VErr::Cosig;
  if (e.has_cosig) {
    if (!verify_device_cert(c, e.co_cert)) return VErr::Cert;
    if (e.co_cert.identity == e.cert.identity) return VErr::Cosig;
    if (!c.verify(e.co_cert.device, event_cosig_hash(c, e), e.co_sig)) return VErr::Cosig;
  }
  for (int i = 0; i < 2; ++i) {
    if (e.redacted[i]) {
      if (!e.personal[i].empty()) return VErr::Personal;
      continue;
    }
    if (e.personal[i].empty() && e.personal_hash[i].is_zero()) continue;
    if (personal_blob_hash(c, e.personal[i]) != e.personal_hash[i]) return VErr::Personal;
  }
  if (!payload_valid(e.type, e.payload)) return VErr::Payload;
  if (e.type == EvType::IdentityRotation) {
    RotationP r;
    decode(e.payload, r);
    if (r.new_identity == e.cert.identity) return VErr::Payload;
    if (!c.verify(r.new_identity, rotation_message(c, gym, e.cert.identity, r.new_identity), r.new_sig))
      return VErr::Sig;
  }
  if (e.type == EvType::Join) {
    JoinP j;
    decode(e.payload, j);
    if (j.invite.gym != gym || !verify_invite(c, j.invite)) return VErr::Payload;
  }
  if (e.type == EvType::RivalResult) {
    RivalResultP r;
    decode(e.payload, r);
    if (r.ours != e.cert.identity || r.theirs != e.co_cert.identity || r.rival_gym == gym || r.fight != e.slot_id)
      return VErr::Payload;
  }
  if (e.type == EvType::Result) {
    ResultP r;
    decode(e.payload, r);
    PubKey lo, hi;
    order_pair(e.cert.identity, e.co_cert.identity, lo, hi);
    if (r.a != lo || r.b != hi || r.fight != e.slot_id || r.attempt != e.attempt) return VErr::Payload;
  }
  return VErr::Ok;
}

VErr validate_entry(const ICrypto& c, const Entry& e) {
  if (e.version != kProtocolVersion) return VErr::Version;
  if (e.events.size() > kMaxEventsPerEntry || e.decisions.size() > kMaxDecisionsPerEntry) return VErr::Size;
  if (!verify_install_cert(c, e.signer)) return VErr::Cert;
  if (!c.verify(e.signer.install, entry_hash(c, e), e.sig)) return VErr::Sig;
  switch (e.kind) {
    case EntryKind::Genesis: {
      if (!e.gym.is_zero() || e.term != 1 || e.index != 0 || !e.prev.is_zero()) return VErr::Shape;
      GenesisP g;
      if (!decode(e.kind_payload, g)) return VErr::Kind;
      if (!e.events.empty()) return VErr::Shape;
      break;
    }
    case EntryKind::Normal:
    case EntryKind::ReleaseCancel:
      if (!e.kind_payload.empty()) return VErr::Kind;
      break;
    case EntryKind::Release: {
      ReleaseP r;
      if (!decode(e.kind_payload, r)) return VErr::Kind;
      if (!verify_install_cert(c, r.to_cert) || r.to_cert.identity != r.to_identity) return VErr::Cert;
      if (!c.verify(r.to_cert.install, acceptance_message(c, e.gym, e.term, e.prev, r.to_cert.install),
                    r.acceptance))
        return VErr::Sig;
      if (r.deadline != e.ts + kReleaseDeadline) return VErr::Shape;
      if (!e.events.empty() || !e.decisions.empty()) return VErr::Shape;
      break;
    }
    case EntryKind::TermStart: {
      TermStartP t;
      if (!decode(e.kind_payload, t)) return VErr::Kind;
      if (e.signer.identity != t.claimant) return VErr::Shape;
      if (!e.events.empty() || !e.decisions.empty()) return VErr::Shape;
      if (t.has_cosig) {
        if (!verify_device_cert(c, t.cosig.cert)) return VErr::Cert;
        if (!c.verify(t.cosig.cert.device, cosig_message(c, e.gym, e.term, t.claimant, e.prev, t.cosig),
                      t.cosig.sig))
          return VErr::Cosig;
      }
      break;
    }
    case EntryKind::TermConfirmed: {
      TermConfirmedP t;
      if (!decode(e.kind_payload, t)) return VErr::Kind;
      if (t.claim != e.prev) return VErr::Shape;
      if (!e.events.empty() || !e.decisions.empty()) return VErr::Shape;
      break;
    }
  }
  if (e.kind != EntryKind::Genesis && e.gym.is_zero()) return VErr::Gym;
  for (auto& ev : e.events) {
    VErr v = validate_event(c, e.gym, ev);
    if (v != VErr::Ok) return v;
  }
  for (auto& d : e.decisions)
    if (!decision_valid(d.type, d.payload)) return VErr::Kind;
  return VErr::Ok;
}

VErr validate_witness(const ICrypto& c, const Witness& w) {
  if (!verify_device_cert(c, w.cert)) return VErr::Cert;
  if (!c.verify(w.cert.device, witness_hash(c, w), w.sig)) return VErr::Sig;
  return VErr::Ok;
}

}  // namespace venom::gym
