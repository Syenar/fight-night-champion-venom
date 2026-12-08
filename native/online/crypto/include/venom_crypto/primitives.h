// Venom Online real cryptography: thin, checked wrappers over libsodium 1.0.22.
// Every function returns false (or an empty result) on failure and never
// throws. Call venom::crypto::init() once before use (it is also called by
// every SodiumCrypto / CPace / SodiumRandom constructor).
#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace venom::crypto {

using Bytes = std::vector<uint8_t>;

// sodium_init() once (thread-safe; libsodium guards it). False if libsodium
// could not initialise (no usable OS RNG).
bool init() noexcept;
// "1.0.22" for this build.
const char* sodium_version() noexcept;

// ---- hashes ----
void sha256(const uint8_t* m, size_t n, uint8_t out[32]) noexcept;
void sha512(const uint8_t* m, size_t n, uint8_t out[64]) noexcept;
// BLAKE2b with 1..64-byte output and an optional 16..64-byte key (crypto_generichash).
bool blake2b(uint8_t* out, size_t outlen, const uint8_t* m, size_t n, const uint8_t* key = nullptr,
             size_t keylen = 0) noexcept;

// ---- HKDF-SHA-256 (RFC 5869) ----
bool hkdf_sha256_extract(const uint8_t* salt, size_t saltn, const uint8_t* ikm, size_t ikmn,
                         uint8_t prk[32]) noexcept;
bool hkdf_sha256_expand(const uint8_t prk[32], const uint8_t* info, size_t infon, uint8_t* out,
                        size_t outlen) noexcept;  // outlen <= 255*32
bool hkdf_sha256(const uint8_t* salt, size_t saltn, const uint8_t* ikm, size_t ikmn, const uint8_t* info,
                 size_t infon, uint8_t* out, size_t outlen) noexcept;

// ---- Ed25519 (RFC 8032, libsodium crypto_sign) ----
// sk64 = seed || pk (libsodium layout).
bool ed25519_seed_keypair(const uint8_t seed[32], uint8_t pk[32], uint8_t sk64[64]) noexcept;
bool ed25519_sign_rfc8032(const uint8_t sk64[64], const uint8_t* m, size_t n, uint8_t sig[64]) noexcept;
bool ed25519_verify(const uint8_t pk[32], const uint8_t* m, size_t n, const uint8_t sig[64]) noexcept;
// Birational map (crypto_sign_ed25519_{pk,sk}_to_curve25519).
bool ed25519_pk_to_x25519(const uint8_t ed_pk[32], uint8_t x_pk[32]) noexcept;
bool ed25519_sk_to_x25519(const uint8_t sk64[64], uint8_t x_sk[32]) noexcept;

// ---- X25519 (RFC 7748) ----
// Fails (returns false) when the result is all-zero (small-order input).
bool x25519(const uint8_t scalar[32], const uint8_t u[32], uint8_t out[32]) noexcept;
bool x25519_base(const uint8_t scalar[32], uint8_t out[32]) noexcept;

// ---- XChaCha20-Poly1305-IETF (draft-irtf-cfrg-xchacha) ----
// Output / input = ciphertext || 16-byte tag.
bool xchacha_seal(const uint8_t key[32], const uint8_t nonce[24], const uint8_t* ad, size_t adn, const uint8_t* pt,
                  size_t ptn, Bytes& out) noexcept;
bool xchacha_open(const uint8_t key[32], const uint8_t nonce[24], const uint8_t* ad, size_t adn, const uint8_t* ct,
                  size_t ctn, Bytes& out) noexcept;

// ---- Argon2id v1.3 (RFC 9106; libsodium crypto_pwhash, p = 1) ----
// Design parameters (3.2): 64 MiB, t = 3, p = 1.
constexpr uint64_t kArgonOpsDesign = 3;
constexpr size_t kArgonMemDesign = size_t(64) << 20;
bool argon2id(uint8_t* out, size_t outlen, const uint8_t* pw, size_t pwn, const uint8_t salt[16], uint64_t ops,
              size_t mem) noexcept;

// ---- CSPRNG (libsodium randombytes: RtlGenRandom on Windows) ----
void random_bytes(uint8_t* out, size_t n) noexcept;

// ---- Passphrase-encrypted export (3.1: Argon2id + AEAD) ----
// Envelope: "VNX1" | u32be ops | u32be mem_kib | salt[16] | nonce[24] | XChaCha20-Poly1305(ct||tag)
// with the 52-byte header as associated data. Open refuses parameters above
// t = 16 / 1 GiB (no attacker-chosen memory blow-up) and below t = 1 / 8 MiB.
bool passphrase_seal(const std::string& passphrase, const uint8_t* pt, size_t ptn, Bytes& out,
                     uint64_t ops = kArgonOpsDesign, size_t mem = kArgonMemDesign) noexcept;
bool passphrase_open(const std::string& passphrase, const Bytes& envelope, Bytes& out) noexcept;

// ---- Windows DPAPI at-rest protection (3.1) ----
// User scope by default (CryptProtectData, UI forbidden). `entropy` is an
// optional secondary secret (e.g. a purpose label). Returns false off Windows.
bool dpapi_protect(const uint8_t* pt, size_t ptn, const uint8_t* entropy, size_t entn, Bytes& out) noexcept;
bool dpapi_unprotect(const Bytes& blob, const uint8_t* entropy, size_t entn, Bytes& out) noexcept;

// Constant-time compare / wipe.
bool equal_ct(const uint8_t* a, const uint8_t* b, size_t n) noexcept;
void wipe(void* p, size_t n) noexcept;

}  // namespace venom::crypto
