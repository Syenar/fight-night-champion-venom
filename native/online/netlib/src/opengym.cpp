#include "netlib/opengym.h"

namespace venom::net {

Hash32 open_gym_ctx(const ICrypto& c, const Hash32& sim) {
  Writer w;
  w.h(sim);
  return gym::hash_tagged(c, "venom.net.opengym.ctx.v1", w.data());
}

Bytes encode_list_resp(const Bytes& listing) {
  Writer w;
  w.u8(ogmsg::ListResp);
  w.bytes(listing);
  return w.take();
}

bool parse_list_resp(const uint8_t* p, size_t n, Bytes& listing) {
  if (n < 5 || p[0] != ogmsg::ListResp) return false;
  Reader r(p + 1, n - 1);
  listing = r.bytes(uint32_t(kOpenGymMaxListing));
  return r.finish() && !listing.empty();
}

OpenGymService::OpenGymService(NetStack& s, const Hash32& sim) : s_(s), ctx_(open_gym_ctx(s.env.crypto, sim)) {}

void OpenGymService::set_listing(const Bytes& listing) {
  if (listing.empty() || listing.size() > kOpenGymMaxListing) return;
  listing_ = listing;
  hosting_ = true;
  s_.policy.set_open_gym(ctx_, true);
}

void OpenGymService::clear_listing() {
  hosting_ = false;
  listing_.clear();
  s_.policy.set_open_gym(ctx_, false);
}

bool OpenGymService::fetch(const Addr& peer, Bytes& listing, bool& failed) {
  auto it = fetches_.find(peer);
  if (it == fetches_.end()) {
    Fetch f;
    s_.policy.add_open_gym_search(ctx_);
    // r53: a host behind our own NAT (same public address, as when both players share a router or a
    // PC) is unreachable through the public address unless the router loops it back (hairpin). Then
    // also try our LAN addresses on the host's port: the same PC answers there; other LAN hosts are
    // not covered by this fallback.
    std::vector<Candidate> cands{{CandType::Dht, peer}};
    bool same_nat = false;
    const std::vector<Candidate> own = s_.gather.candidates();
    for (const Candidate& c : own)
      if (c.type != CandType::Lan && c.addr.family == peer.family && c.addr.ip == peer.ip) same_nat = true;
    if (same_nat)
      for (const Candidate& c : own)
        if (c.type == CandType::Lan && cands.size() < kMaxCandidates) {
          Addr a = c.addr;
          a.port = peer.port;
          cands.push_back({CandType::Lan, a});
        }
    f.attempt = s_.tunnel.connect(cands, Purpose::OpenGym, ctx_, nullptr);
    f.deadline = s_.env.clock.now_ms() + 20000;
    if (!f.attempt) {
      f.done = f.failed = true;
    }
    it = fetches_.emplace(peer, std::move(f)).first;
  }
  Fetch& f = it->second;
  if (!f.done) return false;
  listing = f.listing;
  failed = f.failed;
  return true;
}

void OpenGymService::on_events(const std::vector<TunnelEvent>& ev) {
  for (const TunnelEvent& e : ev) {
    const ConnInfo* ci = s_.tunnel.info(e.conn);
    if (e.type == TunnelEvent::Established && ci && ci->purpose == Purpose::OpenGym && ci->ctx == ctx_) {
      if (ci->initiator) {
        for (auto& kv : fetches_)
          if (kv.second.attempt == e.conn && !kv.second.done) {
            kv.second.conn = e.conn;
            s_.tunnel.send(e.conn, Channel::Control, Bytes{ogmsg::ListReq});
          }
      }
    } else if (e.type == TunnelEvent::Data && ci && ci->purpose == Purpose::OpenGym && !e.data.empty()) {
      if (e.data[0] == ogmsg::ListReq && !ci->initiator) {
        uint32_t& n = served_[e.conn];
        if (!hosting_ || ++n > kOpenGymMaxRequests) {
          refused_++;
          s_.tunnel.close(e.conn);
          continue;
        }
        s_.tunnel.send(e.conn, Channel::Control, encode_list_resp(listing_));
        answered_++;
      } else if (e.data[0] == ogmsg::ListResp && ci->initiator) {
        for (auto& kv : fetches_) {
          Fetch& f = kv.second;
          if (f.conn != e.conn || f.done) continue;
          f.done = true;
          f.failed = !parse_list_resp(e.data.data(), e.data.size(), f.listing);
          s_.tunnel.close(e.conn);  // one listing per session
        }
      }
    } else if (e.type == TunnelEvent::Closed) {
      served_.erase(e.conn);
    } else if (e.type == TunnelEvent::AttemptFailed) {
      for (auto& kv : fetches_)
        if (kv.second.attempt == e.conn && !kv.second.done) kv.second.done = kv.second.failed = true;
    }
  }
}

void OpenGymService::tick() {
  uint64_t now = s_.env.clock.now_ms();
  bool pending = false;
  for (auto& kv : fetches_) {
    Fetch& f = kv.second;
    if (!f.done && now >= f.deadline) {
      f.done = f.failed = true;
      if (f.conn) s_.tunnel.close(f.conn);
    }
    pending |= !f.done;
  }
  if (!pending && !fetches_.empty()) s_.policy.remove_open_gym_search(ctx_);
}

}  // namespace venom::net
