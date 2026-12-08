// Structural validation (5.2): independent of the receiver's state or clock.
// Semantic rules (membership, bans, rate limits, roles) are the fold's job.
#pragma once
#include "gymlib/crypto.h"
#include "gymlib/model.h"

namespace venom::gym {

enum class VErr : uint8_t {
  Ok = 0,
  Version,
  Gym,
  Type,
  Size,
  Cert,
  Sig,
  Cosig,
  Payload,
  Personal,
  Kind,
  Shape,
};
const char* verr_name(VErr e);

bool verify_install_cert(const ICrypto& c, const InstallCert& x);
bool verify_device_cert(const ICrypto& c, const DeviceCert& x);
bool verify_chunk(const ICrypto& c, const Chunk& k);
bool verify_setup(const ICrypto& c, const Setup& s);
bool verify_invite(const ICrypto& c, const Invite& i);

// Typed payload check for an event type.
bool payload_valid(EvType t, const Bytes& payload);
bool decision_valid(DecType t, const Bytes& payload);

VErr validate_event(const ICrypto& c, const Hash32& gym, const MemberEvent& e);
VErr validate_entry(const ICrypto& c, const Entry& e);
VErr validate_witness(const ICrypto& c, const Witness& w);

}  // namespace venom::gym
