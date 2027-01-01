// Venom guest kit: log lines from the authored hooks go to prebuilt functions in the game
// executable (native/title/src/venom_guest_log.cpp) instead of formatting in the game files.
#pragma once
#include <cstdint>
extern "C" {
[[gnu::cold]] void venom_guest_log0(const char*);
[[gnu::cold]] void venom_guest_log1(const char*, uint64_t);
[[gnu::cold]] void venom_guest_log2(const char*, uint64_t, uint64_t);
[[gnu::cold]] void venom_guest_log3(const char*, uint64_t, uint64_t, uint64_t);
[[gnu::cold]] void venom_guest_logn(const char*, const uint64_t*, size_t);
}
inline void venom_guest_log(const char* f) { venom_guest_log0(f); }
inline void venom_guest_log(const char* f, uint64_t a) { venom_guest_log1(f, a); }
inline void venom_guest_log(const char* f, uint64_t a, uint64_t b) { venom_guest_log2(f, a, b); }
inline void venom_guest_log(const char* f, uint64_t a, uint64_t b, uint64_t c) { venom_guest_log3(f, a, b, c); }
template <class... A>
[[gnu::cold, gnu::noinline]] void venom_guest_log(const char* f, uint64_t a, uint64_t b, uint64_t c, uint64_t d, A... rest) {
  const uint64_t v[] = {a, b, c, d, uint64_t(rest)...};
  venom_guest_logn(f, v, sizeof(v) / sizeof(v[0]));
}
#define REXLOG_INFO(...) venom_guest_log(__VA_ARGS__)
#define REXCPU_WARN(f, v) venom_guest_log1(f, v)
#define REXCPU_DEBUG(f, v) ((void)(v))
#define assert(e) ((void)0)
