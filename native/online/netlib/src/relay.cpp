#include "netlib/relay.h"

namespace venom::net {

static void grant_core(Writer& w, const RelayGrant& g) {
  w.h(g.relay);
  w.h(g.grantee);
  w.h(g.peer);
  w.u8(g.mode);
  w.h(g.scope);
  w.u64(g.issued);
  w.u64(g.expires);
  w.u64(g.cap_session_bytes);
  w.u64(g.cap_hour_bytes);
}

Bytes encode_grant(const RelayGrant& g) {
  Writer w;
  grant_core(w, g);
  w.sig(g.sig);
  return w.take();
}

bool decode_grant(const Bytes& b, RelayGrant& g) {
  Reader r(b);
  g.relay = r.h();
  g.grantee = r.h();
  g.peer = r.h();
  g.mode = r.u8();
  g.scope = r.h();
  g.issued = r.u64();
  g.expires = r.u64();
  g.cap_session_bytes = r.u64();
  g.cap_hour_bytes = r.u64();
  g.sig = r.sig();
  return r.finish() && (g.mode == 1 || g.mode == 2);
}

Hash32 grant_hash(const ICrypto& c, const RelayGrant& g) {
  Writer w;
  grant_core(w, g);
  return gym::hash_tagged(c, "venom.net.relay.grant.v1", w.data());
}

bool verify_grant(const ICrypto& c, const RelayGrant& g, uint64_t now) {
  if (now >= g.expires || g.issued > now + 120000) return false;
  if (g.grantee == g.peer) return false;
  return c.verify(g.relay, grant_hash(c, g), g.sig);
}

static Hash32 consent_hash(const ICrypto& c, const RelayConsent& x) {
  Writer w;
  w.h(x.relay);
  w.u64(x.issued);
  w.u64(x.expires);
  return gym::hash_tagged(c, "venom.net.relay.consent.v1", w.data());
}

RelayConsent make_consent(const ICrypto& c, const KeyPair& relay, uint64_t issued, uint64_t life_ms) {
  RelayConsent x;
  x.relay = relay.pk;
  x.issued = issued;
  x.expires = issued + life_ms;
  c.sign(relay.sk, consent_hash(c, x), x.sig);
  return x;
}

bool verify_consent(const ICrypto& c, const RelayConsent& x, uint64_t now) {
  return now < x.expires && c.verify(x.relay, consent_hash(c, x), x.sig);
}

bool RelayServer::consents(const PubKey& a, const PubKey& b, RelayMode& mode, Hash32& scope) const {
  for (const auto& g : policy_.gyms) {
    if (g.second.count(a) && g.second.count(b)) {
      mode = RelayMode::GymMember;
      scope = g.first;
      return true;
    }
  }
  uint64_t now = clock_.now_ms();
  if (policy_.have_consent && policy_.consent.relay == id_.pk && verify_consent(c_, policy_.consent, now) &&
      policy_.known_peers.count(a) && policy_.known_peers.count(b)) {
    mode = RelayMode::MutualPeer;
    scope = Hash32{};
    return true;
  }
  return false;
}

bool RelayServer::issue(const PubKey& requester, const PubKey& peer, RelayGrant& out) {
  RelayMode mode;
  Hash32 scope;
  if (requester == peer || requester == id_.pk || peer == id_.pk || !consents(requester, peer, mode, scope)) {
    st_.denied++;
    return false;
  }
  out = RelayGrant();
  out.relay = id_.pk;
  out.grantee = requester;
  out.peer = peer;
  out.mode = uint8_t(mode);
  out.scope = scope;
  out.issued = clock_.now_ms();
  out.expires = out.issued + lim_.grant_life_ms;
  out.cap_session_bytes = lim_.session_bytes;
  out.cap_hour_bytes = lim_.hour_bytes;
  c_.sign(id_.sk, grant_hash(c_, out), out.sig);
  st_.granted++;
  return true;
}

bool RelayServer::bind(const PubKey& requester, uint64_t conn, const RelayGrant& g) {
  if (g.relay != id_.pk || g.grantee != requester || !verify_grant(c_, g, clock_.now_ms())) {
    st_.bind_rejected++;
    return false;
  }
  // Consent is re-checked at bind time (a member removed from the gym loses it).
  RelayMode mode;
  Hash32 scope;
  if (!consents(g.grantee, g.peer, mode, scope)) {
    st_.bind_rejected++;
    return false;
  }
  Bound& b = bound_[requester];
  b.conn = conn;
  b.grants[g.peer] = g;
  return true;
}

void RelayServer::unbind_conn(uint64_t conn) {
  for (auto it = bound_.begin(); it != bound_.end();) {
    if (it->second.conn == conn)
      it = bound_.erase(it);
    else
      ++it;
  }
}

bool RelayServer::route(const PubKey& from, const PubKey& to, size_t bytes, uint64_t& target_conn) {
  uint64_t now = clock_.now_ms();
  auto a = bound_.find(from);
  auto b = bound_.find(to);
  if (a == bound_.end() || b == bound_.end()) {
    st_.refused_no_grant++;
    return false;
  }
  auto ga = a->second.grants.find(to);
  auto gb = b->second.grants.find(from);
  if (ga == a->second.grants.end() || gb == b->second.grants.end() || now >= ga->second.expires ||
      now >= gb->second.expires) {
    st_.refused_no_grant++;
    return false;
  }
  auto key = from < to ? std::make_pair(from, to) : std::make_pair(to, from);
  uint64_t& sb = session_bytes_[key];
  uint64_t cap_s = ga->second.cap_session_bytes < gb->second.cap_session_bytes ? ga->second.cap_session_bytes
                                                                               : gb->second.cap_session_bytes;
  if (sb + bytes > cap_s) {
    st_.refused_cap_session++;
    return false;
  }
  uint64_t hour = now / 3600000;
  auto& hb = hour_bytes_[from];
  if (hb.first != hour) hb = {hour, 0};
  if (hb.second + bytes > ga->second.cap_hour_bytes) {
    st_.refused_cap_hour++;
    return false;
  }
  sb += bytes;
  hb.second += bytes;
  st_.forwarded_pkts++;
  st_.forwarded_bytes += bytes;
  target_conn = b->second.conn;
  return true;
}

}  // namespace venom::net
