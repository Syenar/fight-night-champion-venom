// Venom Online M5: rival fights between gyms (see rivals.h).
#include "m5/rivals.h"

#include <set>

#include "gymlib/validate.h"
#include "m5/weight.h"

namespace venom::m5 {

namespace {
void enc_ch(Writer& w, const RivalChallenge& ch) {
  w.h(ch.gym_a);
  w.h(ch.gym_b);
  w.h(ch.a);
  w.h(ch.b);
  w.u32(ch.counter);
  w.u8(ch.weight_class);
}
bool dec_ch(Reader& r, RivalChallenge& ch) {
  ch.gym_a = r.h();
  ch.gym_b = r.h();
  ch.a = r.h();
  ch.b = r.h();
  ch.counter = r.u32();
  ch.weight_class = r.u8();
  return r.ok() && (ch.weight_class <= kWcHeavy || ch.weight_class == kWcUnknown);
}
}  // namespace

Hash32 rival_fight_id(const ICrypto& c, const RivalChallenge& ch) {
  Writer w;
  enc_ch(w, ch);
  return gym::hash_tagged(c, "venom.m5.rival.fight.v1", w.data());
}

Hash32 rival_record_hash(const ICrypto& c, const RivalRecord& r) {
  Writer w;
  enc_ch(w, r.ch);
  w.bytes(gym::encode(r.result));
  // The device certificates are not covered: each side signs before it knows the other's device, and
  // verify_rival_record checks that each certificate belongs to its fighter's identity.
  return gym::hash_tagged(c, "venom.m5.rival.record.v3", w.data());
}
void sign_rival_side(const ICrypto& c, const KeyPair& device, RivalRecord& r, bool side_a) {
  c.sign(device.sk, rival_record_hash(c, r), side_a ? r.sig_a : r.sig_b);
}
bool verify_rival_record(const ICrypto& c, const RivalRecord& r) {
  if (!(r.ch.a < r.ch.b) || r.ch.gym_a == r.ch.gym_b || r.ch.gym_a.is_zero() || r.ch.gym_b.is_zero()) return false;
  if (r.result.fight != rival_fight_id(c, r.ch) || r.result.a != r.ch.a || r.result.b != r.ch.b || r.result.winner > 2)
    return false;
  if (!gym::verify_device_cert(c, r.cert_a) || !gym::verify_device_cert(c, r.cert_b)) return false;
  if (r.cert_a.identity != r.ch.a || r.cert_b.identity != r.ch.b) return false;
  const Hash32 h = rival_record_hash(c, r);
  return c.verify(r.cert_a.device, h, r.sig_a) && c.verify(r.cert_b.device, h, r.sig_b);
}
Bytes encode_rival_record(const RivalRecord& r) {
  Writer w;
  w.str("VENOM-M5-RIVAL2");
  enc_ch(w, r.ch);
  w.bytes(gym::encode(r.result));
  gym::enc(w, r.cert_a);
  gym::enc(w, r.cert_b);
  w.sig(r.sig_a);
  w.sig(r.sig_b);
  return w.take();
}
bool decode_rival_record(const Bytes& b, RivalRecord& r) {
  if (b.size() > 8192) return false;
  Reader rd(b);
  if (rd.str(32) != "VENOM-M5-RIVAL2" || !dec_ch(rd, r.ch)) return false;
  if (!gym::decode(rd.bytes(4096), r.result)) return false;
  if (!gym::dec(rd, r.cert_a) || !gym::dec(rd, r.cert_b)) return false;
  r.sig_a = rd.sig();
  r.sig_b = rd.sig();
  return rd.finish();
}

namespace {
bool rival_payload(const RivalRecord& r, const Hash32& our_gym, bool& we_a, gym::RivalResultP& p) {
  if (our_gym == r.ch.gym_a) we_a = true;
  else if (our_gym == r.ch.gym_b) we_a = false;
  else return false;
  p.rival_gym = we_a ? r.ch.gym_b : r.ch.gym_a;
  p.fight = r.result.fight;
  p.ours = we_a ? r.ch.a : r.ch.b;
  p.theirs = we_a ? r.ch.b : r.ch.a;
  if (r.result.winner == 2) p.winner = 2;
  else p.winner = (r.result.winner == 0) == we_a ? 0 : 1;
  p.weight_class = r.ch.weight_class;  // G-M5-4: the class both members signed in the record
  return true;
}
}  // namespace

bool prepare_rival_event(const ICrypto& c, const RivalRecord& r, const Hash32& our_gym, const KeyPair& our_device,
                         const gym::DeviceCert& our_cert, uint64_t ts, gym::MemberEvent& out) {
  if (!verify_rival_record(c, r)) return false;
  bool we_a = false;
  gym::RivalResultP p;
  if (!rival_payload(r, our_gym, we_a, p)) return false;
  if (our_cert.identity != p.ours) return false;
  gym::MemberEvent e;
  e.gym = our_gym;
  e.type = gym::EvType::RivalResult;
  e.cert = our_cert;
  e.ts = ts;
  e.slot_id = p.fight;
  e.attempt = r.result.attempt;
  e.payload = gym::encode(p);
  gym::finalize_event(c, our_device, e);
  out = e;
  return true;
}

bool cosign_rival_event(const ICrypto& c, const RivalRecord& r, const KeyPair& their_device,
                        const gym::DeviceCert& their_cert, uint64_t ts, gym::MemberEvent& e) {
  if (!verify_rival_record(c, r) || e.type != gym::EvType::RivalResult) return false;
  bool we_a = false;
  gym::RivalResultP expect;
  if (!rival_payload(r, e.gym, we_a, expect)) return false;
  gym::RivalResultP got;
  if (!gym::decode(e.payload, got)) return false;
  if (got.rival_gym != expect.rival_gym || got.fight != expect.fight || got.ours != expect.ours ||
      got.theirs != expect.theirs || got.winner != expect.winner || their_cert.identity != expect.theirs ||
      e.cert.identity != expect.ours || e.slot_id != expect.fight || got.weight_class != expect.weight_class)
    return false;  // incl. the class the rival member signed in the record
  gym::cosign_event(c, their_device, their_cert, ts, e);
  return true;
}

bool rival_mirror_ok(const gym::FoldState& x, const gym::FoldState& y) {
  auto ix = x.rivals.find(y.gym);
  auto iy = y.rivals.find(x.gym);
  gym::RivalStats sx = ix == x.rivals.end() ? gym::RivalStats{} : ix->second;
  gym::RivalStats sy = iy == y.rivals.end() ? gym::RivalStats{} : iy->second;
  return sx.wins == sy.losses && sx.losses == sy.wins && sx.draws == sy.draws;
}

RivalLedger rival_ledger(const ICrypto& c, const gym::Evidence& ev, const std::vector<Hash32>& path,
                         const gym::FoldState& st) {
  RivalLedger L;
  std::set<std::pair<Hash32, PubKey>> seen;
  for (const Hash32& h : path) {
    const gym::Entry* e = ev.entry(h);
    if (!e) continue;
    for (const gym::MemberEvent& m : e->events) {
      if (m.type != gym::EvType::RivalResult || !m.has_cosig) continue;
      gym::RivalResultP p;
      if (!gym::decode(m.payload, p)) continue;
      if (p.ours != m.cert.identity || p.theirs != m.co_cert.identity) continue;  // the fold's rule (gymlib G-M5-1)
      if (!st.members.count(p.ours)) continue;
      if (!seen.insert({p.fight, p.ours}).second) continue;
      L.fights.push_back({p.fight, p.rival_gym, p.ours, p.theirs, p.winner, e->ts, event_weight_class(m)});
      RivalMemberRow& row = L.members[{p.ours, p.rival_gym}];
      row.member = p.ours;
      row.rival_gym = p.rival_gym;
      if (p.winner == 0) row.wins++;
      else if (p.winner == 1) row.losses++;
      else row.draws++;
    }
  }
  (void)c;
  return L;
}

}  // namespace venom::m5
