// Signed hash-chained chunk streams (3.2, 6): per-second chunks of inputs,
// state hashes and running fight events. Each chunk commits to all earlier
// ones and to the latest counterpart chunk applied (index, hash, frame).
//
// Each chunk carries the gym library's summary form (gym::Chunk), signed with
// gym::sign_chunk by the per-launch device key, so a disconnect claim built
// from these chunks is consumed unchanged by the gym fold
// (gym::evaluate_disconnect). The summary's `prev` field holds the chain
// commitment H(previous summary hash || this chunk's payload hash), so the
// one signature covers the whole stream so far, including this payload.
#pragma once
#include <vector>

#include "gymlib/model.h"
#include "gymlib/rules.h"
#include "netlib/common.h"

namespace venom::net {

struct StateHashRec {
  uint32_t frame = 0;
  uint64_t hash = 0;
};
enum class FightEvType : uint8_t { Knockdown = 1, RoundEnd = 2, Score = 3, Clock = 4 };
struct FightEvent {
  uint32_t frame = 0;
  uint8_t type = 0;
  uint8_t a = 0;   // fighter (0/1) or round
  uint16_t b = 0;  // score or clock seconds
};

struct StreamChunk {
  gym::Chunk sum;      // signed summary (frame_last, ack, running state, final outcome)
  Hash32 prev_chunk;   // chunk_hash of the previous summary (zero for index 0)
  uint32_t frame_first = 0;
  std::vector<uint32_t> inputs;  // frame_first..sum.frame_last, one per frame
  std::vector<StateHashRec> hashes;
  std::vector<FightEvent> events;
};

constexpr uint32_t kMaxChunkInputs = 240;  // up to 4 s of 60 Hz frames
constexpr uint32_t kMaxChunkHashes = 32;
constexpr uint32_t kMaxChunkEvents = 64;
constexpr size_t kMaxChunkBytes = 4096;

Hash32 chunk_payload_hash(const ICrypto& c, const StreamChunk& k);
Hash32 chunk_commit(const ICrypto& c, const Hash32& prev_chunk, const Hash32& payload_hash);
Bytes encode_stream_chunk(const StreamChunk& k);
bool decode_stream_chunk(const Bytes& b, StreamChunk& k);
void enc_summary(Writer& w, const gym::Chunk& s);
bool dec_summary(Reader& r, gym::Chunk& s);

// Outgoing stream of one side.
class ChunkStream {
 public:
  ChunkStream(const ICrypto& c, const KeyPair& device, const gym::DeviceCert& cert, const Hash32& fight,
              uint32_t attempt)
      : c_(c), dev_(device), cert_(cert), fight_(fight), attempt_(attempt) {}
  // Inputs must be added for consecutive frames starting at 0.
  bool add_input(uint32_t frame, uint32_t input);
  void add_state_hash(uint32_t frame, uint64_t h) { hashes_.push_back({frame, h}); }
  void add_event(const FightEvent& e) { events_.push_back(e); }
  void set_running(uint8_t round, uint16_t score_a, uint16_t score_b, uint8_t kd_a, uint8_t kd_b);
  // The latest counterpart chunk applied (only ever moves forward).
  void ack(const gym::Chunk& counterpart);
  // Seals everything pending into the next chunk. `final_state` 0 = not
  // final; 1 a wins, 2 b wins, 3 draw (the side's read outcome).
  bool cut(StreamChunk& out, uint8_t final_state = 0);
  uint32_t next_frame() const { return next_frame_; }
  const std::vector<StreamChunk>& history() const { return hist_; }

 private:
  const ICrypto& c_;
  KeyPair dev_;
  gym::DeviceCert cert_;
  Hash32 fight_;
  uint32_t attempt_;
  uint32_t next_frame_ = 0;
  std::vector<uint32_t> inputs_;
  std::vector<StateHashRec> hashes_;
  std::vector<FightEvent> events_;
  uint8_t round_ = 1;
  uint16_t score_[2] = {0, 0};
  uint8_t kd_[2] = {0, 0};
  uint32_t ack_index_ = 0, ack_frame_ = 0;
  Hash32 ack_hash_;
  bool have_ack_ = false;
  Hash32 prev_;
  std::vector<StreamChunk> hist_;
};

enum class ChunkErr : uint8_t {
  Ok = 0, WrongFight, WrongSigner, BadSig, BadIndex, BadPrev, BadFrames, BadCommit, AckRegress, AfterFinal, Oversize
};
const char* chunk_err_name(ChunkErr e);

// Verifies the counterpart's incoming stream, in order.
class ChunkVerifier {
 public:
  ChunkVerifier(const ICrypto& c, const PubKey& counterpart_identity, const Hash32& fight, uint32_t attempt)
      : c_(c), who_(counterpart_identity), fight_(fight), attempt_(attempt) {}
  ChunkErr accept(const StreamChunk& k);
  const StreamChunk* latest() const { return hist_.empty() ? nullptr : &hist_.back(); }
  const std::vector<StreamChunk>& history() const { return hist_; }

 private:
  const ICrypto& c_;
  PubKey who_;
  Hash32 fight_;
  uint32_t attempt_;
  std::vector<StreamChunk> hist_;
};

// 6.3 stop frames from each side's latest signed summary.
struct StopResult {
  uint32_t stop[2] = {0, 0};  // a, b
  uint32_t band = 0;          // input delay + one chunk
  int first = -1;             // side that stopped first beyond the band, -1 tie
  bool usable[2] = {false, false};  // a side's running state counts as evidence
};
StopResult compute_stop(const gym::Chunk& latest_a, const gym::Chunk& latest_b, uint16_t input_delay,
                        uint16_t chunk_frames);

// Disconnect claim for the gym fold (6.3): co-signed setup, the counterpart's
// last signed chunk, the claimant's own last chunk.
gym::DisconnectClaimP make_disconnect_claim(const gym::Setup& setup, const StreamChunk& counterpart_last,
                                            const StreamChunk& own_last);
// Claim builder for an honest claimant: picks, from its own history, the
// latest chunk that is still evidence (frame_last within the band of the
// counterpart's last acknowledgement). Chunks signed after the opponent's
// stream ended would make the claimant's running state unusable (6.3).
gym::DisconnectClaimP make_disconnect_claim(const gym::Setup& setup, const StreamChunk& counterpart_last,
                                            const std::vector<StreamChunk>& own_history);

}  // namespace venom::net
