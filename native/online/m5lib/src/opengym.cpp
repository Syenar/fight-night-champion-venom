// Venom Online M5: open-gym discovery (see opengym.h).
#include "m5/opengym.h"

#include "gymlib/validate.h"

namespace venom::m5 {

net::Id20 open_gym_infohash(const ICrypto& c, const Hash32& sim, uint64_t bucket) {
  Writer w;
  static const char tag[] = "venom-gym";
  w.raw(reinterpret_cast<const uint8_t*>(tag), 9);
  w.h(sim);
  w.u64(bucket);
  const Hash32 h = c.hash(w.data());
  net::Id20 id;
  for (int i = 0; i < 20; ++i) id[size_t(i)] = h.b[size_t(i)];
  return id;
}

namespace {
void enc_core(Writer& w, const OpenGymListing& l) {
  w.h(l.gym);
  w.h(l.sim_identity);
  w.str(l.name);
  w.u16(l.members);
  w.u8(l.template_id);
  w.u8(l.auto_accept);
  w.str(l.public_code);
  w.u64(l.issued);
  w.u64(l.expires);
  gym::enc(w, l.cert);
}
Hash32 listing_hash(const ICrypto& c, const OpenGymListing& l) {
  Writer w;
  enc_core(w, l);
  return gym::hash_tagged(c, "venom.m5.opengym.listing.v1", w.data());
}
}  // namespace

Bytes encode_listing(const OpenGymListing& l) {
  Writer w;
  w.str("VENOM-M5-OPENGYM1");
  enc_core(w, l);
  w.sig(l.sig);
  return w.take();
}
bool decode_listing(const Bytes& b, OpenGymListing& l) {
  if (b.size() > kMaxListingBytes) return false;
  Reader r(b);
  if (r.str(32) != "VENOM-M5-OPENGYM1") return false;
  l.gym = r.h();
  l.sim_identity = r.h();
  l.name = r.str(32);
  l.members = r.u16();
  l.template_id = r.u8();
  l.auto_accept = r.u8();
  l.public_code = r.str(32);
  l.issued = r.u64();
  l.expires = r.u64();
  if (!gym::dec(r, l.cert)) return false;
  l.sig = r.sig();
  return r.finish();
}
void sign_listing(const ICrypto& c, const KeyPair& device, OpenGymListing& l) {
  c.sign(device.sk, listing_hash(c, l), l.sig);
}
bool verify_listing(const ICrypto& c, const OpenGymListing& l, const Hash32& sim, uint64_t now) {
  if (l.sim_identity != sim || l.gym.is_zero()) return false;
  if (l.name.empty() || l.name.size() > 32) return false;
  for (char ch : l.name)
    if (uint8_t(ch) < 0x20 || uint8_t(ch) > 0x7E) return false;
  if (l.public_code.size() != 16) return false;
  for (char ch : l.public_code)
    if (!((ch >= '0' && ch <= '9') || (ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z'))) return false;
  if (now >= l.expires || l.issued > now + 10 * gym::kMinute || l.expires > l.issued + 2 * kOpenGymBucketMs) return false;
  if (!gym::verify_device_cert(c, l.cert)) return false;
  return c.verify(l.cert.device, listing_hash(c, l), l.sig);
}

gym::KeyPair open_gym_dir_key(ICrypto& c, const Hash32& sim) {
  Writer w;
  w.h(sim);
  return gym::make_keypair(c, gym::hash_tagged(c, "venom.m5.opengym.dir.key.v1", w.data()));
}

std::string open_gym_dir_salt(uint64_t bucket, uint32_t slot) {
  std::string s = "vog1";
  for (int i = 7; i >= 0; --i) s.push_back(char(uint8_t(bucket >> (8 * i))));
  s.push_back(char(uint8_t(slot)));
  return s;
}

void OpenGymHost::tick(uint64_t now) {
  if (!on_) return;
  const uint64_t b = now / kOpenGymBucketMs;
  if (b != bucket_ || now >= next_) {
    t_.announce(open_gym_infohash(c_, sim_, b));
    if (b != bucket_) announces_bucket_ = 0;
    bucket_ = b;
    // gymfix r120: announce again after 2 and 5 minutes, then every 15 (one announce right after
    // the game starts often reached few storing nodes: the routing table was still empty).
    ++announces_bucket_;
    next_ = now + (announces_bucket_ == 1 ? 2 : announces_bucket_ == 2 ? 5 : 15) * gym::kMinute;
    announces_++;
  }
  dir_tick(now);
}

void OpenGymHost::stop() {
  if (on_ && dir_on_ && dir_slot_ >= 0) {  // gymfix r120: clear our slot (searchers ignore a non-listing)
    net::BepItem p;
    p.k = dir_.pk;
    p.salt = open_gym_dir_salt(dir_bucket_, uint32_t(dir_slot_));
    p.seq = seq_ + 1;
    p.v = "-";
    if (net::bep44_sign(c_, dir_.sk, p)) t_.put_item(p);
  }
  on_ = false;
  dir_slot_ = -1;
  dir_get_ = dir_put_ = 0;
  dir_bucket_ = ~0ull;
}

void OpenGymHost::dir_tick(uint64_t now) {
  if (!dir_on_ || listing_.empty()) return;
  if (net::bencode(net::BValue::str(std::string(listing_.begin(), listing_.end()))).size() > net::kBep44MaxV) return;
  bool have = false;
  net::BepItem it;
  if (dir_put_) {
    if (!t_.poll_item(dir_put_, have, it)) return;
    dir_put_ = 0;
    dir_slot_ = int(dir_try_);
    dir_next_ = now + kOpenGymDirRecheckMs;
    return;
  }
  if (dir_get_) {
    if (!t_.poll_item(dir_get_, have, it)) return;
    dir_get_ = 0;
    bool usable = !have;
    if (have) {
      OpenGymListing o;
      const bool ok = decode_listing(Bytes(it.v.begin(), it.v.end()), o);
      if (ok && o.gym == gym_)
        usable = it.seq <= seq_;  // our own (an older copy, or this one)
      else if (ok && verify_listing(c_, o, sim_, now))
        usable = false;  // another gym's live listing
      else
        usable = it.seq <= seq_;  // garbage or expired: overwritable unless its seq is higher
    }
    if (usable) {
      net::BepItem p;
      p.k = dir_.pk;
      p.salt = open_gym_dir_salt(dir_bucket_, dir_try_);
      p.seq = seq_;
      p.v.assign(listing_.begin(), listing_.end());
      if (!net::bep44_sign(c_, dir_.sk, p)) {
        dir_next_ = now + kOpenGymDirRecheckMs;
        return;
      }
      dir_put_ = t_.put_item(p);
      dir_puts_++;
      if (!dir_put_) dir_on_ = false;  // the transport has no BEP 44
      return;
    }
    dir_taken_++;
    if (++dir_probe_ >= kOpenGymDirSlots) {  // every slot holds another live gym: announce only
      dir_slot_ = -1;
      dir_next_ = now + kOpenGymDirRecheckMs;
      return;
    }
    dir_try_ = (dir_try_ + 1) % kOpenGymDirSlots;
    dir_get_ = t_.get_item(dir_.pk, open_gym_dir_salt(dir_bucket_, dir_try_));
    if (!dir_get_) dir_on_ = false;
    return;
  }
  const uint64_t b = now / kOpenGymBucketMs;
  if (b == dir_bucket_ && now < dir_next_) return;
  if (b != dir_bucket_) {  // a new bucket: start from the gym's own slot
    dir_bucket_ = b;
    dir_try_ = uint32_t(gym_.b[0]) % kOpenGymDirSlots;
    dir_slot_ = -1;
  } else if (dir_slot_ >= 0) {
    dir_try_ = uint32_t(dir_slot_);  // re-check the slot we hold (someone may have taken it)
  } else {
    dir_try_ = uint32_t(gym_.b[0]) % kOpenGymDirSlots;
  }
  dir_probe_ = 0;
  dir_get_ = t_.get_item(dir_.pk, open_gym_dir_salt(dir_bucket_, dir_try_));
  if (!dir_get_) dir_on_ = false;
}

void OpenGymSearch::start(uint64_t now) {
  running_ = true;
  started_ = now;
  lookups_.clear();
  peers_.clear();
  fetched_.clear();
  gyms_.clear();
  results_.clear();
  const uint64_t b = now / kOpenGymBucketMs;
  lookups_.push_back(t_.get_peers(open_gym_infohash(c_, sim_, b)));
  if (b) lookups_.push_back(t_.get_peers(open_gym_infohash(c_, sim_, b - 1)));
  dir_reads_.clear();
  dir_found_ = 0;
  dir_gyms_.clear();
  dir_seen_seq_.clear();
  if (dir_on_)  // gymfix r120: every directory slot of both buckets
    for (uint64_t bb : {b, b ? b - 1 : b}) {
      for (uint32_t i = 0; i < kOpenGymDirSlots; ++i)
        if (uint32_t id = t_.get_item(dir_, open_gym_dir_salt(bb, i))) dir_reads_.push_back(id);
      if (!b) break;
    }
}

void OpenGymSearch::add(const OpenGymListing& l, uint64_t now) {
  if (!verify_listing(c_, l, sim_, now)) {
    rejected_++;
    return;
  }
  // gymfix r120: one result per gym, the newest listing wins (from any source: a directory node or
  // an announcing peer may still hold the listing of the host's previous session, whose public
  // code is no longer answered).
  if (gyms_.insert(l.gym).second) {
    results_.push_back(l);
    return;
  }
  for (auto& r : results_)
    if (r.gym == l.gym && l.issued > r.issued) r = l;
}

bool OpenGymSearch::tick(uint64_t now) {
  if (!running_) return true;
  bool lookups_done = true;
  for (uint32_t id : lookups_) {
    std::vector<net::Addr> p;
    if (!t_.poll(id, p)) {
      lookups_done = false;
      continue;
    }
    for (auto& a : p) peers_.insert(a);
  }
  for (size_t i = 0; i < dir_reads_.size();) {  // gymfix r120: directory slots
    const uint32_t id = dir_reads_[i];
    bool have = false;
    net::BepItem it;
    const bool done = t_.poll_item(id, have, it);
    if (done) {
      dir_reads_.erase(dir_reads_.begin() + long(i));
    } else {
      ++i;
    }
    bool fresh = false;
    if (have && it.k == dir_) {
      auto sq = dir_seen_seq_.find(id);
      fresh = sq == dir_seen_seq_.end() || it.seq > sq->second;  // each item once (reads stay open)
      if (fresh) dir_seen_seq_[id] = it.seq;
    }
    if (done) dir_seen_seq_.erase(id);
    OpenGymListing l;
    if (!fresh || !decode_listing(Bytes(it.v.begin(), it.v.end()), l)) continue;
    const size_t before = rejected_;
    add(l, now);
    if (rejected_ == before && dir_gyms_.insert(l.gym).second) dir_found_++;
  }
  bool fetches_done = true;
  for (const net::Addr& a : peers_) {
    if (fetched_.count(a)) continue;
    Bytes b;
    bool failed = false;
    if (!t_.fetch_listing(a, b, failed)) {
      fetches_done = false;
      continue;
    }
    fetched_.insert(a);
    OpenGymListing l;
    if (failed || !decode_listing(b, l)) {
      rejected_++;
      continue;
    }
    add(l, now);
  }
  const bool dir_done = dir_reads_.empty();
  if ((lookups_done && fetches_done && dir_done) || now > started_ + 2 * gym::kMinute) running_ = false;
  // gymfix r120: gyms found and every lookup done: do not wait for fetches that may never answer.
  if (lookups_done && dir_done && !results_.empty()) running_ = false;
  return !running_;
}

}  // namespace venom::m5
