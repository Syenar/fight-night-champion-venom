// The composed per-installation network stack: one multiplexed socket,
// allowlist, STUN / NAT-PMP / UPnP clients, candidate gathering, the
// read-only DHT client and the tunnel, plus the purpose policy registry the
// rendezvous flows register with.
#pragma once
#include <map>
#include <set>

#include "netlib/candidates.h"
#include "netlib/dht.h"
#include "netlib/tunnel.h"

namespace venom::net {

struct StackEnv {
  IUdpSocket& sock;
  const IClock& clock;
  IRandom& rng;
  ICrypto& crypto;
  IStorage& storage;
  INetInfo& netinfo;
  IResolver& resolver;
  IHttp& http;
  IPake* pake;
};

// Purpose checks backed by what the runtime knows (3.2).
class PolicyRegistry final : public IPurposePolicy {
 public:
  explicit PolicyRegistry(const IClock& c) : clock_(c) {}
  // Gym channel: the current members of the gym's chain (ctx = gym ID).
  void set_gym_members(const Hash32& gym, std::set<PubKey> members) { gyms_[gym] = std::move(members); }
  // Fight channel: the matched opponent for a fight (ctx = fight ID).
  void set_opponent(const Hash32& fight, const PubKey& opp) { opponents_[fight] = opp; }
  // Invite channel: the PAKE password (handle) per invite context, until expiry.
  void set_invite(const Hash32& ctx, const Bytes& password, uint64_t expires) { invites_[ctx] = {password, expires}; }
  void remove_invite(const Hash32& ctx) { invites_.erase(ctx); }
  // Quick match: contexts currently being searched.
  void add_quickmatch(const Hash32& ctx) { qm_.insert(ctx); }
  void remove_quickmatch(const Hash32& ctx) { qm_.erase(ctx); }
  // Relay sessions: identities we accept as relays (client side) and whether
  // we accept relay sessions (server side; grants are decided separately).
  void add_relay(const PubKey& relay) { relays_.insert(relay); }
  void set_accept_relay_clients(bool on) { relay_server_ = on; }
  // Open-gym listing sessions (N-M5-1): hosts while opted in; searchers while searching.
  void set_open_gym(const Hash32& ctx, bool on) {
    if (on) og_host_.insert(ctx); else og_host_.erase(ctx);
  }
  void add_open_gym_search(const Hash32& ctx) { og_search_.insert(ctx); }
  void remove_open_gym_search(const Hash32& ctx) { og_search_.erase(ctx); }

  // Friends and Friends-only mode (FRIENDS_ONLY_DESIGN 5, 7). With friends-only
  // off every check below is exactly the pre-friends behaviour; with it on,
  // QuickMatch and OpenGym (the only purposes a stranger can reach) are limited
  // to friends. GymMember, MatchedOpponent, InvitePake and Relay never change:
  // own gyms are never blocked and invites with a shared code always work (7).
  void set_friends(std::set<PubKey> friends) { friends_ = std::move(friends); }
  bool is_friend(const PubKey& peer) const { return friends_.count(peer) != 0; }
  void set_friends_only(bool on) { friends_only_ = on; }
  bool friends_only() const { return friends_only_; }
  // "TRUSTED GYMS COUNT AS FRIENDS" (7): lets the trusted-gym quick-match
  // buckets through while friends-only is on.
  void set_trusted_gyms_count(bool on) { trusted_gyms_count_ = on; }
  bool trusted_gyms_count() const { return trusted_gyms_count_; }
  // Trusted-gym quick-match contexts being searched (trusted_gym_qm_ctx,
  // quickmatch.h). A peer passing here is only provisionally accepted: anyone
  // who knows the gym's genesis can derive the bucket (5, residual), so the
  // runtime must check the peer's membership proof (check_membership_proof,
  // invite.h, 7-day freshness) before it links a fight.
  void add_trusted_gym_qm(const Hash32& ctx) { tqm_.insert(ctx); }
  void remove_trusted_gym_qm(const Hash32& ctx) { tqm_.erase(ctx); }
  bool is_trusted_gym_qm(const Hash32& ctx) const { return tqm_.count(ctx) != 0; }

  bool allow_peer(Purpose p, const Hash32& ctx, const PubKey& peer, bool we_initiated) noexcept override;
  bool pake_password(const Hash32& ctx, Bytes& password) noexcept override;

 private:
  const IClock& clock_;
  std::map<Hash32, std::set<PubKey>> gyms_;
  std::map<Hash32, PubKey> opponents_;
  std::map<Hash32, std::pair<Bytes, uint64_t>> invites_;
  std::set<Hash32> qm_;
  std::set<PubKey> relays_;
  std::set<Hash32> og_host_, og_search_;
  bool relay_server_ = false;
  std::set<PubKey> friends_;
  std::set<Hash32> tqm_;
  bool friends_only_ = false, trusted_gyms_count_ = false;
};

class NetStack {
 public:
  NetStack(const StackEnv& env, const KeyPair& identity, AllowlistConfig acfg = {}, TunnelConfig tcfg = {},
           DhtConfig dcfg = {}, GatherConfig gcfg = {});
  // Resolves the configured lists, reads local interfaces, bootstraps the DHT
  // and starts candidate gathering.
  void start(bool bootstrap_dht = true, bool gather = true);
  // Reads and dispatches every pending datagram, then runs timers. Tunnel
  // events produced are available from events() until the next step().
  void step();
  const std::vector<TunnelEvent>& events() const { return events_; }

  StackEnv env;
  KeyPair identity;
  Allowlist allow;
  Mux mux;
  StunClient stun;
  NatPmpClient pmp;
  UpnpClient upnp;
  CandidateGatherer gather;
  DhtClient dht;
  PolicyRegistry policy;
  Tunnel tunnel;
  SeqSource seq;
  uint64_t rx_unknown = 0;

 private:
  std::vector<TunnelEvent> events_;
};

}  // namespace venom::net
