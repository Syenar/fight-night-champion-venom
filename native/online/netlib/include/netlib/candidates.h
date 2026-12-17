// Candidate gathering (3.2): LAN and public host addresses, IPv6 global,
// UPnP-IGD and NAT-PMP mappings, STUN server-reflexive addresses. All belong
// to the one multiplexed socket.
#pragma once
#include "netlib/candidate.h"
#include "netlib/natpmp.h"
#include "netlib/stun.h"
#include "netlib/upnp.h"

namespace venom::net {

struct GatherConfig {
  bool use_stun = true, use_upnp = true, use_natpmp = true;
  uint32_t timeout_ms = 8000;
};

struct NatHints {
  bool behind_nat4 = false;       // the STUN-reflexive v4 address is not a local interface
  bool endpoint_dependent = false;  // two STUN servers saw different mapped ports (symmetric NAT)
  bool upnp_external_not_public = false;  // e.g. CGNAT: the router's own WAN address is private
};

class CandidateGatherer {
 public:
  CandidateGatherer(Mux& m, StunClient& s, NatPmpClient& p, UpnpClient& u, GatherConfig cfg = {})
      : mux_(m), stun_(s), pmp_(p), upnp_(u), cfg_(cfg) {}
  void start();
  void tick();
  bool done() const { return done_; }
  std::vector<Candidate> candidates() const;
  // v0.1.22: this installation's relay mailbox (published last, as a Srflx-typed candidate so
  // older decoders accept the list; recognised by its 240.0.0.0/5 address).
  void set_relay_candidate(const Addr& a) { relay_ = a; }
  const NatHints& hints() const {
    update_hints();
    return hints_;
  }

 private:
  void update_hints() const;
  Mux& mux_;
  StunClient& stun_;
  NatPmpClient& pmp_;
  UpnpClient& upnp_;
  GatherConfig cfg_;
  uint64_t started_ = 0;
  bool done_ = false, running_ = false;
  mutable NatHints hints_;
  Addr relay_;
};

}  // namespace venom::net
