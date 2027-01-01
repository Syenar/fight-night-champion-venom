/**
 * @file        rex/ppc/venom_fp.h
 * @brief       Venom deterministic floating-point library (Venom Online M0.4, U12).
 *
 * Every routine here is a pure function of its operand bits and, where stated, of the
 * MXCSR control bits it reads explicitly. Nothing calls the UCRT, MSVCP or any other
 * system library, so results do not depend on the installed Windows/UCRT version, on
 * CPU feature dispatch inside the CRT (FMA3/AVX2 code paths), or on locale.
 *
 *  - venom_fma / venom_fmaf: IEEE 754 fusedMultiplyAdd computed with integer
 *    arithmetic. Rounding follows MXCSR.RC; MXCSR.DAZ flushes denormal operands and
 *    MXCSR.FTZ flushes tiny results (tininess detected after rounding, as x86 SSE).
 *    The value equals what an x86 FMA3 instruction returns under the same MXCSR; NaN
 *    results are the first NaN operand (a, b, c order) quieted, or the x86 default NaN.
 *  - venom_sqrt / venom_sqrtf: SQRTSD/SQRTSS (IEEE correctly rounded, MXCSR rounding)
 *    without the errno slow path that calls UCRT sqrt for negative and NaN inputs.
 *  - venom_log2f, venom_exp2f, venom_sinf, venom_cosf: correctly rounded
 *    (round-to-nearest-even) for every binary32 input. Evaluation is double-double
 *    (about 2^-100 relative) under a scoped MXCSR of 0x1F80; the final rounding is a
 *    round-to-odd double followed by an integer RN rounding to binary32.
 *  - venom_floorf, venom_truncf, venom_ldexpf: exact integer implementations.
 *
 * The header must be compiled with -ffp-contract=off and without -ffast-math; it also
 * forces precise semantics locally with float_control/fp pragmas.
 *
 * Copyright (c) 2026 Venom contributors. BSD 3-Clause (same as the SDK).
 */
#pragma once

#include <bit>
#include <cstdint>
#include <cstring>

#if !(defined(__x86_64__) || defined(_M_X64))
#error "venom_fp.h: the Venom deterministic profile targets x86-64 only"
#endif
#if defined(__FAST_MATH__)
#error "venom_fp.h must not be compiled with -ffast-math"
#endif

#include <emmintrin.h>
#include <xmmintrin.h>

#pragma float_control(precise, on, push)
#pragma clang fp contract(off)

