// Discovery items on the DHT (5.8) in real BEP 44 form: contact items in
// slots 0..3, wrapped-secret items, the slot manager and the 30-minute
// republisher. Key derivations follow the gym library (gymlib/discovery.h):
// the per-epoch contact key is the stated fallback (published in the chain)
// until Ed25519 key blinding is confirmed with the real backend.
#pragma once
#include <functional>
#include <map>

#include "netlib/candidate.h"
#include "netlib/dht.h"

namespace venom::net {

constexpr uint8_t kContactSlots = 4;
constexpr uint64_t kRepublishMs = 30ull * 60 * 1000;

struct ContactValue {
  uint64_t epoch = 0;
  PubKey install;  // the writing installation (slot-conflict detection)
  std::vector<Candidate> cands;
  uint64_t latest_index = 0;
  Hash32 latest_hash;  // host only
};
Bytes encode_contact_value(const ContactValue& v);
bool decode_contact_value(const Bytes& b, ContactValue& v);

// Contact item: signed by the per-epoch contact key, salt =
// H(secret, member, epoch, slot), value AEAD-sealed under a key from
// (secret, epoch). The BEP 44 value is nonce || sealed.
std::string contact_salt_str(const ICrypto& c, const Hash32& secret, const PubKey& member, uint64_t epoch,
                             uint8_t slot);
bool make_contact_item(const ICrypto& c, const KeyPair& epoch_key, const Hash32& secret, const PubKey& member,
                       uint8_t slot, int64_t seq, const ContactValue& v, BepItem& out);
// An empty value removes the item (written once with a higher seq, then no
// longer republished).
bool make_contact_tombstone(const ICrypto& c, const KeyPair& epoch_key, const Hash32& secret, const PubKey& member,
                            uint64_t epoch, uint8_t slot, int64_t seq, BepItem& out);
bool read_contact_item(const ICrypto& c, const BepItem& it, const Hash32& secret, uint64_t epoch, ContactValue& out);

// Wrapped-secret item (rotation recovery): signing key, lookup salt and
// encryption key all come from the X25519 shared secret of the writer's and
// the member's identities, so observers can't link items to the host.
struct WrappedValue {
  uint64_t epoch = 0;
  Hash32 secret;
  std::vector<Candidate> host_cands;
};
struct WrapKeys {
  KeyPair sign;
  std::string salt;
  Hash32 enc;
};
bool wrap_keys(ICrypto& c, const SecretKey& mine, const PubKey& theirs, WrapKeys& out);
bool make_wrapped_item(ICrypto& c, const KeyPair& writer_identity, const PubKey& member_identity, int64_t seq,
                       const WrappedValue& v, BepItem& out);
bool open_wrapped_item(ICrypto& c, const KeyPair& member_identity, const PubKey& writer_identity, const BepItem& it,
                       WrappedValue& out);

// Friend presence (FRIENDS_ONLY_DESIGN 6): one encrypted contact item per
// direction of a mutual friend pair, in the contact-item encoding above.
// Everything comes from the pair's X25519 shared secret (as wrap_keys), so
// only the two friends can find the item (BEP 44 key + salt) or read it:
//   pair secret = H("venom.net.friend.presence.v1", shared || writer identity)
//     (per writer, so the two directions are separate items with separate keys),
//   signing key = keypair(derive("venom.net.friend.presence.sign.v1", pair secret, epoch)),
//   salt / value key = contact_salt / contact key of (pair secret, writer, epoch, slot 0).
// The epoch is wall-clock hours, so keys and locations change every hour and
// items of different hours can't be linked by observers; readers try the
// current and the previous hour. Value = ContactValue: epoch, the writer's
// installation, candidates, and latest_index = the writer's publish time (ms);
// latest_hash is unused (zero). The item is signed by the per-epoch key, which
// only the pair can derive, so a read item comes from the friend.
constexpr uint64_t kFriendPresenceEpochMs = 3600ull * 1000;
inline uint64_t friend_presence_epoch(uint64_t now_ms) { return now_ms / kFriendPresenceEpochMs; }
struct FriendPresenceKeys {
  KeyPair sign;      // BEP 44 key of the item (sign.sk only meaningful for the writer)
  Hash32 secret;     // per-direction pair secret
  std::string salt;  // BEP 44 salt
};
// Keys of the item `writer` publishes for the pair {me, other} at `epoch`;
// `writer` must be me.pk (my own item) or `other` (the friend's item).
bool friend_presence_keys(ICrypto& c, const KeyPair& me, const PubKey& other, const PubKey& writer, uint64_t epoch,
                          FriendPresenceKeys& out);
// My item for `friend_pk` at v.epoch.
bool make_friend_presence_item(ICrypto& c, const KeyPair& me, const PubKey& friend_pk, int64_t seq,
                               const ContactValue& v, BepItem& out);
// Reads the friend's item for me at `epoch`: checks the key, salt and BEP 44
// signature, then opens and decodes the value. False for any other item.
bool read_friend_presence_item(ICrypto& c, const KeyPair& me, const PubKey& friend_pk, uint64_t epoch,
                               const BepItem& it, ContactValue& out);

// Slot claim (5.8): claimed once per installation, persisted, recorded in
// every device certificate. An installation that reads its own slot holding
// a foreign installation's candidates under a higher seq moves to a free
// slot; the host installation never moves on this basis.
class ContactSlots {
 public:
  ContactSlots(IStorage& st, std::string key = "ud/net/contact_slot") : st_(st), key_(std::move(key)) {}
  // Claims a slot not in `taken` (from the identity export), or reuses the
  // persisted one. False when all four are taken.
  bool claim(const std::vector<uint8_t>& taken, uint8_t& slot);
  bool current(uint8_t& slot) const;
  // Decides after reading back our own slot. Returns true if we moved.
  bool on_read_own_slot(const ContactValue& read, int64_t read_seq, int64_t my_last_seq, const PubKey& my_install,
                        bool is_host_install, const std::vector<uint8_t>& known_taken, uint8_t& new_slot);
  bool moved_since_cert() const { return moved_; }
  void cert_issued() { moved_ = false; }

 private:
  IStorage& st_;
  std::string key_;
  bool moved_ = false;
};

// Republishes items every 30 minutes with a fresh persisted seq.
class Republisher {
 public:
  using Builder = std::function<bool(int64_t seq, BepItem& out)>;
  Republisher(DhtClient& dht, SeqSource& seq, const IClock& clock) : dht_(dht), seq_(seq), clock_(clock) {}
  void set(const std::string& name, Builder b);  // published at once, then every 30 min
  // Overwrites once (e.g. with a tombstone) and stops republishing.
  void remove(const std::string& name, Builder tombstone);
  void tick();
  uint32_t puts() const { return puts_; }

 private:
  struct E {
    Builder b;
    uint64_t next = 0;
  };
  void publish(E& e);
  DhtClient& dht_;
  SeqSource& seq_;
  const IClock& clock_;
  std::map<std::string, E> items_;
  uint32_t puts_ = 0;
};

// Reads all four slots of a member and returns the union of candidates.
class ContactReader {
 public:
  ContactReader(DhtClient& dht, const ICrypto& c) : dht_(dht), c_(c) {}
  void start(const PubKey& epoch_key, const Hash32& secret, const PubKey& member, uint64_t epoch);
  bool done() const;
  std::vector<Candidate> candidates() const;
  uint32_t items_found() const;

 private:
  DhtClient& dht_;
  const ICrypto& c_;
  Hash32 secret_;
  uint64_t epoch_ = 0;
  DhtClient::LookupId ids_[kContactSlots] = {0, 0, 0, 0};
};

}  // namespace venom::net
