#include "gymlib/node.h"

#include <algorithm>

#include "gymlib/validate.h"

namespace venom::gym {

namespace {
enum ItemKind : uint8_t { kItemEntry = 1, kItemWitness = 2, kItemEvent = 3 };

Bytes item_of(uint8_t kind, const Bytes& body) {
  Writer w;
  w.u8(kind);
  w.bytes(body);
  return w.take();
}
std::string hexkey(const Hash32& h) { return h.hex(32); }
Bytes u64b(uint64_t v) {
  Writer w;
  w.u64(v);
  return w.take();
}
bool b2u64(const Bytes& b, uint64_t& v) {
  Reader r(b);
  v = r.u64();
  return r.finish();
}
}  // namespace

Node::Node(ICrypto& c, IClock& clk, IStorage& st, ITransport& tr, IDht* dht, const NodeKeys& keys, NodeConfig cfg)
    : c_(&c), clock_(&clk), store_(&st), tr_(&tr), dht_(dht), keys_(keys), cfg_(cfg) {}

// ============================================================ lifecycle
uint64_t Node::next_issue_counter() {
  uint64_t persisted = 0;
  Bytes b;
  if (store_->get("ud/clock", b)) b2u64(b, persisted);
  uint64_t chain_hi = 0;
  for (auto& kv : ev_.entries())
    for (auto& e : kv.second.events)
      if (e.cert.identity == identity()) chain_hi = std::max(chain_hi, e.cert.issue_counter);
  uint64_t ctr = std::max({persisted + 1, now(), chain_hi + 1});
  store_->put("ud/clock", u64b(ctr));
  return ctr;
}

void Node::launch(const Hash32& entropy) {
  launched_ = true;
  guard_confirmed_ = false;
  guard_read_ = false;
  slot_read_done_ = false;
  ev_ = Evidence{};
  pending_ = PendingStore{};
  known_events_.clear();
  secrets_.clear();
  witnessed_.clear();
  redactions_done_.clear();
  redaction_scanned_.clear();
  missing_online_.clear();
  res_version_ = ~0ull;
  reincl_version_ = ~0ull;
  last_tick_ts_ = 0;
  last_republish_ = 0;
  gym_ = Hash32{};
  install_cert_ = make_install_cert(*c_, keys_.identity, keys_.install.pk, keys_.slot, now());
  Writer dw;
  dw.h(entropy);
  dw.h(keys_.install_seed);
  dw.u64(now());
  device_ = make_keypair(*c_, hash_tagged(*c_, "venom.gym.device.v1", dw.data()));
  seq_ = 0;
  // reload user data
  Bytes b;
  if (store_->get("ud/g", b)) {
    Entry g;
    if (decode_entry(b, g)) {
      Hash32 h;
      if (ev_.add_entry(*c_, g, &h)) gym_ = h;
    }
  }
  for (auto& k : store_->list("ud/x/"))
    if (store_->get(k, b)) ingest_item(b, false);
  for (auto& k : store_->list("ud/sec/")) {
    if (!store_->get(k, b)) continue;
    Reader r(b);
    uint64_t e = r.u64();
    Hash32 s = r.h();
    if (r.finish()) secrets_[e] = s;
  }
  has_base_ = false;
  if (store_->get("ud/base", b)) {
    Reader br(b);
    Hash32 eh = br.h();
    Bytes snap = br.bytes(1u << 30);
    FoldState st;
    if (br.finish() && decode_state(snap, st)) {
      base_.entry = eh;
      base_.state = st;
      has_base_ = true;
    }
  }
  if (store_->get("ud/claim", b)) {
    Reader r(b);
    my_claim_ = r.h();
  }
  for (auto& kv : ev_.entries()) witnessed_.insert(kv.first);
  device_cert_ = make_device_cert(*c_, keys_.identity, device_.pk, keys_.install.pk, next_issue_counter(), keys_.slot);
  for (auto& k : store_->list("ud/p/"))
    if (store_->get(k, b)) ingest_item(b, false);
}

void Node::resume() {
  guard_confirmed_ = false;
  guard_read_ = false;
  slot_read_done_ = false;
}

// ============================================================ gym
Hash32 Node::create_gym(uint8_t template_id, uint32_t nonce, const std::vector<PubKey>& backups) {
  Hash32 r = derive(*c_, "venom.gym.seed.r", keys_.install_seed, 1);
  Entry g;
  g.term = 1;
  g.index = 0;
  g.ts = now();
  g.kind = EntryKind::Genesis;
  GenesisP gp;
  gp.creator = identity();
  gp.template_id = template_id;
  gp.contact_mode = uint8_t(select_contact_key_mode(*c_));  // gym-wide, fixed at genesis
  gp.seed_commit = seed_commitment(*c_, 1, identity(), r);
  gp.nonce = nonce;
  gp.backups = backups;
  g.kind_payload = encode(gp);
  g.signer = install_cert_;
  sign_entry(*c_, keys_.install, g);
  Hash32 h;
  if (!ev_.add_entry(*c_, g, &h)) return Hash32{};
  gym_ = h;
  store_->put("ud/g", encode_entry(g));
  Writer rw;
  rw.h(r);
  store_->put("ud/r/1", rw.take());
  store_latest(0, h);
  store_->fsync();
  guard_confirmed_ = true;
  learn_secret(1, derive(*c_, "venom.gym.epoch.secret", keys_.install_seed, 1));
  res_version_ = ~0ull;
  return h;
}

bool Node::follow_gym(const Entry& genesis) {
  Hash32 h;
  if (!ev_.add_entry(*c_, genesis, &h)) return false;
  gym_ = h;
  store_->put("ud/g", encode_entry(genesis));
  res_version_ = ~0ull;
  return true;
}

bool Node::adopt_refound(const Entry& genesis) {
  for (auto& k : store_->list("ud/x/")) store_->erase(k);
  for (auto& k : store_->list("ud/p/")) store_->erase(k);
  store_->erase("ud/latest");
  store_->erase("ud/claim");
  ev_ = Evidence{};
  pending_ = PendingStore{};
  known_events_.clear();
  witnessed_.clear();
  my_claim_ = Hash32{};
  bool ok = follow_gym(genesis);
  if (ok && genesis.signer.install == install()) {
    Hash32 h = entry_hash(*c_, genesis);
    store_latest(0, h);
    guard_confirmed_ = true;
  }
  return ok;
}

Invite Node::make_invite(bool is_public, uint64_t life_ms) {
  Hash32 handle = derive(*c_, "venom.gym.invite.handle", keys_.install_seed, now());
  return venom::gym::make_invite(*c_, device_, device_cert_, gym_, handle, now(), life_ms, is_public);
}

// ============================================================ events
MemberEvent Node::new_ordered(EvType t, const Bytes& payload) {
  // If the chain holds a higher issue counter for this identity (another
  // installation, possibly with a clock far ahead), issue a fresh device
  // sub-key whose counter is max(clock, highest in chain + 1), so this
  // installation's ordered events still apply (5.2).
  if (!gym_.is_zero()) {
    const FoldState& st = official();
    auto it = st.members.find(identity());
    if (it != st.members.end() && it->second.has_ctr &&
        (it->second.ctr > device_cert_.issue_counter ||
         (it->second.ctr == device_cert_.issue_counter && device_cert_.install < it->second.ctr_install))) {
      Hash32 seed = derive(*c_, "venom.gym.device.reissue", keys_.install_seed, now() ^ seq_);
      device_ = make_keypair(*c_, seed);
      device_cert_ = make_device_cert(*c_, keys_.identity, device_.pk, keys_.install.pk, next_issue_counter(),
                                      keys_.slot);
      seq_ = 0;
    }
  }
  MemberEvent e;
  e.gym = gym_;
  e.type = t;
  e.cert = device_cert_;
  e.seq = seq_++;
  e.ts = now();
  e.payload = payload;
  finalize_event(*c_, device_, e);
  return e;
}

MemberEvent Node::new_independent(EvType t, const Hash32& slot, uint32_t attempt, const Bytes& payload,
                                  const Bytes& personal) {
  MemberEvent e;
  e.gym = gym_;
  e.type = t;
  e.cert = device_cert_;
  e.seq = 0;
  e.ts = now();
  e.slot_id = slot;
  e.attempt = attempt;
  e.payload = payload;
  e.personal[0] = personal;
  finalize_event(*c_, device_, e);
  return e;
}

void Node::cosign(MemberEvent& e, uint64_t co_ts) const { cosign_event(*c_, device_, device_cert_, co_ts, e); }

bool Node::submit(const MemberEvent& e) {
  if (!ingest_event(e, true)) return false;
  push_all({item_of(kItemEvent, encode_event(e))});
  return true;
}

// ============================================================ persistence / ingest
void Node::persist_item(const std::string& prefix, const Hash32& id, const Bytes& b) {
  store_->put(prefix + hexkey(id), b);
}

bool Node::ingest_item(const Bytes& item, bool persist) {
  Reader r(item);
  uint8_t kind = r.u8();
  Bytes body = r.bytes(1u << 24);
  bool ok = r.finish();
  if (ok && kind == kItemEntry) {
    Entry e;
    if (decode_entry(body, e)) return ingest_entry(e, persist);
  } else if (ok && kind == kItemWitness) {
    Witness w;
    if (decode_witness(body, w)) return ingest_witness(w, persist);
  } else if (ok && kind == kItemEvent) {
    MemberEvent e;
    if (decode_event(body, e)) return ingest_event(e, persist);
  }
  stats.rejected_items++;  // malformed or over-limit encoding
  return false;
}

bool Node::ingest_entry(const Entry& e, bool persist) {
  if (gym_.is_zero()) {
    if (e.kind != EntryKind::Genesis) return false;
    return follow_gym(e);
  }
  Hash32 h;
  size_t before = ev_.entries().size();
  if (!ev_.add_entry(*c_, e, &h)) {
    stats.rejected_items++;
    return false;
  }
  if (persist && ev_.entries().size() != before && e.kind != EntryKind::Genesis)
    persist_item("ud/x/", h, item_of(kItemEntry, encode_entry(e)));
  return true;
}

bool Node::ingest_witness(const Witness& w, bool persist) {
  Hash32 id;
  size_t before = ev_.witness_count();
  if (!ev_.add_witness(*c_, w, &id)) {
    stats.rejected_items++;
    return false;
  }
  if (persist && ev_.witness_count() != before) persist_item("ud/x/", id, item_of(kItemWitness, encode_witness(w)));
  return true;
}

bool Node::ingest_event(const MemberEvent& e, bool persist) {
  if (gym_.is_zero()) return false;
  if (validate_event(*c_, gym_, e) != VErr::Ok) {
    stats.rejected_items++;
    return false;
  }
  Hash32 id = event_id(*c_, e);
  PendingStore::Admit a = pending_.admit(*c_, official(), e, id, now());
  if (a != PendingStore::Admit::Stored) {
    if (a != PendingStore::Admit::Duplicate && a != PendingStore::Admit::AlreadyIncluded) stats.rejected_items++;
    return a == PendingStore::Admit::Duplicate;
  }
  pending_version_++;
  if (persist) persist_item("ud/p/", id, item_of(kItemEvent, encode_event(e)));
  return true;
}

std::vector<Hash32> Node::inventory() const {
  std::vector<Hash32> v;
  for (auto& kv : ev_.entries()) v.push_back(kv.first);
  for (auto& w : ev_.witness_ids()) v.push_back(w);
  for (auto& kv : pending_.items()) v.push_back(kv.first);
  return v;
}

bool Node::item_bytes(const Hash32& h, Bytes& out) const {
  if (const Entry* e = ev_.entry(h)) {
    out = item_of(kItemEntry, encode_entry(*e));
    return true;
  }
  auto pi = pending_.items().find(h);
  if (pi != pending_.items().end()) {
    out = item_of(kItemEvent, encode_event(pi->second));
    return true;
  }
  if (const Witness* w = ev_.witness(h)) {
    out = item_of(kItemWitness, encode_witness(*w));
    return true;
  }
  return false;
}

// ============================================================ transport
bool Node::handle_request(const PubKey& from_install, const Bytes& req, Bytes& resp) {
  if (!launched_) return false;
  Reader r(req);
  uint8_t type = r.u8();
  Writer w;
  switch (type) {
    case kMsgInventory: {
      auto inv = inventory();
      w.u32(uint32_t(inv.size()));
      for (auto& h : inv) w.h(h);
      break;
    }
    case kMsgGet: {
      uint32_t n = r.count(1u << 20);
      std::vector<Bytes> items;
      for (uint32_t i = 0; i < n && r.ok(); ++i) {
        Hash32 h = r.h();
        Bytes b;
        if (item_bytes(h, b)) items.push_back(std::move(b));
      }
      w.u32(uint32_t(items.size()));
      for (auto& b : items) w.bytes(b);
      break;
    }
    case kMsgPush: {
      uint32_t n = r.count(1u << 20);
      for (uint32_t i = 0; i < n && r.ok(); ++i) ingest_item(r.bytes(1u << 24));
      const Resolution& res = resolution();
      const Entry* tip = ev_.entry(res.path.empty() ? Hash32{} : res.path.back());
      w.u64(tip ? tip->index : 0);
      w.h(res.path.empty() ? Hash32{} : res.path.back());
      break;
    }
    case kMsgGuardQuery: {
      const Resolution& res = resolution();
      const Entry* tip = res.path.empty() ? nullptr : ev_.entry(res.path.back());
      w.u64(tip ? tip->index : 0);
      w.h(res.path.empty() ? Hash32{} : res.path.back());
      w.h(identity());
      break;
    }
    case kMsgCosign: {
      uint64_t term = r.u64();
      PubKey claimant = r.h();
      Hash32 ref = r.h();
      uint64_t claim_ts = r.u64();
      if (!r.finish()) return false;
      const Resolution& res = resolution();
      const Entry* tip = res.path.empty() ? nullptr : ev_.entry(res.path.back());
      if (!tip || !cosigner_eligible(res.state, identity(), claimant, claim_ts, tip->ts)) {
        w.u8(0);
        break;
      }
      Cosig cs;
      cs.cert = device_cert_;
      cs.latest_held = res.path.back();
      cs.latest_held_ts = tip->ts;
      cs.cts = now();
      c_->sign(device_.sk, cosig_message(*c_, gym_, term, claimant, ref, cs), cs.sig);
      w.u8(1);
      Writer cw;
      enc(cw, cs.cert);
      cw.h(cs.latest_held);
      cw.u64(cs.latest_held_ts);
      cw.u64(cs.cts);
      cw.sig(cs.sig);
      w.bytes(cw.take());
      break;
    }
    case kMsgAccept: {
      uint64_t term = r.u64();
      Hash32 prev = r.h();
      if (!r.finish()) return false;
      Sig s;
      c_->sign(keys_.install.sk, acceptance_message(*c_, gym_, term, prev, install()), s);
      enc(w, install_cert_);
      w.sig(s);
      break;
    }
    case kMsgSecret: {
      InstallCert from;
      dec(r, from);
      if (!r.finish() || from.install != from_install || !verify_install_cert(*c_, from)) return false;
      const FoldState& st = official();
      auto it = st.members.find(from.identity);
      bool ok = it != st.members.end() && !it->second.banned && !it->second.left;
      std::vector<std::pair<uint64_t, Hash32>> out;
      if (ok)
        for (auto& kv : secrets_)
          if (kv.first <= st.epoch) out.push_back(kv);
      w.u32(uint32_t(out.size()));
      for (auto& p : out) {
        w.u64(p.first);
        w.h(p.second);
      }
      break;
    }
    case kMsgSnapshot: {
      // Serve the state before the previous checkpoint on the official path,
      // plus every entry (and witness) from that checkpoint's index on.
      const Resolution& res = resolution();
      std::vector<size_t> cps;
      for (size_t i = 1; i < res.path.size(); ++i)
        for (auto& d : ev_.entry(res.path[i])->decisions)
          if (d.type == DecType::Checkpoint) {
            cps.push_back(i);
            break;
          }
      if (cps.empty()) {
        w.u8(0);
        break;
      }
      size_t at = cps.size() >= 2 ? cps[cps.size() - 2] : cps.back();
      Fold f(*c_);
      if (has_base_ && res.path[0] == base_.entry) {
        f.set_state(base_.state);
        f.apply(*ev_.entry(base_.entry), base_.entry);
      } else {
        f.genesis(*ev_.entry(res.path[0]), res.path[0]);
      }
      for (size_t k = 1; k < at; ++k) f.apply(*ev_.entry(res.path[k]), res.path[k]);
      const Entry* cpe = ev_.entry(res.path[at]);
      w.u8(1);
      w.h(res.path[at]);
      w.bytes(encode_state(f.state()));
      std::vector<Bytes> items;
      for (auto& kv : ev_.entries()) {
        if (kv.second.kind == EntryKind::Genesis || kv.second.index < cpe->index) continue;
        items.push_back(item_of(kItemEntry, encode_entry(kv.second)));
        for (const Witness& wt : ev_.witnesses_of(kv.first))
          items.push_back(item_of(kItemWitness, encode_witness(wt)));
      }
      w.u32(uint32_t(items.size()));
      for (auto& it : items) w.bytes(it);
      break;
    }
    default:
      return false;
  }
  resp = w.take();
  return true;
}

bool Node::bootstrap_from(const PubKey& peer) {
  if (gym_.is_zero()) return false;
  Writer q;
  q.u8(kMsgSnapshot);
  Bytes resp;
  if (!tr_->request(peer, q.data(), resp)) return false;
  Reader r(resp);
  if (r.u8() != 1) return false;
  Hash32 cph = r.h();
  Bytes snap = r.bytes(1u << 30);
  uint32_t n = r.count(1u << 22);
  std::vector<Bytes> items;
  for (uint32_t i = 0; i < n && r.ok(); ++i) items.push_back(r.bytes(1u << 24));
  if (!r.finish()) return false;
  std::stable_sort(items.begin(), items.end(),
                   [](const Bytes& a, const Bytes& b) { return (a.empty() ? 9 : a[0]) < (b.empty() ? 9 : b[0]); });
  for (auto& it : items) ingest_item(it);
  FoldState st;
  if (!decode_state(snap, st)) return false;
  if (tamper_snapshot_ && !st.members.empty()) st.members.begin()->second.rating += 1;
  const Entry* cpe = ev_.entry(cph);
  if (!cpe || st.gym != gym_ || !verify_snapshot(*c_, *cpe, cph, st)) {
    stats.rejected_items++;
    return false;
  }
  base_.entry = cph;
  base_.state = st;
  has_base_ = true;
  res_version_ = ~0ull;
  // The fold rechecks every later checkpoint (the latest one included).
  if (resolution().state.checkpoint_mismatches != st.checkpoint_mismatches) {
    has_base_ = false;
    res_version_ = ~0ull;
    stats.rejected_items++;
    return false;
  }
  Writer bw;
  bw.h(cph);
  bw.bytes(encode_state(st));
  store_->put("ud/base", bw.take());
  for (auto& kv : ev_.entries()) witnessed_.insert(kv.first);
  return true;
}

void Node::sync_with(const PubKey& peer) {
  Writer q;
  q.u8(kMsgInventory);
  Bytes resp;
  if (!tr_->request(peer, q.data(), resp)) return;
  Reader r(resp);
  uint32_t n = r.count(1u << 22);
  std::set<Hash32> theirs;
  for (uint32_t i = 0; i < n && r.ok(); ++i) theirs.insert(r.h());
  if (!r.ok()) return;
  auto mine_v = inventory();
  std::set<Hash32> mine(mine_v.begin(), mine_v.end());
  std::vector<Hash32> want;
  for (auto& h : theirs)
    if (!mine.count(h)) want.push_back(h);
  if (!want.empty()) {
    Writer g;
    g.u8(kMsgGet);
    g.u32(uint32_t(want.size()));
    for (auto& h : want) g.h(h);
    Bytes gr;
    if (tr_->request(peer, g.data(), gr)) {
      Reader rr(gr);
      uint32_t m = rr.count(1u << 22);
      std::vector<Bytes> items;
      for (uint32_t i = 0; i < m && rr.ok(); ++i) items.push_back(rr.bytes(1u << 24));
      // entries first (genesis first), then witnesses, then events
      std::stable_sort(items.begin(), items.end(), [](const Bytes& a, const Bytes& b) {
        return (a.empty() ? 9 : a[0]) < (b.empty() ? 9 : b[0]);
      });
      for (int pass = 0; pass < 2; ++pass)
        for (auto& it : items) ingest_item(it);
    }
  }
  std::vector<Bytes> give;
  for (auto& h : mine)
    if (!theirs.count(h)) {
      Bytes b;
      if (item_bytes(h, b)) give.push_back(std::move(b));
    }
  if (!give.empty()) {
    Writer p;
    p.u8(kMsgPush);
    p.u32(uint32_t(give.size()));
    for (auto& b : give) p.bytes(b);
    Bytes pr;
    tr_->request(peer, p.data(), pr);
  }
}

void Node::sync_all() {
  for (auto& p : tr_->reachable_peers()) sync_with(p);
}

void Node::push_all(const std::vector<Bytes>& items) {
  if (items.empty()) return;
  Writer p;
  p.u8(kMsgPush);
  p.u32(uint32_t(items.size()));
  for (auto& b : items) p.bytes(b);
  for (auto& peer : tr_->reachable_peers()) {
    Bytes resp;
    tr_->request(peer, p.data(), resp);
  }
}

// ============================================================ queries
const Resolution& Node::resolution() {
  if (ev_.version() != res_version_) {
    size_t ne = ev_.entries().size();
    // Witness-only changes matter only when claims or releases exist.
    bool need = res_version_ == ~0ull || ne != res_entries_ || !ev_.term_starts().empty() || res_.open_release;
    if (need) {
      res_ = resolve_chain(*c_, ev_, has_base_ ? &base_ : nullptr);
      pending_.prune_included(res_.state);
      res_gen_++;
    }
    res_entries_ = ne;
    res_version_ = ev_.version();
  }
  return res_;
}

FoldState Node::provisional() {
  const FoldState& off = official();
  std::vector<MemberEvent> pend;
  for (auto& kv : pending_.items())
    if (!off.included.count(kv.first)) pend.push_back(kv.second);
  return provisional_view(*c_, off, pend, now());
}

Hash32 Node::official_hash() { return state_hash(*c_, official()); }

bool Node::is_host() {
  const Resolution& r = resolution();
  return r.ok && r.state.host_install == install();
}

std::vector<MemberEvent> Node::reinclusion_candidates() {
  const Resolution& r = resolution();
  if (reincl_version_ == res_gen_) return reincl_cache_;
  std::set<Hash32> on_path(r.path.begin(), r.path.end());
  reincl_cache_.clear();
  std::set<Hash32> seen;
  for (auto& kv : ev_.entries()) {
    if (on_path.count(kv.first)) continue;
    for (auto& e : kv.second.events) {
      Hash32 id = event_id(*c_, e);
      if (r.state.included.count(id) || seen.count(id)) continue;
      seen.insert(id);
      reincl_cache_.push_back(e);
    }
  }
  reincl_version_ = res_gen_;
  return reincl_cache_;
}

// ============================================================ writing
bool Node::load_latest(uint64_t& idx, Hash32& h) const {
  Bytes b;
  if (!store_->get("ud/latest", b)) return false;
  Reader r(b);
  idx = r.u64();
  h = r.h();
  return r.finish();
}

void Node::store_latest(uint64_t idx, const Hash32& h) {
  Writer w;
  w.u64(idx);
  w.h(h);
  store_->put("ud/latest", w.take());
}

std::string Node::index_copy_key() {
  const FoldState& st = official();
  return "hidx/" + gym_.hex(8) + "-" + install().hex(8) + "-" + std::to_string(st.term);
}

Hash32 Node::write_entry(Entry e) {
  e.gym = gym_;
  e.signer = install_cert_;
  sign_entry(*c_, keys_.install, e);
  Hash32 h = entry_hash(*c_, e);
  Bytes body = encode_entry(e);
  // fsync before publishing (5.2 write guard)
  persist_item("ud/x/", h, item_of(kItemEntry, body));
  store_latest(e.index, h);
  store_->fsync();
  ev_.add_entry(*c_, e, nullptr);
  witnessed_.insert(h);
  stats.entries_written++;
  last_write_ts_ = now();
  after_write(e, h);
  // The slot item carries the latest written index: republish it at once.
  if (discovery_on() && is_host()) publish_own_contact_impl(active_dht());
  return h;
}

void Node::after_write(const Entry& e, const Hash32& h) {
  Writer p;
  p.u8(kMsgPush);
  p.u32(1);
  p.bytes(item_of(kItemEntry, encode_entry(e)));
  bool acked = false;
  for (auto& peer : tr_->reachable_peers()) {
    Bytes resp;
    if (!tr_->request(peer, p.data(), resp)) continue;
    Reader r(resp);
    uint64_t idx = r.u64();
    Hash32 hh = r.h();
    if (r.ok() && idx >= e.index) acked = true;
    (void)hh;
  }
  if (acked) {
    // The separate index copy is updated only after the first member acknowledgement.
    uint64_t copy = 0;
    Bytes b;
    std::string key = index_copy_key();
    if (store_->get(key, b)) b2u64(b, copy);
    store_->put(key, u64b(index_copy_after_ack(copy, e.index)));
  }
  (void)h;
}

static uint64_t entry_ts(uint64_t now, uint64_t prev_ts) { return now > prev_ts ? now : prev_ts + 1; }

bool Node::write_host_decisions(const std::vector<Decision>& ds) {
  if (!is_host() || !guard_confirmed_) return false;
  const Resolution& r = resolution();
  const Entry* tip = ev_.entry(r.path.back());
  if (!tip || tip->kind == EntryKind::Release) return false;
  Entry e;
  e.term = r.state.term;
  e.index = tip->index + 1;
  e.prev = r.path.back();
  e.ts = entry_ts(now(), tip->ts);
  e.kind = EntryKind::Normal;
  e.decisions = ds;
  write_entry(e);
  return true;
}

bool Node::write_ruling(const RulingD& rd) { return write_host_decisions({Decision{DecType::DisputeRuling, encode(rd)}}); }

Hash32 Node::rotate_epoch() {
  const FoldState& st = official();
  uint64_t ne = st.epoch + 1;
  Hash32 s = derive(*c_, "venom.gym.epoch.secret", keys_.install_seed, ne ^ (now() << 8));
  learn_secret(ne, s);
  EpochD d;
  d.epoch = ne;
  write_host_decisions({Decision{DecType::EpochRotate, encode(d)}, Decision{DecType::RevokeInvites, Bytes{}}});
  return s;
}

bool Node::debug_equivocate() {
  if (!is_host()) return false;
  const Resolution& r = resolution();
  const Entry* tip = ev_.entry(r.path.back());
  Entry a, b;
  for (Entry* e : {&a, &b}) {
    e->gym = gym_;
    e->term = r.state.term;
    e->index = tip->index + 1;
    e->prev = r.path.back();
    e->kind = EntryKind::Normal;
    e->signer = install_cert_;
  }
  a.ts = entry_ts(now(), tip->ts);
  b.ts = a.ts + 1;
  sign_entry(*c_, keys_.install, a);
  sign_entry(*c_, keys_.install, b);
  ev_.add_entry(*c_, a, nullptr);
  auto peers = tr_->reachable_peers();
  for (size_t i = 0; i < peers.size(); ++i) {
    Writer p;
    p.u8(kMsgPush);
    p.u32(1);
    p.bytes(item_of(kItemEntry, encode_entry(i % 2 ? b : a)));
    Bytes resp;
    tr_->request(peers[i], p.data(), resp);
  }
  return true;
}

// ============================================================ guard
void Node::run_guard() {
  guard_read_ = true;
  const Resolution& r = resolution();
  GuardInputs in;
  uint64_t li;
  Hash32 lh;
  const Entry* tip = ev_.entry(r.path.back());
  if (!load_latest(li, lh)) {
    li = tip->index;
    lh = r.path.back();
  }
  in.local_index = li;
  in.local_hash = lh;
  Bytes b;
  if (store_->get(index_copy_key(), b) && b2u64(b, in.copy_index)) in.has_copy = true;
  const FoldState& st = r.state;
  // The slot item is read once, before this launch's first republish: after
  // that, the item would only echo this installation's own republish.
  if (!slot_read_done_) {
    slot_read_done_ = true;
    slot_found_ = false;
    if (discovery_on() && secrets_.count(st.epoch)) {
      KeyPair ek;
      ContactInfo ci;
      if (my_contact_key(st.epoch, secrets_[st.epoch], ek) &&
          read_contact(identity(), ek.pk, st.epoch, keys_.slot, secrets_[st.epoch], ci)) {
        slot_found_ = true;
        slot_index_ = ci.latest_index;
        slot_hash_ = ci.latest_hash;
      }
    }
  }
  stats.slot_found_at_read = slot_found_;
  stats.slot_index_at_read = slot_index_;
  stats.local_index_at_read = li;
  if (slot_found_) {
    in.slot_found = true;
    in.slot_expired = false;
    in.slot_index = slot_index_;
    in.slot_hash = slot_hash_;
  }
  std::map<PubKey, PubKey> member_install;
  // Members' contact items ("latest host index held + entry hash"): usable
  // for confirmation (equal) or restore detection (higher), not for pushing.
  if (discovery_on() && secrets_.count(st.epoch)) {
    const Hash32& sec = secrets_[st.epoch];
    for (auto& kv : st.members) {
      if (kv.first == identity() || kv.second.banned || kv.second.left) continue;
      PubKey ckey;
      if (!contact_pub(st, kv.first, st.epoch, sec, ckey)) continue;
      for (uint8_t sl = 0; sl < 4; ++sl) {
        ContactInfo ci;
        if (!read_contact(kv.first, ckey, st.epoch, sl, sec, ci)) continue;
        stats.member_items_seen++;
        if (ci.latest_index < li) continue;  // older: cannot push through a DHT item
        MemberReport rep;
        rep.member = kv.first;
        rep.index = ci.latest_index;
        rep.hash = ci.latest_hash;
        in.reports.push_back(rep);
      }
    }
  }
  for (auto& peer : tr_->reachable_peers()) {
    Writer q;
    q.u8(kMsgGuardQuery);
    Bytes resp;
    if (!tr_->request(peer, q.data(), resp)) continue;
    Reader rr(resp);
    MemberReport rep;
    rep.index = rr.u64();
    rep.hash = rr.h();
    rep.member = rr.h();
    if (!rr.finish()) continue;
    member_install[rep.member] = peer;
    in.reports.push_back(rep);
  }
  // A report is evidence about this installation's own chain only if its
  // entry is unknown here (possibly an entry this installation wrote and
  // lost) or is an entry this installation signed in the current term. A
  // member whose view briefly followed another branch (e.g. its own claim,
  // later refuted) reports that branch's index: not restore evidence.
  auto own_chain = [&](const MemberReport& rep) {
    const Entry* e = ev_.entry(rep.hash);
    return !e || (e->signer.install == install() && e->term == st.term);
  };
  {
    std::vector<MemberReport> kept;
    for (auto& rep : in.reports)
      if (own_chain(rep)) kept.push_back(rep);
    in.reports.swap(kept);
  }
  GuardDecision d = decide_write_guard(in);
  stats.last_guard_reason = d.reason;
  switch (d.action) {
    case GuardAction::Confirmed:
      guard_confirmed_ = true;
      stats.guard_confirms++;
      return;
    case GuardAction::PushToMember: {
      stats.pushes_for_guard++;
      PubKey peer = member_install[d.member];
      sync_with(peer);
      Writer q;
      q.u8(kMsgGuardQuery);
      Bytes resp;
      if (tr_->request(peer, q.data(), resp)) {
        Reader rr(resp);
        uint64_t idx = rr.u64();
        Hash32 h = rr.h();
        if (rr.ok() && idx == li && h == lh) {
          guard_confirmed_ = true;
          stats.guard_confirms++;
        }
      }
      return;
    }
    case GuardAction::RestoreDetected: {
      stats.restores++;
      guard_read_ = false;  // do not republish a stale index until caught up
      sync_all();
      const Resolution& r2 = resolution();
      uint64_t needed = std::max(in.copy_index, in.slot_index);
      for (auto& rep : in.reports)  // re-checked after catching up: entries now known may be another branch's
        if (own_chain(rep)) needed = std::max(needed, rep.index);
      const Entry* t2 = ev_.entry(r2.path.back());
      if (r2.state.host_install == install() && t2 && t2->index >= needed && t2->signer.install == install()) {
        store_latest(t2->index, r2.path.back());
        guard_confirmed_ = true;
        stats.guard_confirms++;
      }
      return;
    }
    case GuardAction::Wait:
      stats.guard_waits++;
      return;
  }
}

// ============================================================ periodic duties
void Node::tick() {
  if (!launched_ || gym_.is_zero()) return;
  uint64_t t = now();
  const Resolution& r = resolution();
  if (!r.ok) return;
  member_duties();
  redaction_duties();
  recipient_duties();
  if (cfg_.auto_witness) witness_duties();
  if (cfg_.auto_claim) claim_duties();
  host_duties();
  if (discovery_on() && cfg_.republish && t >= last_republish_ + 30 * kMinute) {
    republish_impl(active_dht());
    last_republish_ = t;
  }
  last_tick_ts_ = t;
}

void Node::member_duties() {
  const FoldState& st = official();
  auto me = st.members.find(identity());
  bool active = me != st.members.end() && !me->second.banned && !me->second.left;
  if (!active) return;
  if (!secrets_.count(st.epoch)) {
    Writer q;
    q.u8(kMsgSecret);
    enc(q, install_cert_);
    for (auto& peer : tr_->reachable_peers()) {
      Bytes resp;
      if (!tr_->request(peer, q.data(), resp)) continue;
      Reader r(resp);
      uint32_t n = r.count(4096);
      for (uint32_t i = 0; i < n && r.ok(); ++i) {
        uint64_t e = r.u64();
        Hash32 s = r.h();
        if (r.ok()) learn_secret(e, s);
      }
      if (secrets_.count(st.epoch)) break;
    }
  }
  // Fallback contact-key mode: publish this epoch's contact public key in the chain.
  // (Blinded gyms derive contact keys from identities: no ContactKey event.)
  if (st.contact_mode == uint8_t(ContactKeyMode::ChainPublished) && secrets_.count(st.epoch) &&
      !contact_key_sent_.count(st.epoch) && !me->second.contact_keys.count(st.epoch)) {
    ContactKeyP p;
    p.epoch = st.epoch;
    p.key = epoch_contact_keypair(*c_, contact_id_seed(), secrets_[st.epoch], st.epoch).pk;
    Hash32 slot = derive(*c_, "venom.gym.slot.contact", identity(), st.epoch);
    contact_key_sent_.insert(st.epoch);
    submit(new_independent(EvType::ContactKey, slot, 0, encode(p)));
  }
  // Backups post a fresh seed commitment each season (5.7 seed continuity).
  if (backup_rank(st, identity()) >= 0 && st.season.phase != kNoSeason) {
    uint32_t next = st.season.number + 1;
    if (!backup_commit_sent_.count(next) && !me->second.seed_commits.count(next)) {
      Hash32 rr = derive(*c_, "venom.gym.seed.r", keys_.install_seed, next);
      Writer rw;
      rw.h(rr);
      store_->put("ud/r/" + std::to_string(next), rw.take());
      SeedCommitP p;
      p.season = next;
      p.commit = seed_commitment(*c_, next, identity(), rr);
      backup_commit_sent_.insert(next);
      submit(new_independent(EvType::BackupSeedCommit, derive(*c_, "venom.gym.slot.seed", identity(), next), 0,
                             encode(p)));
    }
  }
}

void Node::redaction_duties() {
  const Resolution& r = resolution();
  for (const Hash32& h : r.path) {
    if (redaction_scanned_.count(h)) continue;
    redaction_scanned_.insert(h);
    const Entry* e = ev_.entry(h);
    for (auto& me : e->events) {
      if (me.type != EvType::Redaction) continue;
      Hash32 rid = event_id(*c_, me);
      if (redactions_done_.count(rid)) continue;
      redactions_done_.insert(rid);
      RedactionP p;
      if (!decode(me.payload, p)) continue;
      for (auto& target : p.events)
        for (auto& eh : ev_.redact_event(*c_, target, me.cert.identity))
          persist_item("ud/x/", eh, item_of(kItemEntry, encode_entry(*ev_.entry(eh))));
    }
  }
}

void Node::witness_duties() {
  const Resolution& r = resolution();
  std::vector<Bytes> out;
  auto wit = [&](const Hash32& h) {
    if (witnessed_.count(h)) return;
    const Entry* e = ev_.entry(h);
    witnessed_.insert(h);
    if (!e || e->signer.install == install()) return;
    Witness w = make_witness(*c_, device_, device_cert_, h, now());
    ev_.add_witness(*c_, w, nullptr);
    Hash32 wid = witness_id(*c_, w);
    persist_item("ud/x/", wid, item_of(kItemWitness, encode_witness(w)));
    out.push_back(item_of(kItemWitness, encode_witness(w)));
    stats.witnesses++;
  };
  size_t n = r.path.size();
  for (size_t i = n > 4 ? n - 4 : 0; i < n; ++i) wit(r.path[i]);
  for (auto& kv : ev_.term_starts())
    if (kv.first >= r.state.term)
      for (auto& h : kv.second) wit(h);
  if (!out.empty()) push_all(out);
}

void Node::recipient_duties() {
  const Resolution& r = resolution();
  if (!r.open_release) return;
  const Hash32 rh = r.path.back();
  const Entry* R = ev_.entry(rh);
  ReleaseP rp;
  if (!decode(R->kind_payload, rp) || rp.to_cert.install != install()) return;
  for (auto& ch : ev_.children_of(rh)) {
    const Entry* k = ev_.entry(ch);
    if (k->kind == EntryKind::TermStart && k->signer.install == install()) return;  // already written
  }
  if (now() >= rp.deadline) return;
  TermStartP t;
  t.kind = uint8_t(TermKind::Release);
  t.claimant = identity();
  t.latest.push_back({R->term, R->index, rh});
  Entry e;
  e.term = R->term + 1;
  e.index = R->index + 1;
  e.prev = rh;
  e.ts = entry_ts(now(), R->ts);
  e.kind = EntryKind::TermStart;
  e.kind_payload = encode(t);
  write_entry(e);
  guard_confirmed_ = true;
}

bool Node::claim(TermKind kind, bool equivocation) {
  sync_all();  // sync before claiming
  const Resolution& r = resolution();
  const FoldState& S = r.state;
  const Hash32 ref = r.path.back();
  const Entry* P = ev_.entry(ref);
  if (!P) return false;  // a dangling release may be the reference (5.7)
  TermStartP t;
  t.kind = uint8_t(kind);
  t.claimant = identity();
  t.latest.push_back({P->term, P->index, ref});
  t.equivocation = equivocation ? 1 : 0;
  if (equivocation) {
    t.eq_a = r.eq_a;
    t.eq_b = r.eq_b;
  }
  uint64_t ts = entry_ts(now(), P->ts);
  if (kind == TermKind::Backup || kind == TermKind::FallThrough) {
    Writer q;
    q.u8(kMsgCosign);
    q.u64(S.term + 1);
    q.h(identity());
    q.h(ref);
    q.u64(ts);
    for (auto& peer : tr_->reachable_peers()) {
      Bytes resp;
      if (!tr_->request(peer, q.data(), resp)) continue;
      Reader rr(resp);
      if (rr.u8() != 1) continue;
      Bytes cb = rr.bytes(4096);
      Reader cr(cb);
      Cosig cs;
      dec(cr, cs.cert);
      cs.latest_held = cr.h();
      cs.latest_held_ts = cr.u64();
      cs.cts = cr.u64();
      cs.sig = cr.sig();
      if (!cr.finish()) continue;
      PubKey who = cs.cert.identity;
      if (!cosigner_eligible(S, who, identity(), ts, cs.latest_held_ts)) continue;
      t.has_cosig = 1;
      t.cosig = cs;
      break;
    }
    if (!equivocation && ts < P->ts + required_silence(S, kind, identity(), t.has_cosig != 0)) return false;
  }
  Entry e;
  e.term = S.term + 1;
  e.index = P->index + 1;
  e.prev = ref;
  e.ts = ts;
  e.kind = EntryKind::TermStart;
  e.kind_payload = encode(t);
  my_claim_ = write_entry(e);
  Writer cw;
  cw.h(my_claim_);
  store_->put("ud/claim", cw.take());
  stats.claims++;
  if (equivocation || kind == TermKind::SelfClaim) guard_confirmed_ = true;  // Venom r78: confirmed at once
  return true;
}

void Node::claim_duties() {
  const Resolution& r = resolution();
  const FoldState& S = r.state;
  if (is_host()) return;
  auto me = S.members.find(identity());
  if (me == S.members.end() || me->second.banned || me->second.left) return;
  // Confirm my own claim after the challenge window.
  if (!my_claim_.is_zero()) {
    const Entry* C = ev_.entry(my_claim_);
    if (C && C->term == S.term + 1 && r.has_pending && r.pending.entry == my_claim_) {
      if (now() >= C->ts + kChallengeWindow) {
        TermConfirmedP tc;
        tc.claim = my_claim_;
        Entry e;
        e.term = C->term;
        e.index = C->index + 1;
        e.prev = my_claim_;
        e.ts = entry_ts(now(), C->ts + kChallengeWindow);
        e.kind = EntryKind::TermConfirmed;
        e.kind_payload = encode(tc);
        write_entry(e);
        stats.confirms++;
        guard_confirmed_ = true;
      }
      return;
    }
    if (C && C->term == S.term + 1 && !r.has_pending) {
      // my claim is invalid or refuted for this term; allow a new attempt only for a later term
    }
    if (C && C->term == S.term + 1) {
      // another claim leads; fall through to the late-higher-ranked check below
    }
  }
  const Entry* P = ev_.entry(r.path.back());
  if (!P) return;
  if (P->kind == EntryKind::Release) {
    ReleaseP rp;
    // an open release (before its deadline) is not silence
    if (decode(P->kind_payload, rp) && now() < rp.deadline) return;
  }
  // A refuted (or invalid) claim is cancelled, not the claimant's right to
  // claim: a later claim with a fresh reference may follow.
  bool already = false;
  if (!my_claim_.is_zero()) {
    const Entry* C = ev_.entry(my_claim_);
    if (C && C->term == S.term + 1)
      for (auto& ci : r.claims)
        if (ci.entry == my_claim_ && ci.valid && !ci.refuted) already = true;
  }
  if (already) return;
  uint64_t t = now();
  // Equivocation proof: takeover at once (rank delays kept).
  if (r.current_equivocated) {
    if (eq_first_seen_ == 0) eq_first_seen_ = t;
    int br = backup_rank(S, identity());
    int fr = fallthrough_rank(S, identity());
    TermKind k = br >= 0 ? TermKind::Backup : TermKind::FallThrough;
    int rank = br >= 0 ? br : int(S.backups.size()) + fr;
    if ((br >= 0 || fr >= 0) && t >= eq_first_seen_ + uint64_t(rank) * kDay) claim(k, true);
    return;
  }
  eq_first_seen_ = 0;
  TermKind kind;
  int my_class;
  uint32_t my_sub;
  if (identity() == S.host_identity && install() != S.host_install) {
    kind = TermKind::SelfClaim;
    my_class = 1;
    my_sub = 0;
    if (t < P->ts + kSelfClaimSilence) return;
    // Venom r78b: the old installation must be gone, not merely quiet. With a 2 min silence a host
    // that is still running (and simply has nothing to write) would otherwise be taken over, and two
    // running installations of one identity hand the term back and forth every few minutes.
    for (auto& peer : tr_->reachable_peers())
      if (peer == S.host_install) return;
  } else if (backup_rank(S, identity()) >= 0) {
    kind = TermKind::Backup;
    my_class = 2;
    my_sub = uint32_t(backup_rank(S, identity()));
    if (t < P->ts + required_silence(S, kind, identity(), true)) return;
  } else if (fallthrough_rank(S, identity()) >= 0) {
    kind = TermKind::FallThrough;
    my_class = 3;
    my_sub = uint32_t(fallthrough_rank(S, identity()));
    if (t < P->ts + required_silence(S, kind, identity(), true)) return;
  } else {
    return;
  }
  if (r.has_pending) {
    bool better = my_class < r.pending.rank_class ||
                  (my_class == r.pending.rank_class && my_sub < r.pending.subrank);
    if (!better || t >= r.pending.ts + kChallengeWindow) return;
  }
  claim(kind, false);
}

void Node::host_duties() {
  if (!cfg_.host_duties || !is_host()) return;
  if (!guard_confirmed_) {
    run_guard();
    if (!guard_confirmed_) return;
  }
  const Resolution& r = resolution();
  const FoldState& S = r.state;
  const Entry* tip = ev_.entry(r.path.back());
  uint64_t t = now();
  if (tip->kind == EntryKind::Release) {
    ReleaseP rp;
    decode(tip->kind_payload, rp);
    if (t >= rp.deadline) {  // no witnessed term-start before the deadline: cancel
      Entry e;
      e.term = S.term;
      e.index = tip->index + 1;
      e.prev = r.path.back();
      e.ts = entry_ts(t, std::max(tip->ts, rp.deadline));
      e.kind = EntryKind::ReleaseCancel;
      write_entry(e);
      stats.release_cancels++;
    }
    return;
  }
  // Host-online time of missing ordered sequence numbers.
  uint64_t dt = last_tick_ts_ ? std::min<uint64_t>(t - std::min(t, last_tick_ts_), kHour) : 0;
  std::vector<MemberEvent> cands;
  for (auto& kv : pending_.items())
    if (!S.included.count(kv.first)) cands.push_back(kv.second);
  for (auto& e : reinclusion_candidates()) cands.push_back(e);
  std::set<MissingSeq> miss = missing_ordered(S, cands);
  for (auto it = missing_online_.begin(); it != missing_online_.end();)
    it = miss.count(it->first) ? std::next(it) : missing_online_.erase(it);
  for (auto& m : miss) missing_online_[m] += dt;

  HostContext ctx;
  ctx.now = t;
  ctx.missing_online_ms = missing_online_;
  if (S.season.phase == kRegular && t >= regular_season_end(S) + kGrace + kClosingWait) {
    sync_all();  // one sync session with every member it can reach
    ctx.synced_all_reachable = true;
  }
  const FoldState& S2 = resolution().state;
  if (season_start_allowed(S2, t)) {
    Bytes rb;
    if (store_->get("ud/r/" + std::to_string(S2.season.number + 1), rb) && rb.size() == 32) {
      ctx.has_reveal = true;
      std::copy(rb.begin(), rb.end(), ctx.reveal.b.begin());
    }
  }
  if (S2.season.phase == kPlayoffs || S2.season.phase == kBreak) {
    uint32_t next = S2.season.number + 1;
    bool have = S2.host_commits.count({next, identity()}) > 0;
    auto mi = S2.members.find(identity());
    if (mi != S2.members.end() && mi->second.seed_commits.count(next)) have = true;
    if (!have) {
      Hash32 rr = derive(*c_, "venom.gym.seed.r", keys_.install_seed, next ^ (S2.term << 20));
      Writer rw;
      rw.h(rr);
      store_->put("ud/r/" + std::to_string(next), rw.take());
      ctx.want_commit = true;
      ctx.next_commit = seed_commitment(*c_, next, identity(), rr);
      ctx.next_commit_season = next;
    }
  }
  for (size_t i = r.path.size(); i-- > 0;) {
    const Entry* e = ev_.entry(r.path[i]);
    bool has_cp = false;
    for (auto& d : e->decisions)
      if (d.type == DecType::Checkpoint) has_cp = true;
    if (has_cp || e->kind == EntryKind::Genesis) {
      ctx.last_checkpoint_ts = e->ts;
      break;
    }
    if (i + 64 < r.path.size()) break;
  }
  HostBatch b = build_host_batch(*c_, S2, cands, ctx);
  bool urgent = false;
  for (auto& d : b.decisions)
    if (d.type == DecType::SeasonStart || d.type == DecType::RegularSeasonClose || d.type == DecType::GapSkip)
      urgent = true;
  bool has_content = !b.events.empty() || !b.decisions.empty();
  bool spaced = t >= last_write_ts_ + cfg_.host_min_spacing_ms;
  const Entry* tip2 = ev_.entry(resolution().path.back());
  if ((has_content && (spaced || urgent)) || heartbeat_due(S2, t) || seeding_due(S2, t)) {
    Entry e;
    e.term = S2.term;
    e.index = tip2->index + 1;
    e.prev = resolution().path.back();
    e.ts = entry_ts(t, tip2->ts);
    e.kind = EntryKind::Normal;
    e.events = b.events;
    e.decisions = b.decisions;
    write_entry(e);
  }
}

// ============================================================ releases
bool Node::release_allowed(const PubKey& to_install, bool rotation) {
  if (!is_host() || !guard_confirmed_ || resolution().has_pending) return false;
  auto peers = tr_->reachable_peers();
  if (std::find(peers.begin(), peers.end(), to_install) == peers.end()) {
    if (to_install != install()) return false;
  }
  if (!rotation) return true;
  // A rotation release needs a witness other than the old and new identity.
  PubKey to_identity;
  std::vector<PubKey> ids;
  for (auto& p : peers) {
    Writer q;
    q.u8(kMsgGuardQuery);
    Bytes resp;
    if (!tr_->request(p, q.data(), resp)) continue;
    Reader rr(resp);
    rr.u64();
    rr.h();
    PubKey id = rr.h();
    if (p == to_install) to_identity = id;
    ids.push_back(id);
  }
  for (auto& id : ids)
    if (id != identity() && id != to_identity) return true;
  return false;
}

bool Node::start_release(const PubKey& to_install, bool rotation) {
  if (!is_host() || !guard_confirmed_) return false;
  sync_all();
  const Resolution& r = resolution();
  if (r.has_pending) return false;  // holds a pending claim for term + 1
  const Entry* tip = ev_.entry(r.path.back());
  if (!tip || tip->kind == EntryKind::Release) return false;
  Writer q;
  q.u8(kMsgAccept);
  q.u64(r.state.term);
  q.h(r.path.back());
  Bytes resp;
  if (!tr_->request(to_install, q.data(), resp)) return false;  // recipient must be online
  Reader rr(resp);
  ReleaseP rp;
  dec(rr, rp.to_cert);
  rp.acceptance = rr.sig();
  if (!rr.finish() || rp.to_cert.install != to_install) return false;
  rp.to_identity = rp.to_cert.identity;
  rp.rotation_release = rotation ? 1 : 0;
  Entry e;
  e.term = r.state.term;
  e.index = tip->index + 1;
  e.prev = r.path.back();
  e.ts = entry_ts(now(), tip->ts);
  rp.deadline = e.ts + kReleaseDeadline;
  e.kind = EntryKind::Release;
  e.kind_payload = encode(rp);
  write_entry(e);
  stats.releases++;
  return true;
}

// ============================================================ discovery
Hash32 Node::contact_id_seed() const { return derive(*c_, "venom.gym.contact.idseed.v1", keys_.identity.sk.k); }

void Node::learn_secret(uint64_t epoch, const Hash32& secret) {
  if (secrets_.count(epoch)) return;
  secrets_[epoch] = secret;
  Writer w;
  w.u64(epoch);
  w.h(secret);
  store_->put("ud/sec/" + std::to_string(epoch), w.take());
}

Hash32 Node::epoch_secret(uint64_t epoch) const {
  auto it = secrets_.find(epoch);
  return it == secrets_.end() ? Hash32{} : it->second;
}

bool Node::my_contact_key(uint64_t epoch, const Hash32& sec, KeyPair& out) {
  if (blinded()) return blinded_contact_keypair(*c_, keys_.identity, sec, epoch, out);
  out = epoch_contact_keypair(*c_, contact_id_seed(), sec, epoch);
  return true;
}

bool Node::contact_pub(const FoldState& st, const PubKey& member, uint64_t epoch, const Hash32& sec, PubKey& out) {
  if (st.contact_mode == uint8_t(ContactKeyMode::Blinded)) return blinded_contact_public(*c_, member, sec, epoch, out);
  auto m = st.members.find(member);
  if (m == st.members.end()) return false;
  auto ck = m->second.contact_keys.find(epoch);
  if (ck == m->second.contact_keys.end()) return false;
  out = ck->second;
  return true;
}

void Node::republish(IDht& dht) { republish_impl(&dht); }
void Node::publish_own_contact(IDht& dht) { publish_own_contact_impl(&dht); }

bool Node::read_contact(const PubKey& who, const PubKey& epoch_key, uint64_t epoch, uint8_t slot, const Hash32& sec,
                        ContactInfo& out) {
  Hash32 salt = contact_salt(*c_, sec, who, epoch, slot);
  if (vhook_) {
    ContactLookup l;
    l.identity = who;
    l.epoch = epoch;
    l.slot = slot;
    l.epoch_key = epoch_key;
    l.salt = salt;
    l.epoch_secret = sec;
    VerifiedContact v;
    if (!vhook_->lookup_contact(l, v)) return false;
    if (!accept_verified_contact(*c_, l, v, out)) {
      rejected_discovery_++;
      return false;
    }
    return true;
  }
  IDht* d = active_dht();
  DhtItem it;
  if (!d || !d->get(epoch_key, salt, it)) return false;
  if (!read_contact_item(*c_, it, sec, out) || out.member != who || out.slot != slot) {
    rejected_discovery_++;
    return false;
  }
  return true;
}

bool Node::read_wrapped(const PubKey& writer, WrappedSecret& out) {
  if (vhook_) {
    WrappedLookup l;
    l.writer = writer;
    l.member = identity();
    KeyPair ik;
    if (!wrapped_material(*c_, keys_.identity, writer, ik, l.salt, l.enc_key)) return false;
    l.item_key = ik.pk;
    VerifiedWrapped v;
    if (!vhook_->lookup_wrapped(l, v)) return false;
    if (!accept_verified_wrapped(*c_, l, v, out)) {
      rejected_discovery_++;
      return false;
    }
    return true;
  }
  IDht* d = active_dht();
  return d && find_wrapped_item(*c_, *d, keys_.identity, writer, out);
}

void Node::republish_impl(IDht* dht) {
  const Resolution& r = resolution();
  if (!r.ok) return;
  const FoldState& st = r.state;
  if (!secrets_.count(st.epoch)) return;
  const Hash32& sec = secrets_[st.epoch];
  dht_seq_ = std::max(dht_seq_ + 1, now());
  bool host = is_host();
  // Own contact slot item. The host reads its slot item (write guard) before
  // republishing it, and never republishes a stale index after a restore.
  bool host_may_publish = guard_confirmed_ || guard_read_;
  publish_own_contact_impl(dht);
  // Members keep the host's slot item alive by republishing it unchanged.
  if (!host) {
    auto hm = st.members.find(st.host_identity);
    if (hm != st.members.end()) {
      PubKey hk;
      if (contact_pub(st, st.host_identity, st.epoch, sec, hk))
        for (uint8_t s = 0; s < 4; ++s) {
          if (vhook_) {
            ContactLookup l;
            l.identity = st.host_identity;
            l.epoch = st.epoch;
            l.slot = s;
            l.epoch_key = hk;
            l.salt = contact_salt(*c_, sec, st.host_identity, st.epoch, s);
            l.epoch_secret = sec;
            vhook_->keep_alive_contact(l);
          } else if (dht) {
            DhtItem it;
            if (dht->get(hk, contact_salt(*c_, sec, st.host_identity, st.epoch, s), it)) dht->put(it);
          }
        }
    }
  }
  // Wrapped-secret items: written only by the host installation and backups.
  bool writer = (host && host_may_publish) || backup_rank(st, identity()) >= 0;
  if (!writer) return;
  for (auto& kv : st.members) {
    if (kv.first == identity() || kv.second.banned || kv.second.left) continue;
    WrappedSecret ws;
    ws.epoch = st.epoch;
    ws.secret = sec;
    ws.writer_candidates = candidates_;
    DhtItem it;
    if (!make_wrapped_item(*c_, keys_.identity, kv.first, dht_seq_, ws, it)) continue;
    WrappedPublication pub;
    if (hook_ || vhook_) {
      pub.writer = identity();
      pub.member = kv.first;
      wrapped_material(*c_, keys_.identity, kv.first, pub.item_key, pub.salt, pub.enc_key);
      pub.value = ws;
      pub.value.writer = identity();
      pub.value.member = kv.first;
      c_->sign(keys_.identity.sk, wrapped_inner_message(*c_, pub.value), pub.value.sig);
      pub.item = it;
    }
    if (vhook_) {
      vhook_->publish_wrapped(pub);
      continue;
    }
    if (!dht) continue;
    if (hook_) {
      pending_wrapped_ = pub;
      pending_kind_ = 2;
    }
    dht->put(it);
    pending_kind_ = 0;
  }
}

void Node::publish_own_contact_impl(IDht* dht) {
  const Resolution& r = resolution();
  if (!r.ok) return;
  const FoldState& st = r.state;
  auto sit = secrets_.find(st.epoch);
  if (sit == secrets_.end()) return;
  bool host = is_host();
  if (host && !(guard_confirmed_ || guard_read_)) return;
  dht_seq_ = std::max(dht_seq_ + 1, now());
  ContactInfo ci;
  ci.epoch = st.epoch;
  ci.candidates = candidates_;
  uint64_t li;
  Hash32 lh;
  if (host && load_latest(li, lh)) {
    ci.latest_index = li;  // the host's latest written index
    ci.latest_hash = lh;
  } else {
    const Entry* tip = ev_.entry(r.path.back());
    ci.latest_index = tip ? tip->index : 0;  // a member's latest host index held
    ci.latest_hash = r.path.back();
  }
  sign_contact_info(*c_, keys_.identity, keys_.slot, ci);  // inner identity signature
  KeyPair ek;
  if (!my_contact_key(st.epoch, sit->second, ek)) return;
  DhtItem it;
  if (!make_contact_item(*c_, ek, sit->second, identity(), keys_.slot, dht_seq_, ci, it)) return;
  ContactPublication pub;
  pub.identity = identity();
  pub.epoch = st.epoch;
  pub.slot = keys_.slot;
  pub.epoch_secret = sit->second;
  pub.epoch_key = ek;
  pub.salt = it.salt;
  pub.info = ci;
  pub.item = it;
  if (vhook_) {
    vhook_->publish_contact(pub);
    return;
  }
  if (!dht) return;
  if (hook_) {
    pending_contact_ = pub;
    pending_kind_ = 1;
  }
  dht->put(it);
  pending_kind_ = 0;
}

bool Node::HookAdapter::put(const DhtItem& item) noexcept {
  if (!n || !n->hook_) return false;
  if (n->pending_kind_ == 1) {
    ContactPublication p = n->pending_contact_;
    p.item = item;
    n->hook_->publish_contact(p);
  } else if (n->pending_kind_ == 2) {
    WrappedPublication p = n->pending_wrapped_;
    p.item = item;
    n->hook_->publish_wrapped(p);
  } else {
    n->hook_->republish_item(item);
  }
  return true;
}

bool Node::HookAdapter::get(const PubKey& key, const Hash32& salt, DhtItem& out) noexcept {
  return n && n->hook_ && n->hook_->lookup(key, salt, out);
}

std::vector<std::pair<PubKey, std::vector<Candidate>>> Node::discover() {
  std::vector<std::pair<PubKey, std::vector<Candidate>>> out;
  const FoldState& st = official();
  auto sit = secrets_.find(st.epoch);
  if (sit == secrets_.end() || !discovery_on()) return out;
  for (auto& kv : st.members) {
    if (kv.first == identity()) continue;
    PubKey ckey;
    if (!contact_pub(st, kv.first, st.epoch, sit->second, ckey)) continue;
    for (uint8_t s = 0; s < 4; ++s) {
      ContactInfo ci;
      if (read_contact(kv.first, ckey, st.epoch, s, sit->second, ci)) out.push_back({kv.first, ci.candidates});
    }
  }
  return out;
}

std::vector<std::pair<PubKey, std::vector<Candidate>>> Node::discover(IDht& dht) {
  IDht* saved = dht_;
  IDiscoveryHook* sh = hook_;
  IVerifiedDiscoveryHook* sv = vhook_;
  dht_ = &dht;
  hook_ = nullptr;
  vhook_ = nullptr;
  auto out = discover();
  dht_ = saved;
  hook_ = sh;
  vhook_ = sv;
  return out;
}

std::vector<std::pair<PubKey, std::vector<Candidate>>> Node::recover_via_wrapped() {
  std::vector<std::pair<PubKey, std::vector<Candidate>>> out;
  if (!discovery_on()) return out;
  const FoldState& st = official();
  // Roster in fall-through order: host, backups, GMs then members by tenure.
  std::vector<PubKey> order;
  order.push_back(st.host_identity);
  for (auto& b : st.backups) order.push_back(b);
  std::vector<std::pair<std::pair<int, uint64_t>, PubKey>> rest;
  for (auto& kv : st.members) rest.push_back({{kv.second.role == uint8_t(Role::GM) ? 0 : 1, kv.second.join_ts}, kv.first});
  std::sort(rest.begin(), rest.end());
  for (auto& p : rest) order.push_back(p.second);
  std::set<PubKey> done;
  for (auto& w : order) {
    if (w == identity() || done.count(w)) continue;
    done.insert(w);
    WrappedSecret ws;
    if (read_wrapped(w, ws)) {
      learn_secret(ws.epoch, ws.secret);
      out.push_back({w, ws.writer_candidates});
    }
  }
  return out;
}

std::vector<std::pair<PubKey, std::vector<Candidate>>> Node::recover_via_wrapped(IDht& dht) {
  IDht* saved = dht_;
  IDiscoveryHook* sh = hook_;
  IVerifiedDiscoveryHook* sv = vhook_;
  dht_ = &dht;
  hook_ = nullptr;
  vhook_ = nullptr;
  auto out = recover_via_wrapped();
  dht_ = saved;
  hook_ = sh;
  vhook_ = sv;
  return out;
}

}  // namespace venom::gym
