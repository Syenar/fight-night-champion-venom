// Bencode (BEP 3) and KRPC (BEP 5) message codec. Strict, bounded decoder.
#pragma once
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace venom::net {

struct BValue {
  enum Type : uint8_t { None = 0, Int, Str, List, Dict };
  Type t = None;
  int64_t i = 0;
  std::string s;
  std::vector<BValue> list;
  std::vector<std::pair<std::string, BValue>> dict;

  static BValue integer(int64_t v) {
    BValue b;
    b.t = Int;
    b.i = v;
    return b;
  }
  static BValue str(std::string v) {
    BValue b;
    b.t = Str;
    b.s = std::move(v);
    return b;
  }
  static BValue mklist() {
    BValue b;
    b.t = List;
    return b;
  }
  static BValue mkdict() {
    BValue b;
    b.t = Dict;
    return b;
  }
  const BValue* get(const char* key) const;
  const std::string* get_str(const char* key) const;
  bool get_int(const char* key, int64_t& out) const;
  // Sets (replaces) a dict entry.
  void set(const std::string& key, BValue v);
};

struct BLimits {
  uint32_t max_depth = 16;
  uint32_t max_items = 2048;  // total values in the document
  uint32_t max_str = 4096;
};

// Decodes exactly one value spanning all n bytes. Rejects: leading zeros,
// "-0", integers outside int64, strings past the end or over max_str,
// duplicate dict keys, non-string keys, unsorted keys (strict mode only),
// trailing bytes, depth / item limits.
bool bdecode(const uint8_t* p, size_t n, BValue& out, bool strict_key_order = false, const BLimits& lim = {});
inline bool bdecode(const std::string& s, BValue& out, bool strict_key_order = false) {
  return bdecode(reinterpret_cast<const uint8_t*>(s.data()), s.size(), out, strict_key_order);
}
// Canonical encoding (dict keys sorted as raw byte strings).
void bencode(const BValue& v, std::string& out);
inline std::string bencode(const BValue& v) {
  std::string s;
  bencode(v, s);
  return s;
}

// ---- KRPC ----
struct KrpcMsg {
  std::string t;  // transaction id
  char y = 0;     // 'q', 'r', 'e'
  std::string q;  // method for queries
  bool ro = false;  // BEP 43 read-only flag on queries
  BValue body;      // "a" for queries, "r" for responses
  int64_t err_code = 0;
  std::string err_msg;
  std::string ip;   // optional "ip" (compact requester address, BEP 42)
};
// Parses and validates the KRPC envelope: t (1..16 bytes), y, and for q/r a
// dict body carrying a 20-byte "id"; for e a [int, string] list.
bool krpc_parse(const uint8_t* p, size_t n, KrpcMsg& out);
std::string krpc_query(const std::string& t, const std::string& method, BValue args, bool read_only);
std::string krpc_response(const std::string& t, BValue r);
std::string krpc_error(const std::string& t, int64_t code, const std::string& msg);

}  // namespace venom::net
