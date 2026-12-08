// Quick match (3.2): BEP 5 announce on H("venom-qm" || simulation identity
// || 10-minute bucket), querying the current and previous bucket; both
// sides punch and hello at once; the lower ephemeral key is the initiator
// and fight host; pairing is exclusive via accept/lock messages.
//
// Lock protocol (control 0x30..0x3F): only the lower-key side of a pair
// proposes (REQ). A free peer answers ACK and is reserved; the proposer then
// CONFIRMs and both are locked. A peer already reserved or locked REFUSEs.
// When locks cross (a peer with its own outstanding proposal receives one),
// the lower ephemeral key wins: the receiver abandons its own proposal
// (CANCEL) and accepts. Unpaired peers keep searching.
#pragma once
#include <map>
#include <set>

#include "netlib/stack.h"

namespace venom::net {

namespace qmmsg {
constexpr uint8_t Hello = 0x30, Req = 0x31, Ack = 0x32, Refuse = 0x33, Confirm = 0x34, Cancel = 0x35, Break = 0x36,
                  Confirmed = 0x37;
}

constexpr uint64_t kQmBucketMs = 10ull * 60 * 1000;
Id20 qm_infohash(const ICrypto& c, const Hash32& sim_identity, uint64_t bucket);
Hash32 qm_ctx(const ICrypto& c, const Hash32& sim_identity);

// Trusted-gym quick-match bucket (FRIENDS_ONLY_DESIGN 5): the same 10-minute
// buckets and simulation identity as the public bucket, keyed additionally by
// the trusted gym's genesis hash and domain-separated from the public bucket,
// so its announces never meet public quick match. Anyone who knows the gym's
// genesis (its public code) can derive it; members are confirmed afterwards
// by their membership proof.
Id20 trusted_gym_qm_infohash(const ICrypto& c, const Hash32& gym_genesis, const Hash32& sim_identity,
                             uint64_t bucket);
Hash32 trusted_gym_qm_ctx(const ICrypto& c, const Hash32& gym_genesis, const Hash32& sim_identity);

class QuickMatch {
 public:
  enum class State : uint8_t { Idle, Searching, Proposing, Tentative, Locked };
  QuickMatch(NetStack& s, const Hash32& sim_identity) : s_(s), sim_(sim_identity) {}
  // Searches a trusted gym's bucket instead of the public one (5); the context
  // is registered with PolicyRegistry::add_trusted_gym_qm.
  QuickMatch(NetStack& s, const Hash32& sim_identity, const Hash32& trusted_gym_genesis)
      : s_(s), sim_(sim_identity), gym_(trusted_gym_genesis), trusted_(true) {}
  bool trusted_gym() const { return trusted_; }
  const Hash32& ctx() const { return ctx_; }
  void start();
  void stop();
  void on_events(const std::vector<TunnelEvent>& ev);
  void tick();
  State state() const { return state_; }
  ConnId locked_conn() const { return state_ == State::Locked ? partner_ : 0; }
  bool is_host() const { return host_; }
  const Hash32& my_key() const { return key_; }
  uint32_t lock_breaks() const { return breaks_; }

 private:
  struct Peer {
    bool have_key = false;
    Hash32 key;
    uint64_t refused_until = 0;
    uint64_t hello_next = 0;
    int hello_sends = 0;
  };
  void send(ConnId c, uint8_t type);
  void become_searching();
  void lock(ConnId c);
  void on_msg(ConnId c, const Bytes& m);
  Id20 infohash(uint64_t bucket) const;
  void policy_add();
  void policy_remove();
  NetStack& s_;
  Hash32 sim_, ctx_, key_;
  Hash32 gym_;  // trusted-gym genesis (trusted_ only)
  bool trusted_ = false;
  State state_ = State::Idle;
  ConnId partner_ = 0;  // Proposing / Tentative / Locked
  uint64_t state_since_ = 0;
  bool host_ = false;
  std::map<ConnId, Peer> peers_;
  std::set<Addr> tried_;
  uint64_t announced_bucket_ = UINT64_MAX, next_poll_ = 0, next_announce_ = 0;
  uint32_t poll_cur_ = 0, poll_prev_ = 0, breaks_ = 0;
  bool confirmed_ = true;
  int confirm_sends_ = 0;
  uint64_t next_confirm_ = 0;
};

}  // namespace venom::net
