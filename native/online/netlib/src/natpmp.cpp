#include "netlib/natpmp.h"

namespace venom::net {

static uint16_t g16(const uint8_t* p) { return uint16_t((p[0] << 8) | p[1]); }
static uint32_t g32(const uint8_t* p) {
  return (uint32_t(p[0]) << 24) | (uint32_t(p[1]) << 16) | (uint32_t(p[2]) << 8) | p[3];
}
static void p16(Bytes& b, uint16_t v) {
  b.push_back(uint8_t(v >> 8));
  b.push_back(uint8_t(v));
}
static void p32(Bytes& b, uint32_t v) {
  for (int i = 3; i >= 0; --i) b.push_back(uint8_t(v >> (8 * i)));
}

bool natpmp_parse(const uint8_t* p, size_t n, NatPmpResp& out) {
  out = NatPmpResp();
  if (n < 8 || p[0] != 0) return false;
  out.op = p[1];
  out.result = g16(p + 2);
  out.epoch = g32(p + 4);
  if (out.op == 128) {
    if (n != 12) return false;
    out.external = Addr::v4(p[8], p[9], p[10], p[11]);
    return true;
  }
  if (out.op == 129 || out.op == 130) {
    if (n != 16) return false;
    out.internal_port = g16(p + 8);
    out.external_port = g16(p + 10);
    out.lifetime = g32(p + 12);
    return true;
  }
  return false;
}

Bytes natpmp_req_external() { return Bytes{0, 0}; }
Bytes natpmp_req_map_udp(uint16_t internal_port, uint16_t suggested_external, uint32_t lifetime) {
  Bytes b{0, 1, 0, 0};
  p16(b, internal_port);
  p16(b, suggested_external);
  p32(b, lifetime);
  return b;
}
Bytes natpmp_resp_external(uint16_t result, uint32_t epoch, const Addr& ext) {
  Bytes b{0, 128};
  p16(b, result);
  p32(b, epoch);
  for (int i = 0; i < 4; ++i) b.push_back(ext.ip[i]);
  return b;
}
Bytes natpmp_resp_map(uint8_t op, uint16_t result, uint32_t epoch, uint16_t internal, uint16_t external,
                      uint32_t lifetime) {
  Bytes b{0, op};
  p16(b, result);
  p32(b, epoch);
  p16(b, internal);
  p16(b, external);
  p32(b, lifetime);
  return b;
}

void NatPmpClient::send_both() {
  const Addr gw = mux_.allow().netinfo().gateway4.with_port(5351);
  mux_.send(SendKind::NatPmp, gw, natpmp_req_external());
  mux_.send(SendKind::NatPmp, gw, natpmp_req_map_udp(mux_.local_port(), mux_.local_port(), lifetime_));
}

bool NatPmpClient::start(uint32_t lifetime_s) {
  const NetInfo& ni = mux_.allow().netinfo();
  if (!ni.gateway4.valid() || !is_lan(ni.gateway4)) {
    state_ = State::Failed;
    return false;
  }
  lifetime_ = lifetime_s;
  have_ext_ = false;
  mapped_port_ = 0;
  interval_ = 250;
  sends_ = 1;
  state_ = State::Waiting;
  next_ = mux_.clock().now_ms() + interval_;
  send_both();
  return true;
}

bool NatPmpClient::on_datagram(const Datagram& d) {
  NatPmpResp r;
  if (!natpmp_parse(d.data.data(), d.data.size(), r)) return false;
  if (state_ != State::Waiting) return true;
  if (r.result != 0) {
    state_ = State::Failed;
    return true;
  }
  if (r.op == 128) {
    have_ext_ = true;
    external_ = r.external;
  } else if (r.op == 129 && r.internal_port == mux_.local_port() && r.lifetime > 0) {
    mapped_port_ = r.external_port;
    renew_at_ = mux_.clock().now_ms() + uint64_t(r.lifetime) * 500;  // renew at half the lifetime
  }
  if (have_ext_ && mapped_port_) state_ = State::Done;
  return true;
}

void NatPmpClient::tick() {
  uint64_t now = mux_.clock().now_ms();
  if (state_ == State::Waiting && now >= next_) {
    if (sends_ >= 4) {
      state_ = State::Failed;
      return;
    }
    send_both();
    ++sends_;
    interval_ *= 2;
    next_ = now + interval_;
  } else if (state_ == State::Done && renew_at_ && now >= renew_at_) {
    start(lifetime_);
  }
}

}  // namespace venom::net