namespace rex::ppc::venom_fp {

inline constexpr uint32_t kCsrDaz = 0x0040u;
inline constexpr uint32_t kCsrFtz = 0x8000u;
inline constexpr uint32_t kCsrRcShift = 13;
inline constexpr uint32_t kCsrRcMask = 0x6000u;
/// Explicit MXCSR for guest threads and for double-double evaluation:
/// all exceptions masked, round-to-nearest-even, FTZ=0, DAZ=0, flags clear.
inline constexpr uint32_t kCsrDefault = 0x1F80u;
enum : uint32_t { kRoundNearest = 0, kRoundDown = 1, kRoundUp = 2, kRoundZero = 3 };

inline uint32_t read_csr() noexcept { return _mm_getcsr(); }

/// FMA3 usable (CPUID.1:ECX.FMA and the OS saves AVX state). VFMADD is an exactly specified
/// IEEE operation under the live MXCSR, so it returns the bits of the integer path below for
/// every non-NaN result; NaN results always take the integer path, whose operand choice is
/// fixed. A processor without FMA3 therefore computes the same values, only slower.
inline bool detect_fma3() noexcept {
  uint32_t a = 1, b = 0, c = 0, d = 0;
  __asm__("cpuid" : "+a"(a), "=b"(b), "+c"(c), "=d"(d));
  constexpr uint32_t kNeed = (1u << 12) | (1u << 27) | (1u << 28);  // FMA, OSXSAVE, AVX
  if ((c & kNeed) != kNeed) return false;
  uint32_t lo = 0, hi = 0;
  __asm__("xgetbv" : "=a"(lo), "=d"(hi) : "c"(0));
  return (lo & 6u) == 6u;
}
inline const bool kHasFma3 = detect_fma3();
// Assembler forms: the build's instruction baseline stays SSE4.1.
inline float hw_fmaf(float a, float b, float c) noexcept {
  __asm__("vfmadd213ss %2, %1, %0" : "+x"(a) : "x"(b), "x"(c));
  return a;
}
inline double hw_fma(double a, double b, double c) noexcept {
  __asm__("vfmadd213sd %2, %1, %0" : "+x"(a) : "x"(b), "x"(c));
  return a;
}
inline __m128 hw_fma_ps(__m128 a, __m128 b, __m128 c) noexcept {
  __asm__("vfmadd213ps %2, %1, %0" : "+x"(a) : "x"(b), "x"(c));
  return a;
}

namespace detail {

using u128 = unsigned __int128;

template <class F>
struct Fmt;
template <>
struct Fmt<double> {
  using U = uint64_t;
  static constexpr int kMant = 52;
  static constexpr int kExpBits = 11;
  static constexpr int kBias = 1023;
  static constexpr U kDefaultNaN = 0xFFF8000000000000ull;  // x86 "real indefinite"
  static constexpr U kQuiet = U(1) << 51;
};
template <>
struct Fmt<float> {
  using U = uint32_t;
  static constexpr int kMant = 23;
  static constexpr int kExpBits = 8;
  static constexpr int kBias = 127;
  static constexpr U kDefaultNaN = 0xFFC00000u;
  static constexpr U kQuiet = U(1) << 22;
};

inline int clz128(u128 x) noexcept {  // x != 0
  const uint64_t hi = uint64_t(x >> 64);
  return hi ? __builtin_clzll(hi) : 64 + __builtin_clzll(uint64_t(x));
}

/// Round sign * R * 2^E (R != 0, R < 2^127) to format F with rounding mode rc and
/// optional flush-to-zero of tiny results (tininess after rounding).
template <class F>
inline typename Fmt<F>::U round_pack(bool sign, u128 R, int E, uint32_t rc, bool ftz) noexcept {
  using T = Fmt<F>;
  using U = typename T::U;
  constexpr int M = T::kMant;
  constexpr int kWidth = 1 + T::kExpBits + M;
  constexpr U kSign = U(1) << (kWidth - 1);
  constexpr int kEmax = (1 << T::kExpBits) - 1;
  constexpr int kEminNormal = 1 - T::kBias;
  constexpr int kQmin = kEminNormal - M;
  constexpr U kInf = U(kEmax) << M;
  constexpr U kMaxFinite = kInf - 1;
  const U sbit = sign ? kSign : U(0);

  // Round R to a multiple of 2^sh (sh = bits dropped). Returns the kept integer.
  auto rnd = [&](int sh) -> u128 {
    if (sh <= 0) return R << -sh;
    u128 mant, rem, half;
    if (sh >= 128) {
      mant = 0;
      rem = R;
      half = 0;  // R < 2^127 <= half: strictly below half
    } else {
      mant = R >> sh;
      rem = R & ((u128(1) << sh) - 1);
      half = u128(1) << (sh - 1);
    }
    bool up = false;
    switch (rc) {
      case kRoundNearest:
        up = sh < 128 && (rem > half || (rem == half && (mant & 1)));
        break;
      case kRoundDown:
        up = rem != 0 && sign;
        break;
      case kRoundUp:
        up = rem != 0 && !sign;
        break;
      default:
        break;
    }
    return mant + (up ? 1 : 0);
  };

  const int k = 127 - clz128(R);
  const int ex = k + E;  // value in [2^ex, 2^(ex+1))
  if (ftz && ex < kEminNormal) {
    bool tiny = true;
    if (ex == kEminNormal - 1) {
      // Rounded with unbounded exponent range: tiny unless it carries to 2^kEminNormal.
      const u128 mu = rnd((ex - M) - E);
      tiny = mu < (u128(1) << (M + 1));
    }
    if (tiny) return sbit;
  }
  int q = ex - M;
  if (q < kQmin) q = kQmin;
  u128 mant = rnd(q - E);
  if (mant >> (M + 1)) {  // carry out of the significand
    mant >>= 1;
    ++q;
  }
  const int64_t biased = int64_t(q - kQmin) + int64_t(mant >> M);
  if (biased >= kEmax) {
    switch (rc) {
      case kRoundNearest:
        return sbit | kInf;
      case kRoundZero:
        return sbit | kMaxFinite;
      case kRoundDown:
        return sign ? (sbit | kInf) : kMaxFinite;
      default:
        return sign ? (sbit | kMaxFinite) : kInf;
    }
  }
  if (mant == 0) return sbit;
  return sbit | U((U(q - kQmin) << M) + U(mant));
}

template <class F>
inline typename Fmt<F>::U fma_bits(typename Fmt<F>::U ua, typename Fmt<F>::U ub,
                                   typename Fmt<F>::U uc, uint32_t csr) noexcept {
  using T = Fmt<F>;
  using U = typename T::U;
  constexpr int M = T::kMant;
  constexpr int kWidth = 1 + T::kExpBits + M;
  constexpr U kSign = U(1) << (kWidth - 1);
  constexpr U kExpMask = ((U(1) << T::kExpBits) - 1) << M;
  constexpr U kFracMask = (U(1) << M) - 1;
  const uint32_t rc = (csr & kCsrRcMask) >> kCsrRcShift;
  const bool ftz = (csr & kCsrFtz) != 0;

  auto is_nan = [](U u) { return (u & kExpMask) == kExpMask && (u & kFracMask) != 0; };
  auto is_inf = [](U u) { return (u & ~kSign) == kExpMask; };
  if (is_nan(ua)) return ua | T::kQuiet;
  if (is_nan(ub)) return ub | T::kQuiet;
  if (is_nan(uc)) return uc | T::kQuiet;
  if (csr & kCsrDaz) {
    if ((ua & kExpMask) == 0) ua &= kSign;
    if ((ub & kExpMask) == 0) ub &= kSign;
    if ((uc & kExpMask) == 0) uc &= kSign;
  }
  const bool sp = ((ua ^ ub) & kSign) != 0;
  const bool sc = (uc & kSign) != 0;
  const bool za = (ua & ~kSign) == 0, zb = (ub & ~kSign) == 0, zc = (uc & ~kSign) == 0;
  if (is_inf(ua) || is_inf(ub)) {
    if (za || zb) return T::kDefaultNaN;                 // inf * 0
    if (is_inf(uc) && sc != sp) return T::kDefaultNaN;   // inf - inf
    return (sp ? kSign : U(0)) | kExpMask;
  }
  if (is_inf(uc)) return uc;

  auto unpack = [](U u, u128& m, int& e) {
    const int bexp = int((u & kExpMask) >> M);
    const U f = u & kFracMask;
    if (bexp == 0) {
      m = f;
      e = 1 - T::kBias - M;
    } else {
      m = u128(f | (U(1) << M));
      e = bexp - T::kBias - M;
    }
  };
  if (za || zb) {
    if (zc) {
      if (sp == sc) return sp ? kSign : U(0);
      return rc == kRoundDown ? kSign : U(0);
    }
    u128 mc;
    int ec;
    unpack(uc, mc, ec);
    return round_pack<F>(sc, mc, ec, rc, ftz);  // exact, but FTZ may flush
  }
  u128 ma, mb;
  int ea, eb;
  unpack(ua, ma, ea);
  unpack(ub, mb, eb);
  u128 P = ma * mb;  // exact product (<= 2*(M+1) bits)
  int eP = ea + eb;
  {
    const int s = clz128(P) - 2;  // msb at bit 125
    P <<= s;
    eP -= s;
  }
  if (zc) return round_pack<F>(sp, P, eP, rc, ftz);
  u128 C;
  int eC;
  unpack(uc, C, eC);
  {
    const int s = clz128(C) - 2;
    C <<= s;
    eC -= s;
  }
  u128 X, Y;
  int EX, d;
  bool sx, sy;
  if (eP > eC || (eP == eC && P >= C)) {
    X = P; EX = eP; sx = sp; Y = C; sy = sc; d = eP - eC;
  } else {
    X = C; EX = eC; sx = sc; Y = P; sy = sp; d = eC - eP;
  }
  if (d >= 128) {
    Y = Y != 0 ? 1 : 0;
  } else if (d > 0) {
    const bool sticky = (Y & ((u128(1) << d) - 1)) != 0;
    Y = (Y >> d) | (sticky ? 1 : 0);
  }
  const u128 R = (sx == sy) ? X + Y : X - Y;
  if (R == 0) return rc == kRoundDown ? kSign : U(0);  // exact cancellation
  return round_pack<F>(sx, R, EX, rc, ftz);
}

template <class F>
inline typename Fmt<F>::U bits_of(F v) noexcept {
  return std::bit_cast<typename Fmt<F>::U>(v);
}

}  // namespace detail

//=============================================================================
// Fused multiply-add (scalar fmadd family and VMX vmaddfp/vnmsubfp lanes)
//=============================================================================

/// a*b+c with one rounding under the given MXCSR control bits (pure integer path;
/// independent of the live MXCSR).
inline double venom_fma_soft(double a, double b, double c, uint32_t csr) noexcept {
  return std::bit_cast<double>(detail::fma_bits<double>(detail::bits_of(a), detail::bits_of(b),
                                                        detail::bits_of(c), csr));
}
inline float venom_fmaf_soft(float a, float b, float c, uint32_t csr) noexcept {
  return std::bit_cast<float>(detail::fma_bits<float>(detail::bits_of(a), detail::bits_of(b),
                                                      detail::bits_of(c), csr));
}

namespace detail {
inline double round_to_odd_sum(double s, double err) noexcept {
  // s = RN(x + y), err = exact error. Returns RO(x + y).
  uint64_t b = std::bit_cast<uint64_t>(s);
  if (err != 0.0 && (b & 1u) == 0) b = ((err > 0.0) == (s > 0.0)) ? b + 1 : b - 1;
  return std::bit_cast<double>(b);
}
// Forward declarations of the error-free transformations defined further below.
struct DD;
}  // namespace detail

/// a*b+c with one rounding under the live MXCSR (the value an x86 FMA3 instruction
/// would return). Fast path: when MXCSR.RC is round-to-nearest and the operands are
/// normal and far from the overflow/underflow thresholds, the Boldo-Melquiond
/// emulation (exact product, TwoSum, round-to-odd, final RN) is used; it is exact for
/// these operands and every intermediate is a normal double, so FTZ/DAZ cannot act.
/// Everything else takes the integer path. Both paths are IEEE basic operations only.
inline double venom_fma(double a, double b, double c) noexcept;
inline float venom_fmaf(float a, float b, float c) noexcept;

//=============================================================================
// Square root (hardware IEEE sqrt; never the UCRT errno path)
//=============================================================================

inline double venom_sqrt(double x) noexcept {
  return _mm_cvtsd_f64(_mm_sqrt_sd(_mm_setzero_pd(), _mm_set_sd(x)));
}
inline float venom_sqrtf(float x) noexcept {
  return _mm_cvtss_f32(_mm_sqrt_ss(_mm_set_ss(x)));
}

//=============================================================================
// Exact helpers
//=============================================================================

inline float venom_truncf(float x) noexcept {
  uint32_t u = std::bit_cast<uint32_t>(x);
  const int e = int((u >> 23) & 0xFF) - 127;
  if (e >= 23) return x;                       // integral, inf or NaN
  if (e < 0) return std::bit_cast<float>(u & 0x80000000u);
  u &= ~((1u << (23 - e)) - 1u);
  return std::bit_cast<float>(u);
}
inline float venom_floorf(float x) noexcept {
  const float t = venom_truncf(x);
  const uint32_t ux = std::bit_cast<uint32_t>(x);
  if ((ux & 0x80000000u) && t != x) {
    // t - 1 is exact here (|t| < 2^23)
    return t - 1.0f;
  }
  return t;
}
/// x * 2^n, correctly rounded (round-to-nearest-even), no FTZ.
inline float venom_ldexpf(float x, int n) noexcept {
  const uint32_t u = std::bit_cast<uint32_t>(x);
  const uint32_t mag = u & 0x7FFFFFFFu;
  if (mag == 0 || mag >= 0x7F800000u) return x;  // zero, inf, NaN
  if (n > 400) n = 400;
  if (n < -400) n = -400;
  const int bexp = int(mag >> 23);
  const uint32_t frac = mag & 0x7FFFFFu;
  const detail::u128 m = bexp ? (frac | 0x800000u) : frac;
  const int e = (bexp ? bexp : 1) - 150 + n;
  return std::bit_cast<float>(
      detail::round_pack<float>((u >> 31) != 0, m, e, kRoundNearest, false));
}

//=============================================================================
// Correctly rounded binary32 transcendental functions (double-double evaluation)
//=============================================================================

namespace detail {

struct DD {
  double hi, lo;
};

#include "venom_fp_tables.inc"

/// Scoped MXCSR = kCsrDefault (round-to-nearest, no FTZ/DAZ) for error-free
/// transformations; restores the caller's (guest) MXCSR on exit.
class ScopedDefaultCsr {
 public:
  ScopedDefaultCsr() noexcept : saved_(_mm_getcsr()) {
    if (saved_ != kCsrDefault) _mm_setcsr(kCsrDefault);
  }
  ~ScopedDefaultCsr() {
    if (saved_ != kCsrDefault) _mm_setcsr(saved_);
  }
  ScopedDefaultCsr(const ScopedDefaultCsr&) = delete;
  ScopedDefaultCsr& operator=(const ScopedDefaultCsr&) = delete;

