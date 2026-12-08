#include "netlib/quickmatch.h"

namespace venom::net {

Id20 qm_infohash(const ICrypto& c, const Hash32& sim, uint64_t bucket) {
  Writer w;
  static const char tag[] = "venom-qm";
  w.raw(reinterpret_cast<const uint8_t*>(tag), 8);
  w.h(sim);
  w.u64(bucket);
  Hash32 h = c.hash(w.data());
  Id20 id;
  for (int i = 0; i < 20; ++i) id[i] = h.b[i];
  return id;
}

Hash32 qm_ctx(const ICrypto& c, const Hash32& sim) {
  Writer w;
  w.h(sim);
  return gym::hash_tagged(c, "venom.net.qm.ctx.v1", w.data());
}

Id20 trusted_gym_qm_infohash(const ICrypto& c, const Hash32& gym, const Hash32& sim, uint64_t bucket) {
  Writer w;
  w.h(gym);
  w.h(sim);
  w.u64(bucket);
  Hash32 h = gym::hash_tagged(c, "venom.net.qm.trustedgym.ih.v1", w.data());
  Id20 id;
  for (int i = 0; i < 20; ++i) id[i] = h.b[i];
  return id;
}

Hash32 trusted_gym_qm_ctx(const ICrypto& c, const Hash32& gym, const Hash32& sim) {
  Writer w;
  w.h(gym);
  w.h(sim);
  return gym::hash_tagged(c, "venom.net.qm.trustedgym.v1", w.data());
}

Id20 QuickMatch::infohash(uint64_t bucket) const {
  const ICrypto& c = s_.env.crypto;
  return trusted_ ? trusted_gym_qm_infohash(c, gym_, sim_, bucket) : qm_infohash(c, sim_, bucket);
}

// The public and trusted-gym contexts are separate policy sets (stack.h).
void QuickMatch::policy_add() {
  if (trusted_)
    s_.policy.add_trusted_gym_qm(ctx_);
  else
    s_.policy.add_quickmatch(ctx_);
}

void QuickMatch::policy_remove() {
  if (trusted_)
    s_.policy.remove_trusted_gym_qm(ctx_);
  else
    s_.policy.remove_quickmatch(ctx_);
}

void QuickMatch::start() {
  ctx_ = trusted_ ? trusted_gym_qm_ctx(s_.env.crypto, gym_, sim_) : qm_ctx(s_.env.crypto, sim_);
  key_ = s_.env.rng.h32();  // the quick-match ephemeral key (tie-break)
  policy_add();
  state_ = State::Searching;
  state_since_ = s_.env.clock.now_ms();
  next_poll_ = state_since_;
  tick();
}

void QuickMatch::stop() {
  policy_remove();
  for (auto& kv : peers_)
    if (kv.first != partner_ || state_ != State::Locked) s_.tunnel.close(kv.first);
  peers_.clear();
  if (state_ != State::Locked) state_ = State::Idle;
}

void QuickMatch::send(ConnId c, uint8_t type) {
  Writer w;
  w.u8(type);
  w.h(key_);
  s_.tunnel.send(c, Channel::Control, w.data());
}

void QuickMatch::become_searching() {
  state_ = State::Searching;
  partner_ = 0;
  state_since_ = s_.env.clock.now_ms();
}

void QuickMatch::lock(ConnId c) {
  state_ = State::Locked;
  partner_ = c;
  host_ = key_ < peers_[c].key;
  s_.tunnel.promote(c);
  policy_remove();
  // Release everyone else.
  for (auto& kv : peers_)
    if (kv.first != c) s_.tunnel.close(kv.first);
  for (auto it = peers_.begin(); it != peers_.end();) {
    if (it->first != c)
      it = peers_.erase(it);
    else
      ++it;
  }
}

void QuickMatch::tick() {
  uint64_t now = s_.env.clock.now_ms();
  if (state_ == State::Locked && !confirmed_ && confirm_sends_ < 8 && now >= next_confirm_) {
    send(partner_, qmmsg::Confirm);
    confirm_sends_++;
    next_confirm_ = now + 300;
  }
  if (state_ == State::Idle || state_ == State::Locked) return;
  uint64_t bucket = now / kQmBucketMs;
  if (bucket != announced_bucket_ || now >= next_announce_) {
    s_.dht.announce(infohash(bucket));
    announced_bucket_ = bucket;
    next_announce_ = now + 30ull * 60 * 1000;
  }
  if (now >= next_poll_) {
    if (poll_cur_) s_.dht.forget(poll_cur_);
    if (poll_prev_) s_.dht.forget(poll_prev_);
    poll_cur_ = s_.dht.get_peers(infohash(bucket));
    poll_prev_ = bucket ? s_.dht.get_peers(infohash(bucket - 1)) : 0;
    next_poll_ = now + 5000;
  }
  for (uint32_t lk : {poll_cur_, poll_prev_}) {
    if (!lk || !s_.dht.done(lk)) continue;
    if (const LookupResult* r = s_.dht.result(lk))
      for (const Addr& a : r->peers) {
        if (tried_.count(a)) continue;
        tried_.insert(a);
        s_.tunnel.connect({{CandType::Dht, a}}, Purpose::QuickMatch, ctx_, nullptr);
      }
  }
  // Hellos are resent a few times (the peer needs our key to take part).
  for (auto& kv : peers_) {
    Peer& p = kv.second;
    if (p.hello_sends > 0 && p.hello_sends < 5 && now >= p.hello_next) {
      send(kv.first, qmmsg::Hello);
      p.hello_sends++;
      p.hello_next = now + 700;
    }
  }
  // Timeouts.
  if ((state_ == State::Proposing && now - state_since_ > 2000) ||
      (state_ == State::Tentative && now - state_since_ > 3000)) {
    if (state_ == State::Proposing) {
      send(partner_, qmmsg::Cancel);
      peers_[partner_].refused_until = now + 3000;
    }
    become_searching();
  }
  if (state_ == State::Searching) {
    // Propose to the lowest-key free peer, only where we hold the lower key.
    ConnId best = 0;
    for (auto& kv : peers_) {
      const Peer& p = kv.second;
      if (!p.have_key || p.refused_until > now || !(key_ < p.key)) continue;
      if (!best || p.key < peers_[best].key) best = kv.first;
    }
    if (best) {
      state_ = State::Proposing;
      partner_ = best;
      state_since_ = now;
      send(best, qmmsg::Req);
    }
  }
}

void QuickMatch::on_msg(ConnId c, const Bytes& m) {
  Reader r(m.data() + 1, m.size() - 1);
  Hash32 their = r.h();
  if (!r.finish()) return;
  Peer& p = peers_[c];
  if (p.have_key && p.key != their) return;  // the key is fixed per session
  uint64_t now = s_.env.clock.now_ms();
  switch (m[0]) {
    case qmmsg::Hello:
      p.have_key = true;
      p.key = their;
      return;
    case qmmsg::Req:
      if (!p.have_key || !(their < key_)) return;  // only the lower key proposes
      if (state_ == State::Searching ||
          (state_ == State::Proposing && their < key_)) {  // crossing: the lower key wins
        if (state_ == State::Proposing && partner_ != c) send(partner_, qmmsg::Cancel);
        state_ = State::Tentative;
        partner_ = c;
        state_since_ = now;
        send(c, qmmsg::Ack);
      } else {
        send(c, qmmsg::Refuse);
      }
      return;
    case qmmsg::Ack:
      if (state_ == State::Proposing && partner_ == c) {
        send(c, qmmsg::Confirm);
        lock(c);
        confirmed_ = false;
        confirm_sends_ = 1;
        next_confirm_ = now + 300;
      } else {
        send(c, qmmsg::Cancel);  // stale acceptance: release it
      }
      return;
    case qmmsg::Refuse:
      if (state_ == State::Proposing && partner_ == c) {
        p.refused_until = now + 3000;
        become_searching();
      }
      return;
    case qmmsg::Confirm:
      if (state_ == State::Tentative && partner_ == c) {
        lock(c);
        confirmed_ = true;
        send(c, qmmsg::Confirmed);
      } else if (state_ == State::Locked && partner_ == c) {
        send(c, qmmsg::Confirmed);  // retransmitted confirm
      } else {
        send(c, qmmsg::Break);
      }
      return;
    case qmmsg::Confirmed:
      if (state_ == State::Locked && partner_ == c) confirmed_ = true;
      return;
    case qmmsg::Cancel:
      if (state_ == State::Tentative && partner_ == c) become_searching();
      return;
    case qmmsg::Break:
      if (state_ == State::Locked && partner_ == c) {
        breaks_++;
        policy_add();
        become_searching();
      }
      return;
  }
}

void QuickMatch::on_events(const std::vector<TunnelEvent>& ev) {
  if (state_ == State::Idle) return;
  for (const TunnelEvent& e : ev) {
    const ConnInfo* ci = s_.tunnel.info(e.conn);
    if (e.type == TunnelEvent::Established) {
      if (!ci || ci->purpose != Purpose::QuickMatch || ci->ctx != ctx_ || state_ == State::Locked) continue;
      Peer& np = peers_[e.conn];
      send(e.conn, qmmsg::Hello);
      np.hello_sends = 1;
      np.hello_next = s_.env.clock.now_ms() + 700;
    } else if (e.type == TunnelEvent::Data && e.channel == Channel::Control && peers_.count(e.conn) &&
               !e.data.empty() && e.data[0] >= qmmsg::Hello && e.data[0] <= qmmsg::Confirmed) {
      on_msg(e.conn, e.data);
    } else if (e.type == TunnelEvent::Closed && peers_.count(e.conn)) {
      peers_.erase(e.conn);
      if (partner_ == e.conn && state_ != State::Idle) {
        if (state_ == State::Locked) policy_add();
        become_searching();
      }
    }
  }
}

}  // namespace venom::net
