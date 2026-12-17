// [T] Venom tunnel (3.2) over the one multiplexed socket: connections
// demultiplexed by connection ID, the signed purpose-checked handshake, hole
// punching (every candidate every 200 ms for 15 s, first authenticated reply
// wins), per-channel size and rate limits enforced before delivery, replay
// window, keepalive, and relaying (client and server roles).
#pragma once
#include <array>
#include <functional>
#include <map>
#include <vector>

#include "netlib/candidate.h"
#include "netlib/frame.h"
#include "netlib/handshake.h"
#include "netlib/mux.h"
#include "netlib/pake.h"
#include "netlib/relay.h"

namespace venom::net {

using ConnId = uint64_t;

// Control-channel message types (first payload byte).
namespace ctl {
constexpr uint8_t Keepalive = 0x01, Close = 0x02;
constexpr uint8_t GrantReq = 0x20, Grant = 0x21, GrantDeny = 0x22, Bind = 0x23, BindOk = 0x24, BindFail = 0x25;
constexpr uint8_t QmFirst = 0x30, QmLast = 0x3F;
constexpr uint8_t InvFirst = 0x40, InvLast = 0x4F;
constexpr uint8_t OgReq = 0x50, OgResp = 0x51;  // open-gym listing (opengym.h)
constexpr uint8_t AppFirst = 0x80;
}  // namespace ctl

// Per-channel limits. The design takes these from the game protocol's
// measured limits (M3, needs the game); the defaults are placeholders sized
// above the game's 60 Hz lockstep traffic (see DECISIONS.md N-LIM-1).
struct ChannelLimit {
  uint16_t max_payload = 1024;
  uint32_t pkts_per_s = 100;
  uint32_t burst_pkts = 50;
  uint32_t bytes_per_s = 64 * 1024;
};

struct TunnelConfig {
  ChannelLimit limits[kChannels] = {
      {1200, 50, 50, 64 * 1024},     // handshake (pre-auth, per source)
      {1024, 150, 75, 96 * 1024},    // game
      {1024, 40, 40, 48 * 1024},     // control
      {1340, 200, 100, 192 * 1024},  // relay
      {1200, 400, 100, 384 * 1024},  // bulk (gym sync; see DECISIONS N-LIM-3)
  };
  uint32_t punch_interval_ms = 200;
  uint32_t punch_duration_ms = 15000;
  // v0.1.22: relay mailbox candidates are punched only after this long without a direct path.
  uint32_t relay_delay_ms = 5000;
  // Test only (env REX_VENOM_RELAY_ONLY=1): punch relay mailbox candidates only.
  bool relay_only = false;
  uint32_t keepalive_ms = 15000;
  uint32_t idle_timeout_ms = 45000;
  uint32_t max_ts_skew_ms = 120000;
  uint32_t fin_retry_ms = 200;
  uint32_t halfopen_ttl_ms = 20000;
  size_t max_halfopen = 256;
};

// Purpose checks (3.2). The runtime implements this from the gym chain
// (current members), the fight setup (matched opponent), open invites (PAKE
// password per context) and quick-match buckets.
class IPurposePolicy {
 public:
  virtual ~IPurposePolicy() = default;
  virtual bool allow_peer(Purpose p, const Hash32& ctx, const PubKey& peer, bool we_initiated) noexcept = 0;
  virtual bool pake_password(const Hash32& ctx, Bytes& password) noexcept { return false; }
};

enum class PathKind : uint8_t { Direct = 0, Relayed = 1 };
struct Path {
  PathKind kind = PathKind::Direct;
  Addr addr;             // Direct
  ConnId relay_conn = 0; // Relayed: our session with the relay
  PubKey relay_peer;     // Relayed: the far end's identity
  bool operator==(const Path& o) const {
    return kind == o.kind && (kind == PathKind::Direct ? addr == o.addr
                                                       : relay_conn == o.relay_conn && relay_peer == o.relay_peer);
  }
};

struct ConnInfo {
  ConnId id = 0;
  PubKey peer;
  PubKey peer_install;  // the peer's installation key from the handshake (zero if none)
  Purpose purpose = Purpose::GymMember;
  Hash32 ctx;
  bool initiator = false;
  Path path;
  PubKey eph_i, eph_r;
  CandType won = CandType::Prflx;  // remote candidate type of the winning path
  uint64_t established_at = 0;
};

struct TunnelEvent {
  enum Type : uint8_t { Established, Data, Closed, AttemptFailed, RelayBound, RelayDenied };
  Type type = Data;
  ConnId conn = 0;
  Channel channel = Channel::Control;
  Bytes data;
  PubKey peer;  // RelayBound / RelayDenied: the far party
};

struct TunnelStats {
  uint64_t rx_frames = 0, rx_delivered = 0;
  uint64_t drop_parse = 0, drop_unknown_conn = 0, drop_mac = 0, drop_replay = 0, drop_size = 0, drop_rate = 0;
  uint64_t drop_channel = 0, drop_ctl_type = 0, drop_opengym = 0;
  uint64_t hs_bad = 0, hs_bad_sig = 0, hs_bad_ts = 0, hs_purpose_refused = 0, hs_wrong_identity = 0;
  uint64_t hs_bad_confirm = 0, hs_halfopen_full = 0;
  uint64_t probes_sent = 0, tx_refused_limit = 0, dedup_closed = 0;
};

class RelayServer;

class Tunnel {
 public:
  Tunnel(Mux& mux, ICrypto& c, IRandom& rng, const KeyPair& identity, IPurposePolicy& policy, IPake* pake,
         TunnelConfig cfg = {});

