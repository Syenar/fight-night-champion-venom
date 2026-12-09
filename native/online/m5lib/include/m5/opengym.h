// Venom Online M5: open-gym discovery (design v22, 5.8 "Open-gym listing (opt-in): a BEP 5
// announce on H("venom-gym" || simulation identity || time bucket), public by design").
//
// The host of a gym that opted in announces its address on the bucket's info-hash and keeps a
// signed listing (gym name, member count, template, a public gym invite code) ready. A searcher
// (the game's gym search screen: Clubs findClubsAsync, results through FindClubsAsyncNotification)
// asks the DHT for peers on the current and previous bucket, fetches each peer's listing, verifies
// it and shows the gyms. Joining uses the listing's public code through the normal invite flow
// (six-word confirmation, PAKE, petition gate).
//
// The listing fetch rides a tunnel purpose that only carries the listing exchange; netlib has no
// such purpose yet (request N-M5-1). The transport is therefore an interface here.
#pragma once
#include <map>
#include <set>
#include <string>
#include <vector>

#include "m5/replay.h"
#include "netlib/addr.h"
#include "netlib/dht.h"
#include "netlib/sha1.h"

namespace venom::m5 {

constexpr uint64_t kOpenGymBucketMs = 60ull * 60 * 1000;  // listings live longer than quick-match buckets
constexpr size_t kMaxListingBytes = 1024;

net::Id20 open_gym_infohash(const ICrypto& c, const Hash32& sim_identity, uint64_t bucket);

struct OpenGymListing {
  Hash32 gym;
  Hash32 sim_identity;
  std::string name;         // <= 32 printable
  uint16_t members = 0;
  uint8_t template_id = 0;
  uint8_t auto_accept = 0;  // informational; the petition gate still applies
  std::string public_code;  // netlib public gym invite code (16 characters)
  uint64_t issued = 0, expires = 0;
  gym::DeviceCert cert;     // the host's device certificate (identity = host)
  Sig sig;
};
Bytes encode_listing(const OpenGymListing& l);
bool decode_listing(const Bytes& b, OpenGymListing& l);
void sign_listing(const ICrypto& c, const KeyPair& device, OpenGymListing& l);
// Structure, signature, sim identity, expiry and code shape.
bool verify_listing(const ICrypto& c, const OpenGymListing& l, const Hash32& sim_identity, uint64_t now);

// gymfix r120: the open-gym directory. A listing found only by its announce has to be fetched from
// the host over a tunnel; a host behind a home router (nearly all of them) drops that unsolicited
// session, so internet searches failed unless the host's router let it in. The host now also stores
// its signed listing in the DHT itself (BEP 44 mutable items): kOpenGymDirSlots slots per bucket
// under one well-known key derived from the simulation identity. Anyone can write a slot (the key is
// public); a listing is trusted only through its own host signature (verify_listing), so a stranger
// can at worst fill or overwrite a slot for one bucket. A host takes the first slot (from
// H(gym) mod kOpenGymDirSlots) that is empty, already its own, or holds no valid unexpired listing of
// another gym. The searcher reads every slot of the current and previous bucket, and needs no
// connection to the host to show the gym.
constexpr uint32_t kOpenGymDirSlots = 8;
constexpr uint64_t kOpenGymDirRecheckMs = 10ull * 60 * 1000;
gym::KeyPair open_gym_dir_key(ICrypto& c, const Hash32& sim_identity);
std::string open_gym_dir_salt(uint64_t bucket, uint32_t slot);

class IOpenGymTransport {
 public:
  virtual ~IOpenGymTransport() = default;
  virtual void announce(const net::Id20& ih) noexcept = 0;
  // Starts a get_peers lookup; poll() returns true once it finished (peers filled).
  virtual uint32_t get_peers(const net::Id20& ih) noexcept = 0;
  virtual bool poll(uint32_t lookup, std::vector<net::Addr>& peers) noexcept = 0;
  // Asks one peer for its listing (N-M5-1); returns false while pending, true when answered.
  virtual bool fetch_listing(const net::Addr& peer, Bytes& listing, bool& failed) noexcept = 0;
  // gymfix r120: BEP 44 items for the directory (0 = not supported: no directory).
  virtual uint32_t get_item(const PubKey& k, const std::string& salt) noexcept { return 0; }
  virtual uint32_t put_item(const net::BepItem& item) noexcept { return 0; }
  // True once the lookup finished. `have` / `item` = the newest verified item found so far, also
  // while the lookup still runs: the real DHT's get lookups take ~30 s, the first node holding the
  // item usually answers in a few seconds, and a node may still hold an older item (a host that
  // restarted has a new public code), so the search shows the first item at once and keeps the
  // read open for a newer one.
  virtual bool poll_item(uint32_t id, bool& have, net::BepItem& item) noexcept {
    have = false;
    return true;
  }
};

// Host side: announce while opted in (re-announce every 15 minutes and on each new bucket).
class OpenGymHost {
 public:
  OpenGymHost(const ICrypto& c, IOpenGymTransport& t) : c_(c), t_(t) {}
  void set_listing(const OpenGymListing& l) {
    listing_ = encode_listing(l);
    sim_ = l.sim_identity;
    gym_ = l.gym;
    seq_ = int64_t(l.issued / 1000);
    on_ = true;
    dir_next_ = 0;  // gymfix r120: a new listing goes into the directory at once
  }
  // gymfix r120: also keep the listing in the directory (open_gym_dir_key of the same sim identity).
  void set_directory(const gym::KeyPair& dir) {
    dir_ = dir;
    dir_on_ = true;
    dir_next_ = 0;
  }
  void stop();  // gymfix r120: also clears the directory slot
  bool active() const { return on_; }
  void tick(uint64_t now);
  // The listing answer (what the OpenGym purpose would carry).
  const Bytes& answer() const { return listing_; }
  uint32_t announces() const { return announces_; }
  // gymfix r120 diagnostics: the directory slot holding the listing (-1 none yet), puts sent, slots
  // found taken by other gyms.
  int dir_slot() const { return dir_slot_; }
  uint32_t dir_puts() const { return dir_puts_; }
  uint32_t dir_taken() const { return dir_taken_; }

