// Inline SHA-256 and HMAC-SHA-256 (FIPS 180-4 / RFC 2104). No global state.
#pragma once
#include <cstddef>
#include <cstdint>

#include "gymlib/bytes.h"

namespace venom::gym {

class Sha256 {
 public:
  Sha256() noexcept { reset(); }
  void reset() noexcept;
  void update(const uint8_t* data, size_t n) noexcept;
  void update(const Bytes& b) noexcept { update(b.data(), b.size()); }
  Hash32 finish() noexcept;
  static Hash32 digest(const uint8_t* data, size_t n) noexcept {
    Sha256 s;
    s.update(data, n);
    return s.finish();
  }
  static Hash32 digest(const Bytes& b) noexcept { return digest(b.data(), b.size()); }

 private:
  void block(const uint8_t* p) noexcept;
  uint32_t h_[8];
  uint8_t buf_[64];
  size_t buflen_;
  uint64_t total_;
};

Hash32 hmac_sha256(const uint8_t* key, size_t keylen, const uint8_t* msg, size_t msglen) noexcept;

}  // namespace venom::gym
