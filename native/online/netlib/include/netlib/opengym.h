// Open-gym listing exchange (M5 request N-M5-1). A tunnel purpose,
// Purpose::OpenGym, that carries only the listing request and response:
//
//   0x50 LIST_REQ   (no body)              searcher -> host
//   0x51 LIST_RESP  u32 len, listing bytes host -> searcher (len <= 1024)
//
// The listing itself is opaque here (the M5 library signs and verifies it).
// Limits (enforced by the tunnel, before delivery): only these two control
// types; a request is exactly 1 byte, a response at most 1 + 4 + 1024 bytes;
// at most 3 requests per session and a 4 msgs/s per-session budget (burst 4);
// no game, relay or bulk channel. The context is H(simulation identity), so
// current- and previous-bucket peers share it. A host accepts OpenGym
// sessions only while PolicyRegistry::set_open_gym(ctx) is on; a searcher
// only while it has an open search for ctx.
#pragma once
#include <map>
#include <set>

#include "netlib/stack.h"

namespace venom::net {

namespace ogmsg {
constexpr uint8_t ListReq = 0x50, ListResp = 0x51;
}
constexpr size_t kOpenGymMaxListing = 1024;
constexpr uint32_t kOpenGymMaxRequests = 3;

Hash32 open_gym_ctx(const ICrypto& c, const Hash32& sim_identity);
Bytes encode_list_resp(const Bytes& listing);
// Strict: type byte, length, exact size, length <= kOpenGymMaxListing.
bool parse_list_resp(const uint8_t* p, size_t n, Bytes& listing);

class OpenGymService {
 public:
  OpenGymService(NetStack& s, const Hash32& sim_identity);
  // Host side: answer listing requests while a listing is set.
  void set_listing(const Bytes& listing);
  void clear_listing();
  // Searcher side: fetch one peer's listing (an address from get_peers).
  // Returns false while pending; true when done (`listing` set, or `failed`).
  bool fetch(const Addr& peer, Bytes& listing, bool& failed);
  void on_events(const std::vector<TunnelEvent>& ev);
  void tick();
  uint32_t answered() const { return answered_; }
  uint32_t refused() const { return refused_; }

 private:
  struct Fetch {
    ConnId attempt = 0, conn = 0;
    bool done = false, failed = false;
    Bytes listing;
    uint64_t deadline = 0;
  };
  NetStack& s_;
  Hash32 ctx_;
  Bytes listing_;
  bool hosting_ = false;
  std::map<Addr, Fetch> fetches_;
  std::map<ConnId, uint32_t> served_;
  uint32_t answered_ = 0, refused_ = 0;
};

}  // namespace venom::net
