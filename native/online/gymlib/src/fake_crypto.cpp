#include "gymlib/fake_crypto.h"

#include "gymlib/sha256.h"

namespace venom::gym {

Hash32 FakeCrypto::hash(const uint8_t* data, size_t n) const noexcept { return Sha256::digest(data, n); }

PubKey FakeCrypto::pub_of(const SecretKey& sk) const noexcept {
  Bytes b = {'f', 'a', 'k', 'e', '-', 'p', 'k'};
  b.insert(b.end(), sk.k.b.begin(), sk.k.b.end());
  return Sha256::digest(b);
}

bool FakeCrypto::keygen(const Hash32& seed, SecretKey& sk, PubKey& pk) noexcept {
  Bytes b = {'f', 'a', 'k', 'e', '-', 's', 'k'};
  b.insert(b.end(), seed.b.begin(), seed.b.end());
  sk.k = Sha256::digest(b);
  pk = pub_of(sk);
  registry_[pk] = sk;
  return true;
}

bool FakeCrypto::sign(const SecretKey& sk, const uint8_t* msg, size_t n, Sig& out) const noexcept {
  Hash32 a = hmac_sha256(sk.k.b.data(), 32, msg, n);
  Bytes m2;
  m2.reserve(n + 1);
  m2.push_back(1);
  m2.insert(m2.end(), msg, msg + n);
  Hash32 b = hmac_sha256(sk.k.b.data(), 32, m2.data(), m2.size());
  for (int i = 0; i < 32; ++i) {
    out.b[i] = a.b[i];
    out.b[32 + i] = b.b[i];
  }
  return true;
}

bool FakeCrypto::verify(const PubKey& pk, const uint8_t* msg, size_t n, const Sig& sig) const noexcept {
  auto it = registry_.find(pk);
  if (it == registry_.end()) return false;
  Sig expect;
  sign(it->second, msg, n, expect);
  return expect == sig;
}

bool FakeCrypto::kdf(const uint8_t* pw, size_t pwn, const uint8_t* salt, size_t saltn, Hash32& out) const noexcept {
  Bytes m(salt, salt + saltn);
  Hash32 cur = hmac_sha256(pw, pwn, m.data(), m.size());
  for (int i = 0; i < 1024; ++i) cur = hmac_sha256(pw, pwn, cur.b.data(), 32);
  out = cur;
  return true;
}

bool FakeCrypto::dh(const SecretKey& mine, const PubKey& theirs, Hash32& shared) const noexcept {
  PubKey me = pub_of(mine);
  if (registry_.find(me) == registry_.end()) return false;
  Bytes b = {'f', 'a', 'k', 'e', '-', 'd', 'h'};
  const PubKey& lo = me < theirs ? me : theirs;
  const PubKey& hi = me < theirs ? theirs : me;
  b.insert(b.end(), lo.b.begin(), lo.b.end());
  b.insert(b.end(), hi.b.begin(), hi.b.end());
  shared = Sha256::digest(b);
  return true;
}

static void keystream_xor(const Hash32& key, const Hash32& nonce, Bytes& data) {
  for (size_t off = 0, ctr = 0; off < data.size(); off += 32, ++ctr) {
    uint8_t blk[40];
    for (int i = 0; i < 32; ++i) blk[i] = nonce.b[i];
    for (int i = 0; i < 8; ++i) blk[32 + i] = uint8_t(uint64_t(ctr) >> (56 - 8 * i));
    Hash32 ks = hmac_sha256(key.b.data(), 32, blk, sizeof(blk));
    for (size_t i = 0; i < 32 && off + i < data.size(); ++i) data[off + i] ^= ks.b[i];
  }
}

bool FakeCrypto::aead_seal(const Hash32& key, const Hash32& nonce, const Bytes& pt, Bytes& out) const noexcept {
  Bytes ct = pt;
  keystream_xor(key, nonce, ct);
  Bytes mac_in(nonce.b.begin(), nonce.b.end());
  mac_in.insert(mac_in.end(), ct.begin(), ct.end());
  Hash32 tag = hmac_sha256(key.b.data(), 32, mac_in.data(), mac_in.size());
  out = ct;
  out.insert(out.end(), tag.b.begin(), tag.b.end());
  return true;
}

bool FakeCrypto::aead_open(const Hash32& key, const Hash32& nonce, const Bytes& sealed, Bytes& out) const noexcept {
  if (sealed.size() < 32) return false;
  Bytes ct(sealed.begin(), sealed.end() - 32);
  Bytes mac_in(nonce.b.begin(), nonce.b.end());
  mac_in.insert(mac_in.end(), ct.begin(), ct.end());
  Hash32 tag = hmac_sha256(key.b.data(), 32, mac_in.data(), mac_in.size());
  for (int i = 0; i < 32; ++i)
    if (tag.b[i] != sealed[sealed.size() - 32 + i]) return false;
  keystream_xor(key, nonce, ct);
  out = ct;
  return true;
}

}  // namespace venom::gym
