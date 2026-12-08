// Venom gym library: byte containers and canonical encoding primitives.
// Canonical encoding: big-endian fixed-width integers, u32 length/count
// prefixes, no optional padding. Every encode is deterministic, and every
// decode is strict (trailing bytes or over-limit counts fail).
#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace venom::gym {

using Bytes = std::vector<uint8_t>;

struct Hash32 {
  std::array<uint8_t, 32> b{};
  bool is_zero() const noexcept {
    for (uint8_t x : b)
      if (x) return false;
    return true;
  }
  friend bool operator==(const Hash32& x, const Hash32& y) noexcept { return x.b == y.b; }
  friend bool operator!=(const Hash32& x, const Hash32& y) noexcept { return x.b != y.b; }
  friend bool operator<(const Hash32& x, const Hash32& y) noexcept { return x.b < y.b; }
  friend bool operator>(const Hash32& x, const Hash32& y) noexcept { return y.b < x.b; }
  std::string hex(size_t nbytes = 32) const {
    static const char* d = "0123456789abcdef";
    std::string s;
    if (nbytes > 32) nbytes = 32;
    for (size_t i = 0; i < nbytes; ++i) {
      s.push_back(d[b[i] >> 4]);
      s.push_back(d[b[i] & 15]);
    }
    return s;
  }
  uint64_t prefix64() const noexcept {
    uint64_t v = 0;
    for (int i = 0; i < 8; ++i) v = (v << 8) | b[i];
    return v;
  }
};
using PubKey = Hash32;

struct Sig {
  std::array<uint8_t, 64> b{};
  friend bool operator==(const Sig& x, const Sig& y) noexcept { return x.b == y.b; }
  friend bool operator!=(const Sig& x, const Sig& y) noexcept { return x.b != y.b; }
};

class Writer {
 public:
  void u8(uint8_t v) { out_.push_back(v); }
  void boolean(bool v) { u8(v ? 1 : 0); }
  void u16(uint16_t v) {
    u8(uint8_t(v >> 8));
    u8(uint8_t(v));
  }
  void u32(uint32_t v) {
    for (int i = 3; i >= 0; --i) u8(uint8_t(v >> (8 * i)));
  }
  void u64(uint64_t v) {
    for (int i = 7; i >= 0; --i) u8(uint8_t(v >> (8 * i)));
  }
  void i64(int64_t v) { u64(uint64_t(v)); }
  void h(const Hash32& x) { out_.insert(out_.end(), x.b.begin(), x.b.end()); }
  void sig(const Sig& s) { out_.insert(out_.end(), s.b.begin(), s.b.end()); }
  void raw(const uint8_t* p, size_t n) { out_.insert(out_.end(), p, p + n); }
  void bytes(const Bytes& v) {
    u32(uint32_t(v.size()));
    out_.insert(out_.end(), v.begin(), v.end());
  }
  void str(const std::string& s) {
    u32(uint32_t(s.size()));
    out_.insert(out_.end(), s.begin(), s.end());
  }
  const Bytes& data() const { return out_; }
  Bytes take() { return std::move(out_); }
  size_t size() const { return out_.size(); }

 private:
  Bytes out_;
};

class Reader {
 public:
  Reader(const uint8_t* p, size_t n) : p_(p), n_(n) {}
  explicit Reader(const Bytes& b) : p_(b.data()), n_(b.size()) {}
  bool ok() const { return ok_; }
  bool finish() const { return ok_ && pos_ == n_; }
  void fail() { ok_ = false; }
  uint8_t u8() {
    if (!need(1)) return 0;
    return p_[pos_++];
  }
  bool boolean() {
    uint8_t v = u8();
    if (v > 1) ok_ = false;
    return v == 1;
  }
  uint16_t u16() {
    uint16_t v = 0;
    for (int i = 0; i < 2; ++i) v = uint16_t((v << 8) | u8());
    return v;
  }
  uint32_t u32() {
    uint32_t v = 0;
    for (int i = 0; i < 4; ++i) v = (v << 8) | u8();
    return v;
  }
  uint64_t u64() {
    uint64_t v = 0;
    for (int i = 0; i < 8; ++i) v = (v << 8) | u8();
    return v;
  }
  int64_t i64() { return int64_t(u64()); }
  Hash32 h() {
    Hash32 x;
    if (!need(32)) return x;
    std::memcpy(x.b.data(), p_ + pos_, 32);
    pos_ += 32;
    return x;
  }
  Sig sig() {
    Sig s;
    if (!need(64)) return s;
    std::memcpy(s.b.data(), p_ + pos_, 64);
    pos_ += 64;
    return s;
  }
  // Count prefix with an upper bound (fails the reader when exceeded).
  uint32_t count(uint32_t max) {
    uint32_t c = u32();
    if (c > max) {
      ok_ = false;
      return 0;
    }
    return c;
  }
  Bytes bytes(uint32_t max) {
    uint32_t c = count(max);
    Bytes v;
    if (!ok_ || !need(c)) return v;
    v.assign(p_ + pos_, p_ + pos_ + c);
    pos_ += c;
    return v;
  }
  std::string str(uint32_t max) {
    Bytes v = bytes(max);
    return std::string(v.begin(), v.end());
  }
  size_t remaining() const { return n_ - pos_; }

 private:
  bool need(size_t k) {
    if (!ok_ || n_ - pos_ < k) {
      ok_ = false;
      return false;
    }
    return true;
  }
  const uint8_t* p_;
  size_t n_;
  size_t pos_ = 0;
  bool ok_ = true;
};

}  // namespace venom::gym
