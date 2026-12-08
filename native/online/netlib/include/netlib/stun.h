// STUN (RFC 5389) Binding client: request encoding, strict response parser
// (XOR-MAPPED-ADDRESS, MAPPED-ADDRESS, ERROR-CODE, FINGERPRINT check).
#pragma once
#include <array>
#include <map>
#include <vector>

#include "netlib/mux.h"

namespace venom::net {

constexpr uint32_t kStunCookie = 0x2112A442u;
using TxId = std::array<uint8_t, 12>;

struct StunMsg {
  uint16_t type = 0;  // 0x0001 request, 0x0101 success, 0x0111 error
  TxId txid{};
  bool has_xor_mapped = false, has_mapped = false;
  Addr xor_mapped, mapped;
  bool has_fingerprint = false;
  uint16_t error_code = 0;
};

bool stun_looks_like(const uint8_t* p, size_t n);
uint32_t crc32(const uint8_t* p, size_t n);
bool stun_parse(const uint8_t* p, size_t n, StunMsg& out);
Bytes stun_binding_request(const TxId& txid);
// Server side (used by the fake STUN servers and by tests).
Bytes stun_binding_response(const TxId& txid, const Addr& mapped, bool fingerprint);

struct StunResult {
  Addr server;
  Addr mapped;
};

class StunClient {
 public:
  StunClient(Mux& m, IRandom& rng) : mux_(m), rng_(rng) {}
  // Sends a Binding request; retransmits at 500, 1000, 2000 ms (4 sends).
  bool query(const Addr& server);
  bool on_datagram(const Datagram& d);  // true if consumed
  void tick();
  bool pending() const { return !tx_.empty(); }
  const std::vector<StunResult>& results() const { return results_; }
  void clear() { results_.clear(); }

 private:
  struct Tx {
    Addr server;
    uint64_t next = 0;
    uint32_t interval = 500;
    int sends = 0;
  };
  Mux& mux_;
  IRandom& rng_;
  std::map<TxId, Tx> tx_;
  std::vector<StunResult> results_;
};

}  // namespace venom::net
