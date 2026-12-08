// Venom Online M5: rival record exchange over the fight link (see rival_exchange.h).
#include "m5/rival_exchange.h"

namespace venom::m5 {

namespace {
enum : uint8_t { kGym = 1, kRecA = 2, kRecFull = 3, kEvents = 4, kCosigned = 5 };
Bytes msg(uint8_t t, const std::vector<Bytes>& parts) {
  Writer w;
  w.str("VENOM-M5-RIVX1");
  w.u8(t);
  w.u32(uint32_t(parts.size()));
  for (auto& p : parts) w.bytes(p);
  return w.take();
}
bool parse(const Bytes& b, uint8_t& t, std::vector<Bytes>& parts) {
  if (b.size() > 64 * 1024) return false;
  Reader r(b);
  if (r.str(32) != "VENOM-M5-RIVX1") return false;
  t = r.u8();
  const uint32_t n = r.count(4);
  for (uint32_t i = 0; i < n && r.ok(); ++i) parts.push_back(r.bytes(32 * 1024));
  return r.finish();
}
Bytes hbytes(const Hash32& h) { return Bytes(h.b.begin(), h.b.end()); }
bool hfrom(const Bytes& b, Hash32& h) {
  if (b.size() != 32) return false;
  for (size_t i = 0; i < 32; ++i) h.b[i] = b[i];
  return true;
}
// Everything both signatures cover, except the second signature.
bool same_record_body(const RivalRecord& x, const RivalRecord& y) {
  return x.ch.gym_a == y.ch.gym_a && x.ch.gym_b == y.ch.gym_b && x.ch.a == y.ch.a && x.ch.b == y.ch.b &&
         x.ch.counter == y.ch.counter && gym::encode(x.result) == gym::encode(y.result);
}
}  // namespace

bool RivalExchange::same_outcome(const gym::ResultP& x) const {
  return x.a == result_.a && x.b == result_.b && x.winner == result_.winner && x.method == result_.method &&
         x.round == result_.round && x.score_a == result_.score_a && x.score_b == result_.score_b &&
         x.attempt == result_.attempt && x.setup_hash == result_.setup_hash && x.sim_identity == result_.sim_identity &&
         x.recording_hash == result_.recording_hash;
}

std::vector<Bytes> RivalExchange::start(const gym::ResultP& result, bool we_a, uint8_t weight_class) {
  if (st_ != State::Idle) return {};
  result_ = result;
  wc_ = weight_class;
  we_a_ = we_a;
  if (s_.gym().is_zero()) {
    st_ = State::NotRival;
    why_ = "not in a gym";
    return {};
  }
  st_ = State::Running;
  std::vector<Bytes> out = {msg(kGym, {hbytes(s_.gym()), hbytes(s_.identity())})};
  std::vector<Bytes> early;
  early.swap(early_);
  for (auto& m : early)
    for (auto& o : on_message(m)) out.push_back(o);
  return out;
}

std::vector<Bytes> RivalExchange::on_gym(const Hash32& g, const PubKey& id) {
  peer_gym_ = g;
  peer_id_ = id;
  have_peer_gym_ = true;
  if (g.is_zero() || g == s_.gym()) {
    st_ = State::NotRival;
    why_ = g.is_zero() ? "opponent not in a gym" : "same gym (a gym fight, not a rival fight)";
    return {};
  }
  const PubKey me = s_.identity();
  if ((we_a_ ? result_.a : result_.b) != me || (we_a_ ? result_.b : result_.a) != id) return fail("identities");
  if (!we_a_) return {};
  // Fighter a builds the record from the M3 result.
  rec_ = RivalRecord{};
  rec_.ch.a = result_.a;
  rec_.ch.b = result_.b;
  rec_.ch.gym_a = s_.gym();
  rec_.ch.gym_b = g;
  rec_.ch.counter = uint32_t(result_.fight.prefix64() >> 32) ^ result_.attempt;
  rec_.ch.weight_class = wc_;
  rec_.result = result_;
  rec_.result.fight = rival_fight_id(c_, rec_.ch);
  if (!s_.sign_record(rec_, true)) return fail("sign (a)");
  return {msg(kRecA, {encode_rival_record(rec_)})};
}

std::vector<Bytes> RivalExchange::on_message(const Bytes& m) {
  if (st_ == State::Idle) {
    if (early_.size() < 8) early_.push_back(m);
    return {};
  }
  if (st_ != State::Running) return {};
  uint8_t t = 0;
  std::vector<Bytes> p;
  if (!parse(m, t, p)) return fail("malformed message");
  switch (t) {
    case kGym: {
      Hash32 g, id;
      if (p.size() != 2 || !hfrom(p[0], g) || !hfrom(p[1], id)) return fail("gym message");
      return on_gym(g, id);
    }
    case kRecA: {  // fighter b
      RivalRecord r;
      if (we_a_ || !have_peer_gym_ || p.size() != 1 || !decode_rival_record(p[0], r)) return fail("record (a)");
      if (r.ch.gym_a != peer_gym_ || r.ch.gym_b != s_.gym() || r.ch.a != result_.a || r.ch.b != result_.b ||
          r.result.fight != rival_fight_id(c_, r.ch) || !same_outcome(r.result) || r.ch.weight_class != wc_)
        return fail("record does not match this side's result");
      rec_ = r;
      if (!s_.sign_record(rec_, false) || !verify_rival_record(c_, rec_)) return fail("sign (b)");
      gym::MemberEvent eb;
      if (!s_.prepare(rec_, eb)) return fail("prepare (b)");
      return {msg(kRecFull, {encode_rival_record(rec_), gym::encode_event(eb)})};
    }
    case kRecFull: {  // fighter a
      RivalRecord r;
      gym::MemberEvent eb, ea;
      if (!we_a_ || p.size() != 2 || !decode_rival_record(p[0], r) || !gym::decode_event(p[1], eb))
        return fail("full record");
      if (!same_record_body(r, rec_) || r.sig_a != rec_.sig_a || !verify_rival_record(c_, r))
        return fail("full record differs from the one signed");
      rec_ = r;
      if (!s_.cosign(rec_, eb)) return fail("cosign (a)");
      if (!s_.prepare(rec_, ea)) return fail("prepare (a)");
      return {msg(kEvents, {gym::encode_event(eb), gym::encode_event(ea)})};
    }
    case kEvents: {  // fighter b
      gym::MemberEvent eb, ea;
      if (we_a_ || p.size() != 2 || !gym::decode_event(p[0], eb) || !gym::decode_event(p[1], ea)) return fail("events");
      if (!eb.has_cosig || eb.cert.identity != s_.identity()) return fail("own event not countersigned");
      if (!s_.submit(eb)) return fail("submit (b)");
      submitted_ = true;
      if (!s_.cosign(rec_, ea)) return fail("cosign (b)");
      st_ = State::Done;
      return {msg(kCosigned, {gym::encode_event(ea)})};
    }
    case kCosigned: {  // fighter a
      gym::MemberEvent ea;
      if (!we_a_ || p.size() != 1 || !gym::decode_event(p[0], ea) || !ea.has_cosig || ea.cert.identity != s_.identity())
        return fail("cosigned event");
      if (!s_.submit(ea)) return fail("submit (a)");
      submitted_ = true;
      st_ = State::Done;
      return {};
    }
    default:
      return fail("unknown message");
  }
}

}  // namespace venom::m5
