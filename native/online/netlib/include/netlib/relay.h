// Relays (5.10): a relay forwards only between two parties that both hold
// its signed grant. In gyms (M4) an open-port member grants to members of
// the same gym; in M3 a mutual known peer opts in with signed consent.
// Bandwidth caps per session (pair) and per hour (per grantee).
#pragma once
#include <map>
#include <set>

#include "netlib/common.h"

namespace venom::net {

enum class RelayMode : uint8_t { GymMember = 1, MutualPeer = 2 };

struct RelayGrant {
  PubKey relay, grantee, peer;
  uint8_t mode = 0;
  Hash32 scope;  // gym ID (GymMember) or zero (MutualPeer)
  uint64_t issued = 0, expires = 0;
  uint64_t cap_session_bytes = 0, cap_hour_bytes = 0;
  Sig sig;  // by the relay's identity key
};
Bytes encode_grant(const RelayGrant& g);
bool decode_grant(const Bytes& b, RelayGrant& g);
Hash32 grant_hash(const ICrypto& c, const RelayGrant& g);
bool verify_grant(const ICrypto& c, const RelayGrant& g, uint64_t now);

// The relay operator's signed opt-in for mutual-peer relaying (M3).
struct RelayConsent {
  PubKey relay;
  uint64_t issued = 0, expires = 0;
  Sig sig;
};
RelayConsent make_consent(const ICrypto& c, const KeyPair& relay, uint64_t issued, uint64_t life_ms);
bool verify_consent(const ICrypto& c, const RelayConsent& x, uint64_t now);

struct RelayLimits {
  uint64_t session_bytes = 64ull << 20;  // per pair, both directions
  uint64_t hour_bytes = 128ull << 20;    // per grantee per clock hour
  uint64_t grant_life_ms = 6ull * 3600 * 1000;
};

// Consent sources for the relay operator.
struct RelayPolicy {
  // GymMember mode: gyms this relay is an open-port member of, with members.
  std::map<Hash32, std::set<PubKey>> gyms;
  // MutualPeer mode: the operator's signed consent and known peers.
  bool have_consent = false;
  RelayConsent consent;
  std::set<PubKey> known_peers;
};

struct RelayStats {
  uint64_t granted = 0, denied = 0, forwarded_pkts = 0, forwarded_bytes = 0;
  uint64_t refused_no_grant = 0, refused_cap_session = 0, refused_cap_hour = 0, bind_rejected = 0;
};

class RelayServer {
 public:
  RelayServer(ICrypto& c, const KeyPair& identity, const IClock& clock, RelayPolicy policy, RelayLimits lim = {})
      : c_(c), id_(identity), clock_(clock), policy_(std::move(policy)), lim_(lim) {}
  // Decides consent and signs a grant for (requester -> peer).
  bool issue(const PubKey& requester, const PubKey& peer, RelayGrant& out);
  // A client presents a grant; it must be ours, unexpired, for this requester.
  bool bind(const PubKey& requester, uint64_t conn, const RelayGrant& g);
  void unbind_conn(uint64_t conn);
  // Forwarding decision for `bytes` from `from` to `to`; both must be bound
  // with grants naming each other; caps are charged here.
  bool route(const PubKey& from, const PubKey& to, size_t bytes, uint64_t& target_conn);
  const RelayStats& stats() const { return st_; }
  RelayPolicy& policy() { return policy_; }

 private:
  bool consents(const PubKey& a, const PubKey& b, RelayMode& mode, Hash32& scope) const;
  struct Bound {
    uint64_t conn = 0;
    std::map<PubKey, RelayGrant> grants;  // peer -> grant
  };
  ICrypto& c_;
  KeyPair id_;
  const IClock& clock_;
  RelayPolicy policy_;
  RelayLimits lim_;
  std::map<PubKey, Bound> bound_;
  std::map<std::pair<PubKey, PubKey>, uint64_t> session_bytes_;
  std::map<PubKey, std::pair<uint64_t, uint64_t>> hour_bytes_;  // grantee -> (hour, bytes)
  RelayStats st_;
};

}  // namespace venom::net
