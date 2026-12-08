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

void OpenGymHost::tick(uint64_t now) {
  if (!on_) return;
  const uint64_t b = now / kOpenGymBucketMs;
  if (b != bucket_ || now >= next_) {
    t_.announce(open_gym_infohash(c_, sim_, b));
    bucket_ = b;
    next_ = now + 15 * gym::kMinute;
    announces_++;
  }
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
    if (failed || !decode_listing(b, l) || !verify_listing(c_, l, sim_, now)) {
      rejected_++;
      continue;
    }
    if (gyms_.insert(l.gym).second) results_.push_back(l);
  }
  if ((lookups_done && fetches_done) || now > started_ + 2 * gym::kMinute) running_ = false;
  return !running_;
}

}  // namespace venom::m5
