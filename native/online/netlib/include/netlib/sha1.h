// SHA-1 (FIPS 180-4), needed only for BitTorrent DHT identifiers (node IDs,
// BEP 44 targets). Never used for Venom security decisions.
#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <string>

namespace venom::net {

using Id20 = std::array<uint8_t, 20>;

Id20 sha1(const uint8_t* data, size_t n) noexcept;
inline Id20 sha1(const std::string& s) noexcept { return sha1(reinterpret_cast<const uint8_t*>(s.data()), s.size()); }
std::string id_str(const Id20& id);  // 20 raw bytes as a std::string
bool id_from(const std::string& s, Id20& out);
std::string id_hex(const Id20& id, size_t nbytes = 20);

}  // namespace venom::net
