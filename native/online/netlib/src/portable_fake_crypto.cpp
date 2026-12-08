#include "netlib/portable_fake_crypto.h"

#include "gymlib/sha256.h"

namespace venom::net {

using gym::Bytes;
using gym::Hash32;
using gym::hmac_sha256;
using gym::PubKey;
using gym::SecretKey;
using gym::Sha256;
using gym::Sig;

static Hash32 mask() { return Sha256::digest(reinterpret_cast<const uint8_t*>("venom.portable.fake.mask"), 24); }

Hash32 PortableFakeCrypto::hash(const uint8_t* data, size_t n) const noexcept { return Sha256::digest(data, n); }

bool PortableFakeCrypto::keygen(const Hash32& seed, SecretKey& sk, PubKey& pk) noexcept {
  Bytes b = {'p', 'f', 'c', '-', 's', 'k'};
  b.insert(b.end(), seed.b.begin(), seed.b.end());
  sk.k = Sha256::digest(b);
  Hash32 m = mask();
  for (int i = 0; i < 32; ++i) pk.b[i] = uint8_t(sk.k.b[i] ^ m.b[i]);
  return true;
}

bool PortableFakeCrypto::sign(const SecretKey& sk, const uint8_t* msg, size_t n, Sig& out) const noexcept {
  Hash32 a = hmac_sha256(sk.k.b.data(), 32, msg, n);
  Bytes m2(msg, msg + n);
  m2.insert(m2.begin(), 1);
  Hash32 b = hmac_sha256(sk.k.b.data(), 32, m2.data(), m2.size());
  for (int i = 0; i < 32; ++i) {
    out.b[i] = a.b[i];
    out.b[32 + i] = b.b[i];
  }
  return true;
}

bool PortableFakeCrypto::verify(const PubKey& pk, const uint8_t* msg, size_t n, const Sig& sig) const noexcept {
  SecretKey sk;
  Hash32 m = mask();
  for (int i = 0; i < 32; ++i) sk.k.b[i] = uint8_t(pk.b[i] ^ m.b[i]);
  Sig expect;
  sign(sk, msg, n, expect);
  return expect == sig;
}

bool PortableFakeCrypto::kdf(const uint8_t* pw, size_t pwn, const uint8_t* salt, size_t saltn,
                             Hash32& out) const noexcept {
  Hash32 cur = hmac_sha256(pw, pwn, salt, saltn);
  for (int i = 0; i < 1024; ++i) cur = hmac_sha256(pw, pwn, cur.b.data(), 32);
  out = cur;
  return true;
}

bool PortableFakeCrypto::dh(const SecretKey& mine, const PubKey& theirs, Hash32& shared) const noexcept {
  PubKey me;
  Hash32 m = mask();
  for (int i = 0; i < 32; ++i) me.b[i] = uint8_t(mine.k.b[i] ^ m.b[i]);
  Bytes b = {'p', 'f', 'c', '-', 'd', 'h'};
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

bool PortableFakeCrypto::aead_seal(const Hash32& key, const Hash32& nonce, const Bytes& pt, Bytes& out) const noexcept {
  Bytes ct = pt;
  keystream_xor(key, nonce, ct);
  Bytes mac_in(nonce.b.begin(), nonce.b.end());
  mac_in.insert(mac_in.end(), ct.begin(), ct.end());
  Hash32 tag = hmac_sha256(key.b.data(), 32, mac_in.data(), mac_in.size());
  out = ct;
  out.insert(out.end(), tag.b.begin(), tag.b.end());
  return true;
}

bool PortableFakeCrypto::aead_open(const Hash32& key, const Hash32& nonce, const Bytes& sealed,
                                   Bytes& out) const noexcept {
  if (sealed.size() < 32) return false;
  Bytes ct(sealed.begin(), sealed.end() - 32);
  Bytes mac_in(nonce.b.begin(), nonce.b.end());
  mac_in.insert(mac_in.end(), ct.begin(), ct.end());
  Hash32 tag = hmac_sha256(key.b.data(), 32, mac_in.data(), mac_in.size());
  uint8_t diff = 0;
  for (int i = 0; i < 32; ++i) diff |= uint8_t(tag.b[i] ^ sealed[sealed.size() - 32 + i]);
  if (diff) return false;
  keystream_xor(key, nonce, ct);
  out = ct;
  return true;
}

}  // namespace venom::net
