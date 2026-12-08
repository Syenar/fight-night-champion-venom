// Venom Online M5a: headless boot-from-setup replay harness (design v22, 6.5 and 8 M5a).
//
// A recording = the co-signed match setup, both sides' signed chunk streams (netlib) and, per
// side, a signed replay sidecar: the recorded match setup (FightSetupInfo image, GameSettings
// image, bout seed, RNG isolation, boxer snapshots), the frame-0 alignment snapshot and the
// consumed PadInput[4] block of every simulation frame. The sidecar is bound to the side's
// signed stream through the hash of its final chunk summary.
//
// The harness turns one side's sidecar into a ReplayJob (the input of the game launch mode,
// venom_replay_job), runs it through an IReplayRunner (the game in replay mode, or a test
// simulation), and compares the produced state-hash stream and outcome with both sides' signed
// streams. It reports where they first diverge and which side diverged first.
//
// Library rules as gymlib/netlib: C++17, no exceptions, no global mutable state, integer only.
#pragma once
#include <array>
#include <cstdint>
#include <map>
#include <string>
#include <vector>

#include "gymlib/keys.h"
#include "gymlib/model.h"
#include "netlib/chunks.h"

namespace venom::m5 {

using gym::Bytes;
using gym::Hash32;
using gym::ICrypto;
using gym::KeyPair;
using gym::PubKey;
using gym::Reader;
using gym::Sig;
using gym::Writer;

constexpr size_t kPadBytes = 4 * 56;            // PadInput[4] (M0.5a 3), guest byte order
constexpr size_t kFsiBytes = 756;               // FightSetupInfo *0x82FE1E30 (sub_822CC5D8, li r4,756)
constexpr size_t kSettingsBytes = 148;          // GameSettings *0x82FEA050 (sub_822CC570, li r4,148)
constexpr uint32_t kMaxFrames = 60u * 60u * 60u;  // one hour of 60 Hz simulation steps
constexpr size_t kMaxAlignBytes = 64 * 1024;
constexpr size_t kMaxBoxerRecord = 256 * 1024;  // the game's replay boxer record is 186,196 bytes
constexpr size_t kMaxRecordingBytes = 64u * 1024u * 1024u;

struct PadFrame {
  std::array<uint8_t, kPadBytes> p{};
  friend bool operator==(const PadFrame& a, const PadFrame& b) { return a.p == b.p; }
  friend bool operator!=(const PadFrame& a, const PadFrame& b) { return a.p != b.p; }
};

struct BoxerSnapshot {
  uint8_t corner = 0;      // boxer index 0 / 1
  uint32_t roster_id = 0;  // the corner's boxer id in FightSetupInfo (0xFFFFFFFF = created boxer)
  Hash32 record_hash;      // H(the game's boxer record)
  Bytes record;            // optional: the record itself (empty = the verifier must hold it by hash)
};

struct ReplaySetup {
  gym::Setup setup;   // co-signed: fight, attempt, a, b, simulation identity, input delay, chunk frames
  Bytes fsi;          // FightSetupInfo image (kFsiBytes)
  Bytes settings;     // GameSettings image (kSettingsBytes) or empty
  uint32_t bout_seed = 0;
  uint8_t rng_isolate = 1;  // Venom mirrored the game's per-thread RNG isolation
  uint8_t slot_a = 0;       // boxer index / pad slot of fighter a
  std::vector<BoxerSnapshot> boxers;
  uint8_t weight_class = 0xFF;  // the fight's class (m5/weight.h)
};
void enc_setup(Writer& w, const ReplaySetup& s);
bool dec_setup(Reader& r, ReplaySetup& s);
Hash32 replay_setup_hash(const ICrypto& c, const ReplaySetup& s);

// One side's sidecar, signed by that side's device key.
struct SideRecording {
  uint8_t side = 0;  // 0 fighter a, 1 fighter b
  gym::DeviceCert cert;
  ReplaySetup setup;
  Bytes align;                 // frame-0 alignment snapshot (what the state hash reads)
  std::vector<PadFrame> pads;  // frame 0..n-1
  Hash32 final_chunk;          // gym::chunk_hash of this side's final signed summary
  Sig sig;
};
Hash32 side_recording_hash(const ICrypto& c, const SideRecording& s);
void sign_side_recording(const ICrypto& c, const KeyPair& device, SideRecording& s);
Bytes encode_side_recording(const SideRecording& s);  // pads delta-coded
bool decode_side_recording(const Bytes& b, SideRecording& s);

struct Recording {
  gym::Setup setup;
  std::vector<net::StreamChunk> chunks[2];  // the signed stream of fighter a, of fighter b
  bool has_side[2] = {false, false};
  SideRecording side[2];
};
Bytes encode_recording(const Recording& r);
bool decode_recording(const Bytes& b, Recording& r);
// M3's recording hash (venom_online_peer.cpp BuildResultIfReady): H("venom-m3-recording/v1" ||
// chunk_hash(final summary of a) || chunk_hash(final summary of b)); equals ResultP.recording_hash.
Hash32 recording_hash(const ICrypto& c, const Recording& r);

struct VerifiedRecording {
  bool setup_ok = false;
  bool stream_ok[2] = {false, false};
  net::ChunkErr stream_err[2] = {net::ChunkErr::Ok, net::ChunkErr::Ok};
  bool side_ok[2] = {false, false};
  std::string side_err[2];
  std::map<uint32_t, uint64_t> hashes[2];  // signed state-hash stream per side
  uint8_t final_state[2] = {0, 0};         // signed read outcome per side: 1 a wins, 2 b wins, 3 draw
  uint32_t last_frame[2] = {0, 0};
  Hash32 rec_hash;
};
VerifiedRecording verify_recording(const ICrypto& c, const Recording& r);

// ---------------------------------------------------------------- replay job (game launch mode input)
struct ReplayJob {
  Hash32 fight;
  uint32_t attempt = 0;
  uint8_t side = 0;
  Bytes fsi, settings;
  uint32_t bout_seed = 0;
  uint8_t rng_isolate = 1;
  uint8_t slot_a = 0;
  Bytes align;
  std::vector<PadFrame> pads;
  std::map<uint32_t, uint64_t> expect;  // the side's own signed hashes (the runner may stop early on mismatch)
  std::vector<BoxerSnapshot> boxers;
  Hash32 setup_hash;
};
Bytes encode_job(const ReplayJob& j);
bool decode_job(const Bytes& b, ReplayJob& j);
ReplayJob make_job(const ICrypto& c, const Recording& r, int side);

struct ReplayOutcome {
  int32_t winner = -2;  // boxer index, -1 draw, -2 undecided (ScoringManager +4)
  int32_t decision = 0;
  uint32_t end_reason = 0, round = 0;
  uint32_t kd[2] = {0, 0};
};
struct ReplayOutput {
  bool completed = false;
  std::string error;
  uint32_t frames = 0;
  std::map<uint32_t, uint64_t> hashes;
  ReplayOutcome outcome;
  Hash32 setup_seen;  // H(FightSetupInfo image the game had at alignment)
};
Bytes encode_output(const ReplayOutput& o);
bool decode_output(const Bytes& b, ReplayOutput& o);

class IReplayRunner {
 public:
  virtual ~IReplayRunner() = default;
  virtual bool run(const ReplayJob& job, ReplayOutput& out) noexcept = 0;
};

// ---------------------------------------------------------------- comparison and attribution
struct Divergence {
  bool diverged = false;
  bool missing = false;  // the replay ended before a signed frame
  uint32_t frame = 0;
  uint64_t expected = 0, got = 0;
  uint32_t compared = 0;
};
Divergence first_divergence(const std::map<uint32_t, uint64_t>& expected, const std::map<uint32_t, uint64_t>& got);

enum class Verdict : uint8_t { Consistent = 0, Diverged = 1, Inconclusive = 2 };
struct HarnessReport {
  Verdict verdict = Verdict::Inconclusive;
  int diverged_side = -1;
  PubKey diverged;
  Hash32 rec_hash;
  Divergence own[2];      // side X's replay vs side X's signed hashes
  Divergence vs_other[2]; // side X's replay vs the other side's signed hashes
  Divergence cross;       // a's signed hashes vs b's signed hashes
  bool replayed[2] = {false, false};
  int pad_mismatch_frame = -1;
  int pad_mismatch_slot = -1;
  bool outcome_ok[2] = {true, true};  // side's signed outcome agrees with its replay
  uint32_t runs = 0;
  std::string reason;
};
HarnessReport run_harness(const ICrypto& c, const Recording& r, IReplayRunner& runner);
std::string report_text(const HarnessReport& h);
// final_state (1 a wins, 2 b wins, 3 draw) of a replay outcome, given the boxer index of fighter a.
uint8_t outcome_final_state(const ReplayOutcome& o, uint8_t slot_a);

}  // namespace venom::m5
