#include "netlib/frame.h"

#include "gymlib/sha256.h"

namespace venom::net {

const char* channel_name(Channel c) {
  switch (c) {
    case Channel::Handshake: return "handshake";
    case Channel::Game: return "game";
    case Channel::Control: return "control";
    case Channel::Relay: return "relay";
    case Channel::Bulk: return "bulk";
  }
  return "?";
}

bool frame_parse(const uint8_t* p, size_t n, FrameHeader& h, const uint8_t*& body) {
  if (n < kFrameHeader || n > kMaxFrame) return false;
  if (p[0] != kFrameMagic || p[1] != kFrameVersion) return false;
  if (p[2] >= kChannels || p[3] != 0) return false;
  h.channel = Channel(p[2]);
  h.flags = p[3];
  h.conn = 0;
  h.seq = 0;
  for (int i = 0; i < 8; ++i) h.conn = (h.conn << 8) | p[4 + i];
  for (int i = 0; i < 8; ++i) h.seq = (h.seq << 8) | p[12 + i];
  h.len = uint16_t((p[20] << 8) | p[21]);
  if (size_t(h.len) != n - kFrameHeader) return false;
  if (h.conn == 0) return false;
  body = p + kFrameHeader;
  return true;
}

static void put_header(Bytes& b, const FrameHeader& h, uint16_t len) {
  b.push_back(kFrameMagic);
  b.push_back(kFrameVersion);
  b.push_back(uint8_t(h.channel));
  b.push_back(0);
  for (int i = 7; i >= 0; --i) b.push_back(uint8_t(h.conn >> (8 * i)));
  for (int i = 7; i >= 0; --i) b.push_back(uint8_t(h.seq >> (8 * i)));
  b.push_back(uint8_t(len >> 8));
  b.push_back(uint8_t(len));
}

Bytes frame_build(const FrameHeader& h, const uint8_t* body, size_t n) {
  Bytes b;
  b.reserve(kFrameHeader + n);
  put_header(b, h, uint16_t(n));
  b.insert(b.end(), body, body + n);
  return b;
}

static Hash32 nonce_for(const ICrypto& c, const Hash32& key, const FrameHeader& h) {
  Writer w;
  w.h(key);
  w.u8(kFrameVersion);
  w.u8(uint8_t(h.channel));
  w.u8(h.flags);
  w.u64(h.conn);
  w.u64(h.seq);
  return gym::hash_tagged(c, "venom.net.frame.nonce.v1", w.data());
}

bool frame_seal(const ICrypto& c, const Hash32& key, FrameHeader h, const Bytes& payload, Bytes& out_frame) {
  Bytes sealed;
  if (!c.aead_seal(key, nonce_for(c, key, h), payload, sealed)) return false;
  if (kFrameHeader + sealed.size() > kMaxFrame) return false;
  out_frame = frame_build(h, sealed.data(), sealed.size());
  return true;
}

bool frame_open(const ICrypto& c, const Hash32& key, const FrameHeader& h, const uint8_t* body, size_t n,
                Bytes& payload) {
  Bytes sealed(body, body + n);
  return c.aead_open(key, nonce_for(c, key, h), sealed, payload);
}

static Hash32 hs_mac(const FrameHeader& h, const uint8_t* msg, size_t n) {
  static const char k[] = "venom.net.hs.mac.v1";  // public: integrity only
  Bytes m;
  put_header(m, h, uint16_t(n + kHsMac));
  m.insert(m.end(), msg, msg + n);
  return gym::hmac_sha256(reinterpret_cast<const uint8_t*>(k), sizeof(k) - 1, m.data(), m.size());
}

Bytes hs_frame_build(const ICrypto&, uint64_t conn, const Bytes& msg) {
  FrameHeader h;
  h.channel = Channel::Handshake;
  h.conn = conn;
  h.seq = 0;
  Hash32 mac = hs_mac(h, msg.data(), msg.size());
  Bytes body = msg;
  body.insert(body.end(), mac.b.begin(), mac.b.begin() + kHsMac);
  return frame_build(h, body.data(), body.size());
}

bool hs_frame_open(const ICrypto&, const FrameHeader& h, const uint8_t* body, size_t n, Bytes& msg) {
  if (h.channel != Channel::Handshake || h.seq != 0 || n < kHsMac + 1) return false;
  Hash32 mac = hs_mac(h, body, n - kHsMac);
  uint8_t diff = 0;
  for (size_t i = 0; i < kHsMac; ++i) diff |= uint8_t(mac.b[i] ^ body[n - kHsMac + i]);
  if (diff) return false;
  msg.assign(body, body + n - kHsMac);
  return true;
}

}  // namespace venom::net
