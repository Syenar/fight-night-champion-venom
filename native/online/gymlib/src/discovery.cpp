#include "gymlib/discovery.h"

namespace venom::gym {

bool blinding_self_test(ICrypto& c) {
  if (!c.supports_key_blinding()) return false;
  Hash32 seed = derive(c, "venom.gym.blind.testvector.seed", Hash32{}, 1);
  Hash32 tweak = derive(c, "venom.gym.blind.testvector.tweak", Hash32{}, 1);
  KeyPair k = make_keypair(c, seed);
  PubKey from_public;
  SecretKey bsk;
  PubKey from_secret;
  if (!c.blind_public(k.pk, tweak, from_public)) return false;
  if (!c.blind_secret(k.sk, tweak, bsk, from_secret)) return false;
  if (from_public != from_secret) return false;
  // The blinded secret must produce signatures that verify under the blinded public key.
  Hash32 msg = derive(c, "venom.gym.blind.testvector.msg", Hash32{}, 1);
  Sig s;
  return c.sign(bsk, msg, s) && c.verify(from_public, msg, s);
}

ContactKeyMode select_contact_key_mode(ICrypto& c) {
  return blinding_self_test(c) ? ContactKeyMode::Blinded : ContactKeyMode::ChainPublished;
}

KeyPair epoch_contact_keypair(ICrypto& c, const Hash32& install_seed, const Hash32& epoch_secret, uint64_t epoch) {
  Writer w;
  w.h(install_seed);
  w.h(epoch_secret);
  w.u64(epoch);
  return make_keypair(c, hash_tagged(c, "venom.gym.contact.epochkey.v1", w.data()));
}

Hash32 contact_blind_tweak(const ICrypto& c, const Hash32& epoch_secret, uint64_t epoch) {
  Writer w;
  w.h(epoch_secret);
  w.u64(epoch);
  return hash_tagged(c, "venom.gym.contact.blind.v1", w.data());
}
bool blinded_contact_keypair(ICrypto& c, const KeyPair& identity, const Hash32& epoch_secret, uint64_t epoch,
                             KeyPair& out) {
  return c.blind_secret(identity.sk, contact_blind_tweak(c, epoch_secret, epoch), out.sk, out.pk);
}
bool blinded_contact_public(const ICrypto& c, const PubKey& member, const Hash32& epoch_secret, uint64_t epoch,
                            PubKey& out) {
  return c.blind_public(member, contact_blind_tweak(c, epoch_secret, epoch), out);
}

Hash32 contact_salt(const ICrypto& c, const Hash32& secret, const PubKey& member, uint64_t epoch, uint8_t slot) {
  Writer w;
  w.h(secret);
  w.h(member);
  w.u64(epoch);
  w.u8(slot);
  return hash_tagged(c, "venom.gym.contact.salt.v1", w.data());
}

Hash32 dht_sig_message(const ICrypto& c, const Hash32& salt, uint64_t seq, const Bytes& value) {
  Writer w;
  w.h(salt);
  w.u64(seq);
  w.bytes(value);
  return hash_tagged(c, "venom.gym.bep44.v1", w.data());
}

bool verify_dht_item(const ICrypto& c, const DhtItem& it) {
  return c.verify(it.key, dht_sig_message(c, it.salt, it.seq, it.value), it.sig);
}

static Hash32 contact_enc_key(const ICrypto& c, const Hash32& secret, uint64_t epoch) {
  Writer w;
  w.h(secret);
  w.u64(epoch);
  return hash_tagged(c, "venom.gym.contact.enc.v1", w.data());
}

bool candidates_valid(const std::vector<Candidate>& v) {
  if (v.size() > kMaxCandidates) return false;
  for (auto& c : v) {
    if (uint8_t(c.kind) > uint8_t(CandidateKind::Reflexive)) return false;
    if (c.family != 4 && c.family != 6) return false;
    if (c.family == 4)
      for (size_t i = 4; i < 16; ++i)
        if (c.ip[i]) return false;
  }
  return true;
}

void enc_candidates(Writer& w, const std::vector<Candidate>& v) {
  w.u8(uint8_t(v.size()));
  for (auto& c : v) {
    w.u8(uint8_t(c.kind));
    w.u8(c.family);
    w.raw(c.ip.data(), c.family == 4 ? 4 : 16);
    w.u16(c.port);
  }
}

bool dec_candidates(Reader& r, std::vector<Candidate>& v) {
  v.clear();
  uint8_t n = r.u8();
  if (n > kMaxCandidates) {
    r.fail();
    return false;
  }
  for (uint8_t i = 0; i < n && r.ok(); ++i) {
    Candidate c;
    uint8_t k = r.u8();
    c.family = r.u8();
    if (k > uint8_t(CandidateKind::Reflexive) || (c.family != 4 && c.family != 6)) {
      r.fail();
      return false;
    }
    c.kind = CandidateKind(k);
    for (size_t j = 0; j < (c.family == 4 ? 4u : 16u); ++j) c.ip[j] = r.u8();
    c.port = r.u16();
    v.push_back(c);
  }
  return r.ok();
}

Hash32 contact_inner_message(const ICrypto& c, const ContactInfo& i) {
  Writer w;
  w.h(i.member);
  w.u8(i.slot);
  w.u64(i.epoch);
  enc_candidates(w, i.candidates);
  w.u64(i.latest_index);
  w.h(i.latest_hash);
  return hash_tagged(c, "venom.gym.contact.inner.v1", w.data());
}
bool sign_contact_info(const ICrypto& c, const KeyPair& identity, uint8_t slot, ContactInfo& i) {
  if (!candidates_valid(i.candidates)) return false;
  i.member = identity.pk;
  i.slot = slot;
  return c.sign(identity.sk, contact_inner_message(c, i), i.sig);
}
bool verify_contact_info(const ICrypto& c, const ContactInfo& i) {
  return candidates_valid(i.candidates) && c.verify(i.member, contact_inner_message(c, i), i.sig);
}
Hash32 wrapped_inner_message(const ICrypto& c, const WrappedSecret& ws) {
  Writer w;
  w.h(ws.writer);
  w.h(ws.member);
  w.u64(ws.epoch);
  w.h(hash_tagged(c, "venom.gym.wrapped.secret.v1", Bytes(ws.secret.b.begin(), ws.secret.b.end())));
  enc_candidates(w, ws.writer_candidates);
  return hash_tagged(c, "venom.gym.wrapped.inner.v1", w.data());
}
bool verify_wrapped_secret(const ICrypto& c, const WrappedSecret& ws) {
  return candidates_valid(ws.writer_candidates) && c.verify(ws.writer, wrapped_inner_message(c, ws), ws.sig);
}

bool make_contact_item(ICrypto& c, const KeyPair& epoch_key, const Hash32& secret, const PubKey& member, uint8_t slot,
                       uint64_t seq, const ContactInfo& info, DhtItem& out) {
  Writer pw;
  if (!candidates_valid(info.candidates)) return false;
  pw.u64(info.epoch);
  enc_candidates(pw, info.candidates);
  pw.u64(info.latest_index);
  pw.h(info.latest_hash);
  pw.h(info.member);
  pw.u8(info.slot);
  pw.sig(info.sig);
  out.key = epoch_key.pk;
  out.salt = contact_salt(c, secret, member, info.epoch, slot);
  out.seq = seq;
  Writer nw;
  nw.h(out.salt);
  nw.u64(seq);
  Hash32 nonce = hash_tagged(c, "venom.gym.contact.nonce.v1", nw.data());
  Bytes sealed;
  if (!c.aead_seal(contact_enc_key(c, secret, info.epoch), nonce, pw.data(), sealed)) return false;
  Writer vw;
  vw.u64(info.epoch);
  vw.h(nonce);
  vw.bytes(sealed);
  out.value = vw.take();
  return c.sign(epoch_key.sk, dht_sig_message(c, out.salt, out.seq, out.value), out.sig);
}

bool read_contact_item(const ICrypto& c, const DhtItem& it, const Hash32& secret, ContactInfo& out) {
  if (!verify_dht_item(c, it)) return false;
  Reader r(it.value);
  uint64_t epoch = r.u64();  // in clear: the salt is already per-epoch
  Hash32 nonce = r.h();
  Bytes sealed = r.bytes(4096);
  if (!r.finish()) return false;
  Bytes pt;
  if (!c.aead_open(contact_enc_key(c, secret, epoch), nonce, sealed, pt)) return false;
  Reader pr(pt);
  out.epoch = pr.u64();
  if (!dec_candidates(pr, out.candidates)) return false;
  out.latest_index = pr.u64();
  out.latest_hash = pr.h();
  out.member = pr.h();
  out.slot = pr.u8();
  out.sig = pr.sig();
  return pr.finish() && out.epoch == epoch && verify_contact_info(c, out);
}

static void wrapped_keys(ICrypto& c, const Hash32& shared, KeyPair& sign_key, Hash32& salt, Hash32& enc) {
  sign_key = make_keypair(c, derive(c, "venom.gym.wrapped.sign.v1", shared));
  salt = derive(c, "venom.gym.wrapped.salt.v1", shared);
  enc = derive(c, "venom.gym.wrapped.enc.v1", shared);
}

bool wrapped_material(ICrypto& c, const KeyPair& my_identity, const PubKey& other_identity, KeyPair& item_key,
                      Hash32& salt, Hash32& enc_key) {
  Hash32 shared;
  if (!c.dh(my_identity.sk, other_identity, shared)) return false;
  wrapped_keys(c, shared, item_key, salt, enc_key);
  return true;
}

bool make_wrapped_item(ICrypto& c, const KeyPair& writer_identity, const PubKey& member_identity, uint64_t seq,
                       const WrappedSecret& ws, DhtItem& out) {
  Hash32 shared;
  if (!c.dh(writer_identity.sk, member_identity, shared)) return false;
  KeyPair sk;
  Hash32 salt, enc;
  wrapped_keys(c, shared, sk, salt, enc);
  WrappedSecret in = ws;
  in.writer = writer_identity.pk;
  in.member = member_identity;
  c.sign(writer_identity.sk, wrapped_inner_message(c, in), in.sig);
  Writer pw;
  pw.u64(in.epoch);
  pw.h(in.secret);
  if (!candidates_valid(in.writer_candidates)) return false;
  enc_candidates(pw, in.writer_candidates);
  pw.h(in.writer);
  pw.h(in.member);
  pw.sig(in.sig);
  Hash32 nonce = derive(c, "venom.gym.wrapped.nonce.v1", salt, seq);
  Bytes sealed;
  if (!c.aead_seal(enc, nonce, pw.data(), sealed)) return false;
  Writer vw;
  vw.h(nonce);
  vw.bytes(sealed);
  out.key = sk.pk;
  out.salt = salt;
  out.seq = seq;
  out.value = vw.take();
  return c.sign(sk.sk, dht_sig_message(c, out.salt, out.seq, out.value), out.sig);
}

bool find_wrapped_item(ICrypto& c, IDht& dht, const KeyPair& member_identity, const PubKey& writer_identity,
                       WrappedSecret& out) {
  Hash32 shared;
  if (!c.dh(member_identity.sk, writer_identity, shared)) return false;
  KeyPair sk;
  Hash32 salt, enc;
  wrapped_keys(c, shared, sk, salt, enc);
  DhtItem it;
  if (!dht.get(sk.pk, salt, it) || !verify_dht_item(c, it)) return false;
  Reader r(it.value);
  Hash32 nonce = r.h();
  Bytes sealed = r.bytes(4096);
  if (!r.finish()) return false;
  Bytes pt;
  if (!c.aead_open(enc, nonce, sealed, pt)) return false;
  Reader pr(pt);
  out.epoch = pr.u64();
  out.secret = pr.h();
  if (!dec_candidates(pr, out.writer_candidates)) return false;
  out.writer = pr.h();
  out.member = pr.h();
  out.sig = pr.sig();
  return pr.finish() && out.writer == writer_identity && out.member == member_identity.pk &&
         verify_wrapped_secret(c, out);
}

bool accept_verified_contact(const ICrypto& c, const ContactLookup& l, const VerifiedContact& v, ContactInfo& out) {
  if (v.proof.scheme == OuterScheme::None) return false;
  if (v.proof.verified_by != l.epoch_key || v.proof.salt != l.salt) return false;  // statement must match the lookup
  const ContactInfo& i = v.info;
  if (i.member != l.identity || i.epoch != l.epoch || i.slot != l.slot) return false;
  if (!verify_contact_info(c, i)) return false;  // inner identity signature
  out = i;
  return true;
}

bool accept_verified_wrapped(const ICrypto& c, const WrappedLookup& l, const VerifiedWrapped& v, WrappedSecret& out) {
  if (v.proof.scheme == OuterScheme::None) return false;
  if (v.proof.verified_by != l.item_key || v.proof.salt != l.salt) return false;
  const WrappedSecret& w = v.value;
  if (w.writer != l.writer || w.member != l.member) return false;
  if (!verify_wrapped_secret(c, w)) return false;  // inner writer signature
  out = w;
  return true;
}

}  // namespace venom::gym
