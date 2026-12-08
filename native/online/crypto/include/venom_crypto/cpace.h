// CPace over ristretto255 with SHA-512 (draft-irtf-cfrg-cpace, initiator-
// responder setting) on libsodium crypto_core_ristretto255 /
// crypto_scalarmult_ristretto255. Implements netlib's IPake (3.2: "a CPace
// PAKE keyed on the handle"). Also: SodiumRandom, the OS CSPRNG as IRandom.
//
//   DSI         "CPaceRistretto255"
//   PRS         the password (invite handle)
//   CI          channel identifier, default "venom.net.cpace.ci.v1"
//   sid         the 32-byte session id from netlib (pake_sid)
//   gen string  lv_cat(DSI, PRS, zero_bytes(len_zpad), CI, sid),
//               len_zpad = max(0, 128 - 1 - len(prepend_len(PRS)) - len(prepend_len(DSI)))
//   g           crypto_core_ristretto255_from_hash(SHA-512(gen string))
//   y           64 bytes from the injected IRandom, reduced mod L (non-zero)
//   Y           y*g;  MSG = lv_cat(Y, AD) with AD empty (34 bytes)
//   K           y*Y_peer (decode failure or identity aborts)
//   ISK         SHA-512(lv_cat(DSI || "_ISK", sid, K) || MSGa || MSGb), first 32 bytes
//               (MSGa = initiator's message). lengths are LEB128 (prepend_len).
#pragma once
#include <string>

#include "netlib/pake.h"

namespace venom::crypto {

class SodiumRandom final : public net::IRandom {
 public:
  SodiumRandom() noexcept;
  void fill(uint8_t* out, size_t n) noexcept override;
};

class CPace final : public net::IPake {
 public:
  explicit CPace(net::IRandom& rng, std::string ci = "venom.net.cpace.ci.v1") noexcept;
  bool start(const gym::Bytes& password, const gym::Hash32& sid, bool initiator, net::PakeState& st,
             gym::Bytes& msg) noexcept override;
  bool finish(net::PakeState& st, const gym::Bytes& peer_msg, gym::Hash32& isk) noexcept override;

  // Building blocks, exposed for test vectors.
  static gym::Bytes prepend_len(const gym::Bytes& data);
  static gym::Bytes generator_string(const gym::Bytes& dsi, const gym::Bytes& prs, const gym::Bytes& ci,
                                     const gym::Bytes& sid, size_t s_in_bytes = 128);
  static bool calculate_generator(const gym::Bytes& prs, const gym::Bytes& ci, const gym::Bytes& sid,
                                  uint8_t g[32]) noexcept;
  // Y = y*g for an explicit scalar (32 bytes, little endian, reduced).
  static bool scalar_mult_vfy(const uint8_t y[32], const uint8_t point[32], uint8_t out[32]) noexcept;
  static void isk_ir(const gym::Bytes& sid, const uint8_t K[32], const gym::Bytes& msga, const gym::Bytes& msgb,
                     uint8_t out[64]) noexcept;

 private:
  net::IRandom& rng_;
  gym::Bytes ci_;
};

}  // namespace venom::crypto
