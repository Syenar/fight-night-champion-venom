// Gym node: one Venom installation's gym logic over injected clock, storage,
// transport and DHT. Holds evidence and the pending store, runs the write
// guard, hosts (when its installation is the term's), witnesses, issues
// automatic claims and confirms them. All decisions are delegated to the
// pure modules (fold, forkchoice, guard, policy).
#pragma once
#include <map>
#include <set>
#include <string>
#include <vector>

#include "gymlib/discovery.h"
#include "gymlib/env.h"
#include "gymlib/forkchoice.h"
#include "gymlib/guard.h"
#include "gymlib/keys.h"
#include "gymlib/policy.h"

namespace venom::gym {

struct NodeKeys {
  KeyPair identity;
  KeyPair install;
  Hash32 install_seed;  // private per-installation seed
  uint8_t slot = 0;
};

struct NodeConfig {
  bool auto_claim = true;
  bool auto_witness = true;
  bool host_duties = true;
  bool republish = true;
  uint64_t host_min_spacing_ms = 10 * kMinute;
};

struct NodeStats {
  uint64_t entries_written = 0;
  uint64_t claims = 0;
  uint64_t confirms = 0;
  uint64_t guard_confirms = 0;
  uint64_t guard_waits = 0;
  uint64_t restores = 0;
  uint64_t pushes_for_guard = 0;
  uint64_t witnesses = 0;
  uint64_t releases = 0;
  uint64_t release_cancels = 0;
  uint64_t rejected_items = 0;
  std::string last_guard_reason;
  bool slot_found_at_read = false;
  uint64_t slot_index_at_read = 0;
  uint64_t local_index_at_read = 0;
  uint64_t member_items_seen = 0;
};

enum MsgType : uint8_t {
  kMsgInventory = 1,
  kMsgGet = 2,
  kMsgPush = 3,
  kMsgGuardQuery = 4,
  kMsgCosign = 5,
  kMsgAccept = 6,
  kMsgSecret = 7,
  kMsgSnapshot = 8,
};

class Node {
 public:
  Node(ICrypto& c, IClock& clk, IStorage& st, ITransport& tr, IDht* dht, const NodeKeys& keys, NodeConfig cfg = {});

  // ---- lifecycle
  void launch(const Hash32& entropy);  // fresh per-launch device key; reload from storage
  void resume();                       // after sleep: the guard must confirm again
  void shutdown() { launched_ = false; }
  void set_config(const NodeConfig& c) { cfg_ = c; }
  // The Node's clock (wall clock or an injected TestClock).
  uint64_t now() const { return clock_->now_ms(); }
  // Test-clock injection: swap the clock (e.g. to a TestClock driven by a
  // test-only cvar). The clock must outlive the Node.
  void set_clock(IClock& clk) { clock_ = &clk; }
  void set_dht(IDht* dht) { dht_ = dht; }
  // Discovery hook (netlib): when set, all discovery item reads and writes go
  // through it instead of the IDht. nullptr detaches it.
  void set_discovery_hook(IDiscoveryHook* h) { hook_ = h; }
  // Verified-contents variant (netlib reads BEP 44 items with its own signer):
  // takes precedence over the IDht and the plain discovery hook.
  void set_verified_discovery_hook(IVerifiedDiscoveryHook* h) { vhook_ = h; }
  uint64_t rejected_discovery() const { return rejected_discovery_; }
  const NodeConfig& config() const { return cfg_; }
  bool launched() const { return launched_; }

  // ---- identity
  const PubKey& identity() const { return keys_.identity.pk; }
  const PubKey& install() const { return keys_.install.pk; }
  const InstallCert& install_cert() const { return install_cert_; }
  const DeviceCert& device_cert() const { return device_cert_; }
  const KeyPair& device_key() const { return device_; }

  // ---- gym
  Hash32 create_gym(uint8_t template_id, uint32_t nonce, const std::vector<PubKey>& backups = {});
  bool follow_gym(const Entry& genesis);
  bool adopt_refound(const Entry& genesis);  // switch to a re-founded gym
  const Hash32& gym() const { return gym_; }
  Invite make_invite(bool is_public, uint64_t life_ms);

