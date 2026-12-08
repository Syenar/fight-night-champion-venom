// Connection candidates (3.2): LAN, IPv6 global, UPnP / NAT-PMP mapped and
// STUN server-reflexive, all on the one multiplexed socket.
#pragma once
#include <vector>

#include "netlib/common.h"

namespace venom::net {

enum class CandType : uint8_t {
  Lan = 0,      // host address on a private LAN
  Public = 1,   // host address that is publicly routable (no NAT)
  Ipv6 = 2,     // global IPv6 host address
  Upnp = 3,     // UPnP-IGD mapped
  NatPmp = 4,   // NAT-PMP mapped
  Srflx = 5,    // STUN server-reflexive
  Prflx = 6,    // peer-reflexive (learned from an authenticated packet)
  Dht = 7,      // address seen by DHT nodes (get_peers result)
};
const char* cand_name(CandType t);

struct Candidate {
  CandType type = CandType::Lan;
  Addr addr;
  friend bool operator==(const Candidate& a, const Candidate& b) { return a.type == b.type && a.addr == b.addr; }
};

constexpr uint32_t kMaxCandidates = 12;
void encode_candidates(Writer& w, const std::vector<Candidate>& c);
bool decode_candidates(Reader& r, std::vector<Candidate>& out);

}  // namespace venom::net