  const PubKey& identity() const { return id_.pk; }
  // v0.1.22 fallback relay: the relay mailbox both sides derive from a rendezvous context (invite
  // codes: the first contact has only the DHT address, so the mailbox cannot come from a candidate
  // list). own = true: this side hosts the context and opens the mailbox. Unset = no relay.
  std::function<Addr(const Hash32& ctx, bool own)> rendezvous;
  // This installation's key, sent (identity-signed) in every handshake, so
  // two installations of one identity hold separate sessions (M4 N3).
  void set_installation(const PubKey& install) { install_ = install; }
  const PubKey& installation() const { return install_; }
  ICrypto& crypto() const { return c_; }
  // Punched connection attempt: INIT to every candidate every 200 ms for 15 s.
  // For InvitePake, the policy's pake_password(ctx) is the PAKE password.
  ConnId connect(const std::vector<Candidate>& remote, Purpose p, const Hash32& ctx, const PubKey* expected,
                 const PubKey* expected_install = nullptr);
  ConnId connect_via_relay(ConnId relay_conn, const PubKey& peer, Purpose p, const Hash32& ctx);
  void cancel(ConnId attempt);
  bool send(ConnId c, Channel ch, const Bytes& payload);
  void close(ConnId c);
  // QuickMatch -> MatchedOpponent after an exclusive lock.
  bool promote(ConnId c);

  // Relay client role.
  bool request_grant(ConnId relay_conn, const PubKey& peer);
  bool has_bound_grant(ConnId relay_conn, const PubKey& peer) const;
  // Relay server role (null to disable).
  void set_relay_server(RelayServer* rs) { relay_server_ = rs; }

  bool on_datagram(const Datagram& d);
  void tick();
  std::vector<TunnelEvent> take_events();

  const ConnInfo* info(ConnId c) const;
  std::vector<ConnId> connections() const;
  ConnId find(const PubKey& peer, Purpose p, const Hash32& ctx) const;  // any installation
  ConnId find(const PubKey& peer, const PubKey& install, Purpose p, const Hash32& ctx) const;
  bool attempt_pending(ConnId a) const { return attempts_.count(a) != 0; }
  const TunnelStats& stats() const { return st_; }
  const TunnelConfig& config() const { return cfg_; }
  size_t aead_overhead() const { return overhead_; }

