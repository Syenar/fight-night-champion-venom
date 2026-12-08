#include "netlib/reliable.h"

#include <algorithm>

namespace venom::net {

bool parse_frag(const uint8_t* p, size_t n, size_t frag_payload, size_t max_message, FragHeader& f) {
  if (n < 12 || frag_payload == 0) return false;
  f.msg_id = (uint32_t(p[0]) << 24) | (uint32_t(p[1]) << 16) | (uint32_t(p[2]) << 8) | p[3];
  f.index = uint16_t((p[4] << 8) | p[5]);
  f.count = uint16_t((p[6] << 8) | p[7]);
  f.total = (uint32_t(p[8]) << 24) | (uint32_t(p[9]) << 16) | (uint32_t(p[10]) << 8) | p[11];
  f.data = p + 12;
  f.len = n - 12;
  if (f.total == 0 || f.total > max_message) return false;
  size_t need = (size_t(f.total) + frag_payload - 1) / frag_payload;
  if (f.count == 0 || f.count != need || f.index >= f.count) return false;
  size_t expect = f.index + 1u < f.count ? frag_payload : f.total - (size_t(f.count) - 1) * frag_payload;
  return f.len == expect;
}

bool ReliableTransfer::send(ConnId c, const Bytes& msg) {
  if (msg.empty() || msg.size() > cfg_.max_message) return false;
  size_t inflight = 0;
  for (const Out& o : out_) inflight += o.conn == c;
  if (inflight >= cfg_.max_inflight_per_conn) return false;
  Out o;
  o.conn = c;
  uint32_t& nid = next_id_[c];
  o.id = ++nid;
  size_t count = (msg.size() + cfg_.frag_payload - 1) / cfg_.frag_payload;
  for (size_t i = 0; i < count; ++i) {
    size_t off = i * cfg_.frag_payload, len = std::min(cfg_.frag_payload, msg.size() - off);
    Writer w;
    w.u8(cfg_.frag_type);
    w.u32(o.id);
    w.u16(uint16_t(i));
    w.u16(uint16_t(count));
    w.u32(uint32_t(msg.size()));
    w.raw(msg.data() + off, len);
    o.frags.push_back(w.take());
  }
  o.acked.assign(count, false);
  o.sent.assign(count, false);
  uint64_t now = clock_.now_ms();
  o.round_at = now + cfg_.retransmit_ms;
  st_.sent_msgs++;
  out_.push_back(std::move(o));
  pump(out_.back(), now);
  return true;
}

void ReliableTransfer::pump(Out& o, uint64_t now) {
  for (size_t i = 0; i < o.frags.size(); ++i) {
    if (o.acked[i] || o.sent[i]) continue;
    if (!t_.send(o.conn, cfg_.channel, o.frags[i])) return;  // rate-limited: retry on a later tick
    o.sent[i] = true;
    st_.frags_sent++;
    o.round_at = now + cfg_.retransmit_ms;
  }
}

void ReliableTransfer::send_ack(ConnId c, uint32_t id, const In& in) {
  Writer w;
  w.u8(cfg_.ack_type);
  w.u32(id);
  w.u16(in.count);
  for (size_t b = 0; b < (size_t(in.count) + 7) / 8; ++b) {
    uint8_t v = 0;
    for (size_t k = 0; k < 8; ++k) {
      size_t i = b * 8 + k;
      if (i < in.count && in.have[i]) v |= uint8_t(1u << k);
    }
    w.u8(v);
  }
  t_.send(c, cfg_.channel, w.data());
}

bool ReliableTransfer::on_event(const TunnelEvent& e) {
  if (e.type == TunnelEvent::Closed) {
    forget(e.conn);
    return false;
  }
  if (e.type != TunnelEvent::Data || e.channel != cfg_.channel || e.data.empty()) return false;
  const uint8_t* p = e.data.data() + 1;
  size_t n = e.data.size() - 1;
  if (e.data[0] == cfg_.frag_type) {
    FragHeader f;
    if (!parse_frag(p, n, cfg_.frag_payload, cfg_.max_message, f)) {
      st_.bad_frags++;
      return true;
    }
    st_.frags_rx++;
    std::set<uint32_t>& done = done_[e.conn];
    if (done.count(f.msg_id)) {  // already delivered: re-acknowledge everything
      In full;
      full.count = f.count;
      full.have.assign(f.count, true);
      send_ack(e.conn, f.msg_id, full);
      st_.dup_frags++;
      return true;
    }
    auto key = std::make_pair(e.conn, f.msg_id);
    auto it = in_.find(key);
    if (it == in_.end()) {
      size_t held = 0;
      for (const auto& kv : in_) held += kv.first.first == e.conn;
      if (held >= cfg_.max_assembling_per_conn) {
        st_.bad_frags++;
        return true;
      }
      In in;
      in.count = f.count;
      in.total = f.total;
      in.parts.resize(f.count);
      in.have.assign(f.count, false);
      it = in_.emplace(key, std::move(in)).first;
    }
    In& in = it->second;
    if (in.count != f.count || in.total != f.total) {
      st_.bad_frags++;
      return true;
    }
    if (in.have[f.index]) {
      st_.dup_frags++;
      send_ack(e.conn, f.msg_id, in);
      return true;
    }
    in.have[f.index] = true;
    in.parts[f.index].assign(f.data, f.data + f.len);
    in.got++;
    in.since_ack++;
    bool complete = in.got == in.count;
    if (complete || in.since_ack >= 8 || f.index + 1u == f.count) {
      send_ack(e.conn, f.msg_id, in);
      in.since_ack = 0;
    }
    if (complete) {
      Bytes msg;
      msg.reserve(in.total);
      for (const Bytes& b : in.parts) msg.insert(msg.end(), b.begin(), b.end());
      completed_.emplace_back(e.conn, std::move(msg));
      st_.delivered_msgs++;
      in_.erase(it);
      if (done.size() >= 64) done.erase(done.begin());
      done.insert(f.msg_id);
    }
    return true;
  }
  if (e.data[0] == cfg_.ack_type) {
    Reader r(p, n);
    uint32_t id = r.u32();
    uint16_t count = r.u16();
    if (!r.ok() || r.remaining() != (size_t(count) + 7) / 8) return true;
    st_.acks_rx++;
    for (Out& o : out_) {
      if (o.conn != e.conn || o.id != id || o.frags.size() != count) continue;
      for (size_t i = 0; i < count; ++i)
        if (p[6 + i / 8] & (1u << (i % 8))) o.acked[i] = true;
    }
    out_.erase(std::remove_if(out_.begin(), out_.end(),
                              [](const Out& o) { return std::all_of(o.acked.begin(), o.acked.end(), [](bool b) { return b; }); }),
               out_.end());
    return true;
  }
  return false;
}

void ReliableTransfer::tick() {
  uint64_t now = clock_.now_ms();
  for (Out& o : out_) {
    if (now >= o.round_at) {
      // A retransmission round: everything not yet acknowledged goes again.
      if (++o.rounds > cfg_.max_rounds) continue;
      for (size_t i = 0; i < o.frags.size(); ++i)
        if (!o.acked[i] && o.sent[i]) {
          o.sent[i] = false;
          st_.frags_resent++;
        }
      o.round_at = now + cfg_.retransmit_ms;
    }
    pump(o, now);
  }
  size_t before = out_.size();
  out_.erase(std::remove_if(out_.begin(), out_.end(), [&](const Out& o) { return o.rounds > cfg_.max_rounds; }),
             out_.end());
  st_.failed_msgs += before - out_.size();
}

std::vector<std::pair<ConnId, Bytes>> ReliableTransfer::take_completed() {
  std::vector<std::pair<ConnId, Bytes>> v;
  v.swap(completed_);
  return v;
}

bool ReliableTransfer::idle(ConnId c) const {
  for (const Out& o : out_)
    if (o.conn == c) return false;
  return true;
}

void ReliableTransfer::forget(ConnId c) {
  out_.erase(std::remove_if(out_.begin(), out_.end(), [&](const Out& o) { return o.conn == c; }), out_.end());
  for (auto it = in_.begin(); it != in_.end();) {
    if (it->first.first == c)
      it = in_.erase(it);
    else
      ++it;
  }
  done_.erase(c);
  next_id_.erase(c);
}

}  // namespace venom::net
