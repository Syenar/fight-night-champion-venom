// The multiplexed socket: every Venom send goes through the allowlist, and
// every received datagram is classified (Venom frame, STUN, KRPC, NAT-PMP,
// SSDP) before it reaches a parser.
#pragma once
#include "netlib/allowlist.h"
#include "netlib/common.h"

namespace venom::net {

enum class RxKind : uint8_t { Unknown = 0, Venom, Stun, Krpc, NatPmp, Ssdp };

struct MuxStats {
  uint64_t sent = 0, blocked = 0, received = 0, dropped_unknown = 0;
  uint64_t blocked_by_kind[7] = {0, 0, 0, 0, 0, 0, 0};
};

class Mux {
 public:
  Mux(IUdpSocket& s, Allowlist& a, const IClock& c) : sock_(s), allow_(a), clock_(c) {}
  bool send(SendKind k, const Addr& to, const uint8_t* p, size_t n);
  bool send(SendKind k, const Addr& to, const Bytes& b) { return send(k, to, b.data(), b.size()); }
  bool send(SendKind k, const Addr& to, const std::string& s) {
    return send(k, to, reinterpret_cast<const uint8_t*>(s.data()), s.size());
  }
  bool recv(Datagram& d);
  RxKind classify(const Datagram& d) const;
  Allowlist& allow() { return allow_; }
  const IClock& clock() const { return clock_; }
  uint16_t local_port() const { return sock_.local_port(); }
  const MuxStats& stats() const { return stats_; }
  void count_unknown() { stats_.dropped_unknown++; }

 private:
  IUdpSocket& sock_;
  Allowlist& allow_;
  const IClock& clock_;
  MuxStats stats_;
};

}  // namespace venom::net
