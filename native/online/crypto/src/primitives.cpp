#include "venom_crypto/primitives.h"

#include <sodium.h>

#include <cstring>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <dpapi.h>
#pragma comment(lib, "crypt32.lib")
#endif

namespace venom::crypto {

bool init() noexcept { return sodium_init() >= 0; }
const char* sodium_version() noexcept { return sodium_version_string(); }

void sha256(const uint8_t* m, size_t n, uint8_t out[32]) noexcept { crypto_hash_sha256(out, m, n); }
void sha512(const uint8_t* m, size_t n, uint8_t out[64]) noexcept { crypto_hash_sha512(out, m, n); }

bool blake2b(uint8_t* out, size_t outlen, const uint8_t* m, size_t n, const uint8_t* key, size_t keylen) noexcept {
  if (outlen < crypto_generichash_BYTES_MIN || outlen > crypto_generichash_BYTES_MAX) return false;
  if (key && (keylen < crypto_generichash_KEYBYTES_MIN || keylen > crypto_generichash_KEYBYTES_MAX)) return false;
  return crypto_generichash(out, outlen, m, n, key, key ? keylen : 0) == 0;
}

bool hkdf_sha256_extract(const uint8_t* salt, size_t saltn, const uint8_t* ikm, size_t ikmn,
                         uint8_t prk[32]) noexcept {
  return crypto_kdf_hkdf_sha256_extract(prk, salt, saltn, ikm, ikmn) == 0;
}

bool hkdf_sha256_expand(const uint8_t prk[32], const uint8_t* info, size_t infon, uint8_t* out,
                        size_t outlen) noexcept {
  if (outlen > crypto_kdf_hkdf_sha256_BYTES_MAX) return false;
  return crypto_kdf_hkdf_sha256_expand(out, outlen, reinterpret_cast<const char*>(info), infon, prk) == 0;
}

bool hkdf_sha256(const uint8_t* salt, size_t saltn, const uint8_t* ikm, size_t ikmn, const uint8_t* info,
                 size_t infon, uint8_t* out, size_t outlen) noexcept {
  uint8_t prk[32];
  bool ok = hkdf_sha256_extract(salt, saltn, ikm, ikmn, prk) && hkdf_sha256_expand(prk, info, infon, out, outlen);
  sodium_memzero(prk, sizeof prk);
  return ok;
}

bool ed25519_seed_keypair(const uint8_t seed[32], uint8_t pk[32], uint8_t sk64[64]) noexcept {
  return crypto_sign_seed_keypair(pk, sk64, seed) == 0;
}

bool ed25519_sign_rfc8032(const uint8_t sk64[64], const uint8_t* m, size_t n, uint8_t sig[64]) noexcept {
  return crypto_sign_detached(sig, nullptr, m, n, sk64) == 0;
}

bool ed25519_verify(const uint8_t pk[32], const uint8_t* m, size_t n, const uint8_t sig[64]) noexcept {
  return crypto_sign_verify_detached(sig, m, n, pk) == 0;
}

bool ed25519_pk_to_x25519(const uint8_t ed_pk[32], uint8_t x_pk[32]) noexcept {
  return crypto_sign_ed25519_pk_to_curve25519(x_pk, ed_pk) == 0;
}

bool ed25519_sk_to_x25519(const uint8_t sk64[64], uint8_t x_sk[32]) noexcept {
  return crypto_sign_ed25519_sk_to_curve25519(x_sk, sk64) == 0;
}

bool x25519(const uint8_t scalar[32], const uint8_t u[32], uint8_t out[32]) noexcept {
  return crypto_scalarmult_curve25519(out, scalar, u) == 0;
}

bool x25519_base(const uint8_t scalar[32], uint8_t out[32]) noexcept {
  return crypto_scalarmult_curve25519_base(out, scalar) == 0;
}

bool xchacha_seal(const uint8_t key[32], const uint8_t nonce[24], const uint8_t* ad, size_t adn, const uint8_t* pt,
                  size_t ptn, Bytes& out) noexcept {
  out.resize(ptn + crypto_aead_xchacha20poly1305_ietf_ABYTES);
  unsigned long long clen = 0;
  if (crypto_aead_xchacha20poly1305_ietf_encrypt(out.data(), &clen, pt, ptn, ad, adn, nullptr, nonce, key) != 0) {
    out.clear();
    return false;
  }
  out.resize(size_t(clen));
  return true;
}

bool xchacha_open(const uint8_t key[32], const uint8_t nonce[24], const uint8_t* ad, size_t adn, const uint8_t* ct,
                  size_t ctn, Bytes& out) noexcept {
  if (ctn < crypto_aead_xchacha20poly1305_ietf_ABYTES) return false;
  out.resize(ctn - crypto_aead_xchacha20poly1305_ietf_ABYTES);
  unsigned long long mlen = 0;
  if (crypto_aead_xchacha20poly1305_ietf_decrypt(out.data(), &mlen, nullptr, ct, ctn, ad, adn, nonce, key) != 0) {
    out.clear();
    return false;
  }
  out.resize(size_t(mlen));
  return true;
}

bool argon2id(uint8_t* out, size_t outlen, const uint8_t* pw, size_t pwn, const uint8_t salt[16], uint64_t ops,
              size_t mem) noexcept {
  if (outlen < crypto_pwhash_argon2id_BYTES_MIN) return false;
  return crypto_pwhash_argon2id(out, outlen, reinterpret_cast<const char*>(pw), pwn, salt, ops, mem,
                                crypto_pwhash_argon2id_ALG_ARGON2ID13) == 0;
}

void random_bytes(uint8_t* out, size_t n) noexcept { randombytes_buf(out, n); }

static void put32(uint8_t* p, uint32_t v) {
  p[0] = uint8_t(v >> 24);
  p[1] = uint8_t(v >> 16);
  p[2] = uint8_t(v >> 8);
  p[3] = uint8_t(v);
}
static uint32_t get32(const uint8_t* p) {
  return (uint32_t(p[0]) << 24) | (uint32_t(p[1]) << 16) | (uint32_t(p[2]) << 8) | uint32_t(p[3]);
}

constexpr size_t kEnvHeader = 4 + 4 + 4 + 16 + 24;

bool passphrase_seal(const std::string& pass, const uint8_t* pt, size_t ptn, Bytes& out, uint64_t ops,
                     size_t mem) noexcept {
  if (ops < 1 || ops > 16 || mem < (size_t(8) << 20) || mem > (size_t(1) << 30) || (mem & 1023)) return false;
  uint8_t hdr[kEnvHeader];
  std::memcpy(hdr, "VNX1", 4);
  put32(hdr + 4, uint32_t(ops));
  put32(hdr + 8, uint32_t(mem >> 10));
  randombytes_buf(hdr + 12, 16 + 24);
  uint8_t key[32];
  if (!argon2id(key, 32, reinterpret_cast<const uint8_t*>(pass.data()), pass.size(), hdr + 12, ops, mem)) return false;
  Bytes ct;
  bool ok = xchacha_seal(key, hdr + 28, hdr, kEnvHeader, pt, ptn, ct);
  sodium_memzero(key, sizeof key);
  if (!ok) return false;
  out.assign(hdr, hdr + kEnvHeader);
  out.insert(out.end(), ct.begin(), ct.end());
  return true;
}

bool passphrase_open(const std::string& pass, const Bytes& env, Bytes& out) noexcept {
  if (env.size() < kEnvHeader + crypto_aead_xchacha20poly1305_ietf_ABYTES) return false;
  if (std::memcmp(env.data(), "VNX1", 4) != 0) return false;
  uint64_t ops = get32(env.data() + 4);
  uint64_t mem = uint64_t(get32(env.data() + 8)) << 10;
  if (ops < 1 || ops > 16 || mem < (uint64_t(8) << 20) || mem > (uint64_t(1) << 30)) return false;
  uint8_t key[32];
  if (!argon2id(key, 32, reinterpret_cast<const uint8_t*>(pass.data()), pass.size(), env.data() + 12, ops,
                size_t(mem)))
    return false;
  bool ok = xchacha_open(key, env.data() + 28, env.data(), kEnvHeader, env.data() + kEnvHeader,
                         env.size() - kEnvHeader, out);
  sodium_memzero(key, sizeof key);
  return ok;
}

#ifdef _WIN32
bool dpapi_protect(const uint8_t* pt, size_t ptn, const uint8_t* ent, size_t entn, Bytes& out) noexcept {
  DATA_BLOB in{DWORD(ptn), const_cast<BYTE*>(pt)};
  DATA_BLOB e{DWORD(entn), const_cast<BYTE*>(ent)};
  DATA_BLOB res{};
  if (!CryptProtectData(&in, L"venom", ent ? &e : nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &res))
    return false;
  out.assign(res.pbData, res.pbData + res.cbData);
  LocalFree(res.pbData);
  return true;
}

bool dpapi_unprotect(const Bytes& blob, const uint8_t* ent, size_t entn, Bytes& out) noexcept {
  DATA_BLOB in{DWORD(blob.size()), const_cast<BYTE*>(blob.data())};
  DATA_BLOB e{DWORD(entn), const_cast<BYTE*>(ent)};
  DATA_BLOB res{};
  if (!CryptUnprotectData(&in, nullptr, ent ? &e : nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &res))
    return false;
  out.assign(res.pbData, res.pbData + res.cbData);
  SecureZeroMemory(res.pbData, res.cbData);
  LocalFree(res.pbData);
  return true;
}
#else
bool dpapi_protect(const uint8_t*, size_t, const uint8_t*, size_t, Bytes&) noexcept { return false; }
bool dpapi_unprotect(const Bytes&, const uint8_t*, size_t, Bytes&) noexcept { return false; }
#endif

bool equal_ct(const uint8_t* a, const uint8_t* b, size_t n) noexcept { return sodium_memcmp(a, b, n) == 0; }
void wipe(void* p, size_t n) noexcept { sodium_memzero(p, n); }

}  // namespace venom::crypto
