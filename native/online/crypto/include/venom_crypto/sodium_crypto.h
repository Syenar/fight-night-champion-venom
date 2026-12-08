// Production gym::ICrypto backend on libsodium 1.0.22 (replaces the test-only
// FakeCrypto / PortableFakeCrypto / CrossProcessTestCrypto). Stateless and
// thread-safe: every method is a pure function of its arguments, so any
// process verifies any other process's signatures.
//
//   hash        SHA-256 (canonical hashing; byte-identical to gym::Sha256)
//   keygen      Ed25519 from a 32-byte seed. SecretKey holds the Ed25519
//               secret SCALAR a = clamp(SHA-512(seed)[0..32]) mod L (32 bytes;
//               see DECISIONS.md C-2). pk = a*B is the RFC 8032 public key of
//               that seed.
//   sign        Ed25519 signature by scalar a (R = r*B, S = r + H(R,A,M)*a)
//               with the deterministic nonce key SHA-512("venom.ed25519.nonce.v1"
//               || 0 || a)[0..32]. Signatures are standard Ed25519: any RFC 8032
//               verifier (libsodium, OpenSSL, BEP 44 nodes) accepts them. They
//               are not byte-identical to RFC 8032 signatures of the seed.
//   verify      crypto_sign_verify_detached (RFC 8032 + libsodium's
//               canonical / small-order checks)
//   dh          X25519 between Ed25519 keys through the birational map, then
//               HKDF-SHA-256 with label "venom-x25519-v1" (5.8): equal to
//               X25519(sk_to_curve25519(seed), pk_to_curve25519(peer)) before
//               the HKDF step. Peer keys must be canonical, prime-order points.
//   kdf         Argon2id v1.3, 32-byte output, design parameters 64 MiB, t=3,
//               p=1 by default (3.2). A salt that is not 16 bytes is first
//               compressed to 16 with BLAKE2b (netlib always passes 16).
//   blind_*     Scalar-multiplication key blinding (5.8 contact keys):
//               s = SHA-512("venom.ed25519.blind.v1" || 0 || pk || tweak) mod L,
//               pk' = s*pk, a' = s*a mod L. Public and secret derivations agree.
//   aead_*      XChaCha20-Poly1305-IETF: nonce = first 24 bytes of the 32-byte
//               nonce, associated data = the whole 32-byte nonce. 16-byte tag.
#pragma once
#include "gymlib/crypto.h"

namespace venom::crypto {

struct KdfParams {
  uint64_t opslimit = 3;               // Argon2id t
  size_t memlimit = size_t(64) << 20;  // bytes (64 MiB)
};

class SodiumCrypto : public gym::ICrypto {
 public:
  using ICrypto::hash;
  using ICrypto::sign;
  using ICrypto::verify;

  explicit SodiumCrypto(KdfParams kdf = {}) noexcept;
  // False if libsodium failed to initialise; every operation then fails.
  bool ok() const noexcept { return ok_; }
  const KdfParams& kdf_params() const noexcept { return kdf_; }

  gym::Hash32 hash(const uint8_t* data, size_t n) const noexcept override;
  bool keygen(const gym::Hash32& seed, gym::SecretKey& sk, gym::PubKey& pk) noexcept override;
  bool sign(const gym::SecretKey& sk, const uint8_t* msg, size_t n, gym::Sig& out) const noexcept override;
  bool verify(const gym::PubKey& pk, const uint8_t* msg, size_t n, const gym::Sig& sig) const noexcept override;
  bool kdf(const uint8_t* pw, size_t pwn, const uint8_t* salt, size_t saltn, gym::Hash32& out) const noexcept override;
  bool dh(const gym::SecretKey& mine, const gym::PubKey& theirs, gym::Hash32& shared) const noexcept override;
  bool supports_key_blinding() const noexcept override { return ok_; }
  bool blind_public(const gym::PubKey& pk, const gym::Hash32& tweak, gym::PubKey& out) const noexcept override;
  bool blind_secret(const gym::SecretKey& sk, const gym::Hash32& tweak, gym::SecretKey& out,
                    gym::PubKey& out_pk) noexcept override;
  bool aead_seal(const gym::Hash32& key, const gym::Hash32& nonce, const gym::Bytes& pt,
                 gym::Bytes& out) const noexcept override;
  bool aead_open(const gym::Hash32& key, const gym::Hash32& nonce, const gym::Bytes& sealed,
                 gym::Bytes& out) const noexcept override;

  // Public key of a SecretKey (a*B). False for a zero / non-canonical scalar.
  static bool public_of(const gym::SecretKey& sk, gym::PubKey& pk) noexcept;
  // The raw X25519 value u(a*P) before the HKDF step (tests / diagnostics).
  static bool dh_raw(const gym::SecretKey& mine, const gym::PubKey& theirs, uint8_t u[32]) noexcept;
  // The blinding scalar s for (pk, tweak) (tests / diagnostics).
  static bool blind_scalar(const gym::PubKey& pk, const gym::Hash32& tweak, uint8_t s[32]) noexcept;

 private:
  bool ok_;
  KdfParams kdf_;
};

}  // namespace venom::crypto
