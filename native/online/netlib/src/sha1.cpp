#include "netlib/sha1.h"

#include <cstring>

namespace venom::net {

static inline uint32_t rol(uint32_t x, int n) { return (x << n) | (x >> (32 - n)); }

Id20 sha1(const uint8_t* data, size_t n) noexcept {
  uint32_t h[5] = {0x67452301u, 0xEFCDAB89u, 0x98BADCFEu, 0x10325476u, 0xC3D2E1F0u};
  uint64_t bitlen = uint64_t(n) * 8;
  size_t total = ((n + 9 + 63) / 64) * 64;
  uint8_t blk[64];
  for (size_t off = 0; off < total; off += 64) {
    for (size_t i = 0; i < 64; ++i) {
      size_t k = off + i;
      uint8_t v;
      if (k < n)
        v = data[k];
      else if (k == n)
        v = 0x80;
      else if (k >= total - 8)
        v = uint8_t(bitlen >> (8 * (total - 1 - k)));
      else
        v = 0;
      blk[i] = v;
    }
    uint32_t w[80];
    for (int i = 0; i < 16; ++i)
      w[i] = (uint32_t(blk[4 * i]) << 24) | (uint32_t(blk[4 * i + 1]) << 16) | (uint32_t(blk[4 * i + 2]) << 8) |
             blk[4 * i + 3];
    for (int i = 16; i < 80; ++i) w[i] = rol(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
    uint32_t a = h[0], b = h[1], c = h[2], d = h[3], e = h[4];
    for (int i = 0; i < 80; ++i) {
      uint32_t f, k;
      if (i < 20) {
        f = (b & c) | (~b & d);
        k = 0x5A827999u;
      } else if (i < 40) {
        f = b ^ c ^ d;
        k = 0x6ED9EBA1u;
      } else if (i < 60) {
        f = (b & c) | (b & d) | (c & d);
        k = 0x8F1BBCDCu;
      } else {
        f = b ^ c ^ d;
        k = 0xCA62C1D6u;
      }
      uint32_t t = rol(a, 5) + f + e + k + w[i];
      e = d;
      d = c;
      c = rol(b, 30);
      b = a;
      a = t;
    }
    h[0] += a;
    h[1] += b;
    h[2] += c;
    h[3] += d;
    h[4] += e;
  }
  Id20 out;
  for (int i = 0; i < 5; ++i)
    for (int j = 0; j < 4; ++j) out[4 * i + j] = uint8_t(h[i] >> (24 - 8 * j));
  return out;
}

std::string id_str(const Id20& id) { return std::string(reinterpret_cast<const char*>(id.data()), 20); }
bool id_from(const std::string& s, Id20& out) {
  if (s.size() != 20) return false;
  std::memcpy(out.data(), s.data(), 20);
  return true;
}
std::string id_hex(const Id20& id, size_t nbytes) {
  static const char* d = "0123456789abcdef";
  std::string s;
  for (size_t i = 0; i < nbytes && i < 20; ++i) {
    s.push_back(d[id[i] >> 4]);
    s.push_back(d[id[i] & 15]);
  }
  return s;
}

}  // namespace venom::net
