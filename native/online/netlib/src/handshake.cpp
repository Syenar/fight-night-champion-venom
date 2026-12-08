#include "netlib/handshake.h"

#include "gymlib/sha256.h"

namespace venom::net {

const char* purpose_name(Purpose p) {
  switch (p) {
    case Purpose::GymMember: return "gym-member";
    case Purpose::MatchedOpponent: return "matched-opponent";
    case Purpose::InvitePake: return "invite-pake";
    case Purpose::QuickMatch: return "quick-match";
    case Purpose::Relay: return "relay";
    case Purpose::OpenGym: return "open-gym";
  }
  return "?";
}
bool purpose_valid(uint8_t p) { return p >= 1 && p <= 6; }

static void init_core(Writer& w, const HsInit& m) {
  w.u8(m.purpose);
  w.h(m.ctx);
  w.h(m.identity);
  w.h(m.install);
  w.h(m.eph);
  w.u64(m.ts);
  w.bytes(m.pake);
}

Bytes encode_init(const HsInit& m) {
  Writer w;
  w.u8(kHsInit);
  init_core(w, m);
  w.sig(m.sig);
  return w.take();
}
Bytes encode_resp(const HsResp& m) {
  Writer w;
  w.u8(kHsResp);
  w.h(m.identity);
  w.h(m.install);
  w.h(m.eph);
  w.bytes(m.pake);
  w.sig(m.sig);
  w.h(m.confirm);
  return w.take();
}
Bytes encode_fin(const HsFin& m) {
  Writer w;
  w.u8(kHsFin);
  w.sig(m.sig);
  w.h(m.confirm);
  return w.take();
}

bool decode_init(const Bytes& b, HsInit& m) {
  Reader r(b);
  if (r.u8() != kHsInit) return false;
  m.purpose = r.u8();
  m.ctx = r.h();
  m.identity = r.h();
  m.install = r.h();
  m.eph = r.h();
  m.ts = r.u64();
  m.pake = r.bytes(kMaxPakeMsg);
  m.sig = r.sig();
  return r.finish() && purpose_valid(m.purpose);
}
bool decode_resp(const Bytes& b, HsResp& m) {
  Reader r(b);
  if (r.u8() != kHsResp) return false;
  m.identity = r.h();
  m.install = r.h();
  m.eph = r.h();
  m.pake = r.bytes(kMaxPakeMsg);
  m.sig = r.sig();
  m.confirm = r.h();
  return r.finish();
}
bool decode_fin(const Bytes& b, HsFin& m) {
  Reader r(b);
  if (r.u8() != kHsFin) return false;
  m.sig = r.sig();
  m.confirm = r.h();
  return r.finish();
}

Hash32 init_signed_hash(const ICrypto& c, const HsInit& m) {
  Writer w;
  init_core(w, m);
  return gym::hash_tagged(c, "venom.net.hs.init.v1", w.data());
}

Hash32 transcript2(const ICrypto& c, const HsInit& i, const HsResp& r) {
  Writer w;
  init_core(w, i);
  w.sig(i.sig);
  w.h(r.identity);
  w.h(r.install);
  w.h(r.eph);
  w.bytes(r.pake);
  return gym::hash_tagged(c, "venom.net.hs.t2.v1", w.data());
}

Hash32 transcript3(const ICrypto& c, const Hash32& t2, const HsResp& r) {
  Writer w;
  w.h(t2);
  w.sig(r.sig);
  w.h(r.confirm);
  return gym::hash_tagged(c, "venom.net.hs.t3.v1", w.data());
}

Hash32 hs_master(const ICrypto& c, const Hash32& dh, const Hash32& isk, const Hash32& t2) {
  Writer w;
  w.h(dh);
  w.h(isk);
  w.h(t2);
  return gym::hash_tagged(c, "venom.net.hs.master.v1", w.data());
}

Hash32 hs_confirm(const ICrypto& c, const Hash32& master, const char* label, const Hash32& t) {
  Bytes m;
  for (const char* p = label; *p; ++p) m.push_back(uint8_t(*p));
  m.insert(m.end(), t.b.begin(), t.b.end());
  return gym::hmac_sha256(master.b.data(), 32, m.data(), m.size());
}

void hs_keys(const ICrypto& c, const Hash32& master, const Hash32& t3, Hash32& k_i2r, Hash32& k_r2i) {
  Writer w;
  w.h(master);
  w.h(t3);
  k_i2r = gym::hash_tagged(c, "venom.net.key.i2r.v1", w.data());
  k_r2i = gym::hash_tagged(c, "venom.net.key.r2i.v1", w.data());
}

Hash32 hs_sig_hash(const ICrypto& c, const char* label, const Hash32& t) {
  Writer w;
  w.h(t);
  return gym::hash_tagged(c, label, w.data());
}

}  // namespace venom::net
