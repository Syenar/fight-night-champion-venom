#include "netlib/invite.h"

#include <cstring>

#include "gymlib/forkchoice.h"

namespace venom::net {

// FRIENDS_ONLY_DESIGN 5: the same chain check the runtime's gym-invite
// verifier makes (GymMembership::verify), with the freshness bound passed in.
bool check_membership_proof(const ICrypto& c, const Hash32& genesis, const PubKey& member, const Bytes& proof,
                            uint64_t now_ms, uint64_t max_age_ms, MembershipProofInfo* info) noexcept {
  if (proof.empty() || proof.size() > kMaxMembershipProof) return false;
  Reader r(proof);
  uint32_t n = r.count(4096);
  if (!r.ok() || n == 0) return false;
  gym::Evidence ev;
  for (uint32_t i = 0; i < n && r.ok(); ++i) {
    gym::Entry e;
    if (!gym::decode_entry(r.bytes(kMaxMembershipProof), e)) return false;
    Hash32 id;
    if (!ev.add_entry(c, e, &id)) return false;  // entry and installation-certificate signatures
    if (i == 0 && id != genesis) return false;   // the proof starts at the trusted gym's genesis
  }
  if (!r.finish()) return false;
  gym::Resolution res = gym::resolve_chain(c, ev);
  if (!res.ok || res.path.empty() || res.path.front() != genesis) return false;
  auto it = res.state.members.find(member);
  if (it == res.state.members.end() || it->second.banned || it->second.left) return false;
  uint64_t tip = res.state.tip_ts;
  if (tip < now_ms && now_ms - tip > max_age_ms) return false;
  if (info) {
    info->tip_ts = tip;
    info->tip_index = res.state.tip_index;
    info->entries = n;
    info->host_identity = res.state.host_identity;
  }
  return true;
}

static const char kB32[] = "0123456789ABCDEFGHJKMNPQRSTVWXYZ";  // Crockford

// 256 short, distinct, easy-to-read words (Venom's own list).
static const char* const kWords[256] = {
    "acorn", "adobe", "agent", "alarm", "album", "alder", "alpha", "amber", "anchor", "angle", "apple",
    "apron", "arena", "arrow", "aspen", "atlas", "badge", "baker", "bamboo", "banjo", "barge", "basin",
    "beacon", "bean", "bear", "bell", "bench", "berry", "birch", "bison", "blade", "bloom", "boat",
    "bolt", "bonus", "boot", "brass", "bread", "brick", "bridge", "brook", "brush", "bucket", "bugle",
    "cabin", "cable", "cactus", "camel", "canal", "candle", "canoe", "canyon", "cargo", "carpet", "castle",
    "cedar", "chalk", "cherry", "chess", "chimney", "cider", "cinema", "circle", "clay", "cliff", "clock",
    "cloud", "clover", "coast", "cobalt", "comet", "copper", "coral", "cotton", "crane", "crater", "crown",
    "cube", "dagger", "daisy", "delta", "denim", "desert", "diamond", "dingo", "dock", "dolphin", "dome",
    "donkey", "dragon", "drum", "dune", "eagle", "easel", "echo", "elbow", "ember", "emerald", "engine",
    "falcon", "fern", "ferry", "fiddle", "flag", "flame", "flint", "flute", "forest", "forge", "fossil",
    "fox", "frost", "galaxy", "garden", "garlic", "gecko", "geyser", "ginger", "glacier", "globe", "goat",
    "granite", "grape", "gravel", "guitar", "hammer", "harbor", "hawk", "hazel", "helmet", "heron", "hill",
    "honey", "hornet", "husky", "igloo", "island", "ivory", "jacket", "jade", "jaguar", "jelly", "jungle",
    "kayak", "kernel", "kettle", "kite", "koala", "ladder", "lagoon", "lantern", "laser", "lemon", "lens",
    "lily", "lime", "lion", "lizard", "llama", "lobster", "locket", "lotus", "lumber", "magnet", "mango",
    "maple", "marble", "meadow", "melon", "meteor", "mint", "mirror", "mole", "moose", "mosaic", "moss",
    "nectar", "needle", "nickel", "noodle", "oak", "oasis", "ocean", "olive", "onion", "opal", "orbit",
    "orchid", "otter", "owl", "oyster", "paddle", "palm", "panda", "paper", "parrot", "peach", "pearl",
    "pebble", "pecan", "pepper", "piano", "pigeon", "pillow", "pine", "pirate", "planet", "plum", "pocket",
    "polar", "pony", "poppy", "prism", "pumpkin", "quail", "quartz", "rabbit", "radar", "raven", "reef",
    "ribbon", "river", "robin", "rocket", "ruby", "saddle", "salmon", "sand", "satin", "seal", "shell",
    "silver", "sketch", "sloth", "snail", "spark", "spider", "spruce", "squid", "stone", "storm", "sugar",
    "summit", "swan", "tango", "teapot", "thistle", "tiger", "timber", "toast", "topaz", "torch", "tulip",
    "tundra", "turtle", "umbrella",
};

const char* word_at(uint8_t i) { return kWords[i]; }

char code_type_char(CodeType t) {
  switch (t) {
    case CodeType::PrivateGym: return 'G';
    case CodeType::PublicGym: return 'P';
    case CodeType::Private1v1: return 'F';
    case CodeType::Public1v1: return 'M';
  }
  return '?';
}
size_t handle_len(CodeType t) { return code_public(t) ? 8 : 9; }
size_t fp_len(CodeType t) { return code_public(t) ? 7 : 6; }

std::string format_code(const InviteCode& c) {
  return std::string(1, code_type_char(c.type)) + c.handle + c.fingerprint;
}

static int b32val(char ch) {
  for (int i = 0; i < 32; ++i)
    if (kB32[i] == ch) return i;
  return -1;
}

bool parse_code(const std::string& s, InviteCode& out) {
  std::string n;
  for (char ch : s) {
    if (ch == '-' || ch == ' ') continue;
    if (ch >= 'a' && ch <= 'z') ch = char(ch - 'a' + 'A');
    if (ch == 'I' || ch == 'L') ch = '1';
    if (ch == 'O') ch = '0';
    if (b32val(ch) < 0) return false;
    n.push_back(ch);
    if (n.size() > 16) return false;
  }
  if (n.size() != 16) return false;
  CodeType t;
  switch (n[0]) {
    case 'G': t = CodeType::PrivateGym; break;
    case 'P': t = CodeType::PublicGym; break;
    case 'F': t = CodeType::Private1v1; break;
    case 'M': t = CodeType::Public1v1; break;
    default: return false;
  }
  out.type = t;
  out.handle = n.substr(1, handle_len(t));
  out.fingerprint = n.substr(1 + handle_len(t));
  return out.fingerprint.size() == fp_len(t);
}

std::string random_handle(IRandom& r, CodeType t) {
  std::string h;
  for (size_t i = 0; i < handle_len(t); ++i) h.push_back(kB32[r.below(32)]);
  return h;
}

// KDF salts: Argon2id needs a >= 16-byte salt; the design's role labels are
// expanded to H(label)[0..16].
static Bytes salt16(const ICrypto& c, const char* label) {
  Hash32 h = c.hash(reinterpret_cast<const uint8_t*>(label), std::strlen(label));
  return Bytes(h.b.begin(), h.b.begin() + 16);
}

std::string code_fingerprint(const ICrypto& c, CodeType t, const PubKey& inviter, const Hash32& genesis,
                             const std::string& handle, int bits) {
  Bytes pw;
  Bytes salt;
  if (code_gym(t)) {
    pw.insert(pw.end(), inviter.b.begin(), inviter.b.end());
    pw.insert(pw.end(), genesis.b.begin(), genesis.b.end());
    pw.insert(pw.end(), handle.begin(), handle.end());
    salt = salt16(c, "venom.fp.gym.v1");
  } else {
    static const char tag[] = "venom-1v1";
    pw.insert(pw.end(), tag, tag + 9);
    pw.insert(pw.end(), inviter.b.begin(), inviter.b.end());
    pw.insert(pw.end(), handle.begin(), handle.end());
    salt = salt16(c, "venom.fp.1v1.v1");
  }
  Hash32 out;
  c.kdf(pw.data(), pw.size(), salt.data(), salt.size(), out);
  size_t chars = fp_len(t);
  int total_bits = bits < 0 ? int(chars * 5) : bits;
  std::string fp;
  for (size_t i = 0; i < chars; ++i) {
    int v = 0;
    for (int k = 0; k < 5; ++k) {
      int bit = int(i) * 5 + k;
      int b = bit < total_bits ? (out.b[bit / 8] >> (7 - bit % 8)) & 1 : 0;
      v = (v << 1) | b;
    }
    fp.push_back(kB32[v]);
  }
  return fp;
}

Id20 invite_infohash(const ICrypto& c, const std::string& handle, const char* role) {
  std::string label = std::string("venom.invite.ih.") + role;
  Bytes salt = salt16(c, label.c_str());
  Hash32 out;
  c.kdf(reinterpret_cast<const uint8_t*>(handle.data()), handle.size(), salt.data(), salt.size(), out);
  Id20 id;
  for (int i = 0; i < 20; ++i) id[i] = out.b[i];
  return id;
}

Hash32 invite_ctx(const ICrypto& c, const std::string& handle) {
  Id20 ih = invite_infohash(c, handle, "inviter");
  Bytes b(ih.begin(), ih.end());
  return gym::hash_tagged(c, "venom.net.invite.ctx.v1", b);
}

std::string six_words(const ICrypto& c, const PubKey& inviter, const Hash32& genesis, const std::string& handle) {
  Writer w;
  w.h(inviter);
  w.h(genesis);
  w.str(handle);
  Hash32 h = gym::hash_tagged(c, "venom.net.sixword.v1", w.data());
  std::string s;
  for (int i = 0; i < 6; ++i) {
    if (i) s += ' ';
    s += kWords[h.b[i]];
  }
  return s;
}

static void deleg_core(Writer& w, const InviteDelegation& d) {
  w.h(d.inviter);
  w.h(d.member);
  w.h(d.genesis);
  w.h(d.handle_commit);
  w.u64(d.expires);
}
Bytes encode_delegation(const InviteDelegation& d) {
  Writer w;
  deleg_core(w, d);
  w.sig(d.sig);
  return w.take();
}
bool decode_delegation(const Bytes& b, InviteDelegation& d) {
  Reader r(b);
  d.inviter = r.h();
  d.member = r.h();
  d.genesis = r.h();
  d.handle_commit = r.h();
  d.expires = r.u64();
  d.sig = r.sig();
  return r.finish();
}
static Hash32 deleg_hash(const ICrypto& c, const InviteDelegation& d) {
  Writer w;
  deleg_core(w, d);
  return gym::hash_tagged(c, "venom.net.invite.delegation.v1", w.data());
}
Hash32 invite_handle_commit(const ICrypto& c, const std::string& handle) {
  return gym::hash_tagged(c, "venom.net.invite.handle.v1", to_bytes(handle));
}
InviteDelegation make_delegation(const ICrypto& c, const KeyPair& inviter, const PubKey& member, const Hash32& genesis,
                                 const std::string& handle, uint64_t expires) {
  InviteDelegation d;
  d.inviter = inviter.pk;
  d.member = member;
  d.genesis = genesis;
  d.handle_commit = invite_handle_commit(c, handle);
  d.expires = expires;
  c.sign(inviter.sk, deleg_hash(c, d), d.sig);
  return d;
}
bool verify_delegation(const ICrypto& c, const InviteDelegation& d, const std::string& handle, uint64_t now) {
  return now < d.expires && d.handle_commit == invite_handle_commit(c, handle) && c.verify(d.inviter, deleg_hash(c, d), d.sig);
}

ReliableConfig invite_transfer_config() {
  ReliableConfig c;
  c.channel = Channel::Control;
  c.frag_type = kInvFrag;
  c.ack_type = kInvFragAck;
  c.frag_payload = 900;
  c.max_message = 1 + 1 + 32 + 4 + 128 + 4 + kMaxGymPayload + 4 + 512 + 4 + kMaxMembershipProof;
  return c;
}

// ------------------------------------------------------------------ punch dialing (gymfix r120)

void PunchDialer::found(const std::vector<Addr>& peers, uint64_t now) {
  for (const Addr& a : peers) {
    if (!a.valid() || a.port == 0) continue;
    auto it = m_.find(a);
    if (it == m_.end()) {
      if (m_.size() >= kPunchMaxAddrs) {  // drop the address seen longest ago
        auto old = m_.begin();
        for (auto j = m_.begin(); j != m_.end(); ++j)
          if (j->second.last_seen < old->second.last_seen) old = j;
        m_.erase(old);
      }
      it = m_.emplace(a, E{}).first;
    }
    E& e = it->second;
    e.last_seen = now;
    if (e.dials >= kPunchMaxDials && now - e.last_dial >= kPunchForgetMs) e.dials = 0;  // back again later
  }
}

uint32_t PunchDialer::tick(Tunnel& t, Purpose p, const Hash32& ctx, uint64_t now) {
  uint32_t n = 0;
  for (auto& kv : m_) {
    E& e = kv.second;
    if (e.dials >= kPunchMaxDials || now - e.last_seen > kPunchStaleMs) continue;
    if (e.dials && now - e.last_dial < kPunchRedialMs) continue;
    t.connect({{CandType::Dht, kv.first}}, p, ctx, nullptr);
    e.dials++;
    e.last_dial = now;
    n++;
  }
  return n;
}

void PunchDialer::connected(const Addr& a) {
  auto it = m_.find(a);
  if (it != m_.end()) it->second.dials = kPunchMaxDials;
}

// ------------------------------------------------------------------ host

bool InviteHost::allowed_now() const {
  uint64_t now = s_.env.clock.now_ms();
  if (now >= inv_.expires) return false;
  if (inv_.as_member) {
    if (!member_answering_ || now - host_entry_ms_ >= kMemberFreshMs) return false;
    if (now >= inv_.delegation.expires) return false;
  }
  return true;
}

bool InviteHost::start() {
  if (!allowed_now()) return false;
  if (inv_.gym_payload.size() > kMaxGymPayload || inv_.membership_proof.size() > kMaxMembershipProof ||
      inv_.gym_name.size() > 128)
    return false;
  const ICrypto& c = s_.env.crypto;
  ctx_ = invite_ctx(c, inv_.code.handle);
  if (s_.tunnel.rendezvous) s_.tunnel.rendezvous(ctx_, true);  // v0.1.22: open the invite's relay mailbox
  ih_inviter_ = invite_infohash(c, inv_.code.handle, "inviter");
  ih_join_ = invite_infohash(c, inv_.code.handle, "join");
  Writer w;
  w.u8(invmsg::Proof);
  w.u8(inv_.as_member ? 1 : 0);
  w.h(inv_.genesis);
  w.str(inv_.gym_name);
  w.bytes(inv_.gym_payload);
  if (inv_.as_member) {
    w.bytes(encode_delegation(inv_.delegation));
    w.bytes(inv_.membership_proof);
  }
  proof_msg_ = w.take();
  s_.policy.set_invite(ctx_, to_bytes(inv_.code.handle), inv_.expires);
  running_ = true;
  uint64_t now = s_.env.clock.now_ms();
  next_announce_ = now;
  next_poll_ = now;
  tick();
  return true;
}

void InviteHost::stop() {
  if (!running_) return;
  running_ = false;
  s_.policy.remove_invite(ctx_);
  for (ConnId c : conns_) {
    rel_.forget(c);
    s_.tunnel.close(c);
  }
  conns_.clear();
}

void InviteHost::tick() {
  if (!running_) return;
  if (!allowed_now()) {
    stop();  // expired, or the 48 h member freshness bound passed
    return;
  }
  uint64_t now = s_.env.clock.now_ms();
  if (now >= next_announce_) {
    s_.dht.announce(ih_inviter_);
    announces_++;
    next_announce_ = now + kReannounceMs;
  }
  if (poll_lookup_ && s_.dht.done(poll_lookup_)) {  // gymfix r120: take the result, then poll again
    if (const LookupResult* r = s_.dht.result(poll_lookup_)) dial_.found(r->peers, now);
    s_.dht.forget(poll_lookup_);
    poll_lookup_ = 0;
  }
  if (now >= next_poll_ && poll_lookup_ == 0) {
    poll_lookup_ = s_.dht.get_peers(ih_join_);
    polls_++;
    // gymfix r120: every 8 to 12 s (was 30 to 60 s, longer than most routers keep a joiner's pinhole)
    next_poll_ = now + kInviterPollMinMs + s_.env.rng.below(uint32_t(kInviterPollJitterMs) + 1);
  }
  dial_.tick(s_.tunnel, Purpose::InvitePake, ctx_, now);
  rel_.tick();
}

void InviteHost::on_events(const std::vector<TunnelEvent>& ev) {
  if (!running_) return;
  for (const TunnelEvent& e : ev) {
    if (e.type == TunnelEvent::Established) {
      const ConnInfo* ci = s_.tunnel.info(e.conn);
      if (!ci || ci->purpose != Purpose::InvitePake || ci->ctx != ctx_) continue;
      if (ci->path.kind == PathKind::Direct) dial_.connected(ci->path.addr);  // gymfix r120
      conns_.insert(e.conn);
      rel_.send(e.conn, proof_msg_);  // fragmented, retransmitted until acknowledged
      continue;
    }
    if (e.type == TunnelEvent::Closed) {
      conns_.erase(e.conn);
      rel_.on_event(e);
      continue;
    }
    if (conns_.count(e.conn)) rel_.on_event(e);
  }
  for (auto& m : rel_.take_completed()) {
    const Bytes& d = m.second;
    if (!conns_.count(m.first) || d.empty() || d[0] != invmsg::Join) continue;
    Reader r(d.data() + 1, d.size() - 1);
    Bytes payload = r.bytes(kMaxJoinPayload);
    if (!r.finish()) continue;
    if (!joined_.count(m.first)) {
      joined_.insert(m.first);
      JoinRequest j;
      j.conn = m.first;
      if (const ConnInfo* ci = s_.tunnel.info(m.first)) j.joiner = ci->peer;
      j.payload = payload;
      joins_.push_back(j);
    }
    rel_.send(m.first, Bytes{invmsg::Ack});
  }
}

// ------------------------------------------------------------------ joiner

bool InviteJoiner::start() {
  const ICrypto& c = s_.env.crypto;
  ctx_ = invite_ctx(c, code_.handle);
  ih_inviter_ = invite_infohash(c, code_.handle, "inviter");
  ih_join_ = invite_infohash(c, code_.handle, "join");
  // The joiner also needs the handle as its PAKE password for this context.
  s_.policy.set_invite(ctx_, to_bytes(code_.handle), s_.env.clock.now_ms() + kInviteLifePrivateMs);
  state_ = State::Searching;
  uint64_t now = s_.env.clock.now_ms();
  next_poll_ = now;
  next_announce_ = now;
  tick();
  return true;
}

void InviteJoiner::tick() {
  rel_.tick();
  if (state_ != State::Searching) return;
  uint64_t now = s_.env.clock.now_ms();
  if (now >= next_announce_) {
    s_.dht.announce(ih_join_);
    next_announce_ = now + kReannounceMs;
  }
  if (poll_lookup_ && s_.dht.done(poll_lookup_)) {  // gymfix r120: take the result, then poll again
    if (const LookupResult* r = s_.dht.result(poll_lookup_)) dial_.found(r->peers, now);
    s_.dht.forget(poll_lookup_);
    poll_lookup_ = 0;
  }
  if (now >= next_poll_ && poll_lookup_ == 0) {
    poll_lookup_ = s_.dht.get_peers(ih_inviter_);
    next_poll_ = now + 2000;  // the joiner polls every 2 s
  }
  attempts_ += dial_.tick(s_.tunnel, Purpose::InvitePake, ctx_, now);
  // v0.1.22: also the invite's relay mailbox (the tunnel tries it only after relay_delay_ms).
  if (s_.tunnel.rendezvous && now >= next_rdv_) {
    next_rdv_ = now + kPunchRedialMs;
    const Addr m = s_.tunnel.rendezvous(ctx_, false);
    if (is_relay_mailbox(m)) {
      s_.tunnel.connect({{CandType::Srflx, m}}, Purpose::InvitePake, ctx_, nullptr);
      attempts_++;
    }
  }
}

void InviteJoiner::on_proof(ConnId conn, const PubKey& peer, const Bytes& msg) {
  Reader r(msg.data() + 1, msg.size() - 1);
  uint8_t kind = r.u8();
  Hash32 genesis = r.h();
  std::string name = r.str(128);
  Bytes gym_payload = r.bytes(kMaxGymPayload);
  InviteDelegation d;
  Bytes proof;
  if (kind == 1) {
    Bytes db = r.bytes(512);
    proof = r.bytes(kMaxMembershipProof);
    if (!decode_delegation(db, d)) r.fail();
  }
  if (!r.finish() || kind > 1) {
    rel_.forget(conn);
    s_.tunnel.close(conn);
    return;
  }
  const ICrypto& c = s_.env.crypto;
  if (!code_gym(code_.type)) genesis = Hash32{};
  PubKey inviter = kind == 0 ? peer : d.inviter;
  bool ok = code_fingerprint(c, code_.type, inviter, genesis, code_.handle) == code_.fingerprint;
  if (ok && kind == 1) {
    ok = code_gym(code_.type) && d.member == peer && d.genesis == genesis &&
         verify_delegation(c, d, code_.handle, s_.env.clock.now_ms()) && mv_ && mv_->verify(genesis, peer, proof);
  }
  if (!ok) {
    // A code holder that is not the inviter completes the PAKE but cannot
    // match the fingerprint. Refuse it and keep searching.
    fp_mismatch_++;
    rel_.forget(conn);
    s_.tunnel.close(conn);
    return;
  }
  verified_conn_ = conn;
  inviter_ = inviter;
  genesis_ = genesis;
  by_member_ = kind == 1;
  answer_kind_ = by_member_ ? AnswerKind::DelegatedMember : AnswerKind::Inviter;
  answering_peer_ = peer;
  if (const ConnInfo* ci = s_.tunnel.info(conn)) answering_install_ = ci->peer_install;
  gym_name_ = name;
  gym_payload_ = std::move(gym_payload);
  state_ = State::Verified;
}

void InviteJoiner::on_events(const std::vector<TunnelEvent>& ev) {
  for (const TunnelEvent& e : ev) {
    if (e.type == TunnelEvent::Closed) {
      rel_.on_event(e);
      if (e.conn == verified_conn_ && state_ != State::Accepted) {
        state_ = State::Searching;
        verified_conn_ = 0;
      }
      continue;
    }
    const ConnInfo* ci = s_.tunnel.info(e.conn);
    if (e.type == TunnelEvent::Established && ci && ci->purpose == Purpose::InvitePake && ci->ctx == ctx_ &&
        ci->path.kind == PathKind::Direct)
      dial_.connected(ci->path.addr);  // gymfix r120
    if (e.type == TunnelEvent::Data && ci && ci->purpose == Purpose::InvitePake && ci->ctx == ctx_) rel_.on_event(e);
  }
  for (auto& m : rel_.take_completed()) {
    const Bytes& d = m.second;
    const ConnInfo* ci = s_.tunnel.info(m.first);
    if (d.empty() || !ci) continue;
    if (d[0] == invmsg::Proof && state_ == State::Searching)
      on_proof(m.first, ci->peer, d);
    else if (d[0] == invmsg::Ack && m.first == verified_conn_ && state_ == State::Submitted)
      state_ = State::Accepted;
    else if (d[0] == invmsg::Refuse && m.first == verified_conn_)
      state_ = State::Refused;
  }
}

std::string InviteJoiner::six_words_shown() const {
  if (state_ == State::Idle || state_ == State::Searching) return "";
  return six_words(s_.env.crypto, inviter_, genesis_, code_.handle);
}

bool InviteJoiner::confirm_six_words(const std::string& words) {
  if (state_ != State::Verified) return false;
  words_ok_ = words == six_words_shown();
  return words_ok_;
}

bool InviteJoiner::submit_join(const Bytes& payload) {
  if (state_ != State::Verified || payload.size() > kMaxJoinPayload) return false;
  if (code_public(code_.type) && !words_ok_) return false;
  Writer w;
  w.u8(invmsg::Join);
  w.bytes(payload);
  if (!rel_.send(verified_conn_, w.data())) return false;
  state_ = State::Submitted;
  return true;
}

}  // namespace venom::net
