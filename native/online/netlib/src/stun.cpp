#include "netlib/stun.h"

namespace venom::net {

bool stun_looks_like(const uint8_t* p, size_t n) {
  if (n < 20 || (p[0] & 0xC0) != 0) return false;
  uint32_t c = (uint32_t(p[4]) << 24) | (uint32_t(p[5]) << 16) | (uint32_t(p[6]) << 8) | p[7];
  return c == kStunCookie;
}

uint32_t crc32(const uint8_t* p, size_t n) {
  uint32_t c = 0xFFFFFFFFu;
  for (size_t i = 0; i < n; ++i) {
    c ^= p[i];
    for (int k = 0; k < 8; ++k) c = (c >> 1) ^ (0xEDB88320u & (0u - (c & 1)));
  }
  return c ^ 0xFFFFFFFFu;
}

static bool parse_addr_attr(const uint8_t* v, size_t len, bool xored, const TxId& txid, Addr& out) {
  if (len < 4 || v[0] != 0) return false;
  uint8_t fam = v[1];
  uint16_t port = uint16_t((v[2] << 8) | v[3]);
  if (xored) port ^= uint16_t(kStunCookie >> 16);
  uint8_t mask[16] = {0x21, 0x12, 0xA4, 0x42};
  for (int i = 0; i < 12; ++i) mask[4 + i] = txid[i];
  if (fam == 0x01) {
    if (len != 8) return false;
    uint8_t a[4];
    for (int i = 0; i < 4; ++i) a[i] = uint8_t(v[4 + i] ^ (xored ? mask[i] : 0));
    out = Addr::v4(a[0], a[1], a[2], a[3], port);
    return true;
  }
  if (fam == 0x02) {
    if (len != 20) return false;
    std::array<uint8_t, 16> a{};
    for (int i = 0; i < 16; ++i) a[i] = uint8_t(v[4 + i] ^ (xored ? mask[i] : 0));
    out = Addr::v6(a, port);
    return true;
  }
  return false;
}

bool stun_parse(const uint8_t* p, size_t n, StunMsg& out) {
  out = StunMsg();
  if (!stun_looks_like(p, n) || n > 1500) return false;
  uint16_t len = uint16_t((p[2] << 8) | p[3]);
  if (len % 4 != 0 || size_t(len) + 20 != n) return false;
  out.type = uint16_t((p[0] << 8) | p[1]);
  for (int i = 0; i < 12; ++i) out.txid[i] = p[8 + i];
  size_t pos = 20;
  while (pos < n) {
    if (n - pos < 4) return false;
    uint16_t at = uint16_t((p[pos] << 8) | p[pos + 1]);
    uint16_t al = uint16_t((p[pos + 2] << 8) | p[pos + 3]);
    size_t padded = (size_t(al) + 3) & ~size_t(3);
    if (padded > n - pos - 4) return false;
    const uint8_t* v = p + pos + 4;
    if (out.has_fingerprint) return false;  // FINGERPRINT must be last
    switch (at) {
      case 0x0020:
        if (out.has_xor_mapped || !parse_addr_attr(v, al, true, out.txid, out.xor_mapped)) return false;
        out.has_xor_mapped = true;
        break;
      case 0x0001:
        if (out.has_mapped || !parse_addr_attr(v, al, false, out.txid, out.mapped)) return false;
        out.has_mapped = true;
        break;
      case 0x0009:
        if (al < 4) return false;
        out.error_code = uint16_t((v[2] & 7) * 100 + v[3]);
        break;
      case 0x8028: {
        if (al != 4) return false;
        uint32_t got = (uint32_t(v[0]) << 24) | (uint32_t(v[1]) << 16) | (uint32_t(v[2]) << 8) | v[3];
        if ((crc32(p, pos) ^ 0x5354554eu) != got) return false;
        out.has_fingerprint = true;
        break;
      }
      default:
        // Unknown comprehension-required attributes (< 0x8000) in a response
        // are an error per RFC 5389 7.3.3.
        if (at < 0x8000 && at != 0x0006 && at != 0x0008 && at != 0x8022 && at != 0x802B && at != 0x802C) return false;
        break;
    }
    pos += 4 + padded;
  }
  return true;
}

static void put16(Bytes& b, uint16_t v) {
  b.push_back(uint8_t(v >> 8));
  b.push_back(uint8_t(v));
}
static void put32(Bytes& b, uint32_t v) {
  for (int i = 3; i >= 0; --i) b.push_back(uint8_t(v >> (8 * i)));
}

Bytes stun_binding_request(const TxId& txid) {
  Bytes b;
  put16(b, 0x0001);
  put16(b, 0);
  put32(b, kStunCookie);
  b.insert(b.end(), txid.begin(), txid.end());
  return b;
}

Bytes stun_binding_response(const TxId& txid, const Addr& mapped, bool fingerprint) {
  Bytes b;
  put16(b, 0x0101);
  put16(b, 0);
  put32(b, kStunCookie);
  b.insert(b.end(), txid.begin(), txid.end());
  uint8_t mask[16] = {0x21, 0x12, 0xA4, 0x42};
  for (int i = 0; i < 12; ++i) mask[4 + i] = txid[i];
  put16(b, 0x0020);
  put16(b, mapped.family == 4 ? 8 : 20);
  b.push_back(0);
  b.push_back(mapped.family == 4 ? 1 : 2);
  put16(b, uint16_t(mapped.port ^ (kStunCookie >> 16)));
  size_t al = mapped.family == 4 ? 4 : 16;
  for (size_t i = 0; i < al; ++i) b.push_back(uint8_t(mapped.ip[i] ^ mask[i]));
  if (fingerprint) {
    uint16_t len = uint16_t(b.size() - 20 + 8);
    b[2] = uint8_t(len >> 8);
    b[3] = uint8_t(len);
    uint32_t crc = crc32(b.data(), b.size()) ^ 0x5354554eu;
    put16(b, 0x8028);
    put16(b, 4);
    put32(b, crc);
  } else {
    uint16_t len = uint16_t(b.size() - 20);
    b[2] = uint8_t(len >> 8);
    b[3] = uint8_t(len);
  }
  return b;
}

bool StunClient::query(const Addr& server) {
  TxId id;
  rng_.fill(id.data(), id.size());
  Tx t;
  t.server = server;
  t.next = mux_.clock().now_ms() + t.interval;
  t.sends = 1;
  if (!mux_.send(SendKind::Stun, server, stun_binding_request(id))) return false;
  tx_[id] = t;
  return true;
}

bool StunClient::on_datagram(const Datagram& d) {
  StunMsg m;
  if (!stun_parse(d.data.data(), d.data.size(), m)) return false;
  auto it = tx_.find(m.txid);
  if (it == tx_.end() || it->second.server != d.from) return false;  // unsolicited or wrong source
  if (m.type == 0x0101 && (m.has_xor_mapped || m.has_mapped)) {
    StunResult r;
    r.server = d.from;
    r.mapped = m.has_xor_mapped ? m.xor_mapped : m.mapped;
    results_.push_back(r);
  }
  tx_.erase(it);
  return true;
}

void StunClient::tick() {
  uint64_t now = mux_.clock().now_ms();
  for (auto it = tx_.begin(); it != tx_.end();) {
    Tx& t = it->second;
    if (now >= t.next) {
      if (t.sends >= 4) {
        it = tx_.erase(it);
        continue;
      }
      mux_.send(SendKind::Stun, t.server, stun_binding_request(it->first));
      t.sends++;
      t.interval *= 2;
      t.next = now + t.interval;
    }
    ++it;
  }
}

}  // namespace venom::net
