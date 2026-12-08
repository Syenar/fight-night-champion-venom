#include "netlib/chunks.h"

#include "gymlib/keys.h"
#include "gymlib/validate.h"

namespace venom::net {

const char* chunk_err_name(ChunkErr e) {
  switch (e) {
    case ChunkErr::Ok: return "ok";
    case ChunkErr::WrongFight: return "wrong-fight";
    case ChunkErr::WrongSigner: return "wrong-signer";
    case ChunkErr::BadSig: return "bad-sig";
    case ChunkErr::BadIndex: return "bad-index";
    case ChunkErr::BadPrev: return "bad-prev";
    case ChunkErr::BadFrames: return "bad-frames";
    case ChunkErr::BadCommit: return "bad-commit";
    case ChunkErr::AckRegress: return "ack-regress";
    case ChunkErr::AfterFinal: return "after-final";
    case ChunkErr::Oversize: return "oversize";
  }
  return "?";
}

Hash32 chunk_payload_hash(const ICrypto& c, const StreamChunk& k) {
  Writer w;
  w.h(k.prev_chunk);
  w.u32(k.frame_first);
  w.u32(uint32_t(k.inputs.size()));
  for (uint32_t x : k.inputs) w.u32(x);
  w.u32(uint32_t(k.hashes.size()));
  for (const auto& h : k.hashes) {
    w.u32(h.frame);
    w.u64(h.hash);
  }
  w.u32(uint32_t(k.events.size()));
  for (const auto& e : k.events) {
    w.u32(e.frame);
    w.u8(e.type);
    w.u8(e.a);
    w.u16(e.b);
  }
  return gym::hash_tagged(c, "venom.net.chunk.payload.v1", w.data());
}

Hash32 chunk_commit(const ICrypto& c, const Hash32& prev_chunk, const Hash32& payload_hash) {
  Writer w;
  w.h(prev_chunk);
  w.h(payload_hash);
  return gym::hash_tagged(c, "venom.net.chunk.commit.v1", w.data());
}

static void enc_cert(Writer& w, const gym::DeviceCert& d) {
  w.h(d.identity);
  w.h(d.device);
  w.h(d.install);
  w.u64(d.issue_counter);
  w.u8(d.slot);
  w.sig(d.sig);
}
static void dec_cert(Reader& r, gym::DeviceCert& d) {
  d.identity = r.h();
  d.device = r.h();
  d.install = r.h();
  d.issue_counter = r.u64();
  d.slot = r.u8();
  d.sig = r.sig();
}

void enc_summary(Writer& w, const gym::Chunk& s) {
  w.h(s.fight);
  w.u32(s.attempt);
  enc_cert(w, s.cert);
  w.u32(s.index);
  w.u32(s.frame_last);
  w.u32(s.ack_frame);
  w.h(s.ack_chunk);
  w.h(s.prev);
  w.u8(s.round);
  w.u16(s.score[0]);
  w.u16(s.score[1]);
  w.u8(s.kd[0]);
  w.u8(s.kd[1]);
  w.u8(s.final_state);
  w.sig(s.sig);
}

bool dec_summary(Reader& r, gym::Chunk& s) {
  s.fight = r.h();
  s.attempt = r.u32();
  dec_cert(r, s.cert);
  s.index = r.u32();
  s.frame_last = r.u32();
  s.ack_frame = r.u32();
  s.ack_chunk = r.h();
  s.prev = r.h();
  s.round = r.u8();
  s.score[0] = r.u16();
  s.score[1] = r.u16();
  s.kd[0] = r.u8();
  s.kd[1] = r.u8();
  s.final_state = r.u8();
  s.sig = r.sig();
  return r.ok() && s.final_state <= 3;
}

Bytes encode_stream_chunk(const StreamChunk& k) {
  Writer w;
  enc_summary(w, k.sum);
  w.h(k.prev_chunk);
  w.u32(k.frame_first);
  w.u32(uint32_t(k.inputs.size()));
  for (uint32_t x : k.inputs) w.u32(x);
  w.u32(uint32_t(k.hashes.size()));
  for (const auto& h : k.hashes) {
    w.u32(h.frame);
    w.u64(h.hash);
  }
  w.u32(uint32_t(k.events.size()));
  for (const auto& e : k.events) {
    w.u32(e.frame);
    w.u8(e.type);
    w.u8(e.a);
    w.u16(e.b);
  }
  return w.take();
}

bool decode_stream_chunk(const Bytes& b, StreamChunk& k) {
  k = StreamChunk();
  if (b.size() > kMaxChunkBytes) return false;
  Reader r(b);
  if (!dec_summary(r, k.sum)) return false;
  k.prev_chunk = r.h();
  k.frame_first = r.u32();
  uint32_t n = r.count(kMaxChunkInputs);
  for (uint32_t i = 0; i < n && r.ok(); ++i) k.inputs.push_back(r.u32());
  n = r.count(kMaxChunkHashes);
  for (uint32_t i = 0; i < n && r.ok(); ++i) {
    StateHashRec h;
    h.frame = r.u32();
    h.hash = r.u64();
    k.hashes.push_back(h);
  }
  n = r.count(kMaxChunkEvents);
  for (uint32_t i = 0; i < n && r.ok(); ++i) {
    FightEvent e;
    e.frame = r.u32();
    e.type = r.u8();
    e.a = r.u8();
    e.b = r.u16();
    if (e.type < 1 || e.type > 4) r.fail();
    k.events.push_back(e);
  }
  if (!r.finish()) return false;
  // Structural frame consistency.
  if (k.inputs.empty()) return false;
  if (uint64_t(k.frame_first) + k.inputs.size() - 1 != k.sum.frame_last) return false;
  for (const auto& h : k.hashes)
    if (h.frame < k.frame_first || h.frame > k.sum.frame_last) return false;
  for (const auto& e : k.events)
    if (e.frame < k.frame_first || e.frame > k.sum.frame_last) return false;
  return true;
}

bool ChunkStream::add_input(uint32_t frame, uint32_t input) {
  if (frame != next_frame_) return false;
  inputs_.push_back(input);
  ++next_frame_;
  return true;
}

void ChunkStream::set_running(uint8_t round, uint16_t sa, uint16_t sb, uint8_t ka, uint8_t kb) {
  round_ = round;
  score_[0] = sa;
  score_[1] = sb;
  kd_[0] = ka;
  kd_[1] = kb;
}

void ChunkStream::ack(const gym::Chunk& k) {
  if (have_ack_ && k.index <= ack_index_) return;
  have_ack_ = true;
  ack_index_ = k.index;
  ack_frame_ = k.frame_last;
  ack_hash_ = gym::chunk_hash(c_, k);
}

bool ChunkStream::cut(StreamChunk& out, uint8_t final_state) {
  if (inputs_.empty() || inputs_.size() > kMaxChunkInputs) return false;
  if (!hist_.empty() && hist_.back().sum.final_state != 0) return false;
  StreamChunk k;
  k.prev_chunk = prev_;
  k.frame_first = next_frame_ - uint32_t(inputs_.size());
  k.inputs.swap(inputs_);
  k.hashes.swap(hashes_);
  k.events.swap(events_);
  gym::Chunk& s = k.sum;
  s.fight = fight_;
  s.attempt = attempt_;
  s.cert = cert_;
  s.index = uint32_t(hist_.size());
  s.frame_last = next_frame_ - 1;
  s.ack_frame = ack_frame_;
  s.ack_chunk = ack_hash_;
  s.prev = chunk_commit(c_, k.prev_chunk, chunk_payload_hash(c_, k));
  s.round = round_;
  s.score[0] = score_[0];
  s.score[1] = score_[1];
  s.kd[0] = kd_[0];
  s.kd[1] = kd_[1];
  s.final_state = final_state;
  gym::sign_chunk(c_, dev_, s);
  prev_ = gym::chunk_hash(c_, s);
  hist_.push_back(k);
  out = k;
  return true;
}

ChunkErr ChunkVerifier::accept(const StreamChunk& k) {
  if (encode_stream_chunk(k).size() > kMaxChunkBytes) return ChunkErr::Oversize;
  const gym::Chunk& s = k.sum;
  if (s.fight != fight_ || s.attempt != attempt_) return ChunkErr::WrongFight;
  if (s.cert.identity != who_) return ChunkErr::WrongSigner;
  if (!gym::verify_chunk(c_, s)) return ChunkErr::BadSig;
  if (!hist_.empty() && hist_.back().sum.final_state != 0) return ChunkErr::AfterFinal;
  if (s.index != hist_.size()) return ChunkErr::BadIndex;
  Hash32 expect_prev = hist_.empty() ? Hash32{} : gym::chunk_hash(c_, hist_.back().sum);
  if (k.prev_chunk != expect_prev) return ChunkErr::BadPrev;
  uint32_t expect_first = hist_.empty() ? 0 : hist_.back().sum.frame_last + 1;
  if (k.frame_first != expect_first || k.inputs.empty() ||
      uint64_t(k.frame_first) + k.inputs.size() - 1 != s.frame_last)
    return ChunkErr::BadFrames;
  if (s.prev != chunk_commit(c_, k.prev_chunk, chunk_payload_hash(c_, k))) return ChunkErr::BadCommit;
  if (!hist_.empty() && s.ack_frame < hist_.back().sum.ack_frame) return ChunkErr::AckRegress;
  if (s.cert.device != (hist_.empty() ? s.cert.device : hist_.back().sum.cert.device)) return ChunkErr::WrongSigner;
  hist_.push_back(k);
  return ChunkErr::Ok;
}

StopResult compute_stop(const gym::Chunk& a, const gym::Chunk& b, uint16_t input_delay, uint16_t chunk_frames) {
  StopResult r;
  r.band = uint32_t(input_delay) + uint32_t(chunk_frames);
  // Stop frame: the last frame a side signed AND the counterpart acknowledges.
  r.stop[0] = a.frame_last < b.ack_frame ? a.frame_last : b.ack_frame;
  r.stop[1] = b.frame_last < a.ack_frame ? b.frame_last : a.ack_frame;
  // Chunks a side signed on its own after the opponent's stream ended do not
  // count: its running state is evidence only within the band of the
  // counterpart's acknowledgement.
  r.usable[0] = a.frame_last <= b.ack_frame + r.band;
  r.usable[1] = b.frame_last <= a.ack_frame + r.band;
  uint32_t diff = r.stop[0] > r.stop[1] ? r.stop[0] - r.stop[1] : r.stop[1] - r.stop[0];
  r.first = diff > r.band ? (r.stop[0] < r.stop[1] ? 0 : 1) : -1;
  return r;
}

gym::DisconnectClaimP make_disconnect_claim(const gym::Setup& setup, const StreamChunk& counterpart_last,
                                            const StreamChunk& own_last) {
  gym::DisconnectClaimP d;
  d.setup = setup;
  d.counterpart_last = counterpart_last.sum;
  d.own_last = own_last.sum;
  return d;
}

gym::DisconnectClaimP make_disconnect_claim(const gym::Setup& setup, const StreamChunk& counterpart_last,
                                            const std::vector<StreamChunk>& own_history) {
  uint32_t band = uint32_t(setup.input_delay) + uint32_t(setup.chunk_frames);
  uint64_t limit = uint64_t(counterpart_last.sum.ack_frame) + band;
  const StreamChunk* pick = own_history.empty() ? nullptr : &own_history.front();
  for (const StreamChunk& k : own_history)
    if (k.sum.frame_last <= limit) pick = &k;
  gym::DisconnectClaimP d;
  d.setup = setup;
  d.counterpart_last = counterpart_last.sum;
  if (pick) d.own_last = pick->sum;
  return d;
}

}  // namespace venom::net
