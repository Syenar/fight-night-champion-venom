// Venom gym library: data model (design v20, sections 3.1, 5, 6).
// All structures have canonical encodings (codec.cpp). Hashes and signatures
// are computed over canonical encodings with domain-separation tags.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

#include "gymlib/bytes.h"
#include "gymlib/crypto.h"

namespace venom::gym {

constexpr uint64_t kSecond = 1000ull;
constexpr uint64_t kMinute = 60ull * kSecond;
constexpr uint64_t kHour = 60ull * kMinute;
constexpr uint64_t kDay = 24ull * kHour;

constexpr uint16_t kProtocolVersion = 1;
constexpr size_t kMaxEventBody = 16 * 1024;     // 5.2: body <= 16 KB
constexpr uint32_t kMaxEventsPerEntry = 512;
constexpr uint32_t kMaxDecisionsPerEntry = 512;
constexpr uint32_t kMaxListLen = 1024;
constexpr uint64_t kGrace = 12 * kHour;              // 5.5
constexpr uint64_t kClosingWait = 24 * kHour;        // 5.6.5
constexpr uint64_t kChallengeWindow = 24 * kHour;    // 5.7
// Venom r78: hosting follows the player identity. A new installation of the host's own identity
// (a reinstall or update makes a new installation key; the identity key moves with the saves)
// takes the host role back after a short silence of the old installation, confirmed at once
// (no 24 h challenge window). Was 48 h (5.7). Other players' claims are unchanged.
constexpr uint64_t kSelfClaimSilence = 2 * kMinute;  // 5.7 (Venom r78; was 48 * kHour)
constexpr uint64_t kReleaseDeadline = 1 * kHour;     // 5.7
constexpr uint64_t kGapSkipHostOnline = 48 * kHour;  // 5.2
constexpr uint64_t kAnswerFreshness = 48 * kHour;    // 5.4
constexpr uint64_t kDisputeAutoRule = 3 * kDay;      // 6.4
constexpr uint32_t kRatePerDay = 50;                 // 5.4
constexpr uint32_t kRateCap = 350;                   // 5.4
constexpr uint32_t kPendingCapPerDay = 50;           // 5.2
constexpr uint32_t kJoinsPerInvite = 5;              // 5.2
constexpr int32_t kInitialRating = 1500;

enum class Role : uint8_t { Member = 0, GM = 1 };

// Weight class of a fight (G-M5-4). Part of the signed payload of results,
// rival results and setups; not personal data, so redaction never touches it.
constexpr uint8_t kWeightLight = 0, kWeightMiddle = 1, kWeightHeavy = 2, kWeightUnknown = 0xFF;
inline bool weight_class_valid(uint8_t wc) { return wc <= kWeightHeavy || wc == kWeightUnknown; }

// ---------------------------------------------------------------- certificates
struct InstallCert {
  PubKey identity;
  PubKey install;
  uint8_t slot = 0;  // contact slot 0..3 (5.8)
  uint64_t issued_ms = 0;
  Sig sig;  // by identity key
};

struct DeviceCert {
  PubKey identity;
  PubKey device;
  PubKey install;
  uint64_t issue_counter = 0;  // max(persisted wall clock, highest in chain + 1)
  uint8_t slot = 0;
  Sig sig;  // by identity key
};

// ---------------------------------------------------------------- member events
enum class EvType : uint8_t {
  // independent (no sequence number)
  Result = 1,           // two-signed fight result
  Availability = 2,     // offered times / challenge for a round
  PendingClaim = 3,     // single-signed result claim (pending)
  DisconnectClaim = 4,  // 6.3
  Verdict = 5,          // 6.5 (M5 producer; fold consumes)
  Redaction = 6,        // 5.9
  ContactKey = 7,       // 5.8 fallback: epoch public key published in the chain
  BackupSeedCommit = 8, // 5.7 seed continuity
  News = 9,             // free text (rate limited)
  DesyncReport = 10,    // two-signed desync
  RivalResult = 11,     // M5 rivals data model: two-signed with a rival gym's member
  // ordered (per-device sequence number)
  Join = 32,
  SetRole = 33,
  SetSetting = 34,
  Ban = 35,
  Unban = 36,
  IdentityRotation = 37,
  CreatorTransfer = 38,
  SetBackups = 39,
  Leave = 40,
  Manual = 41,
};
inline bool is_ordered(EvType t) { return uint8_t(t) >= 32; }
bool is_known_type(uint8_t t);
bool requires_cosig(EvType t);
// Schedule-bounded / governance types are exempt from the fold rate limit (5.4).
bool rate_exempt(EvType t);

struct MemberEvent {
  uint16_t version = kProtocolVersion;
  Hash32 gym;
  EvType type = EvType::News;
  DeviceCert cert;
  uint64_t seq = 0;  // ordered only (0 for independent)
  uint64_t ts = 0;   // author timestamp (ms), never used for validity
  Hash32 slot_id;    // independent: fight ID or other slot key
  uint32_t attempt = 0;
  Bytes payload;               // fold-relevant typed payload
  Hash32 personal_hash[2];     // H(personal blob) for author [0] and cosigner [1]
  Sig sig;                     // by cert.device over core hash
  bool has_cosig = false;
  DeviceCert co_cert;
  uint64_t co_ts = 0;          // cosigner's timestamp (availability countersign)
  Sig co_sig;
  // Detachable personal blobs (redactable, 5.9). Not covered by the event ID
  // except through personal_hash.
  Bytes personal[2];
  bool redacted[2] = {false, false};
};

// ---------------------------------------------------------------- fight evidence
struct Chunk {  // 3.2 signed stream chunk (summary form used in claims)
  Hash32 fight;
  uint32_t attempt = 0;
  DeviceCert cert;
  uint32_t index = 0;
  uint32_t frame_last = 0;  // last frame whose inputs this side signed
  uint32_t ack_frame = 0;   // latest counterpart frame applied/acknowledged
  Hash32 ack_chunk;         // hash of latest counterpart chunk applied
  Hash32 prev;              // hash chain
  uint8_t round = 1;
  uint16_t score[2] = {0, 0};  // running score of fighter a / b
  uint8_t kd[2] = {0, 0};      // knockdowns suffered by fighter a / b
  uint8_t final_state = 0;     // 0 none, 1 a wins, 2 b wins, 3 draw
  Sig sig;
};

struct Setup {  // co-signed match setup
  Hash32 fight;
  uint32_t attempt = 0;
  PubKey a, b;  // a < b
  Hash32 sim_identity;
  uint16_t input_delay = 4;
  uint16_t chunk_frames = 30;
  uint8_t weight_class = kWeightUnknown;
  DeviceCert cert_a, cert_b;
  Sig sig_a, sig_b;
};

// ---------------------------------------------------------------- payloads
struct ResultP {
  Hash32 fight;
  uint32_t attempt = 0;
  PubKey a, b;
  uint8_t winner = 0;  // 0 a, 1 b, 2 draw
  uint8_t method = 0;  // 0 decision, 1 KO, 2 TKO
  uint8_t round = 0;
  uint16_t score_a = 0, score_b = 0;
  Hash32 setup_hash, sim_identity, recording_hash;
  uint8_t weight_class = kWeightUnknown;
};
struct AvailabilityP {
  Hash32 fight;
  uint32_t round = 0;
  uint64_t offered = 0;
};
struct PendingClaimP {
  Hash32 fight;
  uint32_t attempt = 0;
  PubKey a, b;
  uint8_t claimed_winner = 0;
  Chunk own_final;
};
struct DisconnectClaimP {
  Setup setup;
  Chunk counterpart_last;
  Chunk own_last;
};
struct DesyncP {
  Hash32 fight;
  uint32_t attempt = 0;
  uint32_t frame = 0;
};
struct VerdictP {
  Hash32 fight;
  uint32_t attempt = 0;
  Hash32 recording_hash;
  uint8_t verdict = 0;  // 0 consistent, 1 diverged
  PubKey diverged;
};
struct RedactionP {
  std::vector<Hash32> events;
};
struct ContactKeyP {
  uint64_t epoch = 0;
  PubKey key;
};
struct SeedCommitP {
  uint32_t season = 0;
  Hash32 commit;
};
// Rivals data model (M5 producer; the fold aggregates rival stats now).
struct RivalResultP {
  Hash32 rival_gym;     // the rival gym's ID (its genesis hash)
  Hash32 fight;         // rival fight ID
  PubKey ours, theirs;  // our member (author) and the rival member (cosigner)
  uint8_t winner = 0;   // 0 ours, 1 theirs, 2 draw
  uint8_t weight_class = kWeightUnknown;
};
struct NewsP {
  uint32_t nonce = 0;
};
struct Invite {
  Hash32 gym;
  PubKey inviter;
  Hash32 handle_commit;
  uint64_t created = 0, expires = 0;
  uint8_t is_public = 0;
  DeviceCert cert;
  Sig sig;
};
struct JoinP {
  Invite invite;
};
struct SetRoleP {
  PubKey target;
  uint8_t role = 0;
};
enum class Setting : uint32_t {
  AutoAccept = 1,
  MemberAnswering = 2,
  Autopilot = 3,
  DisconnectThreshold = 4,
  MinMembers = 5,
  Template = 6,
  PlayoffFormat = 7,  // 0 best-of-N (default), 1 N-game total-points series
  PlayoffGames = 8,   // games per playoff pairing (0 = template's best_of)
  CommitReveal = 9,   // M5: optional input commit-reveal for gym fights
  OpenGym = 10,       // M5: opt-in open-gym listing
  WeightClassSplit = 11,  // 1: results count only with a known weight class; standings per class
};
constexpr uint16_t kForfeitWinPoints = 120;  // total-points series: forfeit winner's points (no-show scores 0)
struct SetSettingP {
  uint32_t key = 0;
  int64_t value = 0;
};
struct TargetP {
  PubKey target;
};
struct RotationP {
  PubKey new_identity;
  Sig new_sig;  // by new identity over rotation_message()
};
struct CreatorTransferP {
  PubKey new_creator;  // zero = renounce
};
struct SetBackupsP {
  std::vector<PubKey> backups;
};
// Manual GM season actions (5.6: "Manual GM actions are member events that
// the host includes; they take precedence over the autopilot for that step").
enum class ManualAction : uint8_t {
  SetAutopilot = 1,      // value: 0 manual, 1 autopilot
  StartSeason = 2,       // start the next season now (no break wait)
  EndRegularSeason = 3,  // close the regular season now; unplayed fights are cancelled
  EndPlayoffRound = 4,   // resolve the current playoff round now (unplayed games simulated / forfeited)
  EndSeason = 5,         // end playoffs now: crown the current regular-season leader if no bracket is left
};
struct ManualP {
  uint8_t action = 0;
  int64_t value = 0;
};

// ---------------------------------------------------------------- host decisions
enum class DecType : uint8_t {
  GapSkip = 1,
  Checkpoint = 2,
  SeedCommit = 3,
  SeasonStart = 4,
  RegularSeasonClose = 5,
  DisputeRuling = 6,
  ReAdmit = 7,
  EpochRotate = 8,
  RevokeInvites = 9,
};
struct Decision {
  DecType type = DecType::Checkpoint;
  Bytes payload;
};
struct GapSkipD {
  PubKey device;
  uint64_t seq = 0;
};
struct CheckpointD {
  Hash32 state_hash;
};
struct SeasonStartD {
  uint32_t season = 0;
  uint8_t has_reveal = 0;
  Hash32 reveal;
};
struct CloseD {
  uint32_t season = 0;
};
struct RulingD {
  Hash32 fight;
  uint32_t attempt = 0;
  uint8_t outcome = 3;  // 0 a, 1 b, 2 draw, 3 void
  PubKey against;       // zero = nobody
};
struct ReAdmitD {
  PubKey old_identity, new_identity;
};
struct EpochD {
  uint64_t epoch = 0;
};

// ---------------------------------------------------------------- chain entries
enum class EntryKind : uint8_t {
  Genesis = 0,
  Normal = 1,  // includes heartbeats (no events, no decisions)
  Release = 2,
  ReleaseCancel = 3,
  TermStart = 4,
  TermConfirmed = 5,
};

enum class TermKind : uint8_t {
  Release = 0,
  SelfClaim = 1,
  CreatorReclaim = 2,
  Backup = 3,
  FallThrough = 4,
};

struct EntryRef {
  uint64_t term = 0;
  uint64_t index = 0;
  Hash32 hash;
};

struct RefoundMember {
  PubKey identity;
  uint8_t role = 0;
  uint64_t join_ts = 0;
  int32_t rating = kInitialRating;
};
struct RefoundSig {
  DeviceCert cert;
  Sig sig;  // over refound_message(source_gym, source_entry, new host)
};
struct GenesisP {
  PubKey creator;
  uint8_t template_id = 0;
  Hash32 seed_commit;  // H(season 1, host, r)
  uint32_t nonce = 0;
  uint8_t is_refound = 0;
  Hash32 source_gym;
  Hash32 source_entry;
  std::vector<RefoundMember> members;
  std::vector<PubKey> backups;
  std::vector<RefoundSig> sigs;
  uint8_t contact_mode = 1;  // gym-wide: 0 blinded contact keys, 1 chain-published (fallback)
};
struct ReleaseP {
  PubKey to_identity;
  InstallCert to_cert;
  Sig acceptance;  // by to_cert.install over acceptance_message()
  uint64_t deadline = 0;
  uint8_t rotation_release = 0;
};
struct Cosig {
  DeviceCert cert;
  Hash32 latest_held;       // latest host entry the co-signer holds
  uint64_t latest_held_ts = 0;
  uint64_t cts = 0;
  Sig sig;
};
struct TermStartP {
  uint8_t kind = 0;  // TermKind
  PubKey claimant;
  std::vector<EntryRef> latest;  // writer's latest received entry per term
  uint8_t has_cosig = 0;
  Cosig cosig;
  uint8_t equivocation = 0;  // justified by an equivocation proof (no window)
  Hash32 eq_a, eq_b;
};
struct TermConfirmedP {
  Hash32 claim;
  std::vector<Hash32> refutations;
};

struct Entry {
  uint16_t version = kProtocolVersion;
  Hash32 gym;  // zero in genesis (gym ID = genesis hash)
  uint64_t term = 1;
  uint64_t index = 0;
  Hash32 prev;
  uint64_t ts = 0;
  EntryKind kind = EntryKind::Normal;
  std::vector<MemberEvent> events;
  std::vector<Decision> decisions;
  Bytes kind_payload;
  InstallCert signer;
  Sig sig;  // by signer.install over entry hash
};

// Witness countersignature (5.7 Claim finality, Release).
struct Witness {
  Hash32 entry;
  DeviceCert cert;
  uint64_t wts = 0;
  Sig sig;
};

// ---------------------------------------------------------------- codec API
void enc(Writer& w, const InstallCert& c);
bool dec(Reader& r, InstallCert& c);
void enc(Writer& w, const DeviceCert& c);
bool dec(Reader& r, DeviceCert& c);
void enc(Writer& w, const Chunk& c);
bool dec(Reader& r, Chunk& c);
void enc(Writer& w, const Setup& s);
bool dec(Reader& r, Setup& s);
void enc(Writer& w, const Invite& i);
bool dec(Reader& r, Invite& i);

#define VENOM_GYM_PAYLOAD(T) \
  Bytes encode(const T& v);  \
  bool decode(const Bytes& b, T& v);
VENOM_GYM_PAYLOAD(ResultP)
VENOM_GYM_PAYLOAD(AvailabilityP)
VENOM_GYM_PAYLOAD(PendingClaimP)
VENOM_GYM_PAYLOAD(DisconnectClaimP)
VENOM_GYM_PAYLOAD(DesyncP)
VENOM_GYM_PAYLOAD(VerdictP)
VENOM_GYM_PAYLOAD(RedactionP)
VENOM_GYM_PAYLOAD(ContactKeyP)
VENOM_GYM_PAYLOAD(SeedCommitP)
VENOM_GYM_PAYLOAD(NewsP)
VENOM_GYM_PAYLOAD(RivalResultP)
VENOM_GYM_PAYLOAD(JoinP)
VENOM_GYM_PAYLOAD(SetRoleP)
VENOM_GYM_PAYLOAD(SetSettingP)
VENOM_GYM_PAYLOAD(TargetP)
VENOM_GYM_PAYLOAD(RotationP)
VENOM_GYM_PAYLOAD(CreatorTransferP)
VENOM_GYM_PAYLOAD(SetBackupsP)
VENOM_GYM_PAYLOAD(ManualP)
VENOM_GYM_PAYLOAD(GapSkipD)
VENOM_GYM_PAYLOAD(CheckpointD)
VENOM_GYM_PAYLOAD(SeasonStartD)
VENOM_GYM_PAYLOAD(CloseD)
VENOM_GYM_PAYLOAD(RulingD)
VENOM_GYM_PAYLOAD(ReAdmitD)
VENOM_GYM_PAYLOAD(EpochD)
VENOM_GYM_PAYLOAD(GenesisP)
VENOM_GYM_PAYLOAD(ReleaseP)
VENOM_GYM_PAYLOAD(TermStartP)
VENOM_GYM_PAYLOAD(TermConfirmedP)
#undef VENOM_GYM_PAYLOAD

// Full (wire) encodings, including detachable blobs.
Bytes encode_event(const MemberEvent& e);
bool decode_event(const Bytes& b, MemberEvent& e);
void enc_event(Writer& w, const MemberEvent& e);
bool dec_event(Reader& r, MemberEvent& e);
Bytes encode_entry(const Entry& e);
bool decode_entry(const Bytes& b, Entry& e);
Bytes encode_witness(const Witness& w);
bool decode_witness(const Bytes& b, Witness& w);

// ---------------------------------------------------------------- hashes
Hash32 install_cert_hash(const ICrypto& c, const InstallCert& x);   // signed by identity
Hash32 device_cert_hash(const ICrypto& c, const DeviceCert& x);     // signed by identity
Hash32 event_core_hash(const ICrypto& c, const MemberEvent& e);     // signed by device
Hash32 event_cosig_hash(const ICrypto& c, const MemberEvent& e);    // signed by co device
Hash32 event_id(const ICrypto& c, const MemberEvent& e);            // stable under redaction
Hash32 entry_hash(const ICrypto& c, const Entry& e);                // signed by signer.install
Hash32 witness_hash(const ICrypto& c, const Witness& w);            // signed by device
Hash32 witness_id(const ICrypto& c, const Witness& w);
Hash32 chunk_hash(const ICrypto& c, const Chunk& k);                // signed by device
Hash32 setup_hash(const ICrypto& c, const Setup& s);                // signed by both devices
Hash32 invite_hash(const ICrypto& c, const Invite& i);              // signed by inviter device
Hash32 rotation_message(const ICrypto& c, const Hash32& gym, const PubKey& old_id, const PubKey& new_id);
Hash32 acceptance_message(const ICrypto& c, const Hash32& gym, uint64_t term, const Hash32& prev,
                          const PubKey& to_install);
Hash32 cosig_message(const ICrypto& c, const Hash32& gym, uint64_t term, const PubKey& claimant,
                     const Hash32& ref, const Cosig& cs);
Hash32 refound_message(const ICrypto& c, const Hash32& source_gym, const Hash32& source_entry,
                       const PubKey& new_host);
Hash32 personal_blob_hash(const ICrypto& c, const Bytes& blob);
Hash32 seed_commitment(const ICrypto& c, uint32_t season, const PubKey& who, const Hash32& r);

// Fighter ordering helper: returns (lo, hi).
inline void order_pair(const PubKey& x, const PubKey& y, PubKey& lo, PubKey& hi) {
  if (x < y) {
    lo = x;
    hi = y;
  } else {
    lo = y;
    hi = x;
  }
}

}  // namespace venom::gym
