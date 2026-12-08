// Tunnel handshake (3.2): ephemeral X25519, signed by both identity keys
// (SIGMA-style), with a purpose and a context. Three messages:
//
//   INIT  i->r  purpose, ctx, identity_i, install_i, eph_i, ts, [pake msg], sig_i(INIT)
//   RESP  r->i  identity_r, install_r, eph_r, [pake msg], sig_r(T2), confirm_r
//   FIN   i->r  sig_i(T3), confirm_i
//
// master = H(DH(eph_i, eph_r) || ISK (InvitePake only, else zero) || T2).
// Direction keys come from master and the full transcript T3.
#pragma once
#include "netlib/common.h"

namespace venom::net {

enum class Purpose : uint8_t {
  GymMember = 1,        // gym channel: current members of that gym's chain only
  MatchedOpponent = 2,  // fight channel: the matched opponent only
  InvitePake = 3,       // invite channel: a peer that completed the invite PAKE
  QuickMatch = 4,       // quick-match pairing (promoted to MatchedOpponent on lock)
  Relay = 5,            // session with a relay (grants, relayed packets)
  OpenGym = 6,          // open-gym listing request / response only (M5 N-M5-1)
};
const char* purpose_name(Purpose p);
bool purpose_valid(uint8_t p);

struct HsInit {
  uint8_t purpose = 0;
  Hash32 ctx;
  PubKey identity;
  PubKey install;  // the initiator's installation key (zero if none); covered by the identity signature
  PubKey eph;
  uint64_t ts = 0;
  Bytes pake;
  Sig sig;
};
struct HsResp {
  PubKey identity;
  PubKey install;  // the responder's installation key (zero if none); covered by the identity signature
  PubKey eph;
  Bytes pake;
  Sig sig;
  Hash32 confirm;
};
struct HsFin {
  Sig sig;
  Hash32 confirm;
};

constexpr uint8_t kHsInit = 1, kHsResp = 2, kHsFin = 3;
constexpr uint32_t kMaxPakeMsg = 128;

Bytes encode_init(const HsInit& m);
Bytes encode_resp(const HsResp& m);
Bytes encode_fin(const HsFin& m);
// Strict decoders; the first byte selects the type.
bool decode_init(const Bytes& b, HsInit& m);
bool decode_resp(const Bytes& b, HsResp& m);
bool decode_fin(const Bytes& b, HsFin& m);
inline int hs_type(const Bytes& b) { return b.empty() ? -1 : b[0]; }

Hash32 init_signed_hash(const ICrypto& c, const HsInit& m);
Hash32 transcript2(const ICrypto& c, const HsInit& i, const HsResp& r);  // over INIT (with sig) + RESP core
Hash32 transcript3(const ICrypto& c, const Hash32& t2, const HsResp& r);
Hash32 hs_master(const ICrypto& c, const Hash32& dh, const Hash32& isk, const Hash32& t2);
Hash32 hs_confirm(const ICrypto& c, const Hash32& master, const char* label, const Hash32& t);
void hs_keys(const ICrypto& c, const Hash32& master, const Hash32& t3, Hash32& k_i2r, Hash32& k_r2i);
Hash32 hs_sig_hash(const ICrypto& c, const char* label, const Hash32& t);

}  // namespace venom::net