 private:
  uint32_t saved_;
};

// The arithmetic below goes through volatile-free SSE2 scalar ops; -ffp-contract=off and
// the pragmas at the top of this file keep every operation individually rounded.
inline DD two_sum(double a, double b) noexcept {
  const double s = a + b;
  const double bb = s - a;
  const double e = (a - (s - bb)) + (b - bb);
  return {s, e};
}
inline DD quick_two_sum(double a, double b) noexcept {
  const double s = a + b;
  const double e = b - (s - a);
  return {s, e};
}
inline void split(double a, double& hi, double& lo) noexcept {
  const double c = 134217729.0 * a;  // 2^27 + 1
  hi = c - (c - a);
  lo = a - hi;
}
inline DD two_prod(double a, double b) noexcept {
  const double p = a * b;
  double ah, al, bh, bl;
  split(a, ah, al);
  split(b, bh, bl);
  const double e = ((ah * bh - p) + ah * bl + al * bh) + al * bl;
  return {p, e};
}
inline DD dd_add(DD x, DD y) noexcept {
  DD s = two_sum(x.hi, y.hi);
  DD t = two_sum(x.lo, y.lo);
  s.lo += t.hi;
  s = quick_two_sum(s.hi, s.lo);
  s.lo += t.lo;
  return quick_two_sum(s.hi, s.lo);
}
inline DD dd_mul(DD x, DD y) noexcept {
  DD p = two_prod(x.hi, y.hi);
  p.lo += x.hi * y.lo + x.lo * y.hi;
  return quick_two_sum(p.hi, p.lo);
}
inline DD dd_mul_d(DD x, double y) noexcept {
  DD p = two_prod(x.hi, y);
  p.lo += x.lo * y;
  return quick_two_sum(p.hi, p.lo);
}
inline DD dd_neg(DD x) noexcept { return {-x.hi, -x.lo}; }
inline DD dd_div(DD x, DD y) noexcept {
  const double q1 = x.hi / y.hi;
  DD r = dd_add(x, dd_neg(dd_mul_d(y, q1)));
  const double q2 = r.hi / y.hi;
  r = dd_add(r, dd_neg(dd_mul_d(y, q2)));
  const double q3 = r.hi / y.hi;
  DD q = quick_two_sum(q1, q2);
  return dd_add(q, DD{q3, 0.0});
}

/// Round hi+lo to binary32 with round-to-nearest-even (result exact for any MXCSR).
inline float dd_to_float(DD x, bool ftz) noexcept {
  uint64_t b = std::bit_cast<uint64_t>(x.hi);
  if (x.lo != 0.0 && (b & 1u) == 0) {
    // Round to odd: move to the neighbour with an odd significand on lo's side.
    const bool away = (x.lo > 0.0) == (x.hi > 0.0);
    b = away ? b + 1 : b - 1;
  }
  const bool sign = (b >> 63) != 0;
  const int bexp = int((b >> 52) & 0x7FF);
  if (bexp == 0x7FF) {  // inf/NaN pass through (not produced by callers)
    return std::bit_cast<float>(uint32_t(sign ? 0xFF800000u : 0x7F800000u));
  }
  const uint64_t frac = b & 0xFFFFFFFFFFFFFull;
  if (bexp == 0 && frac == 0) return std::bit_cast<float>(uint32_t(sign ? 0x80000000u : 0u));
  const u128 m = bexp ? (frac | (1ull << 52)) : frac;
  const int e = (bexp ? bexp : 1) - 1075;
  return std::bit_cast<float>(round_pack<float>(sign, m, e, kRoundNearest, ftz));
}

/// sin(r) or cos(r) for |r| <= pi/4 in double-double.
inline DD dd_sin_small(DD r) noexcept {
  const DD r2 = dd_mul(r, r);
  // sum_{k=0}^{13} (-1)^k r^(2k) / (2k+1)!
  DD s = (13 & 1) ? dd_neg(kInvFact[27]) : kInvFact[27];
  for (int k = 12; k >= 0; --k) {
    const DD c = (k & 1) ? dd_neg(kInvFact[2 * k + 1]) : kInvFact[2 * k + 1];
    s = dd_add(dd_mul(s, r2), c);
  }
  return dd_mul(s, r);
}
inline DD dd_cos_small(DD r) noexcept {
  const DD r2 = dd_mul(r, r);
  DD s = (13 & 1) ? dd_neg(kInvFact[26]) : kInvFact[26];
  for (int k = 12; k >= 0; --k) {
    const DD c = (k & 1) ? dd_neg(kInvFact[2 * k]) : kInvFact[2 * k];
    s = dd_add(dd_mul(s, r2), c);
  }
  return s;
}

/// Payne-Hanek: |x| (finite, >= pi/4) = (4n + q) * pi/2 + r, |r| <= pi/4.
inline DD reduce_pio2(uint32_t mag, int& quadrant) noexcept {
  const int bexp = int(mag >> 23);
  const uint64_t mx = (mag & 0x7FFFFFu) | 0x800000u;  // |x| >= pi/4 is normal
  const int ex = bexp - 150;                           // |x| = mx * 2^ex
  int i0 = ex - 1;
  if (i0 < 1) i0 = 1;
  // 192-bit window of 2/pi: bits i0 .. i0+191 (bit 1 = first bit after the point).
  uint64_t w[3];
  for (int j = 0; j < 3; ++j) {
    const int start = i0 + 64 * j;  // first bit index of this word
    const int word = (start - 1) / 64;
    const int off = (start - 1) % 64;
    uint64_t v = kTwoOverPi[word] << off;
    if (off) v |= kTwoOverPi[word + 1] >> (64 - off);
    w[j] = v;
  }
  // P = mx * W (W = w0:w1:w2, big-endian) as four 64-bit words p0 (high) .. p3.
  const u128 t2 = u128(w[2]) * mx;
  const u128 t1 = u128(w[1]) * mx + (t2 >> 64);
  const u128 t0 = u128(w[0]) * mx + (t1 >> 64);
  const uint64_t p3 = uint64_t(t2), p2 = uint64_t(t1), p1 = uint64_t(t0),
                 p0 = uint64_t(t0 >> 64);
  // Binary point after bit bp (counted from bit 0 of p3).
  const int bp = i0 + 191 - ex;
  auto bit_range = [&](int lo_bit) -> u128 {  // 128 bits starting at lo_bit
    u128 out = 0;
    const uint64_t words[4] = {p3, p2, p1, p0};  // little-endian word order
    for (int b = 0; b < 2; ++b) {
      const int pos = lo_bit + 64 * b;
      const int wi = pos / 64, off = pos % 64;
      uint64_t v = wi < 4 ? words[wi] >> off : 0;
      if (off && wi + 1 < 4) v |= words[wi + 1] << (64 - off);
      out |= u128(v) << (64 * b);
    }
    return out;
  };
  const u128 above = bit_range(bp);  // integer part (low bits)
  u128 frac = bit_range(bp - 128);   // 128 fraction bits
  quadrant = int(uint64_t(above) & 3u);
  bool neg = false;
  if (frac >> 127) {  // fraction >= 1/2: use frac - 1
    frac = (~frac) + 1;  // 2^128 - frac
    neg = true;
    quadrant = (quadrant + 1) & 3;
  }
  if (frac == 0) return {0.0, 0.0};
  const int lz = clz128(frac);
  const u128 nrm = frac << lz;  // msb at bit 127; value = nrm * 2^(-128-lz)
  const uint64_t hi_int = uint64_t(nrm >> 75);
  const uint64_t lo_int = uint64_t(nrm >> 22) & ((1ull << 53) - 1);
  const double hi = double(hi_int) * std::bit_cast<double>(uint64_t(1023 + 75 - 128 - lz) << 52);
  const double lo = double(lo_int) * std::bit_cast<double>(uint64_t(1023 + 22 - 128 - lz) << 52);
  DD f = quick_two_sum(hi, lo);
  if (neg) f = dd_neg(f);
  return dd_mul(f, kPiOver2);
}

inline float sincos_impl(float x, bool want_cos) noexcept {
  const uint32_t u = std::bit_cast<uint32_t>(x);
  const uint32_t mag = u & 0x7FFFFFFFu;
  const bool neg = (u >> 31) != 0;
  if (mag > 0x7F800000u) return std::bit_cast<float>(u | 0x00400000u);  // NaN
  if (mag == 0x7F800000u) return std::bit_cast<float>(0xFFC00000u);     // +-inf
  if (mag == 0) return want_cos ? 1.0f : x;
  ScopedDefaultCsr env;
  int q = 0;
  DD r;
  if (mag <= 0x3F490FDAu) {  // |x| <= largest float below pi/4
    r = {double(std::bit_cast<float>(mag)), 0.0};
  } else {
    r = reduce_pio2(mag, q);
  }
  DD v;
  bool flip;
  if (want_cos) {
    // cos(|x|): q0 cos r, q1 -sin r, q2 -cos r, q3 sin r
    v = (q & 1) ? dd_sin_small(r) : dd_cos_small(r);
    flip = (q == 1 || q == 2);
  } else {
    // sin(|x|): q0 sin r, q1 cos r, q2 -sin r, q3 -cos r
    v = (q & 1) ? dd_cos_small(r) : dd_sin_small(r);
    flip = (q >= 2) != neg;
  }
  if (flip) v = dd_neg(v);
  return dd_to_float(v, false);
}

}  // namespace detail

/// log2(x), correctly rounded. With flush_denormal_input, denormal inputs count as zero
/// (VMX non-Java mode / MXCSR.DAZ semantics).
inline float venom_log2f(float x, bool flush_denormal_input = false) noexcept {
  using namespace detail;
  uint32_t u = std::bit_cast<uint32_t>(x);
  const uint32_t mag = u & 0x7FFFFFFFu;
  if (mag > 0x7F800000u) return std::bit_cast<float>(u | 0x00400000u);  // NaN
  if (flush_denormal_input && mag < 0x00800000u) u &= 0x80000000u;
  if ((u & 0x7FFFFFFFu) == 0) return std::bit_cast<float>(0xFF800000u);  // -inf
  if (u >> 31) return std::bit_cast<float>(0xFFC00000u);                 // negative
  if (mag == 0x7F800000u) return x;                                      // +inf
  int bexp = int(mag >> 23);
  uint32_t frac = mag & 0x7FFFFFu;
  if (bexp == 0) {  // normalize a denormal
    const int s = __builtin_clz(frac) - 8;
    frac = (frac << s) & 0x7FFFFFu;
    bexp = 1 - s;
  }
  int e = bexp - 127;
  double m = double(frac | 0x800000u) * 0x1p-23;  // [1, 2)
  if (frac > 0x3504F3u) {                          // m > sqrt(2): use m/2
    m *= 0.5;
    ++e;
  }
  if ((_mm_getcsr() & kCsrRcMask) == 0) {
    // Plain double evaluation (relative error below 2^-48; all values normal or zero, so
    // FTZ/DAZ cannot act). Used only when every value within 2^-45 of it rounds to the same
    // binary32, i.e. when it is certainly the correctly rounded result found below.
    const double q = (m - 1.0) / (m + 1.0);
    const double z = q * q;
    double p = 1.0 / 25;
    p = p * z + 1.0 / 23;
    p = p * z + 1.0 / 21;
    p = p * z + 1.0 / 19;
    p = p * z + 1.0 / 17;
    p = p * z + 1.0 / 15;
    p = p * z + 1.0 / 13;
    p = p * z + 1.0 / 11;
    p = p * z + 1.0 / 9;
    p = p * z + 1.0 / 7;
    p = p * z + 1.0 / 5;
    p = p * z + 1.0 / 3;
    p = p * z + 1.0;
    const double y = double(e) + (q * p) * 2.8853900817779268;  // 2/ln 2
    const float lo = _mm_cvtss_f32(_mm_cvtsd_ss(_mm_setzero_ps(), _mm_set_sd(y * (1.0 - 0x1p-45))));
    const float hi = _mm_cvtss_f32(_mm_cvtsd_ss(_mm_setzero_ps(), _mm_set_sd(y * (1.0 + 0x1p-45))));
    if (lo == hi) [[likely]] return lo;
  }
  ScopedDefaultCsr env;
  // ln(m) = 2 atanh(t), t = (m-1)/(m+1); m-1 and m+1 are exact.
  const DD t = dd_div(DD{m - 1.0, 0.0}, DD{m + 1.0, 0.0});
  const DD t2 = dd_mul(t, t);
  DD s = kInvOdd[22];
  for (int k = 21; k >= 0; --k) s = dd_add(dd_mul(s, t2), kInvOdd[k]);
  const DD ln_m = dd_mul_d(dd_mul(s, t), 2.0);
  const DD r = dd_add(DD{double(e), 0.0}, dd_mul(ln_m, kInvLn2));
  return dd_to_float(r, false);
}

/// 2^x, correctly rounded; ftz flushes tiny results (tininess after rounding).
inline float venom_exp2f(float x, bool ftz = false) noexcept {
  using namespace detail;
  const uint32_t u = std::bit_cast<uint32_t>(x);
  const uint32_t mag = u & 0x7FFFFFFFu;
  if (mag > 0x7F800000u) return std::bit_cast<float>(u | 0x00400000u);
  if (u == 0x7F800000u) return x;
  if (u == 0xFF800000u) return 0.0f;
  if (!(u >> 31) && mag >= 0x43000000u) return std::bit_cast<float>(0x7F800000u);  // x >= 128
  if ((u >> 31) && mag >= 0x43170000u) return 0.0f;                               // x <= -151
  ScopedDefaultCsr env;
  const double xd = double(x);
  // k = nearest integer (ties away; any consistent choice works), f = x - k exact.
  const double shifted = xd + (xd < 0 ? -0.5 : 0.5);
  const int k = int(shifted);  // truncation toward zero
  const double f = xd - double(k);
  const DD g = dd_mul_d(kLn2, f);  // |g| <= 0.347
  DD s = kInvFact[24];
  for (int n = 23; n >= 0; --n) s = dd_add(dd_mul(s, g), kInvFact[n]);
  const double scale = std::bit_cast<double>(uint64_t(1023 + k) << 52);  // exact 2^k
  const DD r{s.hi * scale, s.lo * scale};
  return dd_to_float(r, ftz);
}

inline float venom_sinf(float x) noexcept { return detail::sincos_impl(x, false); }
inline float venom_cosf(float x) noexcept { return detail::sincos_impl(x, true); }

/// live_csr must be the current MXCSR (the fast path relies on its rounding mode).
inline double venom_fma_live(double a, double b, double c, uint32_t live_csr) noexcept {
  const uint32_t csr = live_csr;
  if ((csr & kCsrRcMask) == 0) {
    const uint64_t ua = std::bit_cast<uint64_t>(a), ub = std::bit_cast<uint64_t>(b),
                   uc = std::bit_cast<uint64_t>(c);
    const int ea = int((ua >> 52) & 0x7FF) - 1023, eb = int((ub >> 52) & 0x7FF) - 1023,
              ec = int((uc >> 52) & 0x7FF) - 1023;
    if (ea >= -450 && ea <= 450 && eb >= -450 && eb <= 450 && ec >= -900 && ec <= 900) {
      const detail::DD u = detail::two_prod(a, b);   // a*b = u.hi + u.lo exactly
      const detail::DD t = detail::two_sum(c, u.hi);  // c + u.hi = t.hi + t.lo exactly
      const detail::DD v = detail::two_sum(t.lo, u.lo);
      const double r = t.hi + detail::round_to_odd_sum(v.hi, v.lo);
      const uint64_t ur = std::bit_cast<uint64_t>(r);
      if (((ur >> 52) & 0x7FF) >= 1023 - 960) return r;  // excludes 0 and tiny results
    }
  }
  return venom_fma_soft(a, b, c, csr);
}

/// live_csr must be the current MXCSR (the fast path relies on its rounding mode).
inline float venom_fmaf_live(float a, float b, float c, uint32_t live_csr) noexcept {
  const uint32_t csr = live_csr;
  if ((csr & kCsrRcMask) == 0) {
    const uint32_t ua = std::bit_cast<uint32_t>(a), ub = std::bit_cast<uint32_t>(b),
                   uc = std::bit_cast<uint32_t>(c);
    auto normal = [](uint32_t u) { return ((u + 0x00800000u) & 0x7F800000u) >= 0x01000000u; };
    if (normal(ua) && normal(ub) && normal(uc)) {
      const double p = double(a) * double(b);  // exact (24 x 24 bits)
      const detail::DD s = detail::two_sum(p, double(c));
      const double r = detail::round_to_odd_sum(s.hi, s.lo);
      const uint64_t mag = std::bit_cast<uint64_t>(r) & 0x7FFFFFFFFFFFFFFFull;
      // [2^-125, 2^127): the binary32 result is normal and finite; CVTSD2SS under RN is exact
      // rounding of the round-to-odd value, so the result equals the fused one.
      if (mag >= 0x3820000000000000ull && mag < 0x47E0000000000000ull) {
        return _mm_cvtss_f32(_mm_cvtsd_ss(_mm_setzero_ps(), _mm_set_sd(r)));
      }
    }
  }
  return venom_fmaf_soft(a, b, c, csr);
}

inline double venom_fma(double a, double b, double c) noexcept {
  if (kHasFma3) [[likely]] {
    const double r = hw_fma(a, b, c);
    if (r == r) [[likely]] return r;
  }
  return venom_fma_live(a, b, c, read_csr());
}
inline float venom_fmaf(float a, float b, float c) noexcept {
  if (kHasFma3) [[likely]] {
    const float r = hw_fmaf(a, b, c);
    if (r == r) [[likely]] return r;
  }
  return venom_fmaf_live(a, b, c, read_csr());
}

}  // namespace rex::ppc::venom_fp

namespace rex::ppc {
using venom_fp::venom_cosf;
using venom_fp::venom_exp2f;
using venom_fp::venom_floorf;
using venom_fp::venom_fma;
using venom_fp::venom_fmaf;
using venom_fp::venom_fmaf_live;
using venom_fp::venom_fma_live;
using venom_fp::venom_ldexpf;
using venom_fp::venom_log2f;
using venom_fp::venom_sinf;
using venom_fp::venom_sqrt;
using venom_fp::venom_sqrtf;
using venom_fp::venom_truncf;
}  // namespace rex::ppc

#pragma float_control(pop)
