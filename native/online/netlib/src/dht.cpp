#include "netlib/dht.h"

#include <algorithm>
#include <cstdio>

namespace venom::net {

std::string bep44_sign_buffer(const std::string& salt, int64_t seq, const std::string& v) {
  std::string out;
  char buf[48];
  if (!salt.empty()) {
    std::snprintf(buf, sizeof(buf), "4:salt%zu:", salt.size());
    out += buf;
    out += salt;
  }
  std::snprintf(buf, sizeof(buf), "3:seqi%llde1:v", (long long)seq);
  out += buf;
  out += bencode(BValue::str(v));
  return out;
}

Id20 bep44_target(const PubKey& k, const std::string& salt) {
  std::string s(reinterpret_cast<const char*>(k.b.data()), 32);
  s += salt;
  return sha1(s);
}

bool bep44_sign(const ICrypto& c, const SecretKey& sk, BepItem& it) {
  std::string buf = bep44_sign_buffer(it.salt, it.seq, it.v);
  return c.sign(sk, reinterpret_cast<const uint8_t*>(buf.data()), buf.size(), it.sig);
}

bool bep44_verify(const ICrypto& c, const BepItem& it) {
  if (it.salt.size() > 64 || bencode(BValue::str(it.v)).size() > kBep44MaxV || it.seq < 0) return false;
  std::string buf = bep44_sign_buffer(it.salt, it.seq, it.v);
  return c.verify(it.k, reinterpret_cast<const uint8_t*>(buf.data()), buf.size(), it.sig);
}

bool parse_nodes(const std::string& s, bool v6, std::vector<DhtNodeInfo>& out) {
  size_t step = v6 ? 38 : 26;
  if (s.size() % step != 0 || s.size() > step * 64) return false;
  const uint8_t* p = reinterpret_cast<const uint8_t*>(s.data());
  for (size_t off = 0; off < s.size(); off += step) {
    DhtNodeInfo n;
    for (int i = 0; i < 20; ++i) n.id[i] = p[off + i];
    if (!from_compact(p + off + 20, step - 20, n.addr)) return false;
    out.push_back(n);
  }
  return true;
}

std::string compact_nodes(const std::vector<DhtNodeInfo>& v) {
  std::string s;
  for (const auto& n : v) {
    s += id_str(n.id);
    s += compact(n.addr);
  }
  return s;
}

static bool closer(const Id20& t, const Id20& a, const Id20& b) {
  for (int i = 0; i < 20; ++i) {
    uint8_t x = uint8_t(a[i] ^ t[i]), y = uint8_t(b[i] ^ t[i]);
    if (x != y) return x < y;
  }
  return false;
}

DhtClient::DhtClient(Mux& m, ICrypto& c, IRandom& rng, DhtConfig cfg) : mux_(m), c_(c), rng_(rng), cfg_(cfg) {
  rng_.fill(id_.data(), id_.size());
}

std::string DhtClient::next_t() {
  ++tx_counter_;
  std::string t;
  t.push_back(char(tx_counter_ >> 8));
  t.push_back(char(tx_counter_ & 0xff));
  return t;
}

BValue DhtClient::base_args() const {
  BValue a = BValue::mkdict();
  a.set("id", BValue::str(id_str(id_)));
  return a;
}

void DhtClient::learn(const DhtNodeInfo& n) {
  if (!is_public(n.addr) || n.addr.port == 0) return;
  if (routing_.size() >= cfg_.max_routing && !routing_.count(n.id)) return;
  routing_[n.id] = n.addr;
}

void DhtClient::add_cand(Lookup& l, const DhtNodeInfo& n) {
  if (!is_public(n.addr) || n.addr.port == 0) return;
  for (auto& c : l.cands)
    if (c.addr == n.addr) {
      if (!c.id_known) {
        c.id = n.id;
        c.id_known = true;
      }
      return;
    }
  Cand c;
  c.id = n.id;
  c.id_known = true;
  c.addr = n.addr;
  l.cands.push_back(c);
  std::stable_sort(l.cands.begin(), l.cands.end(), [&](const Cand& a, const Cand& b) {
    if (a.id_known != b.id_known) return a.id_known;
    return closer(l.target, a.id, b.id);
  });
  if (l.cands.size() > cfg_.max_candidates) {
    // drop the farthest unqueried ones
    for (size_t i = l.cands.size(); i-- > 0 && l.cands.size() > cfg_.max_candidates;)
      if (l.cands[i].st == 0) l.cands.erase(l.cands.begin() + long(i));
  }
}

void DhtClient::seed(Lookup& l) {
  // Drop routing entries the allowlist no longer covers (learned-node TTL).
  uint64_t now = mux_.clock().now_ms();
  for (auto it = routing_.begin(); it != routing_.end();) {
    if (!mux_.allow().is_dht_node(it->second, now))
      it = routing_.erase(it);
    else
      ++it;
  }
  std::vector<std::pair<Id20, Addr>> known(routing_.begin(), routing_.end());
  std::sort(known.begin(), known.end(), [&](auto& a, auto& b) { return closer(l.target, a.first, b.first); });
  for (size_t i = 0; i < known.size() && i < cfg_.k * 2; ++i) add_cand(l, {known[i].first, known[i].second});
  if (l.cands.size() < cfg_.k) {
    for (const Addr& b : mux_.allow().bootstrap_addrs()) {
      bool dup = false;
      for (auto& c : l.cands) dup |= c.addr == b;
      if (dup) continue;
      Cand c;
      c.addr = b;
      c.id_known = false;
      l.cands.push_back(c);
    }
  }
}

DhtClient::LookupId DhtClient::bootstrap() {
  Lookup l;
  l.kind = Kind::FindNode;
  l.target = id_;
  l.started = mux_.clock().now_ms();
  seed(l);
  LookupId id = next_lookup_++;
  lookups_[id] = std::move(l);
  step(id, lookups_[id]);
  return id;
}

DhtClient::LookupId DhtClient::get_peers(const Id20& ih) {
  Lookup l;
  l.kind = Kind::GetPeers;
  l.target = ih;
  l.started = mux_.clock().now_ms();
  seed(l);
  LookupId id = next_lookup_++;
  lookups_[id] = std::move(l);
  step(id, lookups_[id]);
  return id;
}

DhtClient::LookupId DhtClient::announce(const Id20& ih) {
  LookupId id = get_peers(ih);
  lookups_[id].kind = Kind::Announce;
  return id;
}

DhtClient::LookupId DhtClient::get_item(const PubKey& k, const std::string& salt) {
  Lookup l;
  l.kind = Kind::Get;
  l.key = k;
  l.salt = salt;
  l.target = bep44_target(k, salt);
  l.started = mux_.clock().now_ms();
  seed(l);
  LookupId id = next_lookup_++;
  lookups_[id] = std::move(l);
  step(id, lookups_[id]);
  return id;
}

DhtClient::LookupId DhtClient::put_item(const BepItem& item) {
  LookupId id = get_item(item.k, item.salt);
  lookups_[id].kind = Kind::Put;
  lookups_[id].put = item;
  return id;
}

bool DhtClient::done(LookupId id) const {
  auto it = lookups_.find(id);
  return it == lookups_.end() || it->second.phase == Phase::Done;
}

const LookupResult* DhtClient::result(LookupId id) const {
  auto it = lookups_.find(id);
  return it == lookups_.end() ? nullptr : &it->second.res;
}

void DhtClient::send_query(LookupId id, Lookup& l, Cand& c) {
  BValue a = base_args();
  std::string method;
  BValue want = BValue::mklist();
  want.list.push_back(BValue::str("n4"));
  want.list.push_back(BValue::str("n6"));
  switch (l.kind) {
    case Kind::FindNode:
      method = "find_node";
      a.set("target", BValue::str(id_str(l.target)));
      break;
    case Kind::GetPeers:
    case Kind::Announce:
      method = "get_peers";
      a.set("info_hash", BValue::str(id_str(l.target)));
      break;
    case Kind::Get:
    case Kind::Put:
      method = "get";
      a.set("target", BValue::str(id_str(l.target)));
      break;
  }
  a.set("want", want);
  std::string t = next_t();
  if (!mux_.send(SendKind::Dht, c.addr, krpc_query(t, method, std::move(a), true))) {
    c.st = 3;
    return;
  }
  st_.queries_sent++;
  c.st = 1;
  c.sent_at = mux_.clock().now_ms();
  tx_[t] = Tx{id, c.addr, false, c.sent_at};
}

void DhtClient::step(LookupId id, Lookup& l) {
  if (l.phase != Phase::Search) return;
  uint32_t inflight = 0;
  for (const auto& c : l.cands) inflight += c.st == 1;
  // Done when the k closest live candidates have all answered or failed.
  uint32_t seen = 0;
  bool pending_close = false;
  for (auto& c : l.cands) {
    if (c.st == 3) continue;
    if (seen >= cfg_.k) break;
    ++seen;
    if (c.st == 0) {
      if (inflight < cfg_.alpha) {
        send_query(id, l, c);
        if (c.st == 1) ++inflight;
      }
      pending_close = true;
    } else if (c.st == 1) {
      pending_close = true;
    }
  }
  if (!pending_close && inflight == 0) {
    if (l.kind == Kind::Announce || l.kind == Kind::Put)
      start_store(id, l);
    else
      l.phase = Phase::Done;
  }
}

void DhtClient::start_store(LookupId id, Lookup& l) {
  l.phase = Phase::Store;
  l.store_started = mux_.clock().now_ms();
  uint32_t sent = 0;
  for (auto& c : l.cands) {
    if (sent >= cfg_.k) break;
    if (c.st != 2 || c.token.empty()) continue;
    BValue a = base_args();
    std::string method;
    if (l.kind == Kind::Announce) {
      method = "announce_peer";
      a.set("implied_port", BValue::integer(1));
      a.set("info_hash", BValue::str(id_str(l.target)));
      a.set("port", BValue::integer(mux_.local_port()));
      a.set("token", BValue::str(c.token));
    } else {
      method = "put";
      a.set("k", BValue::str(std::string(reinterpret_cast<const char*>(l.put.k.b.data()), 32)));
      if (!l.put.salt.empty()) a.set("salt", BValue::str(l.put.salt));
      a.set("seq", BValue::integer(l.put.seq));
      a.set("sig", BValue::str(std::string(reinterpret_cast<const char*>(l.put.sig.b.data()), 64)));
      a.set("token", BValue::str(c.token));
      a.set("v", BValue::str(l.put.v));
    }
    std::string t = next_t();
    if (!mux_.send(SendKind::Dht, c.addr, krpc_query(t, method, std::move(a), true))) continue;
    st_.queries_sent++;
    tx_[t] = Tx{id, c.addr, true, mux_.clock().now_ms()};
    ++sent;
  }
  l.res.store_sent = sent;
  l.store_pending = sent;
  if (sent == 0) l.phase = Phase::Done;
}

bool DhtClient::on_datagram(const Datagram& d) {
  KrpcMsg m;
  if (!krpc_parse(d.data.data(), d.data.size(), m)) return false;
  if (m.y == 'q') {
    st_.inbound_queries_dropped++;  // BEP 43 read-only: never answer, never store
    return true;
  }
  auto tx = tx_.find(m.t);
  if (tx == tx_.end() || tx->second.addr != d.from) {
    st_.unmatched++;
    return true;
  }
  Tx t = tx->second;
  tx_.erase(tx);
  auto lit = lookups_.find(t.lookup);
  if (lit == lookups_.end()) return true;
  LookupId lid = lit->first;
  Lookup& l = lit->second;
  if (t.store) {
    if (m.y == 'r')
      l.res.store_acks++;
    else
      l.res.store_errors++;
    if (l.store_pending) --l.store_pending;
    if (l.store_pending == 0) l.phase = Phase::Done;
    return true;
  }
  Cand* c = nullptr;
  for (auto& x : l.cands)
    if (x.addr == d.from) c = &x;
  if (!c) return true;
  if (m.y == 'e') {
    st_.errors++;
    c->st = 3;
    step(lid, l);
    return true;
  }
  st_.responses++;
  const BValue& r = m.body;
  DhtNodeInfo self;
  id_from(*r.get_str("id"), self.id);
  self.addr = d.from;
  c->id = self.id;
  c->id_known = true;
  c->st = 2;
  l.res.responded++;
  learn(self);
  mux_.allow().add_learned_node(d.from, mux_.clock().now_ms());
  if (const std::string* tok = r.get_str("token"))
    if (tok->size() <= 64) c->token = *tok;
  std::vector<DhtNodeInfo> nodes;
  if (const std::string* n4 = r.get_str("nodes")) parse_nodes(*n4, false, nodes);
  if (const std::string* n6 = r.get_str("nodes6")) parse_nodes(*n6, true, nodes);
  uint64_t now = mux_.clock().now_ms();
  size_t accepted = 0;
  for (const auto& n : nodes) {
    if (accepted >= 16) break;  // bounded fan-out per response
    if (!is_public(n.addr)) continue;
    mux_.allow().add_learned_node(n.addr, now);
    add_cand(l, n);
    ++accepted;
  }
  if (l.kind == Kind::GetPeers || l.kind == Kind::Announce) {
    if (const BValue* vals = r.get("values")) {
      if (vals->t == BValue::List) {
        size_t n = 0;
        for (const auto& v : vals->list) {
          if (v.t != BValue::Str || ++n > 100) continue;
          Addr a;
          if (from_compact(reinterpret_cast<const uint8_t*>(v.s.data()), v.s.size(), a) && a.port != 0 &&
              std::find(l.res.peers.begin(), l.res.peers.end(), a) == l.res.peers.end())
            l.res.peers.push_back(a);
        }
      }
    }
  }
  if ((l.kind == Kind::Get || l.kind == Kind::Put) && r.get("v")) {
    BepItem it;
    const std::string* k = r.get_str("k");
    const std::string* sig = r.get_str("sig");
    const BValue* v = r.get("v");
    int64_t seq = 0;
    if (k && k->size() == 32 && sig && sig->size() == 64 && v->t == BValue::Str && r.get_int("seq", seq)) {
      std::copy(k->begin(), k->end(), it.k.b.begin());
      std::copy(sig->begin(), sig->end(), it.sig.b.begin());
      it.salt = l.salt;
      it.seq = seq;
      it.v = v->s;
      if (it.k == l.key && bep44_target(it.k, it.salt) == l.target && bep44_verify(c_, it)) {
        if (!l.res.have_item || it.seq > l.res.item.seq) {
          l.res.have_item = true;
          l.res.item = it;
        }
      } else {
        st_.bad_items++;
      }
    }
  }
  step(lid, l);
  return true;
}

void DhtClient::tick() {
  uint64_t now = mux_.clock().now_ms();
  for (auto it = tx_.begin(); it != tx_.end();) {
    if (now - it->second.sent > cfg_.query_timeout_ms) {
      st_.timeouts++;
      auto lit = lookups_.find(it->second.lookup);
      if (lit != lookups_.end()) {
        if (it->second.store) {
          if (lit->second.store_pending) --lit->second.store_pending;
          if (lit->second.store_pending == 0) lit->second.phase = Phase::Done;
        } else {
          for (auto& c : lit->second.cands)
            if (c.addr == it->second.addr && c.st == 1) c.st = 3;
        }
      }
      it = tx_.erase(it);
    } else {
      ++it;
    }
  }
  for (auto& kv : lookups_) {
    Lookup& l = kv.second;
    if (l.phase == Phase::Done) continue;
    if (now - l.started > cfg_.lookup_timeout_ms) {
      l.res.timed_out = true;
      l.phase = Phase::Done;
      continue;
    }
    if (l.phase == Phase::Store && now - l.store_started > cfg_.store_timeout_ms) {
      l.phase = Phase::Done;
      continue;
    }
    step(kv.first, l);
  }
}

}  // namespace venom::net