 private:
  void dir_tick(uint64_t now);
  const ICrypto& c_;
  IOpenGymTransport& t_;
  Bytes listing_;
  Hash32 sim_, gym_;
  int64_t seq_ = 0;
  bool on_ = false;
  uint64_t bucket_ = ~0ull, next_ = 0;
  uint32_t announces_ = 0, announces_bucket_ = 0;
  // gymfix r120: directory
  gym::KeyPair dir_;
  bool dir_on_ = false;
  uint64_t dir_next_ = 0, dir_bucket_ = ~0ull;
  uint32_t dir_probe_ = 0, dir_try_ = 0, dir_get_ = 0, dir_put_ = 0;
  int dir_slot_ = -1;
  uint32_t dir_puts_ = 0, dir_taken_ = 0;
};

// Searcher side: one search, current and previous bucket.
class OpenGymSearch {
 public:
  OpenGymSearch(const ICrypto& c, IOpenGymTransport& t, const Hash32& sim) : c_(c), t_(t), sim_(sim) {}
  // gymfix r120: also read the directory (the public key of open_gym_dir_key).
  void set_directory(const PubKey& dir) {
    dir_ = dir;
    dir_on_ = true;
  }
  void start(uint64_t now);
  // Returns true once finished (all lookups done and all fetches answered or failed). gymfix r120:
  // also once the directory reads and the announce lookups are done and a gym was found (fetches
  // still pending are then dropped: mostly addresses that never answer).
  bool tick(uint64_t now);
  // Verified listings so far (usable before the search finishes).
  const std::vector<OpenGymListing>& results() const { return results_; }
  uint32_t rejected() const { return rejected_; }
  uint32_t dir_found() const { return dir_found_; }
  bool dir_done() const { return dir_reads_.empty(); }

 private:
  void add(const OpenGymListing& l, uint64_t now);
  const ICrypto& c_;
  IOpenGymTransport& t_;
  Hash32 sim_;
  PubKey dir_;
  bool dir_on_ = false;
  std::vector<uint32_t> dir_reads_;
  uint32_t dir_found_ = 0;
  std::vector<uint32_t> lookups_;
  std::set<net::Addr> peers_, fetched_;
  std::set<Hash32> gyms_;
  std::set<Hash32> dir_gyms_;                // gymfix r120: gyms found in the directory
  std::map<uint32_t, int64_t> dir_seen_seq_;  // gymfix r120: newest item seq handled per open read
  std::vector<OpenGymListing> results_;
  uint32_t rejected_ = 0;
  uint64_t started_ = 0;
  bool running_ = false;
};

}  // namespace venom::m5
