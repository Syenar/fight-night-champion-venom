// NAT-PMP (RFC 6886) client: external-address and UDP map requests to the
// default gateway only (port 5351).
#pragma once
#include "netlib/mux.h"

namespace venom::net {

struct NatPmpResp {
  uint8_t op = 0;  // 128 external address, 129 map UDP, 130 map TCP
  uint16_t result = 0;
  uint32_t epoch = 0;
  Addr external;  // op 128
  uint16_t internal_port = 0, external_port = 0;
  uint32_t lifetime = 0;
};

bool natpmp_parse(const uint8_t* p, size_t n, NatPmpResp& out);
Bytes natpmp_req_external();
Bytes natpmp_req_map_udp(uint16_t internal_port, uint16_t suggested_external, uint32_t lifetime);
// Server-side encoders (fake router).
Bytes natpmp_resp_external(uint16_t result, uint32_t epoch, const Addr& ext);
Bytes natpmp_resp_map(uint8_t op, uint16_t result, uint32_t epoch, uint16_t internal, uint16_t external,
                      uint32_t lifetime);

class NatPmpClient {
 public:
  explicit NatPmpClient(Mux& m) : mux_(m) {}
  bool start(uint32_t lifetime_s = 3600);
  bool on_datagram(const Datagram& d);
  void tick();
  bool done() const { return state_ == State::Done || state_ == State::Failed; }
  bool ok() const { return state_ == State::Done && have_ext_ && mapped_port_ != 0; }
  Addr mapped() const { return external_.with_port(mapped_port_); }
  uint64_t renew_at() const { return renew_at_; }

 private:
  enum class State { Idle, Waiting, Done, Failed };
  void send_both();
  Mux& mux_;
  State state_ = State::Idle;
  uint32_t lifetime_ = 3600;
  bool have_ext_ = false;
  Addr external_;
  uint16_t mapped_port_ = 0;
  uint64_t next_ = 0, renew_at_ = 0;
  uint32_t interval_ = 250;
  int sends_ = 0;
};

}  // namespace venom::net
