// TEST-ONLY deterministic fake crypto backend. NOT SECURE.
//
// - Signatures: HMAC-SHA-256(sk, msg) || HMAC-SHA-256(sk, 0x01 || msg).
//   Verification looks the secret key up in this instance's key registry, so
//   only keys generated through this instance can sign: a forger that does not
//   hold a key cannot produce a verifying signature (the property the
//   simulator's forgery scenarios rely on).
// - DH: H("dh" || min(pkA,pkB) || max(pkA,pkB)), after checking that the
//   caller holds the secret key of its side.
// - KDF: 1024 rounds of HMAC-SHA-256 (Argon2id stand-in).
// - Key blinding: reported unsupported, so the library selects the fallback
//   contact-key mode (epoch public key published in the chain).
#pragma once
#include <map>

#include "gymlib/crypto.h"

namespace venom::gym {

class FakeCrypto final : public ICrypto {
 public:
  using ICrypto::hash;
  using ICrypto::sign;
  using ICrypto::verify;
  Hash32 hash(const uint8_t* data, size_t n) const noexcept override;
  bool keygen(const Hash32& seed, SecretKey& sk, PubKey& pk) noexcept override;
  bool sign(const SecretKey& sk, const uint8_t* msg, size_t n, Sig& out) const noexcept override;
  bool verify(const PubKey& pk, const uint8_t* msg, size_t n, const Sig& sig) const noexcept override;
  bool kdf(const uint8_t* pw, size_t pwn, const uint8_t* salt, size_t saltn, Hash32& out) const noexcept override;
  bool dh(const SecretKey& mine, const PubKey& theirs, Hash32& shared) const noexcept override;
  bool supports_key_blinding() const noexcept override { return false; }
  bool blind_public(const PubKey&, const Hash32&, PubKey&) const noexcept override { return false; }
  bool blind_secret(const SecretKey&, const Hash32&, SecretKey&, PubKey&) noexcept override { return false; }
  // HMAC-SHA-256 counter-mode keystream + HMAC tag (encrypt-then-MAC). Test only.
  bool aead_seal(const Hash32& key, const Hash32& nonce, const Bytes& pt, Bytes& out) const noexcept override;
  bool aead_open(const Hash32& key, const Hash32& nonce, const Bytes& sealed, Bytes& out) const noexcept override;

  size_t registry_size() const noexcept { return registry_.size(); }

 private:
  PubKey pub_of(const SecretKey& sk) const noexcept;
  std::map<PubKey, SecretKey> registry_;
};

}  // namespace venom::gym
