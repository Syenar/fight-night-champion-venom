// Invite codes and the invite rendezvous (3.2).
//
// Code: 16 Crockford base32 characters = 1 type character + handle +
// fingerprint: 9 + 6 for private codes, 8 + 7 for public codes. Clients parse
// strictly by the type character. Fingerprint = Argon2id(inviter identity ||
// genesis entry hash || handle) (gym) or Argon2id("venom-1v1" || inviter ||
// handle) (play-a-friend), truncated to 30 / 35 bits. Rendezvous by BEP 5 on
// Argon2id(handle, "inviter") and Argon2id(handle, "join"); CPace keyed on
// the handle; then the inviter's identity is checked against the fingerprint.
#pragma once
#include <map>
#include <set>
#include <string>

#include "netlib/kdf_params.h"
#include "netlib/reliable.h"
#include "netlib/stack.h"

namespace venom::net {

enum class CodeType : uint8_t { PrivateGym = 0, PublicGym = 1, Private1v1 = 2, Public1v1 = 3 };
inline bool code_public(CodeType t) { return t == CodeType::PublicGym || t == CodeType::Public1v1; }
inline bool code_gym(CodeType t) { return t == CodeType::PrivateGym || t == CodeType::PublicGym; }
char code_type_char(CodeType t);

struct InviteCode {
  CodeType type = CodeType::PrivateGym;
  std::string handle;       // 9 (private) or 8 (public) base32 characters
  std::string fingerprint;  // 6 (private) or 7 (public) base32 characters
};
size_t handle_len(CodeType t);
size_t fp_len(CodeType t);
std::string format_code(const InviteCode& c);  // 16 characters
// Normalizes (upper-case; '-' and ' ' removed; I/L -> 1, O -> 0) and parses
// strictly by the type character.
bool parse_code(const std::string& s, InviteCode& out);
std::string random_handle(IRandom& r, CodeType t);
// Fingerprint characters for (inviter, genesis or zero, handle). Like the
// info-hashes, it uses c.kdf, which must be Argon2id at kInviteKdf (kdf_params.h). `bits`
// overrides the truncation for the weakened-KDF test only.
std::string code_fingerprint(const ICrypto& c, CodeType t, const PubKey& inviter, const Hash32& genesis,
                             const std::string& handle, int bits = -1);
Id20 invite_infohash(const ICrypto& c, const std::string& handle, const char* role);  // "inviter" / "join"
Hash32 invite_ctx(const ICrypto& c, const std::string& handle);
// The six-word confirmation (public codes): 6 x 8 bits of H(inviter, genesis, handle).
std::string six_words(const ICrypto& c, const PubKey& inviter, const Hash32& genesis, const std::string& handle);
const char* word_at(uint8_t i);

// Inviter-signed delegation for a member answering on the inviter's behalf
// (while the freshest host entry it holds is under 48 h old and the gym's
// "member answering" setting is on).
struct InviteDelegation {
  PubKey inviter, member;
  Hash32 genesis;
  Hash32 handle_commit;  // H(handle)
  uint64_t expires = 0;
  Sig sig;  // by the inviter identity
};
Bytes encode_delegation(const InviteDelegation& d);
bool decode_delegation(const Bytes& b, InviteDelegation& d);
InviteDelegation make_delegation(const ICrypto& c, const KeyPair& inviter, const PubKey& member, const Hash32& genesis,
                                 const std::string& handle, uint64_t expires);
bool verify_delegation(const ICrypto& c, const InviteDelegation& d, const std::string& handle, uint64_t now);
// H("venom.net.invite.handle.v1", handle): the commitment the delegation signs and
// the gym chain Invite's handle_commit (M4 D-M4-4, finding N5).
Hash32 invite_handle_commit(const ICrypto& c, const std::string& handle);

// The gym library checks a membership proof (identity + chain from genesis).
class IMembershipVerifier {
 public:
  virtual ~IMembershipVerifier() = default;
  virtual bool verify(const Hash32& genesis, const PubKey& member, const Bytes& proof) noexcept = 0;
};

// Trusted-gym membership with a freshness bound (FRIENDS_ONLY_DESIGN 5).
// The proof is the runtime's membership proof (vg_membership_proof): u32 entry
// count, then the encoded entries of the winning chain from genesis. Every
// entry on the resolved path is signed by the installation of that term's host
// (the gym's own signed chain; gymlib validate_entry + resolve_chain), and the
// host writes at least a heartbeat every 23 h (gymlib heartbeat_due), so the
// time of the path's last entry (FoldState::tip_ts) is the "latest host-signed
// entry". A member removed or banned later can only show a chain cut before
// that entry, whose tip ages out: it stops passing within max_age.
constexpr uint64_t kTrustedGymProofMaxAgeMs = 7ull * 24 * 3600 * 1000;
struct MembershipProofInfo {
  uint64_t tip_ts = 0;     // time of the latest host-signed entry
  uint64_t tip_index = 0;  // its index
  uint32_t entries = 0;    // entries in the proof
  PubKey host_identity;    // the host identity at the tip
};
// True when `proof` is a valid chain starting at `genesis` whose resolved state
// lists `member` (not banned, not left) and whose latest host-signed entry is
// at most max_age_ms old at `now_ms` (an entry dated after `now_ms`, host clock
// ahead, counts as fresh). The proof is bounded by kMaxMembershipProof.
bool check_membership_proof(const ICrypto& c, const Hash32& genesis, const PubKey& member, const Bytes& proof,
                            uint64_t now_ms, uint64_t max_age_ms, MembershipProofInfo* info = nullptr) noexcept;

// IMembershipVerifier with the trusted-gym bound (7 days by default), for the
// runtime's trusted-gym checks; gym invites keep their own 48 h verifier.
class FreshMembershipVerifier final : public IMembershipVerifier {
 public:
  FreshMembershipVerifier(const ICrypto& c, const IClock& clock, uint64_t max_age_ms = kTrustedGymProofMaxAgeMs)
      : c_(c), clock_(clock), max_age_(max_age_ms) {}
  bool verify(const Hash32& genesis, const PubKey& member, const Bytes& proof) noexcept override {
    return check_membership_proof(c_, genesis, member, proof, clock_.now_ms(), max_age_);
  }

