#include "netlib/allowlist.h"

namespace venom::net {

const char* send_kind_name(SendKind k) {
  switch (k) {
    case SendKind::Stun: return "stun";
    case SendKind::Dht: return "dht";
    case SendKind::Peer: return "peer";
    case SendKind::Relay: return "relay";
    case SendKind::Ssdp: return "ssdp";
    case SendKind::NatPmp: return "natpmp";
    case SendKind::Http: return "http";
  }
  return "?";
}

bool split_host_port(const std::string& s, std::string& host, uint16_t& port) {
  size_t c = s.rfind(':');
  if (c == std::string::npos || c == 0 || c + 1 >= s.size() || s.size() > 255) return false;
  unsigned p = 0;
  for (size_t i = c + 1; i < s.size(); ++i) {
    if (s[i] < '0' || s[i] > '9') return false;
    p = p * 10 + unsigned(s[i] - '0');
    if (p > 65535) return false;
  }
  if (p == 0) return false;
  host = s.substr(0, c);
  for (char ch : host)
    if (!((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9') || ch == '.' || ch == '-'))
      return false;
  port = uint16_t(p);
  return true;
}

size_t Allowlist::resolve(IResolver& r) {
  size_t added = 0;
  auto run = [&](const std::vector<std::string>& names, std::set<Addr>& into) {
    for (const auto& hp : names) {
      std::string host;
      uint16_t port;
      if (!split_host_port(hp, host, port)) continue;
      std::vector<Addr> out;
      if (!r.resolve(host, out)) continue;
      for (Addr a : out) {
        if (!is_public(a)) continue;  // a name resolving to a LAN/loopback address is ignored
        a.port = port;
        if (into.insert(a).second) ++added;
      }
    }
  };
  run(cfg_.stun_hosts, stun_);
  run(cfg_.dht_bootstrap, boot_);
  return added;
}

bool Allowlist::is_dht_node(const Addr& a, uint64_t now) const {
  if (boot_.count(a)) return true;
  auto it = learned_.find(a);
  return it != learned_.end() && now - it->second <= cfg_.learned_ttl_ms;
}

void Allowlist::add_learned_node(const Addr& a, uint64_t now) {
  if (!is_public(a) || a.port == 0) return;  // DHT nodes on LAN / reserved ranges are never contacted
  if (learned_.size() >= cfg_.max_learned_nodes && !learned_.count(a)) {
    // evict the stalest entry
    auto old = learned_.begin();
    for (auto it = learned_.begin(); it != learned_.end(); ++it)
      if (it->second < old->second) old = it;
    learned_.erase(old);
  }
  learned_[a] = now;
}

void Allowlist::add_permit(const Addr& a, uint64_t now) {
  if (!a.valid() || a.port == 0 || is_multicast(a) || is_loopback(a)) return;
  if (permits_.size() >= cfg_.max_permits && !permits_.count(a)) {
    for (auto it = permits_.begin(); it != permits_.end();) {
      if (it->second < now)
        it = permits_.erase(it);
      else
        ++it;
    }
    if (permits_.size() >= cfg_.max_permits) return;
  }
  permits_[a] = now + cfg_.permit_ttl_ms;
}

bool Allowlist::has_permit(const Addr& a, uint64_t now) const {
  auto it = permits_.find(a);
  return it != permits_.end() && it->second >= now;
}

bool Allowlist::set_router(const Addr& a) {
  if (!is_lan(a)) return false;
  router_ = a;
  return true;
}

static bool is_ssdp_group(const Addr& a) {
  if (a.port != 1900) return false;
  if (a.family == 4) return a.ip[0] == 239 && a.ip[1] == 255 && a.ip[2] == 255 && a.ip[3] == 250;
  if (a.family == 6) {
    std::array<uint8_t, 16> g{0xff, 0x02, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0x0c};
    return a.ip == g;
  }
  return false;
}

bool Allowlist::allow_send(SendKind k, const Addr& to, uint64_t now) const {
  if (!to.valid() || to.port == 0) return false;
  switch (k) {
    case SendKind::Stun:
      return is_stun(to);
    case SendKind::Dht:
      return is_dht_node(to, now);
    case SendKind::Peer:
      return is_authenticated(to) || has_permit(to, now);
    case SendKind::Relay:
      return is_relay(to) || is_authenticated(to) || has_permit(to, now);
    case SendKind::Ssdp:
      return is_ssdp_group(to);
    case SendKind::NatPmp:
      return net_.gateway4.valid() && is_lan(net_.gateway4) && to.same_ip(net_.gateway4) && to.port == 5351;
    case SendKind::Http:
      return router_.valid() && is_lan(to) && to.same_ip(router_);
  }
  return false;
}

}  // namespace venom::net
