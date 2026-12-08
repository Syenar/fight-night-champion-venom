// Venom network library (M3): shared types and injected interfaces.
// Reuses the gym library's byte containers, codec and crypto interface.
// Rules (as gymlib): C++17, no exceptions, no global mutable state; clock,
// randomness, storage, sockets, DNS, HTTP and crypto are injected.
#pragma once
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "gymlib/bytes.h"
#include "gymlib/crypto.h"
#include "gymlib/env.h"
#include "gymlib/keys.h"
#include "netlib/addr.h"

namespace venom::net {

using gym::Bytes;
using gym::Hash32;
using gym::ICrypto;
using gym::IClock;
using gym::IStorage;
using gym::KeyPair;
using gym::PubKey;
using gym::Reader;
using gym::SecretKey;
using gym::Sig;
using gym::Writer;

// Randomness (OS CSPRNG in production; seeded deterministic stream in tests).
class IRandom {
 public:
  virtual ~IRandom() = default;
  virtual void fill(uint8_t* out, size_t n) noexcept = 0;
  uint64_t u64() noexcept {
    uint8_t b[8];
    fill(b, 8);
    uint64_t v = 0;
    for (int i = 0; i < 8; ++i) v = (v << 8) | b[i];
    return v;
  }
  uint32_t below(uint32_t n) noexcept { return n ? uint32_t(u64() % n) : 0; }
  Hash32 h32() noexcept {
    Hash32 h;
    fill(h.b.data(), 32);
    return h;
  }
};

// One received datagram on the multiplexed socket.
struct Datagram {
  Addr from;
  Bytes data;
};

// The single multiplexed UDP socket (dual-stack IPv4 + IPv6). Non-blocking.
class IUdpSocket {
 public:
  virtual ~IUdpSocket() = default;
  virtual bool send_to(const Addr& dst, const uint8_t* p, size_t n) noexcept = 0;
  virtual bool recv(Datagram& out) noexcept = 0;
  virtual uint16_t local_port() const noexcept = 0;
};

// Local interface and gateway information (from the OS in production).
struct NetInfo {
  std::vector<Addr> interfaces;  // port 0; v4 and v6 unicast addresses
  Addr gateway4;                 // default IPv4 gateway (port 0), family 0 if none
};
class INetInfo {
 public:
  virtual ~INetInfo() = default;
  virtual NetInfo get() const noexcept = 0;
};

// DNS for the configured bootstrap / STUN host names only (the OS resolver).
class IResolver {
 public:
  virtual ~IResolver() = default;
  virtual bool resolve(const std::string& name, std::vector<Addr>& out) noexcept = 0;
};

// Minimal blocking HTTP/1.1 exchange over TCP for the UPnP router only
// (device description GET and SOAP POST). `request` is a full raw request;
// `response` the full raw response. The caller enforces the LAN allowlist
// before calling.
class IHttp {
 public:
  virtual ~IHttp() = default;
  virtual bool request(const Addr& server, const std::string& request, std::string& response) noexcept = 0;
};

// Persisted monotonic BEP 44 sequence: wall-clock milliseconds, never below
// the last persisted value + 1 (5.8). Persisted before it is returned.
class SeqSource {
 public:
  SeqSource(IStorage& st, const IClock& clock, std::string key = "ud/net/bep44_seq")
      : st_(st), clock_(clock), key_(std::move(key)) {}
  bool next(uint64_t& out) noexcept {
    uint64_t last = 0;
    Bytes b;
    if (st_.get(key_, b)) {
      Reader r(b);
      last = r.u64();
      if (!r.finish()) last = 0;
    }
    uint64_t now = clock_.now_ms();
    uint64_t v = now > last ? now : last + 1;
    Writer w;
    w.u64(v);
    if (!st_.put(key_, w.data())) return false;
    st_.fsync();
    out = v;
    return true;
  }

 private:
  IStorage& st_;
  const IClock& clock_;
  std::string key_;
};

inline Bytes to_bytes(const std::string& s) { return Bytes(s.begin(), s.end()); }
inline std::string to_string(const Bytes& b) { return std::string(b.begin(), b.end()); }

}  // namespace venom::net
