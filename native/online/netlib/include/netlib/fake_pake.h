// TEST-ONLY fake PAKE. NOT SECURE. EKE-style masking of an ephemeral fake-DH
// public key with H(password, sid); ISK = H(DH, transcript). A party without
// the password unmasks the wrong key and derives a different ISK.
#pragma once
#include "netlib/pake.h"

namespace venom::net {

class FakePake final : public IPake {
 public:
  FakePake(ICrypto& c, IRandom& r) : c_(c), r_(r) {}
  bool start(const Bytes& password, const Hash32& sid, bool initiator, PakeState& st, Bytes& msg) noexcept override;
  bool finish(PakeState& st, const Bytes& peer_msg, Hash32& isk) noexcept override;

 private:
  ICrypto& c_;
  IRandom& r_;
};

}  // namespace venom::net
