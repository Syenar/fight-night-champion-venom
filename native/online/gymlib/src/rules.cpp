#include "gymlib/rules.h"

#include "gymlib/validate.h"

namespace venom::gym {

namespace {
const Template kTemplates[4] = {
    // id, name, rounds, round_ms, bracket, prounds, pround_ms, bo, break, min, takeover
    {0, "Casual", 6, 2 * kDay, 4, 2, 2 * kDay, 1, 1 * kDay, 4, 7 * kDay},
    {1, "Short", 4, 36 * kHour, 2, 1, 36 * kHour, 1, 12 * kHour, 2, 4 * kDay},  // v22: 4 d takeover
    {2, "Hardcore", 10, 60 * kHour, 8, 3, 3 * kDay, 3, 2 * kDay, 8, 7 * kDay},
    {3, "Custom", 6, 2 * kDay, 4, 2, 2 * kDay, 1, 1 * kDay, 4, 7 * kDay},
};
}  // namespace

const Template& template_by_id(uint8_t id) { return kTemplates[id < 4 ? id : 0]; }
uint64_t closing_gap_min_ms() { return kGrace + kClosingWait; }
uint64_t template_total_min_ms(const Template& t) {
  return uint64_t(t.reg_rounds) * t.reg_round_ms + closing_gap_min_ms() +
         uint64_t(t.playoff_rounds) * t.playoff_round_ms + t.break_ms;
}

template <class F>
static Hash32 th(const ICrypto& c, const char* tag, F f) {
  Writer w;
  f(w);
  return hash_tagged(c, tag, w.data());
}

Hash32 season_seed(const ICrypto& c, const Hash32& r, const Hash32& anchor) {
  return th(c, "venom.gym.seed.season.v1", [&](Writer& w) {
    w.h(r);
    w.h(anchor);
  });
}
Hash32 fallback_seed(const ICrypto& c, const Hash32& ts, const Hash32& lr) {
  return th(c, "venom.gym.seed.fallback.v1", [&](Writer& w) {
    w.h(ts);
    w.h(lr);
  });
}
Hash32 fight_sim_seed(const ICrypto& c, const Hash32& ss, const Hash32& fid, const Hash32& se) {
  return th(c, "venom.gym.seed.fight.v1", [&](Writer& w) {
    w.h(ss);
    w.h(fid);
    w.h(se);
  });
}
Hash32 fight_id(const ICrypto& c, const Hash32& gym, uint32_t season, uint8_t stage, uint32_t round,
                uint32_t game, const PubKey& a, const PubKey& b) {
  return th(c, "venom.gym.fight.v1", [&](Writer& w) {
    w.h(gym);
    w.u32(season);
    w.u8(stage);
    w.u32(round);
    w.u32(game);
    w.h(a);
    w.h(b);
  });
}

int32_t expected_permille(int32_t ra, int32_t rb) {
  int32_t d = ra - rb;
  if (d > 720) d = 720;
  if (d < -720) d = -720;
  int32_t p = 500 + (d * 5) / 8;  // ~ logistic slope near 0
  if (p < 50) p = 50;
  if (p > 950) p = 950;
  return p;
}

bool simulate_fight(const ICrypto& c, uint32_t version, const Hash32& seed, int32_t ra, int32_t rb,
                    SimOutcome& out) {
  if (version != kSimVersion) return false;
  Hash32 h = th(c, "venom.gym.sim.v1", [&](Writer& w) {
    w.u32(version);
    w.h(seed);
    w.i64(ra);
    w.i64(rb);
  });
  uint32_t roll = ((uint32_t(h.b[0]) << 8) | h.b[1]) % 1000;
  uint32_t draw_roll = h.b[2] % 100;
  int32_t pa = expected_permille(ra, rb);
  if (draw_roll < 5) {
    out.winner = 2;
  } else {
    out.winner = int32_t(roll) < pa ? 0 : 1;
  }
  uint32_t m = h.b[3] % 100;
  if (out.winner == 2 || m < 55) {
    out.method = 0;
    out.round = 12;
  } else {
    out.method = m < 85 ? 1 : 2;
    out.round = uint8_t(1 + h.b[4] % 12);
  }
  uint16_t base = uint16_t(100 + h.b[5] % 20);
  uint16_t margin = uint16_t(1 + h.b[6] % 8);
  if (out.winner == 0) {
    out.score_a = base;
    out.score_b = uint16_t(base - margin);
  } else if (out.winner == 1) {
    out.score_b = base;
    out.score_a = uint16_t(base - margin);
  } else {
    out.score_a = out.score_b = base;
  }
  return true;
}

void elo_update(int32_t& ra, int32_t& rb, uint8_t winner) {
  int32_t ea = expected_permille(ra, rb);
  int32_t sa = winner == 0 ? 1000 : winner == 1 ? 0 : 500;
  int32_t delta = (32 * (sa - ea)) / 1000;
  ra += delta;
  rb -= delta;
}

const char* dc_name(DcOutcome o) {
  switch (o) {
    case DcOutcome::Invalid: return "invalid";
    case DcOutcome::ForfeitA: return "forfeit-a";
    case DcOutcome::ForfeitB: return "forfeit-b";
    case DcOutcome::VoidChargeA: return "void-charge-a";
    case DcOutcome::VoidChargeB: return "void-charge-b";
    case DcOutcome::VoidLevelTie: return "void-level-tie";
    case DcOutcome::SelfRefutingA: return "self-refuting-a";
    case DcOutcome::SelfRefutingB: return "self-refuting-b";
  }
  return "?";
}

bool disconnect_claim_well_formed(const ICrypto& c, const DisconnectClaimP& d, const PubKey& claimant,
                                  const Hash32& fight, uint32_t attempt) {
  const Setup& s = d.setup;
  if (s.fight != fight || s.attempt != attempt) return false;
  if (claimant != s.a && claimant != s.b) return false;
  if (!verify_setup(c, s)) return false;
  const PubKey& other = claimant == s.a ? s.b : s.a;
  const Chunk& cp = d.counterpart_last;
  const Chunk& own = d.own_last;
  if (cp.cert.identity != other || own.cert.identity != claimant) return false;
  if (cp.fight != fight || own.fight != fight || cp.attempt != attempt || own.attempt != attempt) return false;
  return verify_chunk(c, cp) && verify_chunk(c, own);
}

static int behind_by(const Chunk& k) {
  // returns -1 level, 0 a behind, 1 b behind according to this chunk's state
  if (k.kd[0] != k.kd[1]) return k.kd[0] > k.kd[1] ? 0 : 1;
  if (k.score[0] != k.score[1]) return k.score[0] < k.score[1] ? 0 : 1;
  return -1;
}

int behind_side(const Chunk& by_a, const Chunk& by_b) {
  // a judged by b's chunk; b judged by a's chunk.
  bool a_behind = behind_by(by_b) == 0;
  bool b_behind = behind_by(by_a) == 1;
  if (a_behind && !b_behind) return 0;
  if (b_behind && !a_behind) return 1;
  return -1;
}

DcOutcome evaluate_disconnect(const ICrypto& c, const std::vector<DisconnectClaimP>& claims,
                              const std::vector<PubKey>& claimants, StopInfo* info) {
  if (claims.empty() || claims.size() != claimants.size()) return DcOutcome::Invalid;
  const Setup& s = claims[0].setup;
  const Chunk* latest[2] = {nullptr, nullptr};
  auto consider = [&](const Chunk& k) {
    int side = k.cert.identity == s.a ? 0 : 1;
    if (!latest[side] || k.index > latest[side]->index ||
        (k.index == latest[side]->index && chunk_hash(c, k) < chunk_hash(c, *latest[side])))
      latest[side] = &k;
  };
  for (size_t i = 0; i < claims.size(); ++i) {
    consider(claims[i].counterpart_last);
    consider(claims[i].own_last);
  }
  if (!latest[0] || !latest[1]) return DcOutcome::Invalid;
  // Signed final outcomes: a side that signed its own loss forfeits.
  for (size_t i = 0; i < claims.size(); ++i) {
    int cl = claimants[i] == s.a ? 0 : 1;
    const Chunk& own = claims[i].own_last;
    if (own.final_state == (cl == 0 ? 2 : 1)) return cl == 0 ? DcOutcome::SelfRefutingA : DcOutcome::SelfRefutingB;
  }
  for (int side = 0; side < 2; ++side) {
    if (latest[side]->final_state == (side == 0 ? 2 : 1)) return side == 0 ? DcOutcome::ForfeitA : DcOutcome::ForfeitB;
  }
  StopInfo si;
  si.band = uint32_t(s.input_delay) + uint32_t(s.chunk_frames);
  // Stop frame: last frame a side signed AND the counterpart acknowledges.
  si.stop[0] = latest[0]->frame_last < latest[1]->ack_frame ? latest[0]->frame_last : latest[1]->ack_frame;
  si.stop[1] = latest[1]->frame_last < latest[0]->ack_frame ? latest[1]->frame_last : latest[0]->ack_frame;
  // A side's running state is evidence against the other side only if the
  // other side acknowledged it (within the band): trailing self-signed chunks
  // after the opponent's stream ended never count (6.3).
  bool usable_a = latest[0]->frame_last <= latest[1]->ack_frame + si.band;
  bool usable_b = latest[1]->frame_last <= latest[0]->ack_frame + si.band;
  {
    bool a_behind = usable_b && behind_by(*latest[1]) == 0;
    bool b_behind = usable_a && behind_by(*latest[0]) == 1;
    si.behind = (a_behind && !b_behind) ? 0 : (b_behind && !a_behind) ? 1 : -1;
  }
  if (info) *info = si;
  uint32_t diff = si.stop[0] > si.stop[1] ? si.stop[0] - si.stop[1] : si.stop[1] - si.stop[0];
  if (diff > si.band) {
    int first = si.stop[0] < si.stop[1] ? 0 : 1;
    if (si.behind == first) return first == 0 ? DcOutcome::ForfeitA : DcOutcome::ForfeitB;
    return first == 0 ? DcOutcome::VoidChargeA : DcOutcome::VoidChargeB;
  }
  if (si.behind == 0) return DcOutcome::ForfeitA;
  if (si.behind == 1) return DcOutcome::ForfeitB;
  return DcOutcome::VoidLevelTie;
}

bool pending_claim_self_refuting(const ICrypto& c, const PendingClaimP& p, const PubKey& claimant) {
  const Chunk& k = p.own_final;
  if (k.cert.identity != claimant || !verify_chunk(c, k) || k.fight != p.fight) return false;
  if (k.final_state == 0) return false;
  uint8_t signed_winner = uint8_t(k.final_state - 1);  // 0 a, 1 b, 2 draw
  return signed_winner != p.claimed_winner;
}

}  // namespace venom::gym
