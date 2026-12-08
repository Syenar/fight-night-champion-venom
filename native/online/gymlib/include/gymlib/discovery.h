// Discovery items (5.8): contact items per epoch and slot, wrapped-secret
// items for rotation recovery, key-blinding mode selection.
#pragma once
#include "gymlib/env.h"
#include "gymlib/keys.h"

#include <array>
#include <vector>

namespace venom::gym {

enum class ContactKeyMode : uint8_t {
  Blinded = 0,         // Ed25519 public key blinding (derivation confirmed by test vector)
  ChainPublished = 1,  // fallback: per-epoch contact public key published in the chain
};

// Runs the public/private derivation test vector; false if unsupported or mismatched.
bool blinding_self_test(ICrypto& c);
ContactKeyMode select_contact_key_mode(ICrypto& c);

// Connection candidates (3.2): IPv4 or IPv6, by kind. At most 8 per value,
// all covered by the inner identity signature.
enum class CandidateKind : uint8_t { Lan = 0, Mapped = 1, Reflexive = 2 };
constexpr size_t kMaxCandidates = 8;
struct Candidate {
  CandidateKind kind = CandidateKind::Lan;
  uint8_t family = 4;            // 4 or 6
  std::array<uint8_t, 16> ip{};  // IPv4 in ip[0..3], the rest zero
  uint16_t port = 0;
  friend bool operator==(const Candidate& a, const Candidate& b) {
    return a.kind == b.kind && a.family == b.family && a.ip == b.ip && a.port == b.port;
  }
  friend bool operator!=(const Candidate& a, const Candidate& b) { return !(a == b); }
};
bool candidates_valid(const std::vector<Candidate>& v);
void enc_candidates(Writer& w, const std::vector<Candidate>& v);
bool dec_candidates(Reader& r, std::vector<Candidate>& v);  // strict: bounded and well-formed

struct ContactInfo {
  uint64_t epoch = 0;
  std::vector<Candidate> candidates;  // at most kMaxCandidates
  uint64_t latest_index = 0;
  Hash32 latest_hash;
  // Inner signature, owned by gymlib: the member's identity key signs the
  // contents, so a value is trusted even when the outer BEP 44 item was
  // verified by another layer.
  PubKey member;
  uint8_t slot = 0;
  Sig sig;
};
Hash32 contact_inner_message(const ICrypto& c, const ContactInfo& i);
bool sign_contact_info(const ICrypto& c, const KeyPair& identity, uint8_t slot, ContactInfo& i);
bool verify_contact_info(const ICrypto& c, const ContactInfo& i);

// Per-epoch contact keypair (fallback mode): derived from the installation's
// private seed and the epoch secret; its public key is published in the chain
// (EvType::ContactKey).
KeyPair epoch_contact_keypair(ICrypto& c, const Hash32& install_seed, const Hash32& epoch_secret, uint64_t epoch);
// Blinded mode: tweak = H("venom.gym.contact.blind.v1", epoch_secret || epoch);
// the member derives sk' = blind_secret(identity.sk, tweak), readers derive
// pk' = blind_public(member identity, tweak). No chain-published key needed.
Hash32 contact_blind_tweak(const ICrypto& c, const Hash32& epoch_secret, uint64_t epoch);
bool blinded_contact_keypair(ICrypto& c, const KeyPair& identity, const Hash32& epoch_secret, uint64_t epoch,
                             KeyPair& out);
bool blinded_contact_public(const ICrypto& c, const PubKey& member, const Hash32& epoch_secret, uint64_t epoch,
                            PubKey& out);
Hash32 contact_salt(const ICrypto& c, const Hash32& secret, const PubKey& member, uint64_t epoch, uint8_t slot);
Hash32 dht_sig_message(const ICrypto& c, const Hash32& salt, uint64_t seq, const Bytes& value);
bool verify_dht_item(const ICrypto& c, const DhtItem& it);

bool make_contact_item(ICrypto& c, const KeyPair& epoch_key, const Hash32& secret, const PubKey& member,
                       uint8_t slot, uint64_t seq, const ContactInfo& info, DhtItem& out);
bool read_contact_item(const ICrypto& c, const DhtItem& it, const Hash32& secret, ContactInfo& out);

struct WrappedSecret {
  uint64_t epoch = 0;
  Hash32 secret;
  std::vector<Candidate> writer_candidates;  // at most kMaxCandidates
  // Inner signature by the writer's identity key (host or backup).
  PubKey writer, member;
  Sig sig;
};
Hash32 wrapped_inner_message(const ICrypto& c, const WrappedSecret& w);
bool verify_wrapped_secret(const ICrypto& c, const WrappedSecret& w);
// Writer (host or backup installation) side. Signing key, lookup salt and
// encryption key all come from the X25519 shared secret of the two identities.
bool make_wrapped_item(ICrypto& c, const KeyPair& writer_identity, const PubKey& member_identity, uint64_t seq,
                       const WrappedSecret& ws, DhtItem& out);
// Member side: look up and open the item written for `member` by `writer`.
bool find_wrapped_item(ICrypto& c, IDht& dht, const KeyPair& member_identity, const PubKey& writer_identity,
                       WrappedSecret& out);

// Wrapped-item key material (signing key, lookup salt, encryption key) from
// the X25519 shared secret of two identities (either side can derive it).
bool wrapped_material(ICrypto& c, const KeyPair& my_identity, const PubKey& other_identity, KeyPair& item_key,
                      Hash32& salt, Hash32& enc_key);

// ---------------------------------------------------------------- discovery hook
// Lets a host-side networking layer (netlib) publish and read discovery items
// instead of an IDht. Every publication carries the signed item *and* the
// material needed to rebuild it with the layer's own BEP 44 signer. Only
// purpose-limited keys are exported (the per-epoch contact key, the per-pair
// wrapped-item key); identity and installation keys never leave the Node.
struct ContactPublication {
  PubKey identity;      // whose contact slot
  uint64_t epoch = 0;
  uint8_t slot = 0;
  Hash32 epoch_secret;  // discovery secret of the epoch (encrypts the value)
  KeyPair epoch_key;    // contact signing key for this epoch (published in the chain)
  Hash32 salt;
  ContactInfo info;     // plaintext value (address, latest index + hash)
  DhtItem item;         // the item as gymlib built and signed it
};
struct WrappedPublication {
  PubKey writer;        // host or backup identity
  PubKey member;        // recipient identity
  KeyPair item_key;     // per-pair signing key (from the X25519 shared secret)
  Hash32 salt;
  Hash32 enc_key;
  WrappedSecret value;  // plaintext value
  DhtItem item;
};
class IDiscoveryHook {
 public:
  virtual ~IDiscoveryHook() = default;
  virtual void publish_contact(const ContactPublication& p) noexcept = 0;
  virtual void publish_wrapped(const WrappedPublication& p) noexcept = 0;
  // Re-put another member's item unchanged (members keep the host's slot item alive).
  virtual void republish_item(const DhtItem& item) noexcept = 0;
  // Read path (write guard, contact discovery, rotation recovery).
  virtual bool lookup(const PubKey& key, const Hash32& salt, DhtItem& out) noexcept = 0;
};

// ---------------------------------------------------------------- verified-contents hook
// Variant for a host layer (netlib) that reads BEP 44 items signed by its own
// signer, which gymlib can't verify. The layer verifies the outer item itself
// and returns the decrypted contents with a statement of which key verified
// them and how. gymlib trusts that statement for the outer signature only:
// the statement must name the key and salt gymlib expects for the lookup, and
// gymlib still checks every inner signature it owns (the member's identity
// signature in a contact value, the writer's in a wrapped secret); entries
// referenced by a contact value are checked against gymlib's own signed chain.
enum class OuterScheme : uint8_t { None = 0, Bep44Ed25519 = 1 };
struct OuterProof {
  OuterScheme scheme = OuterScheme::None;
  PubKey verified_by;  // the BEP 44 public key the outer signature verified under
  Hash32 salt;         // the salt of the verified item
  uint64_t seq = 0;
};
struct ContactLookup {
  PubKey identity;
  uint64_t epoch = 0;
  uint8_t slot = 0;
  PubKey epoch_key;    // expected BEP 44 key (chain-published contact key)
  Hash32 salt;
  Hash32 epoch_secret; // to decrypt the value
};
struct WrappedLookup {
  PubKey writer, member;
  PubKey item_key;     // expected BEP 44 key (per-pair)
  Hash32 salt;
  Hash32 enc_key;
};
struct VerifiedContact {
  ContactInfo info;
  OuterProof proof;
};
struct VerifiedWrapped {
  WrappedSecret value;
  OuterProof proof;
};
class IVerifiedDiscoveryHook {
 public:
  virtual ~IVerifiedDiscoveryHook() = default;
  virtual void publish_contact(const ContactPublication& p) noexcept = 0;
  virtual void publish_wrapped(const WrappedPublication& p) noexcept = 0;
  // Keep another member's contact item alive (members keep the host's slot alive).
  virtual void keep_alive_contact(const ContactLookup& l) noexcept = 0;
  virtual bool lookup_contact(const ContactLookup& l, VerifiedContact& out) noexcept = 0;
  virtual bool lookup_wrapped(const WrappedLookup& l, VerifiedWrapped& out) noexcept = 0;
};
// Acceptance checks applied by gymlib to verified contents.
bool accept_verified_contact(const ICrypto& c, const ContactLookup& l, const VerifiedContact& v, ContactInfo& out);
bool accept_verified_wrapped(const ICrypto& c, const WrappedLookup& l, const VerifiedWrapped& v, WrappedSecret& out);

}  // namespace venom::gym
