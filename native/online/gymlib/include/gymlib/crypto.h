// Crypto backend interface. The library never calls a concrete primitive
// except SHA-256 (used for canonical hashing through ICrypto::hash).
//
// Production backend (pending approval to vendor libsodium):
//   sign/verify = Ed25519, dh = X25519 (from the Ed25519 key via the
//   birational map + HKDF "venom-x25519-v1"), kdf = Argon2id(64 MiB, t=3, p=1),
//   blind_* = Ed25519 public key blinding (if confirmed in M4a; see
//   DECISIONS.md D-CRYPTO-2).
// Test backend: FakeCrypto (gymlib/fake_crypto.h), deterministic, NOT secure.
#pragma once
#include <cstddef>
#include <cstdint>

#include "gymlib/bytes.h"

namespace venom::gym {

struct SecretKey {
  Hash32 k;  // opaque to the library
};

class ICrypto {
 public:
  virtual ~ICrypto() = default;
  // SHA-256 of a byte string.
  virtual Hash32 hash(const uint8_t* data, size_t n) const noexcept = 0;
  // Deterministic key generation from a 32-byte seed.
  virtual bool keygen(const Hash32& seed, SecretKey& sk, PubKey& pk) noexcept = 0;
  virtual bool sign(const SecretKey& sk, const uint8_t* msg, size_t n, Sig& out) const noexcept = 0;
  virtual bool verify(const PubKey& pk, const uint8_t* msg, size_t n, const Sig& sig) const noexcept = 0;
  // Password / handle KDF (Argon2id in production).
  virtual bool kdf(const uint8_t* pw, size_t pwn, const uint8_t* salt, size_t saltn, Hash32& out) const noexcept = 0;
  // Static-static DH shared secret (X25519 in production).
  virtual bool dh(const SecretKey& mine, const PubKey& theirs, Hash32& shared) const noexcept = 0;
  // Ed25519 public key blinding for contact items (5.8). Backends that cannot
  // demonstrate a matching public/secret derivation return false from
  // supports_key_blinding(), and the library selects the fallback mode.
  virtual bool supports_key_blinding() const noexcept = 0;
  virtual bool blind_public(const PubKey& pk, const Hash32& tweak, PubKey& out) const noexcept = 0;
  virtual bool blind_secret(const SecretKey& sk, const Hash32& tweak, SecretKey& out, PubKey& out_pk) noexcept = 0;
  // AEAD for contact and wrapped-secret items (XChaCha20-Poly1305 in production).
  virtual bool aead_seal(const Hash32& key, const Hash32& nonce, const Bytes& plaintext, Bytes& out) const noexcept = 0;
  virtual bool aead_open(const Hash32& key, const Hash32& nonce, const Bytes& sealed, Bytes& out) const noexcept = 0;

  Hash32 hash(const Bytes& b) const noexcept { return hash(b.data(), b.size()); }
  bool sign(const SecretKey& sk, const Hash32& msg, Sig& out) const noexcept {
    return sign(sk, msg.b.data(), msg.b.size(), out);
  }
  bool verify(const PubKey& pk, const Hash32& msg, const Sig& s) const noexcept {
    return verify(pk, msg.b.data(), msg.b.size(), s);
  }
};

// Domain-separated hash: H(tag || 0x00 || data).
inline Hash32 hash_tagged(const ICrypto& c, const char* tag, const Bytes& data) noexcept {
  Bytes b;
  for (const char* p = tag; *p; ++p) b.push_back(uint8_t(*p));
  b.push_back(0);
  b.insert(b.end(), data.begin(), data.end());
  return c.hash(b);
}

}  // namespace venom::gym
