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

class IOpenGymTransport {
 public:
  virtual ~IOpenGymTransport() = default;
  virtual void announce(const net::Id20& ih) noexcept = 0;
  // Starts a get_peers lookup; poll() returns true once it finished (peers filled).
  virtual uint32_t get_peers(const net::Id20& ih) noexcept = 0;
  virtual bool poll(uint32_t lookup, std::vector<net::Addr>& peers) noexcept = 0;
  // Asks one peer for its listing (N-M5-1); returns false while pending, true when answered.
  virtual bool fetch_listing(const net::Addr& peer, Bytes& listing, bool& failed) noexcept = 0;
};

// Host side: announce while opted in (re-announce every 15 minutes and on each new bucket).
class OpenGymHost {
 public:
  OpenGymHost(const ICrypto& c, IOpenGymTransport& t) : c_(c), t_(t) {}
  void set_listing(const OpenGymListing& l) { listing_ = encode_listing(l); sim_ = l.sim_identity; on_ = true; }
  void stop() { on_ = false; }
  bool active() const { return on_; }
  void tick(uint64_t now);
  // The listing answer (what the OpenGym purpose would carry).
  const Bytes& answer() const { return listing_; }
  uint32_t announces() const { return announces_; }

 private:
  const ICrypto& c_;
  IOpenGymTransport& t_;
  Bytes listing_;
  Hash32 sim_;
  bool on_ = false;
  uint64_t bucket_ = ~0ull, next_ = 0;
  uint32_t announces_ = 0;
};

// Searcher side: one search, current and previous bucket.
class OpenGymSearch {
 public:
  OpenGymSearch(const ICrypto& c, IOpenGymTransport& t, const Hash32& sim) : c_(c), t_(t), sim_(sim) {}
  void start(uint64_t now);
  // Returns true once finished (all lookups done and all fetches answered or failed).
  bool tick(uint64_t now);
  const std::vector<OpenGymListing>& results() const { return results_; }
  uint32_t rejected() const { return rejected_; }

 private:
  const ICrypto& c_;
  IOpenGymTransport& t_;
  Hash32 sim_;
  std::vector<uint32_t> lookups_;
  std::set<net::Addr> peers_, fetched_;
  std::set<Hash32> gyms_;
  std::vector<OpenGymListing> results_;
  uint32_t rejected_ = 0;
  uint64_t started_ = 0;
  bool running_ = false;
};

}  // namespace venom::m5