 private:
  struct Bucket {
    uint64_t last_ms = 0;
    uint64_t pkt_milli = 0;   // tokens * 1000
    uint64_t byte_milli = 0;  // bytes * 1000
    bool init = false;
  };
  struct ReplayWin {
    uint64_t top = 0;
    std::array<uint64_t, 16> bits{};  // 1024-frame window
    bool check_and_set(uint64_t seq);
  };
  struct Attempt {
    ConnId id = 0;
    Purpose purpose = Purpose::GymMember;
    Hash32 ctx;
    bool has_expected = false;
    PubKey expected;
    bool has_expected_install = false;
    PubKey expected_install;
    std::vector<Candidate> cands;
    bool via_relay = false;
    Path relay_path;
    KeyPair eph;
    HsInit init;
    Bytes init_frame;
    bool use_pake = false;
    PakeState pake;
    uint64_t start = 0, next = 0;
  };
  struct HalfOpen {
    HsInit init;
    Bytes resp_frame;
    Hash32 master, t3;
    uint64_t created = 0;
    std::vector<Path> answered;
    Path relay_path;
    bool via_relay = false;
    std::vector<std::pair<Path, Bytes>> early;  // data frames that overtook the FIN
  };
  struct Conn {
    ConnInfo info;
    Hash32 k_tx, k_rx;
    uint64_t tx_seq = 1;
    ReplayWin rx;
    Bucket rx_bucket[kChannels], tx_bucket[kChannels];
    uint64_t last_rx = 0, last_tx = 0;
    bool fin_pending = false;
    Bytes fin_frame;
    int fin_sends = 0;
    uint64_t fin_next = 0;
    std::map<PubKey, RelayGrant> held_grants;  // relay client: peer -> grant
    std::map<PubKey, bool> bound;               // relay client: peer -> bound
    std::map<PubKey, std::pair<uint64_t, int>> grant_retry;  // peer -> (next send, sends)
    Bucket og_bucket;  // OpenGym sessions: per-session message budget
  };

  void on_packet(const Path& from, const uint8_t* p, size_t n);
  void on_handshake(const Path& from, const FrameHeader& h, const Bytes& msg);
  void on_init(const Path& from, uint64_t conn, const HsInit& m);
  void on_resp(const Path& from, uint64_t conn, const HsResp& m);
  void on_fin(const Path& from, uint64_t conn, const HsFin& m);
  void on_data(const Path& from, Conn& c, const FrameHeader& h, const uint8_t* body, size_t n);
  void on_control(Conn& c, const Bytes& payload);
  void on_relay_channel(Conn& c, const Bytes& payload);
  bool send_raw(const Path& p, const Bytes& frame, bool authenticated);
  bool take(Bucket& b, const ChannelLimit& lim, size_t bytes, uint64_t now);
  bool channel_allowed(const Conn& c, Channel ch) const;
  bool ctl_allowed(const Conn& c, uint8_t type) const;
  void establish(Conn&& c);
  void drop_conn(ConnId id, bool notify, bool send_close);
  CandType classify_path(const Path& p, const std::vector<Candidate>* cands) const;
  void emit(TunnelEvent::Type t, ConnId c, Channel ch = Channel::Control, Bytes data = {}, PubKey peer = {});

  Mux& mux_;
  ICrypto& c_;
  IRandom& rng_;
  KeyPair id_;
  PubKey install_;
  IPurposePolicy& policy_;
  IPake* pake_;
  TunnelConfig cfg_;
  size_t overhead_ = 0;
  std::map<ConnId, Attempt> attempts_;
  std::map<ConnId, HalfOpen> halfopen_;
  std::map<ConnId, Conn> conns_;
  std::map<Addr, Bucket> hs_buckets_;
  std::map<PubKey, std::vector<Candidate>> recent_cands_;  // last candidates tried per expected peer
  std::vector<TunnelEvent> events_;
  RelayServer* relay_server_ = nullptr;
  TunnelStats st_;
};

}  // namespace venom::net