  // ---- member events
  MemberEvent new_ordered(EvType t, const Bytes& payload);
  MemberEvent new_independent(EvType t, const Hash32& slot, uint32_t attempt, const Bytes& payload,
                              const Bytes& personal = {});
  void cosign(MemberEvent& e, uint64_t co_ts) const;  // as the cosigner
  bool submit(const MemberEvent& e);  // pending store + push to reachable peers

  // ---- transport
  bool handle_request(const PubKey& from_install, const Bytes& req, Bytes& resp);
  void sync_with(const PubKey& peer_install);
  void sync_all();
  void push_all(const std::vector<Bytes>& items);

  // ---- periodic duties
  void tick();

  // ---- queries
  const Resolution& resolution();
  const FoldState& official() { return resolution().state; }
  FoldState provisional();
  Hash32 official_hash();
  bool is_host();
  bool guard_confirmed() const { return guard_confirmed_; }
  const Evidence& evidence() const { return ev_; }
  const PendingStore& pending() const { return pending_; }
  std::vector<MemberEvent> reinclusion_candidates();
  NodeStats stats;

  // ---- hosting actions
  bool release_allowed(const PubKey& to_install, bool rotation);
  bool start_release(const PubKey& to_install, bool rotation);
  bool claim(TermKind kind, bool equivocation = false);  // used by automatic and manual (creator) claims
  Hash32 rotate_epoch();                                  // host: new discovery secret epoch
  bool write_ruling(const RulingD& r);
  bool write_host_decisions(const std::vector<Decision>& ds);
  bool debug_equivocate();  // test hook: sign two different entries at one index

  // ---- newcomer bootstrap from a checkpoint (5.2 State)
  // Asks a peer for the snapshot at its previous checkpoint plus every entry
  // from there on; verifies it against the signed checkpoint hash and folds
  // onward (the latest checkpoint's hash is rechecked by the fold).
  bool bootstrap_from(const PubKey& peer_install);
  bool bootstrapped() const { return has_base_; }
  size_t folded_entries() { return resolution().path.size(); }
  // Test hook: tamper with the snapshot before verification.
  void set_snapshot_tamper(bool t) { tamper_snapshot_ = t; }

  // ---- discovery
  // Own connection candidates (published in the contact value; first 8 kept).
  void set_candidates(const std::vector<Candidate>& c) {
    candidates_.assign(c.begin(), c.begin() + std::min<size_t>(c.size(), kMaxCandidates));
  }
  const std::vector<Candidate>& candidates() const { return candidates_; }
  bool has_epoch_secret(uint64_t epoch) const { return secrets_.count(epoch) > 0; }
  uint64_t latest_secret_epoch() const { return secrets_.empty() ? 0 : secrets_.rbegin()->first; }
  void republish(IDht& dht);
  void publish_own_contact(IDht& dht);
  std::vector<std::pair<PubKey, std::vector<Candidate>>> discover(IDht& dht);          // contact items
  std::vector<std::pair<PubKey, std::vector<Candidate>>> recover_via_wrapped(IDht& dht);  // rotation recovery
  // Same, through the active path (discovery hook, else the IDht).
  std::vector<std::pair<PubKey, std::vector<Candidate>>> discover();
  std::vector<std::pair<PubKey, std::vector<Candidate>>> recover_via_wrapped();
  void learn_secret(uint64_t epoch, const Hash32& secret);

  // ---- persistence keys (exposed for the simulator's restore cases)
  std::string index_copy_key() ;

