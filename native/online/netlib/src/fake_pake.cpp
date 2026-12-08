#include "netlib/fake_pake.h"

namespace venom::net {

static Hash32 mask_of(const ICrypto& c, const Bytes& pw, const Hash32& sid) {
  Writer w;
  w.bytes(pw);
  w.h(sid);
  return gym::hash_tagged(c, "venom.fake.cpace.gen", w.data());
}

bool FakePake::start(const Bytes& password, const Hash32& sid, bool initiator, PakeState& st, Bytes& msg) noexcept {
  st = PakeState();
  st.initiator = initiator;
  st.sid = sid;
  st.password = password;
  if (!c_.keygen(r_.h32(), st.eph_sk, st.eph_pk)) return false;
  Hash32 m = mask_of(c_, password, sid);
  msg.assign(32, 0);
  for (int i = 0; i < 32; ++i) msg[i] = uint8_t(st.eph_pk.b[i] ^ m.b[i]);
  st.my_msg = msg;
  return true;
}

bool FakePake::finish(PakeState& st, const Bytes& peer_msg, Hash32& isk) noexcept {
  if (peer_msg.size() != 32) return false;
  Hash32 m = mask_of(c_, st.password, st.sid);
  PubKey peer;
  for (int i = 0; i < 32; ++i) peer.b[i] = uint8_t(peer_msg[i] ^ m.b[i]);
  Hash32 shared;
  if (!c_.dh(st.eph_sk, peer, shared)) return false;
  Writer w;
  w.h(shared);
  w.h(st.sid);
  if (st.initiator) {
    w.bytes(st.my_msg);
    w.bytes(peer_msg);
  } else {
    w.bytes(peer_msg);
    w.bytes(st.my_msg);
  }
  isk = gym::hash_tagged(c_, "venom.fake.cpace.isk", w.data());
  return true;
}

}  // namespace venom::net
