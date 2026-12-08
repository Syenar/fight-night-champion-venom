// PAKE interface for invite codes (3.2: "a CPace PAKE keyed on the handle").
// Production: CPace over ristretto255 (draft-irtf-cfrg-cpace) on libsodium,
// pending approval to download libsodium. Tests: FakePake (fake_pake.h),
// NOT secure, but with the property the tests need: a party without the
// password derives a different ISK, so key confirmation fails.
#pragma once
#include "netlib/common.h"

namespace venom::net {

struct PakeState {
  bool initiator = false;
  Hash32 sid;
  Bytes password;
  SecretKey eph_sk;
  PubKey eph_pk;
  Bytes my_msg;
};

class IPake {
 public:
  virtual ~IPake() = default;
  virtual bool start(const Bytes& password, const Hash32& sid, bool initiator, PakeState& st,
                     Bytes& msg) noexcept = 0;
  virtual bool finish(PakeState& st, const Bytes& peer_msg, Hash32& isk) noexcept = 0;
};

}  // namespace venom::net
