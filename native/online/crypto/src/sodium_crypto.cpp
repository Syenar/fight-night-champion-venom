#include "venom_crypto/sodium_crypto.h"

#include <sodium.h>

#include <cstring>

#include "venom_crypto/primitives.h"

namespace venom::crypto {

using gym::Bytes;
using gym::Hash32;
using gym::PubKey;
using gym::SecretKey;
using gym::Sig;

namespace {

constexpr char kNonceLabel[] = "venom.ed25519.nonce.v1";
constexpr char kBlindLabel[] = "venom.ed25519.blind.v1";
constexpr char kX25519Label[] = "venom-x25519-v1";
constexpr char kKdfSaltLabel[] = "venom.kdf.salt.v1";

// a is a canonical, non-zero scalar (0 < a < L).
bool scalar_ok(const uint8_t a[32]) {
  uint8_t wide[64] = {0};
  std::memcpy(wide, a, 32);
  uint8_t red[32];
  crypto_core_ed25519_scalar_reduce(red, wide);
  bool ok = sodium_memcmp(red, a, 32) == 0 && !sodium_is_zero(a, 32);
  sodium_memzero(red, sizeof red);
  sodium_memzero(wide, sizeof wide);
  return ok;
}

struct Sha512 {
  crypto_hash_sha512_state st;
  Sha512() { crypto_hash_sha512_init(&st); }
  Sha512& up(const void* p, size_t n) {
    crypto_hash_sha512_update(&st, static_cast<const uint8_t*>(p), n);
    return *this;
  }
  void fin(uint8_t out[64]) { crypto_hash_sha512_final(&st, out); }
  ~Sha512() { sodium_memzero(&st, sizeof st); }
};

const uint8_t kZero = 0;

}  // namespace

SodiumCrypto::SodiumCrypto(KdfParams kdf) noexcept : ok_(init()), kdf_(kdf) {}

Hash32 SodiumCrypto::hash(const uint8_t* data, size_t n) const noexcept {
  Hash32 h;
  crypto_hash_sha256(h.b.data(), data, n);
  return h;
}

bool SodiumCrypto::public_of(const SecretKey& sk, PubKey& pk) noexcept {
  if (!scalar_ok(sk.k.b.data())) return false;
  return crypto_scalarmult_ed25519_base_noclamp(pk.b.data(), sk.k.b.data()) == 0;
}

bool SodiumCrypto::keygen(const Hash32& seed, SecretKey& sk, PubKey& pk) noexcept {
  if (!ok_) return false;
  uint8_t h[64];
  crypto_hash_sha512(h, seed.b.data(), 32);
  h[0] &= 248;
  h[31] &= 127;
  h[31] |= 64;
  std::memset(h + 32, 0, 32);
  uint8_t a[32];
  crypto_core_ed25519_scalar_reduce(a, h);  // clamp(h) mod L: same point a*B as RFC 8032
  sodium_memzero(h, sizeof h);
  std::memcpy(sk.k.b.data(), a, 32);
  sodium_memzero(a, sizeof a);
  return public_of(sk, pk);
}

bool SodiumCrypto::sign(const SecretKey& sk, const uint8_t* msg, size_t n, Sig& out) const noexcept {
  if (!ok_) return false;
  const uint8_t* a = sk.k.b.data();
  PubKey A;
  if (!public_of(sk, A)) return false;
  uint8_t prefix[64], rh[64], r[32], kh[64], k[32], ka[32];
  Sha512().up(kNonceLabel, sizeof kNonceLabel - 1).up(&kZero, 1).up(a, 32).fin(prefix);
  Sha512().up(prefix, 32).up(msg, n).fin(rh);
  crypto_core_ed25519_scalar_reduce(r, rh);
  bool ok = crypto_scalarmult_ed25519_base_noclamp(out.b.data(), r) == 0;  // R (fails only if r == 0)
  if (ok) {
    Sha512().up(out.b.data(), 32).up(A.b.data(), 32).up(msg, n).fin(kh);
    crypto_core_ed25519_scalar_reduce(k, kh);
    crypto_core_ed25519_scalar_mul(ka, k, a);
    crypto_core_ed25519_scalar_add(out.b.data() + 32, r, ka);  // S = r + k*a mod L
  }
  sodium_memzero(prefix, sizeof prefix);
  sodium_memzero(rh, sizeof rh);
  sodium_memzero(r, sizeof r);
  sodium_memzero(ka, sizeof ka);
  return ok;
}

bool SodiumCrypto::verify(const PubKey& pk, const uint8_t* msg, size_t n, const Sig& sig) const noexcept {
  if (!ok_) return false;
  return crypto_sign_verify_detached(sig.b.data(), msg, n, pk.b.data()) == 0;
}

bool SodiumCrypto::kdf(const uint8_t* pw, size_t pwn, const uint8_t* salt, size_t saltn, Hash32& out) const noexcept {
  if (!ok_) return false;
  uint8_t s16[16];
  if (saltn == 16) {
    std::memcpy(s16, salt, 16);
  } else {
    crypto_generichash_state st;
    crypto_generichash_init(&st, nullptr, 0, 16);
    crypto_generichash_update(&st, reinterpret_cast<const uint8_t*>(kKdfSaltLabel), sizeof kKdfSaltLabel);
    crypto_generichash_update(&st, salt, saltn);
    crypto_generichash_final(&st, s16, 16);
  }
  return argon2id(out.b.data(), 32, pw, pwn, s16, kdf_.opslimit, kdf_.memlimit);
}

bool SodiumCrypto::dh_raw(const SecretKey& mine, const PubKey& theirs, uint8_t u[32]) noexcept {
  if (!scalar_ok(mine.k.b.data())) return false;
  uint8_t p[32];
  // Rejects non-canonical, small-order and non-prime-order-subgroup points and an identity result.
  if (crypto_scalarmult_ed25519_noclamp(p, mine.k.b.data(), theirs.b.data()) != 0) return false;
  bool ok = crypto_sign_ed25519_pk_to_curve25519(u, p) == 0;  // u = (1+y)/(1-y): the X25519 value
  sodium_memzero(p, sizeof p);
  return ok;
}

bool SodiumCrypto::dh(const SecretKey& mine, const PubKey& theirs, Hash32& shared) const noexcept {
  if (!ok_) return false;
  uint8_t u[32];
  PubKey me;
  if (!public_of(mine, me) || !dh_raw(mine, theirs, u)) return false;
  const PubKey& lo = me < theirs ? me : theirs;
  const PubKey& hi = me < theirs ? theirs : me;
  uint8_t info[sizeof kX25519Label - 1 + 64];
  std::memcpy(info, kX25519Label, sizeof kX25519Label - 1);
  std::memcpy(info + sizeof kX25519Label - 1, lo.b.data(), 32);
  std::memcpy(info + sizeof kX25519Label - 1 + 32, hi.b.data(), 32);
  bool ok = hkdf_sha256(reinterpret_cast<const uint8_t*>(kX25519Label), sizeof kX25519Label - 1, u, 32, info,
                        sizeof info, shared.b.data(), 32);
  sodium_memzero(u, sizeof u);
  return ok;
}

bool SodiumCrypto::blind_scalar(const PubKey& pk, const Hash32& tweak, uint8_t s[32]) noexcept {
  uint8_t h[64];
  Sha512().up(kBlindLabel, sizeof kBlindLabel - 1).up(&kZero, 1).up(pk.b.data(), 32).up(tweak.b.data(), 32).fin(h);
  crypto_core_ed25519_scalar_reduce(s, h);
  return !sodium_is_zero(s, 32);
}

bool SodiumCrypto::blind_public(const PubKey& pk, const Hash32& tweak, PubKey& out) const noexcept {
  if (!ok_) return false;
  uint8_t s[32];
  if (!blind_scalar(pk, tweak, s)) return false;
  return crypto_scalarmult_ed25519_noclamp(out.b.data(), s, pk.b.data()) == 0;
}

bool SodiumCrypto::blind_secret(const SecretKey& sk, const Hash32& tweak, SecretKey& out, PubKey& out_pk) noexcept {
  if (!ok_) return false;
  PubKey pk;
  uint8_t s[32];
  if (!public_of(sk, pk) || !blind_scalar(pk, tweak, s)) return false;
  SecretKey b;
  crypto_core_ed25519_scalar_mul(b.k.b.data(), s, sk.k.b.data());
  if (!public_of(b, out_pk)) return false;
  out = b;
  sodium_memzero(&b, sizeof b);
  return true;
}

bool SodiumCrypto::aead_seal(const Hash32& key, const Hash32& nonce, const Bytes& pt, Bytes& out) const noexcept {
  if (!ok_) return false;
  return xchacha_seal(key.b.data(), nonce.b.data(), nonce.b.data(), 32, pt.data(), pt.size(), out);
}

bool SodiumCrypto::aead_open(const Hash32& key, const Hash32& nonce, const Bytes& sealed, Bytes& out) const noexcept {
  if (!ok_) return false;
  return xchacha_open(key.b.data(), nonce.b.data(), nonce.b.data(), 32, sealed.data(), sealed.size(), out);
}

}  // namespace venom::crypto