 private:
  const ICrypto& c_;
  const IClock& clock_;
  uint64_t max_age_;
};

// Invite-channel messages (0x40..0x4F).
namespace invmsg {
constexpr uint8_t Proof = 0x40, Join = 0x41, Ack = 0x42, Refuse = 0x43;
}

constexpr uint64_t kInviteLifePrivateMs = 7ull * 24 * 3600 * 1000;
constexpr uint64_t kInviteLifePublicMs = 24ull * 3600 * 1000;
constexpr uint64_t kReannounceMs = 30ull * 60 * 1000;
constexpr uint64_t kMemberFreshMs = 48ull * 3600 * 1000;

// Invite-channel transfer limits (all invite messages go through the
// reliable fragmented transfer: types 0x44 FRAG / 0x45 ACK, M4 finding N2).
constexpr uint8_t kInvFrag = 0x44, kInvFragAck = 0x45;
constexpr uint32_t kMaxGymPayload = 64 * 1024;          // opaque gym payload in the proof (N1)
constexpr uint32_t kMaxMembershipProof = 192 * 1024;    // chain from genesis or checkpoint proof
constexpr uint32_t kMaxJoinPayload = 64 * 1024;         // the join event
ReliableConfig invite_transfer_config();

// gymfix r120: rendezvous dialing through home routers. Most routers drop packets from an address
// the PC has not sent to recently (port-restricted filtering; each pinhole closes 30-60 s after the
// last packet to that address). The two sides find each other at different times (the joiner polls
// every 2 s, the inviter every ~10 s), and each address used to be dialed once (15 s of punching),
// so the two sides' punches often did not overlap and a join worked only when one side's router let
// unsolicited packets in. Each address found is now dialed again every kPunchRedialMs, up to
// kPunchMaxDials times while it keeps turning up, so both sides' punches overlap.
constexpr uint64_t kPunchRedialMs = 16000;        // just over TunnelConfig::punch_duration_ms
constexpr uint32_t kPunchMaxDials = 12;           // ~3 minutes of punching per address
constexpr uint64_t kPunchStaleMs = 3ull * 60 * 1000;    // only addresses seen in a recent lookup
constexpr uint64_t kPunchForgetMs = 10ull * 60 * 1000;  // an address that returns later is dialed again
constexpr size_t kPunchMaxAddrs = 64;
constexpr uint64_t kInviterPollMinMs = 8000, kInviterPollJitterMs = 4000;  // was 30-60 s

class PunchDialer {
 public:
  // Addresses from a finished DHT lookup.
  void found(const std::vector<Addr>& peers, uint64_t now);
  // Dials what is due (new addresses at once, then every kPunchRedialMs). Returns the dial count.
  uint32_t tick(Tunnel& t, Purpose p, const Hash32& ctx, uint64_t now);
  // A session reached this address: stop dialing it.
  void connected(const Addr& a);
  size_t size() const { return m_.size(); }

