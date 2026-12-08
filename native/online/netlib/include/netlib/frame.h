// [T] tunnel framing (3.2): version, connection ID, channel, sequence,
// payload, MAC.
//
//   off  size  field
//   0    1     magic 0x56 ('V')
//   1    1     version (1)
//   2    1     channel (0 handshake, 1 game, 2 control, 3 relay, 4 bulk)
//   3    1     flags (must be 0)
//   4    8     connection ID (chosen by the initiator, used both ways)
//   12   8     sequence (per connection and direction, strictly unique)
//   20   2     body length (must equal the remaining bytes)
//   22   n     body
//
// Data channels: body = AEAD(payload) (ciphertext || tag) under the
// direction key, with nonce = H(direction key, header fields). Tampering with
// any header field changes the nonce, so the AEAD tag is the frame MAC.
// Handshake channel: body = message || 16-byte MAC over header and message
// with a public key (integrity only); handshake messages carry their own
// identity signatures.
#pragma once
#include "netlib/common.h"

namespace venom::net {

constexpr uint8_t kFrameMagic = 0x56;
constexpr uint8_t kFrameVersion = 1;
constexpr size_t kFrameHeader = 22;
constexpr size_t kMaxFrame = 1400;
constexpr size_t kHsMac = 16;

// Bulk (4): gym-sync bulk transfer with its own budget (M4 finding N4).
enum class Channel : uint8_t { Handshake = 0, Game = 1, Control = 2, Relay = 3, Bulk = 4 };
constexpr int kChannels = 5;
const char* channel_name(Channel c);

struct FrameHeader {
  Channel channel = Channel::Handshake;
  uint8_t flags = 0;
  uint64_t conn = 0;
  uint64_t seq = 0;
  uint16_t len = 0;
};

// Strict structural parse; `body` points into p.
bool frame_parse(const uint8_t* p, size_t n, FrameHeader& h, const uint8_t*& body);
Bytes frame_build(const FrameHeader& h, const uint8_t* body, size_t n);

bool frame_seal(const ICrypto& c, const Hash32& key, FrameHeader h, const Bytes& payload, Bytes& out_frame);
bool frame_open(const ICrypto& c, const Hash32& key, const FrameHeader& h, const uint8_t* body, size_t n,
                Bytes& payload);

Bytes hs_frame_build(const ICrypto& c, uint64_t conn, const Bytes& msg);
bool hs_frame_open(const ICrypto& c, const FrameHeader& h, const uint8_t* body, size_t n, Bytes& msg);

}  // namespace venom::net
