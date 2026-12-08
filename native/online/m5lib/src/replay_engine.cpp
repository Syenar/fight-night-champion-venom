// Venom Online M5a: launch-mode engines (see replay_engine.h).
#include "m5/replay_engine.h"

#include <cstring>

namespace venom::m5 {

bool fsi_equal(const uint8_t* x, const uint8_t* y) {
  for (const FsiRange& r : kFsiRanges)
    if (std::memcmp(x + r.off, y + r.off, r.len) != 0) return false;
  return true;
}

bool ReplayEngine::load(const Bytes& b, std::string* err) {
  if (!decode_job(b, job_)) {
    if (err) *err = "replay job does not decode";
    return false;
  }
  if (job_.pads.empty()) {
    if (err) *err = "replay job has no frames";
    return false;
  }
  out_ = ReplayOutput{};
  loaded_ = true;
  done_ = false;
  return true;
}

bool ReplayEngine::setup_image(uint8_t* fsi, size_t n) const {
  if (!loaded_ || n != kFsiBytes || job_.fsi.size() != kFsiBytes) return false;
  for (const FsiRange& r : kFsiRanges) std::memcpy(fsi + r.off, job_.fsi.data() + r.off, r.len);
  return true;
}

void ReplayEngine::on_setup_seen(const uint8_t* fsi, size_t n) {
  if (!loaded_) return;
  if (n == kFsiBytes && fsi_equal(fsi, job_.fsi.data())) {
    out_.setup_seen = job_.setup_hash;
  } else {
    Writer w;
    w.raw(fsi, n);
    out_.setup_seen = gym::hash_tagged(c_, "venom.m5.replay.seen.v1", w.data());
  }
}

bool ReplayEngine::align_snapshot(uint8_t* buf, size_t n, size_t* used) const {
  if (!loaded_ || job_.align.empty() || job_.align.size() > n) return false;
  std::memcpy(buf, job_.align.data(), job_.align.size());
  if (used) *used = job_.align.size();
  return true;
}

bool ReplayEngine::pads(uint32_t frame, uint8_t* out, size_t n) const {
  if (!loaded_ || n != kPadBytes || frame >= job_.pads.size()) return false;
  std::memcpy(out, job_.pads[frame].p.data(), kPadBytes);
  return true;
}

void ReplayEngine::on_frame(uint32_t frame, uint64_t hash) {
  if (!loaded_ || done_) return;
  out_.hashes[frame] = hash;
  out_.frames = frame + 1;
}

void ReplayEngine::on_result(const ReplayOutcome& o) {
  if (!loaded_ || done_) return;
  out_.outcome = o;
  out_.completed = true;
  done_ = true;
}

void ReplayEngine::on_abort(const std::string& why) {
  if (!loaded_ || done_) return;
  out_.completed = false;
  out_.error = why;
  done_ = true;
}

void SideRecorder::begin(const gym::Setup& s, uint8_t side, uint8_t slot_a) {
  rec_ = SideRecording{};
  rec_.side = side;
  rec_.setup.setup = s;
  rec_.setup.slot_a = slot_a;
  active_ = true;
}

void SideRecorder::set_setup_image(const uint8_t* fsi, size_t n, const uint8_t* settings, size_t sn) {
  if (n == kFsiBytes) rec_.setup.fsi.assign(fsi, fsi + n);
  if (settings && sn == kSettingsBytes) rec_.setup.settings.assign(settings, settings + sn);
}

bool SideRecorder::add_pads(uint32_t frame, const uint8_t* p, size_t n) {
  if (!active_ || n != kPadBytes || frame != rec_.pads.size() || frame >= kMaxFrames) return false;
  PadFrame f;
  std::memcpy(f.p.data(), p, kPadBytes);
  rec_.pads.push_back(f);
  return true;
}

bool SideRecorder::finish(const ICrypto& c, const KeyPair& device, const gym::DeviceCert& cert, const Hash32& final_chunk,
                          SideRecording& out) {
  if (!active_ || rec_.pads.empty() || rec_.setup.fsi.size() != kFsiBytes) return false;
  rec_.cert = cert;
  rec_.final_chunk = final_chunk;
  sign_side_recording(c, device, rec_);
  out = rec_;
  active_ = false;
  return true;
}

}  // namespace venom::m5
