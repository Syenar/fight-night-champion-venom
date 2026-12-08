#include "netlib/bencode.h"

#include <algorithm>
#include <cstdio>

namespace venom::net {

const BValue* BValue::get(const char* key) const {
  if (t != Dict) return nullptr;
  for (const auto& kv : dict)
    if (kv.first == key) return &kv.second;
  return nullptr;
}
const std::string* BValue::get_str(const char* key) const {
  const BValue* v = get(key);
  return v && v->t == Str ? &v->s : nullptr;
}
bool BValue::get_int(const char* key, int64_t& out) const {
  const BValue* v = get(key);
  if (!v || v->t != Int) return false;
  out = v->i;
  return true;
}
void BValue::set(const std::string& key, BValue v) {
  t = Dict;
  for (auto& kv : dict)
    if (kv.first == key) {
      kv.second = std::move(v);
      return;
    }
  dict.emplace_back(key, std::move(v));
}

namespace {
struct Dec {
  const uint8_t* p;
  size_t n;
  size_t pos = 0;
  uint32_t items = 0;
  bool strict;
  BLimits lim;

  bool parse_uint(uint64_t& v, char term) {
    // non-empty digits, no leading zero unless the number is exactly 0
    size_t start = pos;
    v = 0;
    while (pos < n && p[pos] >= '0' && p[pos] <= '9') {
      uint64_t d = uint64_t(p[pos] - '0');
      if (v > (UINT64_MAX - d) / 10) return false;
      v = v * 10 + d;
      ++pos;
    }
    size_t len = pos - start;
    if (len == 0) return false;
    if (len > 1 && p[start] == '0') return false;
    if (pos >= n || p[pos] != uint8_t(term)) return false;
    ++pos;
    return true;
  }
  bool str(std::string& out) {
    uint64_t len;
    if (!parse_uint(len, ':')) return false;
    if (len > lim.max_str || len > n - pos) return false;
    out.assign(reinterpret_cast<const char*>(p + pos), size_t(len));
    pos += size_t(len);
    return true;
  }
  bool value(BValue& v, uint32_t depth) {
    if (++items > lim.max_items) return false;
    if (pos >= n) return false;
    uint8_t c = p[pos];
    if (c == 'i') {
      ++pos;
      bool neg = false;
      if (pos < n && p[pos] == '-') {
        neg = true;
        ++pos;
        if (pos < n && p[pos] == '0') return false;  // "-0" and "-0..."
      }
      uint64_t u;
      if (!parse_uint(u, 'e')) return false;
      if (!neg && u > uint64_t(INT64_MAX)) return false;
      if (neg && u > uint64_t(INT64_MAX) + 1) return false;
      v.t = BValue::Int;
      v.i = neg ? int64_t(0 - u) : int64_t(u);
      return true;
    }
    if (c >= '0' && c <= '9') {
      v.t = BValue::Str;
      return str(v.s);
    }
    if (c == 'l') {
      if (depth >= lim.max_depth) return false;
      ++pos;
      v.t = BValue::List;
      while (true) {
        if (pos >= n) return false;
        if (p[pos] == 'e') {
          ++pos;
          return true;
        }
        v.list.emplace_back();
        if (!value(v.list.back(), depth + 1)) return false;
      }
    }
    if (c == 'd') {
      if (depth >= lim.max_depth) return false;
      ++pos;
      v.t = BValue::Dict;
      while (true) {
        if (pos >= n) return false;
        if (p[pos] == 'e') {
          ++pos;
          return true;
        }
        if (p[pos] < '0' || p[pos] > '9') return false;  // keys are strings
        std::string key;
        if (!str(key)) return false;
        if (!v.dict.empty()) {
          const std::string& prev = v.dict.back().first;
          if (strict && !(prev < key)) return false;
        }
        for (const auto& kv : v.dict)
          if (kv.first == key) return false;  // duplicate key
        v.dict.emplace_back(std::move(key), BValue());
        if (!value(v.dict.back().second, depth + 1)) return false;
        if (++items > lim.max_items) return false;
      }
    }
    return false;
  }
};

void enc(const BValue& v, std::string& out) {
  char buf[32];
  switch (v.t) {
    case BValue::Int:
      std::snprintf(buf, sizeof(buf), "i%llde", (long long)v.i);
      out += buf;
      break;
    case BValue::Str:
      std::snprintf(buf, sizeof(buf), "%zu:", v.s.size());
      out += buf;
      out += v.s;
      break;
    case BValue::List:
      out += 'l';
      for (const auto& x : v.list) enc(x, out);
      out += 'e';
      break;
    case BValue::Dict: {
      out += 'd';
      std::vector<const std::pair<std::string, BValue>*> keys;
      for (const auto& kv : v.dict) keys.push_back(&kv);
      std::sort(keys.begin(), keys.end(), [](auto* a, auto* b) { return a->first < b->first; });
      for (auto* kv : keys) {
        std::snprintf(buf, sizeof(buf), "%zu:", kv->first.size());
        out += buf;
        out += kv->first;
        enc(kv->second, out);
      }
      out += 'e';
      break;
    }
    default:
      break;
  }
}
}  // namespace

bool bdecode(const uint8_t* p, size_t n, BValue& out, bool strict_key_order, const BLimits& lim) {
  Dec d{p, n};
  d.strict = strict_key_order;
  d.lim = lim;
  out = BValue();
  if (!d.value(out, 0)) return false;
  return d.pos == n;
}

void bencode(const BValue& v, std::string& out) { enc(v, out); }

}  // namespace venom::net
