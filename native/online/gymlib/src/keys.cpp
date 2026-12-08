#include "gymlib/keys.h"

namespace venom::gym {

KeyPair make_keypair(ICrypto& c, const Hash32& seed) {
  KeyPair k;
  c.keygen(seed, k.sk, k.pk);
  return k;
}

Hash32 derive(const ICrypto& c, const char* label, const Hash32& base, uint64_t n) {
  Writer w;
  w.h(base);
  w.u64(n);
  return hash_tagged(c, label, w.data());
}

InstallCert make_install_cert(const ICrypto& c, const KeyPair& identity, const PubKey& install, uint8_t slot,
                              uint64_t now) {
  InstallCert x;
  x.identity = identity.pk;
  x.install = install;
  x.slot = slot;
  x.issued_ms = now;
  c.sign(identity.sk, install_cert_hash(c, x), x.sig);
  return x;
}

DeviceCert make_device_cert(const ICrypto& c, const KeyPair& identity, const PubKey& device, const PubKey& install,
                            uint64_t counter, uint8_t slot) {
  DeviceCert x;
  x.identity = identity.pk;
  x.device = device;
  x.install = install;
  x.issue_counter = counter;
  x.slot = slot;
  c.sign(identity.sk, device_cert_hash(c, x), x.sig);
  return x;
}

void finalize_event(const ICrypto& c, const KeyPair& device, MemberEvent& e) {
  for (int i = 0; i < 2; ++i)
    e.personal_hash[i] = e.personal[i].empty() ? Hash32{} : personal_blob_hash(c, e.personal[i]);
  c.sign(device.sk, event_core_hash(c, e), e.sig);
}

void cosign_event(const ICrypto& c, const KeyPair& co_device, const DeviceCert& co_cert, uint64_t co_ts,
                  MemberEvent& e) {
  e.has_cosig = true;
  e.co_cert = co_cert;
  e.co_ts = co_ts;
  c.sign(co_device.sk, event_cosig_hash(c, e), e.co_sig);
}

void redact_personal(MemberEvent& e, int party) {
  if (party < 0 || party > 1) return;
  e.personal[party].clear();
  e.redacted[party] = true;
}

void sign_entry(const ICrypto& c, const KeyPair& install, Entry& e) { c.sign(install.sk, entry_hash(c, e), e.sig); }

Witness make_witness(const ICrypto& c, const KeyPair& device, const DeviceCert& cert, const Hash32& entry,
                     uint64_t wts) {
  Witness w;
  w.entry = entry;
  w.cert = cert;
  w.wts = wts;
  c.sign(device.sk, witness_hash(c, w), w.sig);
  return w;
}

void sign_chunk(const ICrypto& c, const KeyPair& device, Chunk& k) { c.sign(device.sk, chunk_hash(c, k), k.sig); }

void sign_setup_side(const ICrypto& c, const KeyPair& device, Setup& s, bool side_a) {
  Hash32 h = setup_hash(c, s);
  c.sign(device.sk, h, side_a ? s.sig_a : s.sig_b);
}

Invite make_invite(const ICrypto& c, const KeyPair& device, const DeviceCert& cert, const Hash32& gym,
                   const Hash32& handle_commit, uint64_t created, uint64_t life_ms, bool is_public) {
  Invite i;
  i.gym = gym;
  i.inviter = cert.identity;
  i.handle_commit = handle_commit;
  i.created = created;
  i.expires = created + life_ms;
  i.is_public = is_public ? 1 : 0;
  i.cert = cert;
  c.sign(device.sk, invite_hash(c, i), i.sig);
  return i;
}

}  // namespace venom::gym
