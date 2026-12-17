#include "netlib/tunnel.h"

#include <algorithm>

namespace venom::net {

static Hash32 pake_sid(const ICrypto& c, const Hash32& ctx, uint64_t conn) {
  Writer w;
  w.h(ctx);
  w.u64(conn);
  return gym::hash_tagged(c, "venom.net.pake.sid.v1", w.data());
}

static Hash32 pair_key(const ICrypto& c, const ConnInfo& i) {
  Writer w;
  const PubKey& lo = i.eph_i < i.eph_r ? i.eph_i : i.eph_r;
  const PubKey& hi = i.eph_i < i.eph_r ? i.eph_r : i.eph_i;
  w.h(lo);
  w.h(hi);
  return gym::hash_tagged(c, "venom.net.dedup.v1", w.data());
}

bool Tunnel::ReplayWin::check_and_set(uint64_t seq) {
  if (seq == 0) return false;
  const uint64_t W = 1024;
  if (seq > top) {
    uint64_t shift = seq - top;
    if (shift >= W) {
      bits.fill(0);
    } else {
      for (uint64_t s = top + 1; s <= seq; ++s) {
        uint64_t idx = s % W;
        bits[idx / 64] &= ~(1ull << (idx % 64));
      }
    }
    top = seq;
  } else if (top - seq >= W) {
    return false;
  }
  uint64_t idx = seq % W;
  uint64_t mask = 1ull << (idx % 64);
  if (bits[idx / 64] & mask) return false;
  bits[idx / 64] |= mask;
  return true;
}

Tunnel::Tunnel(Mux& mux, ICrypto& c, IRandom& rng, const KeyPair& identity, IPurposePolicy& policy, IPake* pake,
               TunnelConfig cfg)
    : mux_(mux), c_(c), rng_(rng), id_(identity), policy_(policy), pake_(pake), cfg_(cfg) {
  Bytes sealed;
  Hash32 k, n;
  c_.aead_seal(k, n, Bytes(), sealed);
  overhead_ = sealed.size();
}

void Tunnel::emit(TunnelEvent::Type t, ConnId c, Channel ch, Bytes data, PubKey peer) {
  TunnelEvent e;
  e.type = t;
  e.conn = c;
  e.channel = ch;
  e.data = std::move(data);
  e.peer = peer;
  events_.push_back(std::move(e));
}

std::vector<TunnelEvent> Tunnel::take_events() {
  std::vector<TunnelEvent> out;
  out.swap(events_);
  return out;
}

const ConnInfo* Tunnel::info(ConnId c) const {
  auto it = conns_.find(c);
  return it == conns_.end() ? nullptr : &it->second.info;
}

std::vector<ConnId> Tunnel::connections() const {
  std::vector<ConnId> v;
  for (const auto& kv : conns_) v.push_back(kv.first);
  return v;
}

ConnId Tunnel::find(const PubKey& peer, Purpose p, const Hash32& ctx) const {
  for (const auto& kv : conns_)
    if (kv.second.info.peer == peer && kv.second.info.purpose == p && kv.second.info.ctx == ctx) return kv.first;
  return 0;
}

ConnId Tunnel::find(const PubKey& peer, const PubKey& install, Purpose p, const Hash32& ctx) const {
  for (const auto& kv : conns_)
    if (kv.second.info.peer == peer && kv.second.info.peer_install == install && kv.second.info.purpose == p &&
        kv.second.info.ctx == ctx)
      return kv.first;
  return 0;
}

bool Tunnel::take(Bucket& b, const ChannelLimit& lim, size_t bytes, uint64_t now) {
  if (!b.init) {
    b.init = true;
    b.last_ms = now;
    b.pkt_milli = uint64_t(lim.burst_pkts) * 1000;
    b.byte_milli = uint64_t(lim.bytes_per_s) * 1000;
  }
  uint64_t dt = now > b.last_ms ? now - b.last_ms : 0;
  b.last_ms = now;
  uint64_t pcap = uint64_t(lim.burst_pkts) * 1000, bcap = uint64_t(lim.bytes_per_s) * 1000;
  b.pkt_milli = std::min(pcap, b.pkt_milli + dt * lim.pkts_per_s);
  b.byte_milli = std::min(bcap, b.byte_milli + dt * lim.bytes_per_s);
  if (b.pkt_milli < 1000 || b.byte_milli < uint64_t(bytes) * 1000) return false;
  b.pkt_milli -= 1000;
  b.byte_milli -= uint64_t(bytes) * 1000;
  return true;
}

bool Tunnel::channel_allowed(const Conn& c, Channel ch) const {
  switch (ch) {
    case Channel::Control: return true;
    case Channel::Game: return c.info.purpose == Purpose::MatchedOpponent;
    case Channel::Relay: return c.info.purpose == Purpose::Relay;
    case Channel::Bulk: return c.info.purpose == Purpose::GymMember;
    default: return false;
  }
}

bool Tunnel::ctl_allowed(const Conn& c, uint8_t t) const {
  if (t == ctl::Keepalive || t == ctl::Close) return true;
  switch (c.info.purpose) {
    case Purpose::GymMember: return t >= ctl::AppFirst;
    case Purpose::MatchedOpponent: return t >= ctl::AppFirst || (t >= ctl::QmFirst && t <= ctl::QmLast);
    case Purpose::InvitePake: return t >= ctl::InvFirst && t <= ctl::InvLast;
    case Purpose::QuickMatch: return t >= ctl::QmFirst && t <= ctl::QmLast;
    case Purpose::Relay: return t >= ctl::GrantReq && t <= ctl::BindFail;
    case Purpose::OpenGym: return t == ctl::OgReq || t == ctl::OgResp;
  }
  return false;
}

CandType Tunnel::classify_path(const Path& p, const std::vector<Candidate>* cands) const {
  if (p.kind == PathKind::Relayed) return CandType::Prflx;
  if (cands)
    for (const Candidate& c : *cands)
      if (c.addr == p.addr) return c.type;
  return CandType::Prflx;
}

bool Tunnel::send_raw(const Path& p, const Bytes& frame, bool) {
  if (p.kind == PathKind::Direct) return mux_.send(SendKind::Peer, p.addr, frame);
  Bytes outer;
  outer.reserve(frame.size() + 33);
  outer.push_back(1);  // relay op DATA
  outer.insert(outer.end(), p.relay_peer.b.begin(), p.relay_peer.b.end());
  outer.insert(outer.end(), frame.begin(), frame.end());
  return send(p.relay_conn, Channel::Relay, outer);
}

// ------------------------------------------------------------------ connect

ConnId Tunnel::connect(const std::vector<Candidate>& remote, Purpose p, const Hash32& ctx, const PubKey* expected,
                       const PubKey* expected_install) {
  uint64_t now = mux_.clock().now_ms();
  Attempt a;
  do {
    a.id = rng_.u64();
  } while (a.id == 0 || attempts_.count(a.id) || conns_.count(a.id) || halfopen_.count(a.id));
  a.purpose = p;
  a.ctx = ctx;
  if (expected) {
    a.has_expected = true;
    a.expected = *expected;
  }
  if (expected_install) {
    a.has_expected_install = true;
    a.expected_install = *expected_install;
  }
  for (const Candidate& c : remote) {
    if (!c.addr.valid() || c.addr.port == 0) continue;
    if (std::find(a.cands.begin(), a.cands.end(), c) != a.cands.end()) continue;
    a.cands.push_back(c);
    mux_.allow().add_permit(c.addr, now);
  }
  if (expected && !a.cands.empty()) {
    if (recent_cands_.size() > 1024) recent_cands_.clear();
    recent_cands_[*expected] = a.cands;
  }
  a.eph = gym::make_keypair(c_, rng_.h32());
  a.init.purpose = uint8_t(p);
  a.init.ctx = ctx;
  a.init.identity = id_.pk;
  a.init.install = install_;
  a.init.eph = a.eph.pk;
  a.init.ts = now;
  if (p == Purpose::InvitePake) {
    Bytes pw;
    if (!pake_ || !policy_.pake_password(ctx, pw)) return 0;
    if (!pake_->start(pw, pake_sid(c_, ctx, a.id), true, a.pake, a.init.pake)) return 0;
    a.use_pake = true;
  }
  c_.sign(id_.sk, init_signed_hash(c_, a.init), a.init.sig);
  a.init_frame = hs_frame_build(c_, a.id, encode_init(a.init));
  a.start = now;
  a.next = now;  // first probe on the next tick
  ConnId id = a.id;
  attempts_[id] = std::move(a);
  tick();
  return id;
}

ConnId Tunnel::connect_via_relay(ConnId relay_conn, const PubKey& peer, Purpose p, const Hash32& ctx) {
  auto rc = conns_.find(relay_conn);
  if (rc == conns_.end() || rc->second.info.purpose != Purpose::Relay) return 0;
  ConnId id = connect({}, p, ctx, &peer);
  if (!id) return 0;
  Attempt& a = attempts_[id];
  a.via_relay = true;
  a.relay_path.kind = PathKind::Relayed;
  a.relay_path.relay_conn = relay_conn;
  a.relay_path.relay_peer = peer;
  a.next = mux_.clock().now_ms();
  tick();
  return id;
}

void Tunnel::cancel(ConnId a) { attempts_.erase(a); }

// ------------------------------------------------------------------ receive

bool Tunnel::on_datagram(const Datagram& d) {
  Path p;
  p.kind = PathKind::Direct;
  p.addr = d.from;
  on_packet(p, d.data.data(), d.data.size());
  return true;
}

void Tunnel::on_packet(const Path& from, const uint8_t* p, size_t n) {
  st_.rx_frames++;
  FrameHeader h;
  const uint8_t* body = nullptr;
  if (!frame_parse(p, n, h, body)) {
    st_.drop_parse++;
    return;
  }
  uint64_t now = mux_.clock().now_ms();
  if (h.channel == Channel::Handshake) {
    if (from.kind == PathKind::Direct && !take(hs_buckets_[from.addr], cfg_.limits[0], n, now)) {
      st_.drop_rate++;
      return;
    }
    if (hs_buckets_.size() > 4096) hs_buckets_.clear();
    Bytes msg;
    if (!hs_frame_open(c_, h, body, h.len, msg)) {
      st_.hs_bad++;
      return;
    }
    on_handshake(from, h, msg);
    return;
  }
  auto it = conns_.find(h.conn);
  if (it == conns_.end()) {
    auto ho = halfopen_.find(h.conn);
    if (ho != halfopen_.end() && ho->second.early.size() < 8) {
      ho->second.early.emplace_back(from, Bytes(p, p + n));  // replayed once the FIN verifies
      return;
    }
    st_.drop_unknown_conn++;
    return;
  }
  on_data(from, it->second, h, body, h.len);
}

void Tunnel::on_handshake(const Path& from, const FrameHeader& h, const Bytes& msg) {
  switch (hs_type(msg)) {
    case kHsInit: {
      HsInit m;
      if (!decode_init(msg, m)) {
        st_.hs_bad++;
        return;
      }
      on_init(from, h.conn, m);
      return;
    }
    case kHsResp: {
      HsResp m;
      if (!decode_resp(msg, m)) {
        st_.hs_bad++;
        return;
      }
      on_resp(from, h.conn, m);
      return;
    }
    case kHsFin: {
      HsFin m;
      if (!decode_fin(msg, m)) {
        st_.hs_bad++;
        return;
      }
      on_fin(from, h.conn, m);
      return;
    }
    default:
      st_.hs_bad++;
  }
}

void Tunnel::on_init(const Path& from, uint64_t conn, const HsInit& m) {
  uint64_t now = mux_.clock().now_ms();
  if (m.identity == id_.pk) return;
  if (attempts_.count(conn) || conns_.count(conn)) return;  // ours / already established
  auto ho = halfopen_.find(conn);
  if (ho != halfopen_.end()) {
    // Same INIT arriving over another candidate path: answer that path too.
    if (encode_init(ho->second.init) != encode_init(m)) return;
    if (std::find(ho->second.answered.begin(), ho->second.answered.end(), from) == ho->second.answered.end() &&
        ho->second.answered.size() < 8) {
      ho->second.answered.push_back(from);
      if (from.kind == PathKind::Direct) mux_.allow().add_permit(from.addr, now);
      send_raw(from, ho->second.resp_frame, false);
    }
    return;
  }
  uint64_t skew = m.ts > now ? m.ts - now : now - m.ts;
  if (skew > cfg_.max_ts_skew_ms) {
    st_.hs_bad_ts++;
    return;
  }
  if (!c_.verify(m.identity, init_signed_hash(c_, m), m.sig)) {
    st_.hs_bad_sig++;
    return;
  }
  if (from.kind == PathKind::Relayed && from.relay_peer != m.identity) {
    st_.hs_wrong_identity++;
    return;
  }
  Purpose p = Purpose(m.purpose);
  Bytes pw;
  if (p == Purpose::InvitePake) {
    if (!pake_ || !policy_.pake_password(m.ctx, pw)) {
      st_.hs_purpose_refused++;
      return;
    }
  } else if (!policy_.allow_peer(p, m.ctx, m.identity, false)) {
    st_.hs_purpose_refused++;
    return;
  }
  if (halfopen_.size() >= cfg_.max_halfopen) {
    st_.hs_halfopen_full++;
    return;
  }
  HsResp r;
  r.identity = id_.pk;
  r.install = install_;
  KeyPair eph = gym::make_keypair(c_, rng_.h32());
  r.eph = eph.pk;
  Hash32 isk;
  if (p == Purpose::InvitePake) {
    PakeState ps;
    if (!pake_->start(pw, pake_sid(c_, m.ctx, conn), false, ps, r.pake)) return;
    if (!pake_->finish(ps, m.pake, isk)) {
      st_.hs_bad++;
      return;
    }
  }
  Hash32 dh;
  if (!c_.dh(eph.sk, m.eph, dh)) return;
  Hash32 t2 = transcript2(c_, m, r);
  HalfOpen h;
  h.master = hs_master(c_, dh, isk, t2);
  c_.sign(id_.sk, hs_sig_hash(c_, "venom.net.hs.resp.v1", t2), r.sig);
  r.confirm = hs_confirm(c_, h.master, "r-confirm", t2);
  h.t3 = transcript3(c_, t2, r);
  h.init = m;
  h.created = now;
  h.answered.push_back(from);
  h.resp_frame = hs_frame_build(c_, conn, encode_resp(r));
  if (from.kind == PathKind::Direct) mux_.allow().add_permit(from.addr, now);
  send_raw(from, h.resp_frame, false);
  halfopen_[conn] = std::move(h);
}

void Tunnel::on_resp(const Path& from, uint64_t conn, const HsResp& m) {
  auto it = attempts_.find(conn);
  if (it == attempts_.end()) return;  // late reply: the first authenticated reply already won
  Attempt& a = it->second;
  if (a.via_relay ? !(from == a.relay_path) : from.kind != PathKind::Direct) return;
  if (m.identity == id_.pk) return;
  if ((a.has_expected && m.identity != a.expected) || (a.via_relay && m.identity != a.relay_path.relay_peer) ||
      (a.has_expected_install && m.install != a.expected_install)) {
    st_.hs_wrong_identity++;
    return;
  }
  Hash32 t2 = transcript2(c_, a.init, m);
  if (!c_.verify(m.identity, hs_sig_hash(c_, "venom.net.hs.resp.v1", t2), m.sig)) {
    st_.hs_bad_sig++;
    return;
  }
  if (a.purpose != Purpose::InvitePake && !policy_.allow_peer(a.purpose, a.ctx, m.identity, true)) {
    st_.hs_purpose_refused++;
    return;
  }
  Hash32 isk;
  if (a.use_pake) {
    PakeState ps = a.pake;
    if (!pake_->finish(ps, m.pake, isk)) {
      st_.hs_bad++;
      return;
    }
  }
  Hash32 dh;
  if (!c_.dh(a.eph.sk, m.eph, dh)) return;
  Hash32 master = hs_master(c_, dh, isk, t2);
  if (hs_confirm(c_, master, "r-confirm", t2) != m.confirm) {
    st_.hs_bad_confirm++;  // e.g. the responder does not hold the invite handle
    return;
  }
  Hash32 t3 = transcript3(c_, t2, m);
  HsFin f;
  c_.sign(id_.sk, hs_sig_hash(c_, "venom.net.hs.fin.v1", t3), f.sig);
  f.confirm = hs_confirm(c_, master, "i-confirm", t3);
  Conn c;
  c.info.id = conn;
  c.info.peer = m.identity;
  c.info.peer_install = m.install;
  c.info.purpose = a.purpose;
  c.info.ctx = a.ctx;
  c.info.initiator = true;
  c.info.path = from;
  c.info.eph_i = a.eph.pk;
  c.info.eph_r = m.eph;
  c.info.won = classify_path(from, &a.cands);
  hs_keys(c_, master, t3, c.k_tx, c.k_rx);
  c.fin_frame = hs_frame_build(c_, conn, encode_fin(f));
  c.fin_pending = true;
  attempts_.erase(it);
  if (from.kind == PathKind::Direct) mux_.allow().add_authenticated(from.addr);
  send_raw(from, c.fin_frame, true);
  uint64_t now = mux_.clock().now_ms();
  c.fin_sends = 1;
  c.fin_next = now + cfg_.fin_retry_ms;
  establish(std::move(c));
}

void Tunnel::on_fin(const Path& from, uint64_t conn, const HsFin& m) {
  auto it = halfopen_.find(conn);
  if (it == halfopen_.end()) return;
  HalfOpen& h = it->second;
  if (std::find(h.answered.begin(), h.answered.end(), from) == h.answered.end()) return;
  if (!c_.verify(h.init.identity, hs_sig_hash(c_, "venom.net.hs.fin.v1", h.t3), m.sig)) {
    st_.hs_bad_sig++;
    return;
  }
  if (hs_confirm(c_, h.master, "i-confirm", h.t3) != m.confirm) {
    st_.hs_bad_confirm++;  // e.g. the initiator does not hold the invite handle
    return;
  }
  Conn c;
  c.info.id = conn;
  c.info.peer = h.init.identity;
  c.info.peer_install = h.init.install;
  c.info.purpose = Purpose(h.init.purpose);
  c.info.ctx = h.init.ctx;
  c.info.initiator = false;
  c.info.path = from;
  c.info.eph_i = h.init.eph;
  // eph_r is inside the cached RESP frame; recover it.
  {
    Bytes msg;
    FrameHeader fh;
    const uint8_t* body;
    HsResp r;
    if (frame_parse(h.resp_frame.data(), h.resp_frame.size(), fh, body) && hs_frame_open(c_, fh, body, fh.len, msg) &&
        decode_resp(msg, r))
      c.info.eph_r = r.eph;
  }
  // Remote candidate type: from a pending attempt of ours towards this peer.
  const std::vector<Candidate>* cands = nullptr;
  auto rc = recent_cands_.find(c.info.peer);
  if (rc != recent_cands_.end()) cands = &rc->second;
  c.info.won = classify_path(from, cands);
  hs_keys(c_, h.master, h.t3, c.k_rx, c.k_tx);
  std::vector<std::pair<Path, Bytes>> early = std::move(h.early);
  halfopen_.erase(it);
  if (from.kind == PathKind::Direct) mux_.allow().add_authenticated(from.addr);
  ConnId id = conn;
  establish(std::move(c));
  // Tell the initiator we have it (stops FIN retransmission).
  if (conns_.count(id)) send(id, Channel::Control, Bytes{ctl::Keepalive});
  for (auto& e : early)
    if (conns_.count(id)) on_packet(e.first, e.second.data(), e.second.size());
}

void Tunnel::establish(Conn&& cin) {
  uint64_t now = mux_.clock().now_ms();
  cin.info.established_at = now;
  cin.last_rx = now;
  cin.last_tx = now;
  ConnId id = cin.info.id;
  // Duplicate sessions (both sides initiated): keep the one with the lower
  // pair key, computed identically on both sides.
  for (auto& kv : conns_) {
    ConnInfo& o = kv.second.info;
    if (o.peer == cin.info.peer && o.peer_install == cin.info.peer_install && o.purpose == cin.info.purpose &&
        o.ctx == cin.info.ctx) {
      if (pair_key(c_, o) < pair_key(c_, cin.info)) {
        st_.dedup_closed++;
        // Still finish the peer's handshake view by sending FIN (if ours) so
        // it can dedup the same way; then drop it silently.
        if (cin.fin_pending) send_raw(cin.info.path, cin.fin_frame, true);
        return;
      }
      ConnId old = kv.first;
      st_.dedup_closed++;
      conns_.emplace(id, std::move(cin));
      drop_conn(old, true, false);
      goto added;
    }
  }
  conns_.emplace(id, std::move(cin));
added:
  // Cancel attempts to the same peer and purpose (the session exists).
  for (auto it = attempts_.begin(); it != attempts_.end();) {
    const Conn& c = conns_[id];
    bool same = it->second.purpose == c.info.purpose && it->second.ctx == c.info.ctx;
    if (same) {
      if (it->second.has_expected) {
        same = it->second.expected == c.info.peer &&
               (!it->second.has_expected_install || it->second.expected_install == c.info.peer_install);
      } else {
        same = c.info.path.kind == PathKind::Direct &&
               std::any_of(it->second.cands.begin(), it->second.cands.end(),
                           [&](const Candidate& k) { return k.addr == c.info.path.addr; });
      }
    }
    if (same)
      it = attempts_.erase(it);
    else
      ++it;
  }
  emit(TunnelEvent::Established, id, Channel::Control, {}, conns_[id].info.peer);
}

void Tunnel::drop_conn(ConnId id, bool notify, bool send_close) {
  auto it = conns_.find(id);
  if (it == conns_.end()) return;
  if (send_close) send(id, Channel::Control, Bytes{ctl::Close});
  if (relay_server_) relay_server_->unbind_conn(id);
  bool still = false;
  for (const auto& kv : conns_)
    if (kv.first != id && kv.second.info.path == it->second.info.path) still = true;
  if (!still && it->second.info.path.kind == PathKind::Direct) mux_.allow().remove_authenticated(it->second.info.path.addr);
  PubKey peer = it->second.info.peer;
  conns_.erase(it);
  // Relayed sessions that ran through this relay session die with it.
  std::vector<ConnId> dead;
  for (const auto& kv : conns_)
    if (kv.second.info.path.kind == PathKind::Relayed && kv.second.info.path.relay_conn == id) dead.push_back(kv.first);
  if (notify) emit(TunnelEvent::Closed, id, Channel::Control, {}, peer);
  for (ConnId d : dead) drop_conn(d, true, false);
}

void Tunnel::on_data(const Path& from, Conn& c, const FrameHeader& h, const uint8_t* body, size_t n) {
  const ChannelLimit& lim = cfg_.limits[size_t(h.channel)];
  // Structural checks before any crypto: channel allowed for the purpose,
  // payload size within the channel limit.
  if (!channel_allowed(c, h.channel)) {
    st_.drop_channel++;
    return;
  }
  if (n < overhead_ || n - overhead_ > lim.max_payload) {
    st_.drop_size++;
    return;
  }
  if (from.kind != c.info.path.kind ||
      (from.kind == PathKind::Relayed && (from.relay_conn != c.info.path.relay_conn ||
                                          from.relay_peer != c.info.path.relay_peer))) {
    st_.drop_mac++;
    return;
  }
  Bytes payload;
  if (!frame_open(c_, c.k_rx, h, body, n, payload)) {
    st_.drop_mac++;
    return;
  }
  if (!c.rx.check_and_set(h.seq)) {
    st_.drop_replay++;
    return;
  }
  uint64_t now = mux_.clock().now_ms();
  if (!take(c.rx_bucket[size_t(h.channel)], lim, payload.size(), now)) {
    st_.drop_rate++;
    return;
  }
  c.last_rx = now;
  c.fin_pending = false;
  if (from.kind == PathKind::Direct && from.addr != c.info.path.addr) {
    // Authenticated packet from a new address (NAT rebinding): follow it.
    mux_.allow().add_authenticated(from.addr);
    c.info.path = from;
  }
  ConnId id = c.info.id;
  if (h.channel == Channel::Control) {
    on_control(c, payload);
    return;
  }
  if (h.channel == Channel::Relay) {
    on_relay_channel(c, payload);
    return;
  }
  st_.rx_delivered++;
  emit(TunnelEvent::Data, id, h.channel, std::move(payload), c.info.peer);
}

void Tunnel::on_control(Conn& c, const Bytes& payload) {
  if (payload.empty()) return;
  uint8_t t = payload[0];
  if (!ctl_allowed(c, t)) {
    st_.drop_ctl_type++;
    return;
  }
  ConnId id = c.info.id;
  if (c.info.purpose == Purpose::OpenGym && t != ctl::Keepalive && t != ctl::Close) {
    // Listing exchange only: a request is exactly 1 byte, a response at most
    // 1 + 4 + 1024 bytes, 4 messages/s per session (burst 4).
    static const ChannelLimit og{1100, 4, 4, 8192};
    bool size_ok = t == ctl::OgReq ? payload.size() == 1 : payload.size() <= 1 + 4 + 1024;
    if (!size_ok || !take(c.og_bucket, og, payload.size(), mux_.clock().now_ms())) {
      st_.drop_opengym++;
      return;
    }
  }
  if (t == ctl::Keepalive) return;
  if (t == ctl::Close) {
    drop_conn(id, true, false);
    return;
  }
  if (t >= ctl::GrantReq && t <= ctl::BindFail) {
    Reader r(payload.data() + 1, payload.size() - 1);
    if (t == ctl::GrantReq && relay_server_) {
      PubKey peer = r.h();
      if (!r.finish()) return;
      RelayGrant g;
      Writer w;
      if (relay_server_->issue(c.info.peer, peer, g)) {
        w.u8(ctl::Grant);
        w.bytes(encode_grant(g));
      } else {
        w.u8(ctl::GrantDeny);
        w.h(peer);
      }
      send(id, Channel::Control, w.data());
    } else if (t == ctl::Bind && relay_server_) {
      RelayGrant g;
      Bytes gb = r.bytes(512);
      if (!r.finish() || !decode_grant(gb, g)) return;
      Writer w;
      w.u8(relay_server_->bind(c.info.peer, id, g) ? ctl::BindOk : ctl::BindFail);
      w.h(g.peer);
      send(id, Channel::Control, w.data());
    } else if (t == ctl::Grant && c.info.initiator) {
      RelayGrant g;
      Bytes gb = r.bytes(512);
      if (!r.finish() || !decode_grant(gb, g)) return;
      if (g.relay != c.info.peer || g.grantee != id_.pk || !verify_grant(c_, g, mux_.clock().now_ms())) return;
      c.held_grants[g.peer] = g;
      Writer w;
      w.u8(ctl::Bind);
      w.bytes(gb);
      send(id, Channel::Control, w.data());
    } else if ((t == ctl::GrantDeny || t == ctl::BindOk || t == ctl::BindFail) && c.info.initiator) {
      PubKey peer = r.h();
      if (!r.finish()) return;
      c.grant_retry.erase(peer);
      if (t == ctl::BindOk && c.held_grants.count(peer)) {
        c.bound[peer] = true;
        emit(TunnelEvent::RelayBound, id, Channel::Control, {}, peer);
      } else if (t != ctl::BindOk) {
        emit(TunnelEvent::RelayDenied, id, Channel::Control, {}, peer);
      }
    }
    return;
  }
  st_.rx_delivered++;
  emit(TunnelEvent::Data, id, Channel::Control, payload, c.info.peer);
}

void Tunnel::on_relay_channel(Conn& c, const Bytes& payload) {
  if (payload.size() < 33 + kFrameHeader) return;
  PubKey other;
  for (int i = 0; i < 32; ++i) other.b[i] = payload[1 + i];
  const uint8_t* inner = payload.data() + 33;
  size_t inner_n = payload.size() - 33;
  if (payload[0] == 1 && relay_server_) {
    uint64_t target = 0;
    if (!relay_server_->route(c.info.peer, other, inner_n, target)) return;
    Bytes out;
    out.reserve(payload.size());
    out.push_back(2);  // DATA_FROM
    out.insert(out.end(), c.info.peer.b.begin(), c.info.peer.b.end());
    out.insert(out.end(), inner, inner + inner_n);
    send(target, Channel::Relay, out);
    return;
  }
  if (payload[0] == 2 && c.info.initiator) {
    // Relayed packet from `other` (the relay authenticated it).
    if (!c.bound.count(other)) return;
    Path p;
    p.kind = PathKind::Relayed;
    p.relay_conn = c.info.id;
    p.relay_peer = other;
    on_packet(p, inner, inner_n);
  }
}

// ------------------------------------------------------------------ send

bool Tunnel::send(ConnId id, Channel ch, const Bytes& payload) {
  auto it = conns_.find(id);
  if (it == conns_.end() || ch == Channel::Handshake) return false;
  Conn& c = it->second;
  if (!channel_allowed(c, ch)) return false;
  const ChannelLimit& lim = cfg_.limits[size_t(ch)];
  uint64_t now = mux_.clock().now_ms();
  if (payload.size() > lim.max_payload || !take(c.tx_bucket[size_t(ch)], lim, payload.size(), now)) {
    st_.tx_refused_limit++;
    return false;
  }
  FrameHeader h;
  h.channel = ch;
  h.conn = id;
  h.seq = c.tx_seq++;
  Bytes frame;
  if (!frame_seal(c_, c.k_tx, h, payload, frame)) return false;
  c.last_tx = now;
  Path p = c.info.path;
  return send_raw(p, frame, true);
}

void Tunnel::close(ConnId id) { drop_conn(id, false, true); }

bool Tunnel::promote(ConnId id) {
  auto it = conns_.find(id);
  if (it == conns_.end() || it->second.info.purpose != Purpose::QuickMatch) return false;
  it->second.info.purpose = Purpose::MatchedOpponent;
  return true;
}

bool Tunnel::request_grant(ConnId relay_conn, const PubKey& peer) {
  auto it = conns_.find(relay_conn);
  if (it == conns_.end() || it->second.info.purpose != Purpose::Relay || !it->second.info.initiator) return false;
  Writer w;
  w.u8(ctl::GrantReq);
  w.h(peer);
  it->second.grant_retry[peer] = {mux_.clock().now_ms() + 500, 1};  // resent until bound or denied
  return send(relay_conn, Channel::Control, w.data());
}

bool Tunnel::has_bound_grant(ConnId relay_conn, const PubKey& peer) const {
  auto it = conns_.find(relay_conn);
  return it != conns_.end() && it->second.bound.count(peer);
}

// ------------------------------------------------------------------ timers

void Tunnel::tick() {
  uint64_t now = mux_.clock().now_ms();
  for (auto it = attempts_.begin(); it != attempts_.end();) {
    Attempt& a = it->second;
    if (now - a.start > cfg_.punch_duration_ms) {
      ConnId id = it->first;
      it = attempts_.erase(it);
      emit(TunnelEvent::AttemptFailed, id);
      continue;
    }
    if (now >= a.next) {
      if (a.via_relay) {
        send_raw(a.relay_path, a.init_frame, false);
        st_.probes_sent++;
      } else {
        for (const Candidate& k : a.cands) {
          if (is_relay_mailbox(k.addr) && now - a.start < cfg_.relay_delay_ms) continue;
          if (cfg_.relay_only && !is_relay_mailbox(k.addr)) continue;
          mux_.allow().add_permit(k.addr, now);
          Path p;
          p.addr = k.addr;
          send_raw(p, a.init_frame, false);
          st_.probes_sent++;
        }
      }
      a.next = now + cfg_.punch_interval_ms;
    }
    ++it;
  }
  for (auto it = halfopen_.begin(); it != halfopen_.end();) {
    if (now - it->second.created > cfg_.halfopen_ttl_ms)
      it = halfopen_.erase(it);
    else
      ++it;
  }
  std::vector<ConnId> dead;
  for (auto& kv : conns_) {
    Conn& c = kv.second;
    if (c.fin_pending && now >= c.fin_next) {
      if (c.fin_sends >= 25) {
        c.fin_pending = false;
      } else {
        send_raw(c.info.path, c.fin_frame, true);
        c.fin_sends++;
        c.fin_next = now + cfg_.fin_retry_ms;
      }
    }
    if (now - c.last_rx > cfg_.idle_timeout_ms) {
      dead.push_back(kv.first);
      continue;
    }
    for (auto& g : c.grant_retry) {
      if (now < g.second.first || g.second.second >= 10) continue;
      Writer w;
      if (c.held_grants.count(g.first)) {  // have the grant: re-send the bind
        w.u8(ctl::Bind);
        w.bytes(encode_grant(c.held_grants[g.first]));
      } else {
        w.u8(ctl::GrantReq);
        w.h(g.first);
      }
      send(kv.first, Channel::Control, w.data());
      g.second = {now + 500, g.second.second + 1};
    }
    if (now - c.last_tx >= cfg_.keepalive_ms) send(kv.first, Channel::Control, Bytes{ctl::Keepalive});
  }
  for (ConnId d : dead) drop_conn(d, true, false);
}

}  // namespace venom::net
