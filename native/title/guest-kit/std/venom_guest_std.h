// Venom guest kit: the few C and C++ library names that the recompiled game files use, written for
// Venom on top of Clang's builtins. It replaces the Microsoft C++ library and Windows SDK headers
// when a player's PC compiles the code translated from their own game. Not a general library.
#pragma once
#ifdef __cplusplus
extern "C" {
#endif
typedef __INT8_TYPE__ int8_t;
typedef __INT16_TYPE__ int16_t;
typedef __INT32_TYPE__ int32_t;
typedef __INT64_TYPE__ int64_t;
typedef __UINT8_TYPE__ uint8_t;
typedef __UINT16_TYPE__ uint16_t;
typedef __UINT32_TYPE__ uint32_t;
typedef __UINT64_TYPE__ uint64_t;
typedef __INT8_TYPE__ int_least8_t;
typedef __INT8_TYPE__ int_fast8_t;
typedef __INT32_TYPE__ int_fast16_t;
typedef __INT32_TYPE__ int_fast32_t;
typedef __INT64_TYPE__ int_fast64_t;
typedef __UINT8_TYPE__ uint_fast8_t;
typedef __UINT32_TYPE__ uint_fast16_t;
typedef __UINT32_TYPE__ uint_fast32_t;
typedef __UINT64_TYPE__ uint_fast64_t;
typedef __INT64_TYPE__ intmax_t;
typedef __UINT64_TYPE__ uintmax_t;
typedef __INTPTR_TYPE__ intptr_t;
typedef __UINTPTR_TYPE__ uintptr_t;
typedef __SIZE_TYPE__ size_t;
typedef __PTRDIFF_TYPE__ ptrdiff_t;
#ifndef __cplusplus
typedef __WCHAR_TYPE__ wchar_t;
#endif
#ifndef NULL
#ifdef __cplusplus
#define NULL __null
#else
#define NULL ((void*)0)
#endif
#endif
#ifndef offsetof
#define offsetof(t, m) __builtin_offsetof(t, m)
#endif
#define INT8_MIN (-128)
#define INT16_MIN (-32768)
#define INT32_MIN (-2147483647 - 1)
#define INT64_MIN (-9223372036854775807ll - 1)
#define INT8_MAX 127
#define INT16_MAX 32767
#define INT32_MAX 2147483647
#define INT64_MAX 9223372036854775807ll
#define UINT8_MAX 255
#define UINT16_MAX 65535
#define UINT32_MAX 4294967295u
#define UINT64_MAX 18446744073709551615ull
#define INT8_C(x) x
#define INT16_C(x) x
#define INT32_C(x) x
#define INT64_C(x) x##ll
#define UINT8_C(x) x
#define UINT16_C(x) x
#define UINT32_C(x) x##u
#define UINT64_C(x) x##ull
void* __cdecl memcpy(void*, const void*, size_t);
void* __cdecl memmove(void*, const void*, size_t);
void* __cdecl memset(void*, int, size_t);
int __cdecl memcmp(const void*, const void*, size_t);
size_t __cdecl strlen(const char*);
// Declared for Clang's own intrinsic headers; the game files never call them.
void* __cdecl malloc(size_t);
void __cdecl free(void*);
void* __cdecl _aligned_malloc(size_t, size_t);
void __cdecl _aligned_free(void*);
#define INFINITY __builtin_inff()
#define NAN __builtin_nanf("")
#define HUGE_VAL __builtin_huge_val()
#ifdef __cplusplus
}
namespace std {
using ::int8_t; using ::int16_t; using ::int32_t; using ::int64_t;
using ::uint8_t; using ::uint16_t; using ::uint32_t; using ::uint64_t;
using ::intptr_t; using ::uintptr_t; using ::size_t; using ::ptrdiff_t;
using ::memcpy; using ::memmove; using ::memset; using ::memcmp; using ::strlen;
using nullptr_t = decltype(nullptr);
template <class To, class From>
[[nodiscard]] constexpr To bit_cast(const From& v) noexcept { return __builtin_bit_cast(To, v); }
template <class T> [[nodiscard]] constexpr bool isnan(T v) noexcept { return __builtin_isnan(v); }
enum memory_order : int {
  memory_order_relaxed, memory_order_consume, memory_order_acquire,
  memory_order_release, memory_order_acq_rel, memory_order_seq_cst
};
// A locked add on the stack: a full barrier on x86-64 (cheaper than MFENCE).
[[clang::always_inline]] inline void atomic_thread_fence(memory_order) noexcept {
  volatile long guard;
  (void)__atomic_fetch_add(&guard, 1, __ATOMIC_SEQ_CST);
}
template <class T, class U> inline constexpr bool is_same_v = __is_same(T, U);
enum class endian { little, big, native = little };
// A (pointer, length) pair, as the trap-message macro builds it.
struct string_view {
  const char* data; size_t size;
  constexpr string_view(const char* d, size_t n) noexcept : data(d), size(n) {}
};
struct runtime_error { explicit runtime_error(const char*) {} };
template <class T> class atomic {
 public:
  constexpr atomic(T v) noexcept : value_(v) {}
  T load() const noexcept { return __atomic_load_n(&value_, __ATOMIC_SEQ_CST); }
  T fetch_add(T v) noexcept { return __atomic_fetch_add(&value_, v, __ATOMIC_SEQ_CST); }
  T fetch_sub(T v) noexcept { return __atomic_fetch_sub(&value_, v, __ATOMIC_SEQ_CST); }
 private:
  T value_;
};
}  // namespace std
#endif
