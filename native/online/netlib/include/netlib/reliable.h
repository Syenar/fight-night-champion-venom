// Reliable, fragmented message transfer over one tunnel channel (M4 finding
// N2): handshake-time payloads (invite proof with a gym membership proof,
// the join event) and bulk gym sync exceed one frame.
//
// Wire (inside a channel payload; the two type bytes are chosen per use):
//   FRAG  [frag_type] u32 msg_id, u16 index, u16 count, u32 total_len, data
//   ACK   [ack_type]  u32 msg_id, u16 count, bitmap (ceil(count / 8) bytes)
// Every fragment except the last carries exactly `frag_payload` bytes. The
// receiver acknowledges every 8 fragments, on completion and on duplicates;
// the sender resends unacknowledged fragments every `retransmit_ms` (paced by
// the tunnel's own rate limit: a refused send is retried later), up to
// `max_rounds` rounds. A completed message is delivered once; duplicates are
// re-acknowledged, not redelivered.
#pragma once
#include <map>
#include <set>
#include <vector>

#include "netlib/tunnel.h"

namespace venom::net {

struct ReliableConfig {
  Channel channel = Channel::Control;
  uint8_t frag_type = 0;
  uint8_t ack_type = 0;
  size_t frag_payload = 900;
  size_t max_message = 256 * 1024;
  uint32_t retransmit_ms = 400;
  uint32_t max_rounds = 30;
  size_t max_inflight_per_conn = 4;   // messages being sent per connection
  size_t max_assembling_per_conn = 4; // partial messages held per connection
};

struct ReliableStats {
  uint64_t sent_msgs = 0, delivered_msgs = 0, failed_msgs = 0;
  uint64_t frags_sent = 0, frags_resent = 0, frags_rx = 0, dup_frags = 0, bad_frags = 0, acks_rx = 0;
};

// Parses one FRAG body (after the type byte). Exposed for fuzzing.
struct FragHeader {
  uint32_t msg_id = 0;
  uint16_t index = 0, count = 0;
  uint32_t total = 0;
  const uint8_t* data = nullptr;
  size_t len = 0;
};
bool parse_frag(const uint8_t* p, size_t n, size_t frag_payload, size_t max_message, FragHeader& out);

class ReliableTransfer {
 public:
  ReliableTransfer(Tunnel& t, const IClock& clock, ReliableConfig cfg) : t_(t), clock_(clock), cfg_(cfg) {}
  // Queues a message; false if too large or too many in flight on that connection.
  bool send(ConnId c, const Bytes& msg);
  // Feed every tunnel event; returns true if it was one of ours.
  bool on_event(const TunnelEvent& e);
  void tick();
  std::vector<std::pair<ConnId, Bytes>> take_completed();
  bool idle(ConnId c) const;  // nothing left to send to c
  void forget(ConnId c);
  const ReliableStats& stats() const { return st_; }
  const ReliableConfig& config() const { return cfg_; }

 private:
  struct Out {
    ConnId conn = 0;
    uint32_t id = 0;
    std::vector<Bytes> frags;
    std::vector<bool> acked, sent;
    uint64_t round_at = 0;
    uint32_t rounds = 0;
  };
  struct In {
    uint16_t count = 0;
    uint32_t total = 0;
    std::vector<Bytes> parts;
    std::vector<bool> have;
    uint16_t got = 0;
    uint16_t since_ack = 0;
  };
  void send_ack(ConnId c, uint32_t id, const In& in);
  void pump(Out& o, uint64_t now);
  Tunnel& t_;
  const IClock& clock_;
  ReliableConfig cfg_;
  std::map<ConnId, uint32_t> next_id_;
  std::vector<Out> out_;
  std::map<std::pair<ConnId, uint32_t>, In> in_;
  std::map<ConnId, std::set<uint32_t>> done_;  // completed message ids (bounded)
  std::vector<std::pair<ConnId, Bytes>> completed_;
  ReliableStats st_;
};

}  // namespace venom::net
