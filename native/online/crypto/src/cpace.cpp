#include "venom_crypto/cpace.h"

#include <sodium.h>

#include <cstring>

#include "venom_crypto/primitives.h"

namespace venom::crypto {

using gym::Bytes;
using gym::Hash32;

namespace {
const char kDsi[] = "CPaceRistretto255";
Bytes str_bytes(const char* s) { return Bytes(s, s + std::strlen(s)); }
void append(Bytes& o, const Bytes& b) { o.insert(o.end(), b.begin(), b.end()); }

// Parse lv_cat(Y, AD): exactly a 32-byte Y and an AD of at most 64 bytes.
bool parse_msg(const Bytes& m, uint8_t Y[32]) {
  if (m.size() < 34 || m[0] != 32) return false;
  std::memcpy(Y, m.data() + 1, 32);
  size_t adlen = m[33];
  if (adlen >= 128) return false;  // AD longer than one LEB128 byte is not used by Venom
  return m.size() == 34 + adlen && adlen <= 64;
}
}  // namespace

SodiumRandom::SodiumRandom() noexcept { init(); }
void SodiumRandom::fill(uint8_t* out, size_t n) noexcept { randombytes_buf(out, n); }

CPace::CPace(net::IRandom& rng, std::string ci) noexcept : rng_(rng), ci_(ci.begin(), ci.end()) { init(); }

Bytes CPace::prepend_len(const Bytes& data) {
  Bytes o;
  size_t len = data.size();
  do {
    uint8_t b = uint8_t(len & 0x7f);
    len >>= 7;
    if (len) b |= 0x80;
    o.push_back(b);
  } while (len);
  append(o, data);
  return o;
}

Bytes CPace::generator_string(const Bytes& dsi, const Bytes& prs, const Bytes& ci, const Bytes& sid,
                              size_t s_in_bytes) {
  Bytes lprs = prepend_len(prs), ldsi = prepend_len(dsi);
  long zpad = long(s_in_bytes) - 1 - long(lprs.size()) - long(ldsi.size());
  if (zpad < 0) zpad = 0;
  Bytes o = ldsi;
  append(o, lprs);
  append(o, prepend_len(Bytes(size_t(zpad), 0)));
  append(o, prepend_len(ci));
  append(o, prepend_len(sid));
  return o;
}

bool CPace::calculate_generator(const Bytes& prs, const Bytes& ci, const Bytes& sid, uint8_t g[32]) noexcept {
  Bytes gs = generator_string(str_bytes(kDsi), prs, ci, sid);
  uint8_t h[64];
  crypto_hash_sha512(h, gs.data(), gs.size());
  sodium_memzero(gs.data(), gs.size());
  bool ok = crypto_core_ristretto255_from_hash(g, h) == 0;
  sodium_memzero(h, sizeof h);
  return ok;
}

bool CPace::scalar_mult_vfy(const uint8_t y[32], const uint8_t point[32], uint8_t out[32]) noexcept {
  // Fails on a non-canonical / invalid encoding and on an identity result.
  return crypto_scalarmult_ristretto255(out, y, point) == 0;
}

void CPace::isk_ir(const Bytes& sid, const uint8_t K[32], const Bytes& msga, const Bytes& msgb,
                   uint8_t out[64]) noexcept {
  Bytes in = prepend_len(str_bytes("CPaceRistretto255_ISK"));
  append(in, prepend_len(sid));
  append(in, prepend_len(Bytes(K, K + 32)));
  append(in, msga);
  append(in, msgb);
  crypto_hash_sha512(out, in.data(), in.size());
  sodium_memzero(in.data(), in.size());
}

bool CPace::start(const Bytes& password, const Hash32& sid, bool initiator, net::PakeState& st,
                  Bytes& msg) noexcept {
  st = net::PakeState();
  st.initiator = initiator;
  st.sid = sid;
  st.password = password;
  Bytes sidb(sid.b.begin(), sid.b.end());
  uint8_t g[32];
  if (!calculate_generator(password, ci_, sidb, g)) return false;
  uint8_t wide[64], y[32];
  do {
    rng_.fill(wide, 64);
    crypto_core_ristretto255_scalar_reduce(y, wide);
  } while (sodium_is_zero(y, 32));
  sodium_memzero(wide, sizeof wide);
  bool ok = scalar_mult_vfy(y, g, st.eph_pk.b.data());
  std::memcpy(st.eph_sk.k.b.data(), y, 32);
  sodium_memzero(y, sizeof y);
  sodium_memzero(g, sizeof g);
  if (!ok) return false;
  msg.clear();
  msg.push_back(32);
  msg.insert(msg.end(), st.eph_pk.b.begin(), st.eph_pk.b.end());
  msg.push_back(0);  // AD: empty
  st.my_msg = msg;
  return true;
}

bool CPace::finish(net::PakeState& st, const Bytes& peer_msg, Hash32& isk) noexcept {
  uint8_t Y[32], K[32], out[64];
  if (st.my_msg.size() != 34 || !parse_msg(peer_msg, Y)) return false;
  if (!scalar_mult_vfy(st.eph_sk.k.b.data(), Y, K)) return false;
  Bytes sidb(st.sid.b.begin(), st.sid.b.end());
  if (st.initiator)
    isk_ir(sidb, K, st.my_msg, peer_msg, out);
  else
    isk_ir(sidb, K, peer_msg, st.my_msg, out);
  std::memcpy(isk.b.data(), out, 32);
  sodium_memzero(K, sizeof K);
  sodium_memzero(out, sizeof out);
  sodium_memzero(st.eph_sk.k.b.data(), 32);  // one-shot: this copy of the state can't finish again
  return true;
}

}  // namespace venom::crypto
