// Venom allowlist (3.1) for Venom's own socket: the STUN list, the DHT
// bootstrap list plus learned DHT nodes, authenticated peers and relays (plus
// short-lived probe permits for rendezvous-supplied candidates), and on the
// LAN only: SSDP multicast, the router control URL and NAT-PMP to the gateway.
// Everything else is blocked and counted.
#pragma once
#include <map>
#include <set>
#include <string>
#include <vector>

#include "netlib/common.h"

namespace venom::net {

enum class SendKind : uint8_t { Stun = 0, Dht, Peer, Relay, Ssdp, NatPmp, Http };
const char* send_kind_name(SendKind k);

struct AllowlistConfig {
  // Defaults named in the design (3.1). User-editable. "host:port".
  std::vector<std::string> stun_hosts = {"stun.cloudflare.com:3478", "stun.l.google.com:19302",
                                         "stun.nextcloud.com:3478"};
  std::vector<std::string> dht_bootstrap = {"router.bittorrent.com:6881", "dht.transmissionbt.com:6881",
                                            "router.utorrent.com:6881"};
  size_t max_learned_nodes = 4096;
  uint64_t learned_ttl_ms = 2ull * 3600 * 1000;
  size_t max_permits = 512;
  uint64_t permit_ttl_ms = 60ull * 1000;
};

// Splits "host:port" (the port is required). Bracketed IPv6 literals are not
// accepted in names; names go through the resolver.
bool split_host_port(const std::string& s, std::string& host, uint16_t& port);

class Allowlist {
 public:
  explicit Allowlist(AllowlistConfig cfg = {}) : cfg_(std::move(cfg)) {}
  const AllowlistConfig& config() const { return cfg_; }

  // Resolves the configured names through the OS resolver (the only DNS
  // lookups Venom makes). Returns the number of addresses added.
  size_t resolve(IResolver& r);
  void set_netinfo(const NetInfo& ni) { net_ = ni; }
  const NetInfo& netinfo() const { return net_; }

  bool is_stun(const Addr& a) const { return stun_.count(a) != 0; }
  bool is_bootstrap(const Addr& a) const { return boot_.count(a) != 0; }
  bool is_dht_node(const Addr& a, uint64_t now) const;
  void add_learned_node(const Addr& a, uint64_t now);
  size_t learned_count() const { return learned_.size(); }
  const std::set<Addr>& stun_addrs() const { return stun_; }
  const std::set<Addr>& bootstrap_addrs() const { return boot_; }

  // Probe permits: candidate addresses supplied by a rendezvous source
  // (DHT get_peers for our own info-hashes, decrypted contact items, an
  // authenticated peer forwarding candidates). Time-limited.
  void add_permit(const Addr& a, uint64_t now);
  bool has_permit(const Addr& a, uint64_t now) const;
  // Peers whose handshake verified, and relays we hold a session with.
  void add_authenticated(const Addr& a) { auth_.insert(a); }
  void remove_authenticated(const Addr& a) { auth_.erase(a); }
  bool is_authenticated(const Addr& a) const { return auth_.count(a) != 0; }
  void add_relay(const Addr& a) { relays_.insert(a); }
  bool is_relay(const Addr& a) const { return relays_.count(a) != 0; }

  // The UPnP router learned from an SSDP reply on the LAN (control URL host).
  bool set_router(const Addr& a);
  const Addr& router() const { return router_; }

  bool allow_send(SendKind k, const Addr& to, uint64_t now) const;

  // Test / configuration hooks.
  void add_stun_addr(const Addr& a) { stun_.insert(a); }
  void add_bootstrap_addr(const Addr& a) { boot_.insert(a); }

 private:
  AllowlistConfig cfg_;
  NetInfo net_;
  std::set<Addr> stun_, boot_, auth_, relays_;
  std::map<Addr, uint64_t> learned_;  // addr -> last seen
  std::map<Addr, uint64_t> permits_;  // addr -> expiry
  Addr router_;
};

}  // namespace venom::net
