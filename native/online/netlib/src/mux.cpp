#include "netlib/mux.h"

#include "netlib/frame.h"
#include "netlib/stun.h"

namespace venom::net {

bool Mux::send(SendKind k, const Addr& to, const uint8_t* p, size_t n) {
  if (!allow_.allow_send(k, to, clock_.now_ms())) {
    stats_.blocked++;
    stats_.blocked_by_kind[size_t(k)]++;
    return false;
  }
  stats_.sent++;
  return sock_.send_to(to, p, n);
}

bool Mux::recv(Datagram& d) {
  if (!sock_.recv(d)) return false;
  stats_.received++;
  return true;
}

RxKind Mux::classify(const Datagram& d) const {
  const Bytes& b = d.data;
  if (b.empty()) return RxKind::Unknown;
  const NetInfo& ni = allow_.netinfo();
  if (d.from.port == 5351 && ni.gateway4.valid() && d.from.same_ip(ni.gateway4) && b[0] == 0) return RxKind::NatPmp;
  if (b.size() >= kFrameHeader && b[0] == kFrameMagic && b[1] == kFrameVersion) return RxKind::Venom;
  if (stun_looks_like(b.data(), b.size())) return RxKind::Stun;
  if (b[0] == 'd') return RxKind::Krpc;
  if (is_lan(d.from) && b.size() >= 9 && std::string(b.begin(), b.begin() + 9) == "HTTP/1.1 ") return RxKind::Ssdp;
  return RxKind::Unknown;
}

}  // namespace venom::net
