// IPv4 / IPv6 socket address with classification helpers.
#pragma once
#include <array>
#include <cstdint>
#include <string>

namespace venom::net {

struct Addr {
  uint8_t family = 0;  // 0 none, 4, 6
  std::array<uint8_t, 16> ip{};  // v4 in ip[0..3]
  uint16_t port = 0;

  static Addr v4(uint8_t a, uint8_t b, uint8_t c, uint8_t d, uint16_t port = 0) {
    Addr x;
    x.family = 4;
    x.ip[0] = a;
    x.ip[1] = b;
    x.ip[2] = c;
    x.ip[3] = d;
    x.port = port;
    return x;
  }
  static Addr v4u(uint32_t ip, uint16_t port = 0) {
    return v4(uint8_t(ip >> 24), uint8_t(ip >> 16), uint8_t(ip >> 8), uint8_t(ip), port);
  }
  static Addr v6(const std::array<uint8_t, 16>& b, uint16_t port = 0) {
    Addr x;
    x.family = 6;
    x.ip = b;
    x.port = port;
    return x;
  }
  bool valid() const noexcept { return family == 4 || family == 6; }
  uint32_t v4u32() const noexcept {
    return (uint32_t(ip[0]) << 24) | (uint32_t(ip[1]) << 16) | (uint32_t(ip[2]) << 8) | ip[3];
  }
  Addr with_port(uint16_t p) const noexcept {
    Addr x = *this;
    x.port = p;
    return x;
  }
  bool same_ip(const Addr& o) const noexcept {
    if (family != o.family) return false;
    size_t n = family == 4 ? 4 : 16;
    for (size_t i = 0; i < n; ++i)
      if (ip[i] != o.ip[i]) return false;
    return true;
  }
  friend bool operator==(const Addr& a, const Addr& b) noexcept { return a.same_ip(b) && a.port == b.port; }
  friend bool operator!=(const Addr& a, const Addr& b) noexcept { return !(a == b); }
  friend bool operator<(const Addr& a, const Addr& b) noexcept {
    if (a.family != b.family) return a.family < b.family;
    if (a.ip != b.ip) return a.ip < b.ip;
    return a.port < b.port;
  }
  std::string str() const;
};

// Classification.
bool is_loopback(const Addr& a);
bool is_private_v4(const Addr& a);    // 10/8, 172.16/12, 192.168/16
bool is_cgnat_v4(const Addr& a);      // 100.64/10 (RFC 6598)
bool is_link_local(const Addr& a);    // 169.254/16, fe80::/10
bool is_multicast(const Addr& a);
bool is_global_v6(const Addr& a);     // 2000::/3
bool is_ula_v6(const Addr& a);        // fc00::/7
// A publicly routable unicast address (v4 not private/cgnat/loopback/link-local
// /multicast/reserved; v6 global unicast).
bool is_public(const Addr& a);
// v0.1.22 fallback relay (Cloudflare mailbox): a mailbox address in 240.0.0.0/5 (43-bit mailbox
// id in ip[0] low 3 bits, ip[1..3], port) and, on the mailbox owner's side, a guest's reply
// address 248.t.t.t:k (24-bit guest tag; port k = 1 + which of its mailboxes). Never sent as UDP; the runtime socket carries them
// over a WebSocket. Older builds see a reserved address and their sends to it simply fail.
inline bool is_relay_mailbox(const Addr& a) { return a.family == 4 && (a.ip[0] & 0xF8) == 240 && a.port; }
inline bool is_relay_guest(const Addr& a) { return a.family == 4 && a.ip[0] == 248 && a.port != 0; }
// A LAN address on which UPnP / NAT-PMP may be spoken.
bool is_lan(const Addr& a);
// Parses "a.b.c.d" or "a.b.c.d:port" (IPv4 only; used for UPnP replies).
bool parse_v4(const std::string& s, Addr& out);

// Compact peer encodings (BEP 5 / BEP 32): 6 bytes v4, 18 bytes v6.
std::string compact(const Addr& a);
bool from_compact(const uint8_t* p, size_t n, Addr& out);

}  // namespace venom::net
