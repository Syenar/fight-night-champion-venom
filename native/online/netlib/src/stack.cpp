#include "netlib/stack.h"

namespace venom::net {

bool PolicyRegistry::allow_peer(Purpose p, const Hash32& ctx, const PubKey& peer, bool we_initiated) noexcept {
  switch (p) {
    case Purpose::GymMember: {
      auto it = gyms_.find(ctx);
      return it != gyms_.end() && it->second.count(peer);
    }
    case Purpose::MatchedOpponent: {
      auto it = opponents_.find(ctx);
      return it != opponents_.end() && it->second == peer;
    }
    case Purpose::InvitePake:
      return false;  // decided by the PAKE (pake_password + key confirmation)
    case Purpose::QuickMatch:
      // Public bucket: anyone searching it, or only friends in friends-only mode (7).
      if (qm_.count(ctx)) return !friends_only_ || is_friend(peer);
      // Trusted-gym bucket (5): a registered search is accepted as today with
      // friends-only off; with it on, only while trusted gyms count as friends
      // (friends always pass). Provisional: the runtime still checks the proof.
      if (tqm_.count(ctx)) return !friends_only_ || trusted_gyms_count_ || is_friend(peer);
      return false;
    case Purpose::Relay:
      return we_initiated ? relays_.count(peer) != 0 : relay_server_;
    case Purpose::OpenGym: {
      bool open = we_initiated ? og_search_.count(ctx) != 0 : og_host_.count(ctx) != 0;
      // Friends-only (7): listing and search sessions with friends only, both directions.
      return open && (!friends_only_ || is_friend(peer));
    }
  }
  return false;
}

bool PolicyRegistry::pake_password(const Hash32& ctx, Bytes& password) noexcept {
  auto it = invites_.find(ctx);
  if (it == invites_.end() || clock_.now_ms() >= it->second.second) return false;
  password = it->second.first;
  return true;
}

NetStack::NetStack(const StackEnv& e, const KeyPair& id, AllowlistConfig acfg, TunnelConfig tcfg, DhtConfig dcfg,
                   GatherConfig gcfg)
    : env(e),
      identity(id),
      allow(std::move(acfg)),
      mux(e.sock, allow, e.clock),
      stun(mux, e.rng),
      pmp(mux),
      upnp(mux, e.http, e.rng),
      gather(mux, stun, pmp, upnp, gcfg),
      dht(mux, e.crypto, e.rng, dcfg),
      policy(e.clock),
      tunnel(mux, e.crypto, e.rng, id, policy, e.pake, tcfg),
      seq(e.storage, e.clock) {}

void NetStack::start(bool bootstrap_dht, bool do_gather) {
  allow.set_netinfo(env.netinfo.get());
  allow.resolve(env.resolver);
  if (bootstrap_dht) dht.bootstrap();
  if (do_gather) gather.start();
}

void NetStack::step() {
  events_.clear();
  Datagram d;
  int budget = 4096;
  while (budget-- > 0 && mux.recv(d)) {
    switch (mux.classify(d)) {
      case RxKind::Venom:
        tunnel.on_datagram(d);
        break;
      case RxKind::Stun:
        if (!stun.on_datagram(d)) rx_unknown++;
        break;
      case RxKind::Krpc:
        if (!allow.is_dht_node(d.from, env.clock.now_ms())) {
          rx_unknown++;  // KRPC from a host we never contacted: dropped unparsed
          break;
        }
        if (!dht.on_datagram(d)) rx_unknown++;
        break;
      case RxKind::NatPmp:
        if (!pmp.on_datagram(d)) rx_unknown++;
        break;
      case RxKind::Ssdp:
        if (!upnp.on_datagram(d)) rx_unknown++;
        break;
      default:
        rx_unknown++;
        mux.count_unknown();
    }
  }
  stun.tick();
  pmp.tick();
  upnp.tick();
  gather.tick();
  dht.tick();
  tunnel.tick();
  for (auto& e : tunnel.take_events()) events_.push_back(std::move(e));
}

}  // namespace venom::net