 private:
  struct E {
    uint64_t last_seen = 0, last_dial = 0;
    uint32_t dials = 0;
  };
  std::map<Addr, E> m_;
};

struct OpenInvite {
  InviteCode code;
  Hash32 genesis;  // zero for 1v1
  std::string gym_name;
  uint64_t created = 0, expires = 0;
  // Opaque payload handed to every verified joiner with the proof, e.g. the
  // gym chain Invite (+ genesis entry) the joiner needs for its Join event.
  Bytes gym_payload;
  // Member answering (not the inviter): the delegation and membership proof.
  bool as_member = false;
  InviteDelegation delegation;
  Bytes membership_proof;
};

struct JoinRequest {
  ConnId conn = 0;
  PubKey joiner;
  Bytes payload;
};

// Inviter, or a member answering on its behalf.
class InviteHost {
 public:
  InviteHost(NetStack& s, OpenInvite inv) : s_(s), inv_(std::move(inv)), rel_(s.tunnel, s.env.clock, invite_transfer_config()) {}
  // False if expired, not allowed (member answering off / stale), or the
  // payloads exceed their limits.
  bool start();
  void stop();
  // For members: the time of the freshest host entry held (48 h bound).
  void set_member_answering(bool on, uint64_t freshest_host_entry_ms) {
    member_answering_ = on;
    host_entry_ms_ = freshest_host_entry_ms;
  }
  void on_events(const std::vector<TunnelEvent>& ev);
  void tick();
  bool running() const { return running_; }
  const std::vector<JoinRequest>& joins() const { return joins_; }
  uint32_t announces() const { return announces_; }
  uint32_t polls() const { return polls_; }
  const ReliableStats& transfer_stats() const { return rel_.stats(); }

 private:
  bool allowed_now() const;
  NetStack& s_;
  OpenInvite inv_;
  ReliableTransfer rel_;
  bool running_ = false;
  bool member_answering_ = false;
  uint64_t host_entry_ms_ = 0;
  Hash32 ctx_;
  Id20 ih_inviter_{}, ih_join_{};
  uint64_t next_announce_ = 0, next_poll_ = 0;
  uint32_t poll_lookup_ = 0, announces_ = 0, polls_ = 0;
  PunchDialer dial_;  // gymfix r120 (was: each address dialed once)
  std::set<ConnId> conns_, joined_;
  std::vector<JoinRequest> joins_;
  Bytes proof_msg_;
};

class InviteJoiner {
 public:
  enum class State : uint8_t { Idle, Searching, Verified, Submitted, Accepted, Refused, Failed };
  InviteJoiner(NetStack& s, const InviteCode& code, IMembershipVerifier* mv = nullptr)
      : s_(s), code_(code), mv_(mv), rel_(s.tunnel, s.env.clock, invite_transfer_config()) {}
  bool start();
  void on_events(const std::vector<TunnelEvent>& ev);
  void tick();
  State state() const { return state_; }
  const std::string& gym_name() const { return gym_name_; }
  const PubKey& inviter() const { return inviter_; }
  const Hash32& genesis() const { return genesis_; }
  // The host's opaque gym payload (valid once verified).
  const Bytes& gym_payload() const { return gym_payload_; }
  bool answered_by_member() const { return by_member_; }
  // The peer that answered (valid once verified, N-M34-1): its authenticated
  // identity and installation key, and whether it answered as the inviter
  // itself or as a delegated member. inviter() stays the code's inviter.
  enum class AnswerKind : uint8_t { None, Inviter, DelegatedMember };
  AnswerKind answer_kind() const { return answer_kind_; }
  const PubKey& answering_peer() const { return answering_peer_; }
  const PubKey& answering_install() const { return answering_install_; }
  // Public codes require the six-word confirmation before a join is submitted.
  std::string six_words_shown() const;
  bool confirm_six_words(const std::string& words);
  // Returns false when not verified, public and not confirmed, or too large.
  bool submit_join(const Bytes& payload);
  uint32_t fingerprint_mismatches() const { return fp_mismatch_; }
  uint32_t pake_attempts() const { return attempts_; }
  const ReliableStats& transfer_stats() const { return rel_.stats(); }

 private:
  void on_proof(ConnId c, const PubKey& peer, const Bytes& msg);
  NetStack& s_;
  InviteCode code_;
  IMembershipVerifier* mv_;
  ReliableTransfer rel_;
  State state_ = State::Idle;
  Hash32 ctx_, genesis_;
  uint64_t next_rdv_ = 0;  // v0.1.22: next dial of the invite's relay mailbox
  Id20 ih_inviter_{}, ih_join_{};
  uint64_t next_poll_ = 0, next_announce_ = 0;
  uint32_t poll_lookup_ = 0;
  PunchDialer dial_;  // gymfix r120 (was: each address dialed once)
  ConnId verified_conn_ = 0;
  PubKey inviter_, answering_peer_, answering_install_;
  AnswerKind answer_kind_ = AnswerKind::None;
  bool by_member_ = false, words_ok_ = false;
  std::string gym_name_;
  Bytes gym_payload_;
  uint32_t fp_mismatch_ = 0, attempts_ = 0;
};

}  // namespace venom::net
