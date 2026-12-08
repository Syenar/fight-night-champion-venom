#include "netlib/addr.h"

#include <cstdio>

namespace venom::net {

std::string Addr::str() const {
  char buf[96];
  if (family == 4) {
    std::snprintf(buf, sizeof(buf), "%u.%u.%u.%u:%u", ip[0], ip[1], ip[2], ip[3], port);
    return buf;
  }
  if (family == 6) {
    std::string s = "[";
    for (int i = 0; i < 16; i += 2) {
      std::snprintf(buf, sizeof(buf), "%x", (ip[i] << 8) | ip[i + 1]);
      if (i) s += ":";
      s += buf;
    }
    std::snprintf(buf, sizeof(buf), "]:%u", port);
    return s + buf;
  }
  return "none";
}

bool is_loopback(const Addr& a) {
  if (a.family == 4) return a.ip[0] == 127;
  if (a.family == 6) {
    for (int i = 0; i < 15; ++i)
      if (a.ip[i]) return false;
    return a.ip[15] == 1;
  }
  return false;
}
bool is_private_v4(const Addr& a) {
  if (a.family != 4) return false;
  return a.ip[0] == 10 || (a.ip[0] == 172 && (a.ip[1] & 0xF0) == 16) || (a.ip[0] == 192 && a.ip[1] == 168);
}
bool is_cgnat_v4(const Addr& a) { return a.family == 4 && a.ip[0] == 100 && (a.ip[1] & 0xC0) == 64; }
bool is_link_local(const Addr& a) {
  if (a.family == 4) return a.ip[0] == 169 && a.ip[1] == 254;
  if (a.family == 6) return a.ip[0] == 0xfe && (a.ip[1] & 0xC0) == 0x80;
  return false;
}
bool is_multicast(const Addr& a) {
  if (a.family == 4) return (a.ip[0] & 0xF0) == 224;
  if (a.family == 6) return a.ip[0] == 0xff;
  return false;
}
bool is_global_v6(const Addr& a) { return a.family == 6 && (a.ip[0] & 0xE0) == 0x20; }
bool is_ula_v6(const Addr& a) { return a.family == 6 && (a.ip[0] & 0xFE) == 0xfc; }

bool is_public(const Addr& a) {
  if (a.family == 4) {
    if (a.ip[0] == 0 || a.ip[0] >= 240) return false;
    if (is_loopback(a) || is_private_v4(a) || is_cgnat_v4(a) || is_link_local(a) || is_multicast(a)) return false;
    return true;
  }
  if (a.family == 6) return is_global_v6(a);
  return false;
}
bool is_lan(const Addr& a) {
  if (a.family == 4) return is_private_v4(a) || is_link_local(a);
  if (a.family == 6) return is_link_local(a) || is_ula_v6(a);
  return false;
}

bool parse_v4(const std::string& s, Addr& out) {
  unsigned v[4] = {0, 0, 0, 0};
  unsigned port = 0;
  size_t i = 0;
  for (int k = 0; k < 4; ++k) {
    if (i >= s.size() || s[i] < '0' || s[i] > '9') return false;
    unsigned x = 0;
    int digits = 0;
    while (i < s.size() && s[i] >= '0' && s[i] <= '9') {
      x = x * 10 + unsigned(s[i] - '0');
      if (++digits > 3 || x > 255) return false;
      ++i;
    }
    v[k] = x;
    if (k < 3) {
      if (i >= s.size() || s[i] != '.') return false;
      ++i;
    }
  }
  if (i < s.size()) {
    if (s[i] != ':') return false;
    ++i;
    int digits = 0;
    if (i >= s.size()) return false;
    while (i < s.size()) {
      if (s[i] < '0' || s[i] > '9') return false;
      port = port * 10 + unsigned(s[i] - '0');
      if (++digits > 5 || port > 65535) return false;
      ++i;
    }
  }
  out = Addr::v4(uint8_t(v[0]), uint8_t(v[1]), uint8_t(v[2]), uint8_t(v[3]), uint16_t(port));
  return true;
}

std::string compact(const Addr& a) {
  std::string s;
  size_t n = a.family == 4 ? 4 : a.family == 6 ? 16 : 0;
  for (size_t i = 0; i < n; ++i) s.push_back(char(a.ip[i]));
  s.push_back(char(a.port >> 8));
  s.push_back(char(a.port & 0xff));
  return s;
}

bool from_compact(const uint8_t* p, size_t n, Addr& out) {
  if (n == 6) {
    out = Addr::v4(p[0], p[1], p[2], p[3], uint16_t((p[4] << 8) | p[5]));
    return true;
  }
  if (n == 18) {
    std::array<uint8_t, 16> b{};
    for (int i = 0; i < 16; ++i) b[i] = p[i];
    out = Addr::v6(b, uint16_t((p[16] << 8) | p[17]));
    return true;
  }
  return false;
}

}  // namespace venom::net
