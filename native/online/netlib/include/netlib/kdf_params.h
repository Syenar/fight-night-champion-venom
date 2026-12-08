// Argon2id cost for invite codes (3.2): fingerprints and the inviter / join
// info-hashes. One constant, so every installation derives the same values.
//
// gymlib's ICrypto::kdf carries no parameters, so the cost is a property of
// the backend instance used for invites. The runtime (and any real-backend
// test build) constructs the libsodium backend with kInviteKdf, for example
// venom::crypto::KdfParams{kInviteKdf.ops, kInviteKdf.mem_bytes}.
//
// Design target is about 100 ms per evaluation (3.2). The real backend
// measured 43 ms at t = 3 (64 MiB, p = 1) on the user's PC, so t = 7.
// Changing these values changes every invite fingerprint and info-hash:
// codes made with different parameters do not interoperate.
//
// Reduced-cost option for tests only: build with -DNETLIB_REDUCED_KDF=ON
// (CMake) to make kInviteKdf = kInviteKdfReduced. Never ship it.
#pragma once
#include <cstddef>
#include <cstdint>

namespace venom::net {

struct Argon2idCost {
  uint64_t ops;       // t (passes)
  size_t mem_bytes;   // m
  uint32_t lanes;     // p
};

constexpr Argon2idCost kInviteKdfDesign{7, size_t(64) << 20, 1};
constexpr Argon2idCost kInviteKdfReduced{1, size_t(8) << 20, 1};  // tests only

#ifdef NETLIB_REDUCED_KDF
constexpr Argon2idCost kInviteKdf = kInviteKdfReduced;
#else
constexpr Argon2idCost kInviteKdf = kInviteKdfDesign;
#endif

}  // namespace venom::net
