// BitTorrent DHT client, BEP 43 read-only (5.8): every query carries ro=1;
// the node never stores or serves anything and answers no inbound query.
// KRPC over the multiplexed socket: find_node, get_peers / announce_peer
// (BEP 5, implied_port=1), BEP 44 mutable get / put, BEP 32 IPv6 nodes.
#pragma once
#include <map>
#include <vector>

#include "netlib/bencode.h"
#include "netlib/mux.h"
#include "netlib/sha1.h"

namespace venom::net {

struct DhtConfig {
  uint32_t alpha = 3;
  uint32_t k = 8;
  uint32_t query_timeout_ms = 2000;
  uint32_t lookup_timeout_ms = 30000;
  uint32_t store_timeout_ms = 3000;
  size_t max_candidates = 64;
  size_t max_routing = 512;
};

// BEP 44 mutable item with a byte-string value.
struct BepItem {
  PubKey k;
  std::string salt;
  int64_t seq = 0;
  std::string v;  // raw value bytes (bencoded as a string), <= 1000 bytes encoded
  Sig sig;
};
constexpr size_t kBep44MaxV = 1000;
// The buffer BEP 44 signs: "4:salt<n>:<salt>3:seqi<seq>e1:v<bencoded v>".
std::string bep44_sign_buffer(const std::string& salt, int64_t seq, const std::string& v);
Id20 bep44_target(const PubKey& k, const std::string& salt);
bool bep44_sign(const ICrypto& c, const SecretKey& sk, BepItem& item);
bool bep44_verify(const ICrypto& c, const BepItem& item);

struct DhtNodeInfo {
  Id20 id{};
  Addr addr;
};
// Compact node info: 26 bytes (v4) / 38 bytes (v6) per node.
bool parse_nodes(const std::string& s, bool v6, std::vector<DhtNodeInfo>& out);
std::string compact_nodes(const std::vector<DhtNodeInfo>& v);

struct LookupResult {
  std::vector<Addr> peers;
  bool have_item = false;
  BepItem item;
  uint32_t responded = 0;
  uint32_t store_sent = 0, store_acks = 0, store_errors = 0;
  bool timed_out = false;
};

struct DhtStats {
  uint64_t queries_sent = 0, responses = 0, errors = 0, timeouts = 0;
  uint64_t inbound_queries_dropped = 0;  // BEP 43: never answered
  uint64_t unmatched = 0, bad_items = 0;
  uint64_t items_stored = 0;  // always 0: read-only
};

class DhtClient {
 public:
  using LookupId = uint32_t;
  DhtClient(Mux& m, ICrypto& c, IRandom& rng, DhtConfig cfg = {});
  const Id20& node_id() const { return id_; }

  LookupId bootstrap();  // find_node(own id) via the bootstrap list
  LookupId get_peers(const Id20& info_hash);
  LookupId announce(const Id20& info_hash);  // get_peers, then announce_peer to the k closest
  LookupId get_item(const PubKey& k, const std::string& salt);
  LookupId put_item(const BepItem& item);    // get (tokens), then put to the k closest

  bool done(LookupId id) const;
  const LookupResult* result(LookupId id) const;
  void forget(LookupId id) { lookups_.erase(id); }

  bool on_datagram(const Datagram& d);
  void tick();
  size_t routing_size() const { return routing_.size(); }
  const DhtStats& stats() const { return st_; }

 private:
  enum class Kind : uint8_t { FindNode, GetPeers, Announce, Get, Put };
  enum class Phase : uint8_t { Search, Store, Done };
  struct Cand {
    Id20 id{};
    bool id_known = false;
    Addr addr;
    uint8_t st = 0;  // 0 new, 1 sent, 2 ok, 3 failed
    std::string token;
    uint64_t sent_at = 0;
  };
  struct Lookup {
    Kind kind = Kind::FindNode;
    Phase phase = Phase::Search;
    Id20 target{};
    std::string salt;  // Get / Put
    PubKey key;        // Get / Put
    BepItem put;       // Put
    std::vector<Cand> cands;
    uint64_t started = 0, store_started = 0;
    uint32_t store_pending = 0;
    LookupResult res;
  };
  struct Tx {
    LookupId lookup = 0;
    Addr addr;
    bool store = false;
    uint64_t sent = 0;
  };
  void seed(Lookup& l);
  void add_cand(Lookup& l, const DhtNodeInfo& n);
  void step(LookupId id, Lookup& l);
  void send_query(LookupId id, Lookup& l, Cand& c);
  void start_store(LookupId id, Lookup& l);
  void learn(const DhtNodeInfo& n);
  std::string next_t();
  BValue base_args() const;

  Mux& mux_;
  ICrypto& c_;
  IRandom& rng_;
  DhtConfig cfg_;
  Id20 id_{};
  uint16_t tx_counter_ = 0;
  LookupId next_lookup_ = 1;
  std::map<LookupId, Lookup> lookups_;
  std::map<std::string, Tx> tx_;
  std::map<Id20, Addr> routing_;
  DhtStats st_;
};

}  // namespace venom::net
