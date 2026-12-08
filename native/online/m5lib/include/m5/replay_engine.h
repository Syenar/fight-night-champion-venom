// Venom Online M5a: the runtime side of the game launch modes, as pure code.
//
//  - ReplayEngine (venom_replay_job=<file>): serves the title's replay hooks from a ReplayJob
//    (recorded setup image, bout seed, alignment snapshot, pads by frame), collects the produced
//    state-hash stream and outcome, and writes a ReplayOutput (venom_replay_out=<file>).
//  - SideRecorder (online fights, venom_online_replay_record): collects the setup image, bout
//    seed, alignment snapshot and consumed pads, and seals the signed sidecar at fight end.
#pragma once
#include <string>

#include "m5/replay.h"

namespace venom::m5 {

// FightSetupInfo bytes the replay writes and compares (guest offsets). The rest (vtable +0,
// inner +8..+15 [I: pointer-like, zeroed by sub_8236E9F8], +460..+491 [three members built by
// sub_8236E7B8], +496 and the string at +500) stays the game's own.
struct FsiRange {
  uint32_t off, len;
};
constexpr FsiRange kFsiRanges[] = {{4, 8}, {20, 440}, {492, 4}};
bool fsi_equal(const uint8_t* x, const uint8_t* y);  // over kFsiRanges

class ReplayEngine {
 public:
  explicit ReplayEngine(const ICrypto& c) : c_(c) {}
  bool load(const Bytes& job_bytes, std::string* err);
  bool loaded() const { return loaded_; }
  const ReplayJob& job() const { return job_; }
  // Title hooks.
  bool setup_image(uint8_t* fsi, size_t n) const;  // the recorded FightSetupInfo image
  void on_setup_seen(const uint8_t* fsi, size_t n);
  bool align_snapshot(uint8_t* buf, size_t n, size_t* used) const;
  bool pads(uint32_t frame, uint8_t* out, size_t n) const;  // false past the recorded frames
  void on_frame(uint32_t frame, uint64_t hash);
  void on_result(const ReplayOutcome& o);
  void on_abort(const std::string& why);
  bool done() const { return done_; }
  const ReplayOutput& output() const { return out_; }
  Bytes output_bytes() const { return encode_output(out_); }
  // Stops early once the replay has run past the last recorded frame plus `slack` frames.
  bool past_end(uint32_t frame, uint32_t slack = 600) const { return frame > job_.pads.size() + slack; }

 private:
  const ICrypto& c_;
  ReplayJob job_;
  ReplayOutput out_;
  bool loaded_ = false, done_ = false;
};

class SideRecorder {
 public:
  void begin(const gym::Setup& s, uint8_t side, uint8_t slot_a);
  bool active() const { return active_; }
  void set_setup_image(const uint8_t* fsi, size_t n, const uint8_t* settings, size_t sn);
  void set_seed(uint32_t seed, bool isolate) { rec_.setup.bout_seed = seed; rec_.setup.rng_isolate = isolate ? 1 : 0; }
  void set_align(const uint8_t* p, size_t n) { rec_.align.assign(p, p + (n > kMaxAlignBytes ? kMaxAlignBytes : n)); }
  void set_weight_class(uint8_t wc) { rec_.setup.weight_class = wc; }
  void add_boxer(const BoxerSnapshot& b) { if (rec_.setup.boxers.size() < 2) rec_.setup.boxers.push_back(b); }
  // Frame f's consumed PadInput[4]; frames must be consecutive from 0.
  bool add_pads(uint32_t frame, const uint8_t* p, size_t n);
  // Seals and signs at fight end; `final_chunk` = chunk_hash of the side's final summary.
  bool finish(const ICrypto& c, const KeyPair& device, const gym::DeviceCert& cert, const Hash32& final_chunk,
              SideRecording& out);
  void reset() { active_ = false; rec_ = SideRecording{}; }
  uint32_t frames() const { return uint32_t(rec_.pads.size()); }

 private:
  bool active_ = false;
  SideRecording rec_;
};

}  // namespace venom::m5
