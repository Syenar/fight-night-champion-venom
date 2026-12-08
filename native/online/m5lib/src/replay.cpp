// Venom Online M5a: recording codec, verification, replay jobs and the harness (see replay.h).
#include "m5/replay.h"

#include <algorithm>
#include <cstdio>

#include "gymlib/validate.h"

namespace venom::m5 {

namespace {
constexpr uint32_t kMaxBoxers = 2;
constexpr uint32_t kMaxChunks = kMaxFrames / 30 + 16;

void enc_boxer(Writer& w, const BoxerSnapshot& b) {
  w.u8(b.corner);
  w.u32(b.roster_id);
  w.h(b.record_hash);
  w.bytes(b.record);
}
bool dec_boxer(Reader& r, BoxerSnapshot& b) {
  b.corner = r.u8();
  b.roster_id = r.u32();
  b.record_hash = r.h();
  b.record = r.bytes(uint32_t(kMaxBoxerRecord));
  return r.ok() && b.corner < 2;
}

// Pads: per frame a flag byte (0 = same as previous frame, 1 = sparse XOR, 2 = full), so a
// one-hour fight of mostly idle pads stays small.
void enc_pads(Writer& w, const std::vector<PadFrame>& pads) {
  w.u32(uint32_t(pads.size()));
  PadFrame prev;
  for (const PadFrame& f : pads) {
    std::vector<uint8_t> idx;
    for (size_t i = 0; i < kPadBytes; ++i)
      if (f.p[i] != prev.p[i]) idx.push_back(uint8_t(i & 0xFF)), idx.push_back(uint8_t(i >> 8));
    const size_t nchg = idx.size() / 2;
    if (nchg == 0) {
      w.u8(0);
    } else if (nchg * 3 < kPadBytes) {
      w.u8(1);
      w.u16(uint16_t(nchg));
      for (size_t k = 0; k < nchg; ++k) {
        const size_t i = size_t(idx[2 * k]) | (size_t(idx[2 * k + 1]) << 8);
        w.u16(uint16_t(i));
        w.u8(f.p[i]);
      }
    } else {
      w.u8(2);
      w.raw(f.p.data(), kPadBytes);
    }
    prev = f;
  }
}
bool dec_pads(Reader& r, std::vector<PadFrame>& pads) {
  const uint32_t n = r.count(kMaxFrames);
  if (!r.ok()) return false;
  pads.clear();
  pads.reserve(n);
  PadFrame cur;
  for (uint32_t k = 0; k < n && r.ok(); ++k) {
    const uint8_t flag = r.u8();
    if (flag == 1) {
      const uint16_t nchg = r.u16();
      if (nchg == 0 || nchg * 3 >= kPadBytes) return false;
      uint32_t last = 0;
      for (uint16_t j = 0; j < nchg && r.ok(); ++j) {
        const uint16_t i = r.u16();
        if (i >= kPadBytes || (j && i <= last)) return false;  // strictly increasing (canonical)
        last = i;
        cur.p[i] = r.u8();
      }
    } else if (flag == 2) {
      for (size_t i = 0; i < kPadBytes; ++i) cur.p[i] = r.u8();
    } else if (flag != 0) {
      return false;
    }
    pads.push_back(cur);
  }
  return r.ok();
}

void enc_side_core(Writer& w, const SideRecording& s) {
  w.u8(s.side);
  gym::enc(w, s.cert);
  enc_setup(w, s.setup);
  w.bytes(s.align);
  enc_pads(w, s.pads);
  w.h(s.final_chunk);
}

void enc_hashes(Writer& w, const std::map<uint32_t, uint64_t>& m) {
  w.u32(uint32_t(m.size()));
  for (auto& kv : m) {
    w.u32(kv.first);
    w.u64(kv.second);
  }
}
bool dec_hashes(Reader& r, std::map<uint32_t, uint64_t>& m) {
  const uint32_t n = r.count(kMaxFrames);
  m.clear();
  uint32_t last = 0;
  for (uint32_t i = 0; i < n && r.ok(); ++i) {
    const uint32_t f = r.u32();
    if (i && f <= last) return false;
    last = f;
    m[f] = r.u64();
  }
  return r.ok();
}
}  // namespace

// ---------------------------------------------------------------- setup
void enc_setup(Writer& w, const ReplaySetup& s) {
  gym::enc(w, s.setup);
  w.bytes(s.fsi);
  w.bytes(s.settings);
  w.u32(s.bout_seed);
  w.u8(s.rng_isolate);
  w.u8(s.slot_a);
  w.u32(uint32_t(s.boxers.size()));
  for (auto& b : s.boxers) enc_boxer(w, b);
  w.u8(s.weight_class);
}
bool dec_setup(Reader& r, ReplaySetup& s) {
  if (!gym::dec(r, s.setup)) return false;
  s.fsi = r.bytes(uint32_t(kFsiBytes));
  s.settings = r.bytes(uint32_t(kSettingsBytes));
  s.bout_seed = r.u32();
  s.rng_isolate = r.u8();
  s.slot_a = r.u8();
  const uint32_t n = r.count(kMaxBoxers);
  s.boxers.assign(n, BoxerSnapshot{});
  for (uint32_t i = 0; i < n && r.ok(); ++i)
    if (!dec_boxer(r, s.boxers[i])) return false;
  s.weight_class = r.u8();
  return r.ok() && (s.weight_class <= 2 || s.weight_class == 0xFF) && s.fsi.size() == kFsiBytes && (s.settings.empty() || s.settings.size() == kSettingsBytes) &&
         s.rng_isolate <= 1 && s.slot_a <= 1;
}
Hash32 replay_setup_hash(const ICrypto& c, const ReplaySetup& s) {
  Writer w;
  // Boxer records count only through their hashes (a verifier may hold a record by hash).
  ReplaySetup t = s;
  for (auto& b : t.boxers) b.record.clear();
  enc_setup(w, t);
  return gym::hash_tagged(c, "venom.m5.replay.setup.v1", w.data());
}

// ---------------------------------------------------------------- side recording
Hash32 side_recording_hash(const ICrypto& c, const SideRecording& s) {
  Writer w;
  SideRecording t = s;
  for (auto& b : t.setup.boxers) b.record.clear();
  enc_side_core(w, t);
  return gym::hash_tagged(c, "venom.m5.replay.side.v1", w.data());
}
void sign_side_recording(const ICrypto& c, const KeyPair& device, SideRecording& s) {
  c.sign(device.sk, side_recording_hash(c, s), s.sig);
}
Bytes encode_side_recording(const SideRecording& s) {
  Writer w;
  w.str("VENOM-M5-SIDE2");
  enc_side_core(w, s);
  w.sig(s.sig);
  return w.take();
}
bool decode_side_recording(const Bytes& b, SideRecording& s) {
  if (b.size() > kMaxRecordingBytes) return false;
  Reader r(b);
  if (r.str(32) != "VENOM-M5-SIDE2") return false;
  s.side = r.u8();
  if (!gym::dec(r, s.cert) || !dec_setup(r, s.setup)) return false;
  s.align = r.bytes(uint32_t(kMaxAlignBytes));
  if (!dec_pads(r, s.pads)) return false;
  s.final_chunk = r.h();
  s.sig = r.sig();
  return r.finish() && s.side <= 1;
}

// ---------------------------------------------------------------- recording
Bytes encode_recording(const Recording& rec) {
  Writer w;
  w.str("VENOM-M5-REC1");
  gym::enc(w, rec.setup);
  for (int s = 0; s < 2; ++s) {
    w.u32(uint32_t(rec.chunks[s].size()));
    for (auto& k : rec.chunks[s]) w.bytes(net::encode_stream_chunk(k));
  }
  for (int s = 0; s < 2; ++s) {
    w.u8(rec.has_side[s] ? 1 : 0);
    if (rec.has_side[s]) w.bytes(encode_side_recording(rec.side[s]));
  }
  return w.take();
}
bool decode_recording(const Bytes& b, Recording& rec) {
  if (b.size() > kMaxRecordingBytes) return false;
  Reader r(b);
  if (r.str(32) != "VENOM-M5-REC1") return false;
  if (!gym::dec(r, rec.setup)) return false;
  for (int s = 0; s < 2; ++s) {
    const uint32_t n = r.count(kMaxChunks);
    rec.chunks[s].clear();
    for (uint32_t i = 0; i < n && r.ok(); ++i) {
      net::StreamChunk k;
      if (!net::decode_stream_chunk(r.bytes(uint32_t(net::kMaxChunkBytes)), k)) return false;
      rec.chunks[s].push_back(std::move(k));
    }
  }
  for (int s = 0; s < 2; ++s) {
    rec.has_side[s] = r.boolean();
    if (rec.has_side[s] && !decode_side_recording(r.bytes(uint32_t(kMaxRecordingBytes)), rec.side[s])) return false;
  }
  return r.finish();
}

Hash32 recording_hash(const ICrypto& c, const Recording& r) {
  Writer w;
  w.str("venom-m3-recording/v1");
  for (int s = 0; s < 2; ++s) w.h(r.chunks[s].empty() ? Hash32{} : gym::chunk_hash(c, r.chunks[s].back().sum));
  return c.hash(w.data());
}

VerifiedRecording verify_recording(const ICrypto& c, const Recording& r) {
  VerifiedRecording v;
  v.setup_ok = gym::verify_setup(c, r.setup);
  v.rec_hash = recording_hash(c, r);
  const Hash32 sh = gym::setup_hash(c, r.setup);
  for (int s = 0; s < 2; ++s) {
    const PubKey who = s == 0 ? r.setup.a : r.setup.b;
    net::ChunkVerifier ver(c, who, r.setup.fight, r.setup.attempt);
    v.stream_ok[s] = !r.chunks[s].empty();
    for (auto& k : r.chunks[s]) {
      const net::ChunkErr e = ver.accept(k);
      if (e != net::ChunkErr::Ok) {
        v.stream_ok[s] = false;
        v.stream_err[s] = e;
        break;
      }
      for (auto& h : k.hashes) v.hashes[s][h.frame] = h.hash;
      v.last_frame[s] = k.sum.frame_last;
      if (k.sum.final_state) v.final_state[s] = k.sum.final_state;
    }
    if (!r.has_side[s]) {
      v.side_err[s] = "no sidecar";
      continue;
    }
    const SideRecording& sr = r.side[s];
    const char* err = nullptr;
    if (sr.side != s) err = "side index";
    else if (!gym::verify_device_cert(c, sr.cert) || sr.cert.identity != who) err = "certificate";
    else if (!c.verify(sr.cert.device, side_recording_hash(c, sr), sr.sig)) err = "signature";
    else if (gym::setup_hash(c, sr.setup.setup) != sh) err = "setup differs from the co-signed setup";
    else if (r.chunks[s].empty() || gym::chunk_hash(c, r.chunks[s].back().sum) != sr.final_chunk)
      err = "not bound to the final signed chunk";
    else if (sr.pads.empty()) err = "no frames";
    else {
      for (auto& b : sr.setup.boxers)
        if (!b.record.empty() && gym::hash_tagged(c, "venom.m5.boxer.v1", b.record) != b.record_hash) err = "boxer record hash";
    }
    if (err) v.side_err[s] = err;
    else v.side_ok[s] = true;
  }
  return v;
}

// ---------------------------------------------------------------- job / output
Bytes encode_job(const ReplayJob& j) {
  Writer w;
  w.str("VENOM-M5-REPLAYJOB1");
  w.h(j.fight);
  w.u32(j.attempt);
  w.u8(j.side);
  w.bytes(j.fsi);
  w.bytes(j.settings);
  w.u32(j.bout_seed);
  w.u8(j.rng_isolate);
  w.u8(j.slot_a);
  w.bytes(j.align);
  enc_pads(w, j.pads);
  enc_hashes(w, j.expect);
  w.u32(uint32_t(j.boxers.size()));
  for (auto& b : j.boxers) enc_boxer(w, b);
  w.h(j.setup_hash);
  return w.take();
}
bool decode_job(const Bytes& b, ReplayJob& j) {
  if (b.size() > kMaxRecordingBytes) return false;
  Reader r(b);
  if (r.str(32) != "VENOM-M5-REPLAYJOB1") return false;
  j.fight = r.h();
  j.attempt = r.u32();
  j.side = r.u8();
  j.fsi = r.bytes(uint32_t(kFsiBytes));
  j.settings = r.bytes(uint32_t(kSettingsBytes));
  j.bout_seed = r.u32();
  j.rng_isolate = r.u8();
  j.slot_a = r.u8();
  j.align = r.bytes(uint32_t(kMaxAlignBytes));
  if (!dec_pads(r, j.pads) || !dec_hashes(r, j.expect)) return false;
  const uint32_t n = r.count(kMaxBoxers);
  j.boxers.assign(n, BoxerSnapshot{});
  for (uint32_t i = 0; i < n && r.ok(); ++i)
    if (!dec_boxer(r, j.boxers[i])) return false;
  j.setup_hash = r.h();
  return r.finish() && j.fsi.size() == kFsiBytes && j.side <= 1 && j.slot_a <= 1 && j.rng_isolate <= 1;
}
ReplayJob make_job(const ICrypto& c, const Recording& r, int side) {
  const SideRecording& s = r.side[side];
  ReplayJob j;
  j.fight = r.setup.fight;
  j.attempt = r.setup.attempt;
  j.side = uint8_t(side);
  j.fsi = s.setup.fsi;
  j.settings = s.setup.settings;
  j.bout_seed = s.setup.bout_seed;
  j.rng_isolate = s.setup.rng_isolate;
  j.slot_a = s.setup.slot_a;
  j.align = s.align;
  j.pads = s.pads;
  for (auto& k : r.chunks[side])
    for (auto& h : k.hashes) j.expect[h.frame] = h.hash;
  j.boxers = s.setup.boxers;
  j.setup_hash = replay_setup_hash(c, s.setup);
  return j;
}

Bytes encode_output(const ReplayOutput& o) {
  Writer w;
  w.str("VENOM-M5-REPLAYOUT1");
  w.u8(o.completed ? 1 : 0);
  w.str(o.error);
  w.u32(o.frames);
  enc_hashes(w, o.hashes);
  w.u32(uint32_t(o.outcome.winner));
  w.u32(uint32_t(o.outcome.decision));
  w.u32(o.outcome.end_reason);
  w.u32(o.outcome.round);
  w.u32(o.outcome.kd[0]);
  w.u32(o.outcome.kd[1]);
  w.h(o.setup_seen);
  return w.take();
}
bool decode_output(const Bytes& b, ReplayOutput& o) {
  Reader r(b);
  if (r.str(32) != "VENOM-M5-REPLAYOUT1") return false;
  o.completed = r.boolean();
  o.error = r.str(512);
  o.frames = r.u32();
  if (!dec_hashes(r, o.hashes)) return false;
  o.outcome.winner = int32_t(r.u32());
  o.outcome.decision = int32_t(r.u32());
  o.outcome.end_reason = r.u32();
  o.outcome.round = r.u32();
  o.outcome.kd[0] = r.u32();
  o.outcome.kd[1] = r.u32();
  o.setup_seen = r.h();
  return r.finish();
}

// ---------------------------------------------------------------- comparison
Divergence first_divergence(const std::map<uint32_t, uint64_t>& expected, const std::map<uint32_t, uint64_t>& got) {
  Divergence d;
  const uint32_t got_last = got.empty() ? 0 : got.rbegin()->first;
  for (auto& kv : expected) {
    auto it = got.find(kv.first);
    if (it == got.end()) {
      if (got.empty() || kv.first > got_last) {  // the replay ended (or produced nothing) before this frame
        d.diverged = d.missing = true;
        d.frame = kv.first;
        d.expected = kv.second;
        return d;
      }
      continue;  // the runner did not sample this frame
    }
    d.compared++;
    if (it->second != kv.second) {
      d.diverged = true;
      d.frame = kv.first;
      d.expected = kv.second;
      d.got = it->second;
      return d;
    }
  }
  return d;
}

uint8_t outcome_final_state(const ReplayOutcome& o, uint8_t slot_a) {
  if (o.winner == -1) return 3;
  if (o.winner < 0) return 0;
  return uint32_t(o.winner) == slot_a ? 1 : 2;
}

namespace {
// ux-fix desync-pads: per-process PadInput words (+28 camera yaw, +40 local input time, +48 auto-repeat
// mask; the state hash masks the same words). The sides' sidecars differ there without any divergence.
bool pad_local_byte(size_t i) {
  const size_t o = (i % 56) & ~size_t(3);
  return o == 28 || o == 40 || o == 48;
}
bool pads_differ(const PadFrame& a, const PadFrame& b, int* slot) {
  for (size_t i = 0; i < kPadBytes; ++i)
    if (!pad_local_byte(i) && a.p[i] != b.p[i]) {
      if (slot) *slot = int(i / 56);
      return true;
    }
  return false;
}

bool earlier(const Divergence& x, const Divergence& y) { return x.diverged && (!y.diverged || x.frame < y.frame); }

void decide(HarnessReport& h, int side, const char* why) {
  h.verdict = Verdict::Diverged;
  h.diverged_side = side;
  h.reason = why;
}
}  // namespace

HarnessReport run_harness(const ICrypto& c, const Recording& r, IReplayRunner& runner) {
  HarnessReport h;
  const VerifiedRecording v = verify_recording(c, r);
  h.rec_hash = v.rec_hash;
  h.cross = first_divergence(v.hashes[0], v.hashes[1]);
  if (!v.setup_ok) {
    h.reason = "co-signed setup invalid";
    return h;
  }
  if (!v.stream_ok[0] || !v.stream_ok[1]) {
    h.reason = std::string("signed stream invalid: a=") + net::chunk_err_name(v.stream_err[0]) +
               " b=" + net::chunk_err_name(v.stream_err[1]);
    return h;
  }
  if (!v.side_ok[0] && !v.side_ok[1]) {
    h.reason = "no valid replay sidecar (a: " + v.side_err[0] + "; b: " + v.side_err[1] + ")";
    return h;
  }
  // Pad streams: identical sidecars need one run.
  bool same = v.side_ok[0] && v.side_ok[1] &&
              replay_setup_hash(c, r.side[0].setup) == replay_setup_hash(c, r.side[1].setup) &&
              r.side[0].align == r.side[1].align;
  if (v.side_ok[0] && v.side_ok[1]) {
    const size_t n = std::min(r.side[0].pads.size(), r.side[1].pads.size());
    for (size_t f = 0; f < n; ++f) {
      if (r.side[0].pads[f] != r.side[1].pads[f]) same = false;  // a run per side (each replays its own words)
      int slot = -1;
      if (pads_differ(r.side[0].pads[f], r.side[1].pads[f], &slot)) {
        h.pad_mismatch_frame = int(f);
        h.pad_mismatch_slot = slot;
        break;
      }
    }
    if (h.pad_mismatch_frame < 0 && r.side[0].pads.size() != r.side[1].pads.size()) same = false;
  }
  ReplayOutput out[2];
  for (int s = 0; s < 2; ++s) {
    if (!v.side_ok[s]) continue;
    if (s == 1 && same) {
      out[1] = out[0];
    } else {
      const ReplayJob job = make_job(c, r, s);
      h.runs++;
      if (!runner.run(job, out[s]) || !out[s].completed) {
        h.reason = "runner failed on side " + std::string(s ? "b" : "a") + ": " + out[s].error;
        return h;
      }
      if (out[s].setup_seen != Hash32{} && out[s].setup_seen != job.setup_hash) {
        h.reason = "the game did not reach the recorded setup (setup hash differs at alignment)";
        return h;
      }
    }
    h.replayed[s] = true;
    h.own[s] = first_divergence(v.hashes[s], out[s].hashes);
    h.vs_other[s] = first_divergence(v.hashes[1 - s], out[s].hashes);
    const uint8_t fs = outcome_final_state(out[s].outcome, r.side[s].setup.slot_a);
    h.outcome_ok[s] = !v.final_state[s] || v.final_state[s] == fs;
  }

  if (h.replayed[0] && h.replayed[1] && same) {
    const Divergence& da = h.own[0];
    const Divergence& db = h.own[1];
    if (!da.diverged && !db.diverged) {
      if (!h.outcome_ok[0] && h.outcome_ok[1]) decide(h, 0, "a's signed outcome contradicts the replay");
      else if (!h.outcome_ok[1] && h.outcome_ok[0]) decide(h, 1, "b's signed outcome contradicts the replay");
      else if (!h.outcome_ok[0]) h.reason = "both signed outcomes contradict the replay";
      else {
        h.verdict = Verdict::Consistent;
        h.reason = "replay reproduces both signed hash streams and outcomes";
      }
    } else if (earlier(da, db)) {
      decide(h, 0, "a's signed hashes diverge from the replay first");
    } else if (earlier(db, da)) {
      decide(h, 1, "b's signed hashes diverge from the replay first");
    } else {
      h.reason = "both signed streams diverge from the replay at the same frame (replay environment differs)";
    }
  } else if (h.replayed[0] && h.replayed[1]) {
    const bool oka = !h.own[0].diverged, okb = !h.own[1].diverged;
    if (oka && okb) {
      // Both simulations were honest on their own inputs; the inputs differed. The owner of the
      // first differing pad slot is authoritative for it; the other side altered its view.
      const int owner = h.pad_mismatch_slot < 0 ? -1
                        : h.pad_mismatch_slot == r.side[0].setup.slot_a ? 0
                        : h.pad_mismatch_slot == (1 - r.side[0].setup.slot_a) ? 1 : -1;
      if (owner >= 0) decide(h, 1 - owner, "input streams differ; the non-owner's view of the owner's pad deviates");
      else h.reason = "input streams differ outside the fighters' pad slots";
    } else if (!oka && okb) {
      decide(h, 0, "a's own replay does not reproduce a's signed hashes");
    } else if (oka && !okb) {
      decide(h, 1, "b's own replay does not reproduce b's signed hashes");
    } else if (earlier(h.own[0], h.own[1])) {
      decide(h, 0, "neither replay reproduces its side; a diverges first");
    } else if (earlier(h.own[1], h.own[0])) {
      decide(h, 1, "neither replay reproduces its side; b diverges first");
    } else {
      h.reason = "neither replay reproduces its side at the same frame";
    }
  } else {
    const int s = h.replayed[0] ? 0 : 1;
    if (h.own[s].diverged) decide(h, s, "the only sidecar does not reproduce its own signed hashes");
    else if (h.vs_other[s].diverged || !h.outcome_ok[s])
      decide(h, 1 - s, "the other side's signed hashes diverge from a replay that reproduces this side");
    else {
      h.verdict = Verdict::Consistent;
      h.reason = "one sidecar; its replay reproduces both signed hash streams";
    }
  }
  if (h.verdict == Verdict::Diverged) h.diverged = h.diverged_side == 0 ? r.setup.a : r.setup.b;
  return h;
}

std::string report_text(const HarnessReport& h) {
  static const char* names[] = {"consistent", "diverged", "inconclusive"};
  char buf[512];
  std::string s = std::string("verdict ") + names[int(h.verdict)];
  if (h.verdict == Verdict::Diverged) s += std::string(" side ") + (h.diverged_side == 0 ? "a" : "b");
  s += " (" + h.reason + ")";
  for (int i = 0; i < 2; ++i) {
    if (!h.replayed[i]) continue;
    std::snprintf(buf, sizeof(buf), "; replay %c vs own: %s at frame %u (%u compared), vs other: %s at frame %u",
                  i ? 'b' : 'a', h.own[i].diverged ? (h.own[i].missing ? "ended" : "diverges") : "matches",
                  h.own[i].frame, h.own[i].compared, h.vs_other[i].diverged ? "diverges" : "matches", h.vs_other[i].frame);
    s += buf;
  }
  std::snprintf(buf, sizeof(buf), "; signed a vs b: %s at frame %u; pad streams: %s", h.cross.diverged ? "diverge" : "agree",
                h.cross.frame, h.pad_mismatch_frame < 0 ? "agree" : ("differ at frame " + std::to_string(h.pad_mismatch_frame)).c_str());
  s += buf;
  return s;
}

}  // namespace venom::m5
