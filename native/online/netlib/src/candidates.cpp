#include "netlib/candidates.h"

#include <algorithm>

namespace venom::net {

const char* cand_name(CandType t) {
  switch (t) {
    case CandType::Lan: return "lan";
    case CandType::Public: return "public";
    case CandType::Ipv6: return "ipv6";
    case CandType::Upnp: return "upnp";
    case CandType::NatPmp: return "natpmp";
    case CandType::Srflx: return "srflx";
    case CandType::Prflx: return "prflx";
    case CandType::Dht: return "dht";
  }
  return "?";
}

void encode_candidates(Writer& w, const std::vector<Candidate>& c) {
  size_t n = c.size() < kMaxCandidates ? c.size() : kMaxCandidates;
  w.u8(uint8_t(n));
  for (size_t i = 0; i < n; ++i) {
    w.u8(uint8_t(c[i].type));
    w.u8(c[i].addr.family);
    size_t len = c[i].addr.family == 4 ? 4 : 16;
    w.raw(c[i].addr.ip.data(), len);
    w.u16(c[i].addr.port);
  }
}

bool decode_candidates(Reader& r, std::vector<Candidate>& out) {
  out.clear();
  uint8_t n = r.u8();
  if (n > kMaxCandidates) return false;
  for (uint8_t i = 0; i < n && r.ok(); ++i) {
    Candidate c;
    uint8_t t = r.u8();
    if (t > uint8_t(CandType::Dht)) return false;
    c.type = CandType(t);
    uint8_t fam = r.u8();
    if (fam != 4 && fam != 6) return false;
    c.addr.family = fam;
    size_t len = fam == 4 ? 4 : 16;
    for (size_t k = 0; k < len; ++k) c.addr.ip[k] = r.u8();
    c.addr.port = r.u16();
    if (c.addr.port == 0) return false;
    out.push_back(c);
  }
  return r.ok();
}

void CandidateGatherer::start() {
  started_ = mux_.clock().now_ms();
  running_ = true;
  done_ = false;
  hints_ = NatHints();
  stun_.clear();
  if (cfg_.use_stun) {
    const NetInfo& ni = mux_.allow().netinfo();
    bool have4 = false, have6 = false;
    for (const Addr& a : ni.interfaces) {
      have4 |= a.family == 4;
      have6 |= a.family == 6 && is_global_v6(a);
    }
    for (const Addr& s : mux_.allow().stun_addrs())
      if ((s.family == 4 && have4) || (s.family == 6 && have6)) stun_.query(s);
  }
  if (cfg_.use_natpmp) pmp_.start();
  if (cfg_.use_upnp) upnp_.start();
}

void CandidateGatherer::tick() {
  if (!running_ || done_) return;
  bool stun_done = !stun_.pending();
  bool pmp_done = !cfg_.use_natpmp || pmp_.done();
  bool upnp_done = !cfg_.use_upnp || upnp_.done();
  if ((stun_done && pmp_done && upnp_done) || mux_.clock().now_ms() - started_ > cfg_.timeout_ms) done_ = true;
}

std::vector<Candidate> CandidateGatherer::candidates() const {
  std::vector<Candidate> out;
  const NetInfo& ni = mux_.allow().netinfo();
  uint16_t port = mux_.local_port();
  auto add = [&](CandType t, const Addr& a) {
    if (!a.valid() || a.port == 0) return;
    for (const Candidate& c : out)
      if (c.addr == a) return;
    out.push_back({t, a});
  };
  // Host addresses first (most direct).
  for (const Addr& a : ni.interfaces) {
    if (a.family == 6 && is_global_v6(a)) add(CandType::Ipv6, a.with_port(port));
  }
  for (const Addr& a : ni.interfaces) {
    if (a.family == 4 && is_public(a)) add(CandType::Public, a.with_port(port));
  }
  // Mapped (only useful when the router's WAN address is public).
  if (pmp_.ok() && is_public(pmp_.mapped())) add(CandType::NatPmp, pmp_.mapped());
  if (upnp_.ok() && is_public(upnp_.mapped())) add(CandType::Upnp, upnp_.mapped());
  // Server-reflexive.
  for (const StunResult& r : stun_.results())
    if (is_public(r.mapped)) add(CandType::Srflx, r.mapped);
  for (const Addr& a : ni.interfaces) {
    if (a.family == 4 && is_lan(a)) add(CandType::Lan, a.with_port(port));
  }
  if (is_relay_mailbox(relay_)) {
    if (out.size() >= kMaxCandidates) out.resize(kMaxCandidates - 1);
    out.push_back({CandType::Srflx, relay_});
  }
  if (out.size() > kMaxCandidates) out.resize(kMaxCandidates);
  update_hints();
  return out;
}

void CandidateGatherer::update_hints() const {
  const NetInfo& ni = mux_.allow().netinfo();
  NatHints h;
  Addr first4;
  for (const StunResult& r : stun_.results()) {
    if (r.mapped.family != 4) continue;
    bool local = false;
    for (const Addr& a : ni.interfaces) local |= a.same_ip(r.mapped);
    if (!local) h.behind_nat4 = true;
    if (!first4.valid())
      first4 = r.mapped;
    else if (r.mapped != first4)
      h.endpoint_dependent = true;
  }
  h.upnp_external_not_public = upnp_.ok() && !is_public(upnp_.external());
  hints_ = h;
}

}  // namespace venom::net
