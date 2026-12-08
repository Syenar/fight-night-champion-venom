#include "netlib/contact.h"

#include <algorithm>

#include "gymlib/discovery.h"

namespace venom::net {

Bytes encode_contact_value(const ContactValue& v) {
  Writer w;
  w.u64(v.epoch);
  w.h(v.install);
  encode_candidates(w, v.cands);
  w.u64(v.latest_index);
  w.h(v.latest_hash);
  return w.take();
}

bool decode_contact_value(const Bytes& b, ContactValue& v) {
  Reader r(b);
  v.epoch = r.u64();
  v.install = r.h();
  if (!decode_candidates(r, v.cands)) return false;
  v.latest_index = r.u64();
  v.latest_hash = r.h();
  return r.finish();
}

std::string contact_salt_str(const ICrypto& c, const Hash32& secret, const PubKey& member, uint64_t epoch,
                             uint8_t slot) {
  Hash32 s = gym::contact_salt(c, secret, member, epoch, slot);
  return std::string(reinterpret_cast<const char*>(s.b.data()), 32);
}

static Hash32 contact_key(const ICrypto& c, const Hash32& secret, uint64_t epoch) {
  Writer w;
  w.h(secret);
  w.u64(epoch);
  return gym::hash_tagged(c, "venom.net.contact.enc.v1", w.data());
}

static Hash32 item_nonce(const ICrypto& c, const std::string& salt, int64_t seq) {
  Writer w;
  w.str(salt);
  w.i64(seq);
  return gym::hash_tagged(c, "venom.net.item.nonce.v1", w.data());
}

static bool seal_value(const ICrypto& c, const Hash32& key, const std::string& salt, int64_t seq, const Bytes& pt,
                       std::string& v) {
  Hash32 nonce = item_nonce(c, salt, seq);
  Bytes sealed;
  if (!c.aead_seal(key, nonce, pt, sealed)) return false;
  v.assign(reinterpret_cast<const char*>(nonce.b.data()), 32);
  v.append(reinterpret_cast<const char*>(sealed.data()), sealed.size());
  return bencode(BValue::str(v)).size() <= kBep44MaxV;
}

static bool open_value(const ICrypto& c, const Hash32& key, const std::string& v, Bytes& pt) {
  if (v.size() < 32) return false;
  Hash32 nonce;
  std::copy(v.begin(), v.begin() + 32, nonce.b.begin());
  Bytes sealed(v.begin() + 32, v.end());
  return c.aead_open(key, nonce, sealed, pt);
}

bool make_contact_item(const ICrypto& c, const KeyPair& epoch_key, const Hash32& secret, const PubKey& member,
                       uint8_t slot, int64_t seq, const ContactValue& v, BepItem& out) {
  if (slot >= kContactSlots) return false;
  out = BepItem();
  out.k = epoch_key.pk;
  out.salt = contact_salt_str(c, secret, member, v.epoch, slot);
  out.seq = seq;
  if (!seal_value(c, contact_key(c, secret, v.epoch), out.salt, seq, encode_contact_value(v), out.v)) return false;
  return bep44_sign(c, epoch_key.sk, out);
}

bool make_contact_tombstone(const ICrypto& c, const KeyPair& epoch_key, const Hash32& secret, const PubKey& member,
                            uint64_t epoch, uint8_t slot, int64_t seq, BepItem& out) {
  out = BepItem();
  out.k = epoch_key.pk;
  out.salt = contact_salt_str(c, secret, member, epoch, slot);
  out.seq = seq;
  out.v.clear();
  return bep44_sign(c, epoch_key.sk, out);
}

bool read_contact_item(const ICrypto& c, const BepItem& it, const Hash32& secret, uint64_t epoch, ContactValue& out) {
  if (it.v.empty()) return false;  // removed
  Bytes pt;
  if (!open_value(c, contact_key(c, secret, epoch), it.v, pt)) return false;
  return decode_contact_value(pt, out) && out.epoch == epoch;
}

bool wrap_keys(ICrypto& c, const SecretKey& mine, const PubKey& theirs, WrapKeys& out) {
  Hash32 shared;
  if (!c.dh(mine, theirs, shared)) return false;
  out.sign = gym::make_keypair(c, gym::derive(c, "venom.net.wrap.sign.v1", shared));
  Hash32 salt = gym::derive(c, "venom.net.wrap.salt.v1", shared);
  out.salt.assign(reinterpret_cast<const char*>(salt.b.data()), 32);
  out.enc = gym::derive(c, "venom.net.wrap.enc.v1", shared);
  return true;
}

static Bytes encode_wrapped(const WrappedValue& v) {
  Writer w;
  w.u64(v.epoch);
  w.h(v.secret);
  encode_candidates(w, v.host_cands);
  return w.take();
}

bool make_wrapped_item(ICrypto& c, const KeyPair& writer, const PubKey& member, int64_t seq, const WrappedValue& v,
                       BepItem& out) {
  WrapKeys k;
  if (!wrap_keys(c, writer.sk, member, k)) return false;
  out = BepItem();
  out.k = k.sign.pk;
  out.salt = k.salt;
  out.seq = seq;
  if (!seal_value(c, k.enc, out.salt, seq, encode_wrapped(v), out.v)) return false;
  return bep44_sign(c, k.sign.sk, out);
}

bool open_wrapped_item(ICrypto& c, const KeyPair& member, const PubKey& writer, const BepItem& it, WrappedValue& out) {
  WrapKeys k;
  if (!wrap_keys(c, member.sk, writer, k)) return false;
  if (it.k != k.sign.pk || it.salt != k.salt) return false;
  Bytes pt;
  if (!open_value(c, k.enc, it.v, pt)) return false;
  Reader r(pt);
  out.epoch = r.u64();
  out.secret = r.h();
  if (!decode_candidates(r, out.host_cands)) return false;
  return r.finish();
}

bool friend_presence_keys(ICrypto& c, const KeyPair& me, const PubKey& other, const PubKey& writer, uint64_t epoch,
                          FriendPresenceKeys& out) {
  if (writer != me.pk && writer != other) return false;
  Hash32 shared;
  if (!c.dh(me.sk, other, shared)) return false;  // the same X25519 pair secret as wrap_keys
  Writer w;
  w.h(shared);
  w.h(writer);
  out.secret = gym::hash_tagged(c, "venom.net.friend.presence.v1", w.data());
  out.sign = gym::make_keypair(c, gym::derive(c, "venom.net.friend.presence.sign.v1", out.secret, epoch));
  out.salt = contact_salt_str(c, out.secret, writer, epoch, 0);
  return true;
}

bool make_friend_presence_item(ICrypto& c, const KeyPair& me, const PubKey& friend_pk, int64_t seq,
                               const ContactValue& v, BepItem& out) {
  FriendPresenceKeys k;
  if (!friend_presence_keys(c, me, friend_pk, me.pk, v.epoch, k)) return false;
  return make_contact_item(c, k.sign, k.secret, me.pk, 0, seq, v, out);
}

bool read_friend_presence_item(ICrypto& c, const KeyPair& me, const PubKey& friend_pk, uint64_t epoch,
                               const BepItem& it, ContactValue& out) {
  FriendPresenceKeys k;
  if (!friend_presence_keys(c, me, friend_pk, friend_pk, epoch, k)) return false;
  if (it.k != k.sign.pk || it.salt != k.salt || !bep44_verify(c, it)) return false;
  return read_contact_item(c, it, k.secret, epoch, out);
}

bool ContactSlots::current(uint8_t& slot) const {
  Bytes b;
  if (!st_.get(key_, b) || b.size() != 1 || b[0] >= kContactSlots) return false;
  slot = b[0];
  return true;
}

bool ContactSlots::claim(const std::vector<uint8_t>& taken, uint8_t& slot) {
  if (current(slot)) return true;  // a relaunch reuses the persisted slot
  for (uint8_t s = 0; s < kContactSlots; ++s) {
    if (std::find(taken.begin(), taken.end(), s) != taken.end()) continue;
    if (!st_.put(key_, Bytes{s})) return false;
    st_.fsync();
    slot = s;
    return true;
  }
  return false;
}

bool ContactSlots::on_read_own_slot(const ContactValue& read, int64_t read_seq, int64_t my_last_seq,
                                    const PubKey& my_install, bool is_host_install,
                                    const std::vector<uint8_t>& known_taken, uint8_t& new_slot) {
  uint8_t cur;
  if (!current(cur)) return false;
  if (read.install == my_install || read_seq <= my_last_seq) return false;
  if (is_host_install) return false;  // host: restore evidence, never a slot move
  for (uint8_t s = 0; s < kContactSlots; ++s) {
    if (s == cur || std::find(known_taken.begin(), known_taken.end(), s) != known_taken.end()) continue;
    if (!st_.put(key_, Bytes{s})) return false;
    st_.fsync();
    new_slot = s;
    moved_ = true;
    return true;
  }
  return false;
}

void Republisher::publish(E& e) {
  uint64_t s;
  if (!seq_.next(s)) return;
  BepItem it;
  if (!e.b(int64_t(s), it)) return;
  dht_.put_item(it);
  puts_++;
  e.next = clock_.now_ms() + kRepublishMs;
}

void Republisher::set(const std::string& name, Builder b) {
  E& e = items_[name];
  e.b = std::move(b);
  publish(e);
}

void Republisher::remove(const std::string& name, Builder tombstone) {
  items_.erase(name);
  E e;
  e.b = std::move(tombstone);
  publish(e);
}

void Republisher::tick() {
  uint64_t now = clock_.now_ms();
  for (auto& kv : items_)
    if (now >= kv.second.next) publish(kv.second);
}

void ContactReader::start(const PubKey& epoch_key, const Hash32& secret, const PubKey& member, uint64_t epoch) {
  secret_ = secret;
  epoch_ = epoch;
  for (uint8_t s = 0; s < kContactSlots; ++s)
    ids_[s] = dht_.get_item(epoch_key, contact_salt_str(c_, secret, member, epoch, s));
}

bool ContactReader::done() const {
  for (auto id : ids_)
    if (id && !dht_.done(id)) return false;
  return true;
}

uint32_t ContactReader::items_found() const {
  uint32_t n = 0;
  for (auto id : ids_) {
    const LookupResult* r = id ? dht_.result(id) : nullptr;
    ContactValue v;
    if (r && r->have_item && read_contact_item(c_, r->item, secret_, epoch_, v)) ++n;
  }
  return n;
}

std::vector<Candidate> ContactReader::candidates() const {
  std::vector<Candidate> out;
  for (auto id : ids_) {
    const LookupResult* r = id ? dht_.result(id) : nullptr;
    ContactValue v;
    if (!r || !r->have_item || !read_contact_item(c_, r->item, secret_, epoch_, v)) continue;
    for (const Candidate& c : v.cands)
      if (std::find(out.begin(), out.end(), c) == out.end()) out.push_back(c);
  }
  return out;
}

}  // namespace venom::net