 private:
  void persist_item(const std::string& prefix, const Hash32& id, const Bytes& b);
  bool ingest_item(const Bytes& item, bool persist = true);
  bool ingest_entry(const Entry& e, bool persist);
  bool ingest_witness(const Witness& w, bool persist);
  bool ingest_event(const MemberEvent& e, bool persist);
  std::vector<Hash32> inventory() const;
  bool item_bytes(const Hash32& h, Bytes& out) const;
  Hash32 write_entry(Entry e);
  void after_write(const Entry& e, const Hash32& h);
  void host_duties();
  void run_guard();
  void witness_duties();
  void redaction_duties();
  void claim_duties();
  void recipient_duties();
  void member_duties();
  uint64_t next_issue_counter();
  bool load_latest(uint64_t& idx, Hash32& h) const;
  void store_latest(uint64_t idx, const Hash32& h);
  Hash32 epoch_secret(uint64_t epoch) const;
  Hash32 contact_id_seed() const;

  ICrypto* c_;
  IClock* clock_;
  IStorage* store_;
  ITransport* tr_;
  IDht* dht_;
  IDiscoveryHook* hook_ = nullptr;
  IVerifiedDiscoveryHook* vhook_ = nullptr;
  uint64_t rejected_discovery_ = 0;
  bool discovery_on() { return vhook_ || active_dht(); }
  bool read_contact(const PubKey& who, const PubKey& epoch_key, uint64_t epoch, uint8_t slot, const Hash32& sec,
                    ContactInfo& out);
  bool read_wrapped(const PubKey& writer, WrappedSecret& out);
  void republish_impl(IDht* dht);
  bool blinded() { return official().contact_mode == uint8_t(ContactKeyMode::Blinded); }
  bool my_contact_key(uint64_t epoch, const Hash32& sec, KeyPair& out);
  bool contact_pub(const FoldState& st, const PubKey& member, uint64_t epoch, const Hash32& sec, PubKey& out);
  void publish_own_contact_impl(IDht* dht);
  // Routes IDht calls to the discovery hook, attaching the publication material.
  struct HookAdapter final : IDht {
    Node* n = nullptr;
    bool put(const DhtItem& item) noexcept override;
    bool get(const PubKey& key, const Hash32& salt, DhtItem& out) noexcept override;
  };
  HookAdapter adapter_;
  int pending_kind_ = 0;  // 1 contact, 2 wrapped (material for the next put)
  ContactPublication pending_contact_;
  WrappedPublication pending_wrapped_;
  IDht* active_dht() {
    adapter_.n = this;
    return hook_ ? static_cast<IDht*>(&adapter_) : dht_;
  }
  NodeKeys keys_;
  NodeConfig cfg_;
  bool launched_ = false;
  InstallCert install_cert_;
  KeyPair device_;
  DeviceCert device_cert_;
  uint64_t seq_ = 0;
  Hash32 gym_;
  Evidence ev_;
  PendingStore pending_;
  std::map<Hash32, MemberEvent> known_events_;  // pending event bodies by id (for inventory)
  Resolution res_;
  uint64_t res_version_ = ~0ull;
  size_t res_entries_ = 0;
  uint64_t res_gen_ = 0;
  uint64_t pending_version_ = 0;
  bool has_base_ = false;
  ChainBase base_;
  bool tamper_snapshot_ = false;
  bool guard_confirmed_ = false;
  bool guard_read_ = false;  // own slot item read since launch/resume
  bool slot_read_done_ = false;
  bool slot_found_ = false;
  uint64_t slot_index_ = 0;
  Hash32 slot_hash_;
  uint64_t last_write_ts_ = 0;
  uint64_t last_tick_ts_ = 0;
  uint64_t last_republish_ = 0;
  std::map<MissingSeq, uint64_t> missing_online_;
  std::set<Hash32> witnessed_;
  std::set<Hash32> redactions_done_;
  std::set<Hash32> redaction_scanned_;
  Hash32 my_claim_;
  uint64_t eq_first_seen_ = 0;
  std::map<uint64_t, Hash32> secrets_;
  std::set<uint64_t> contact_key_sent_;
  std::set<uint32_t> backup_commit_sent_;
  std::vector<Candidate> candidates_;
  uint64_t dht_seq_ = 0;
  std::vector<MemberEvent> reincl_cache_;
  uint64_t reincl_version_ = ~0ull;
};

}  // namespace venom::gym
