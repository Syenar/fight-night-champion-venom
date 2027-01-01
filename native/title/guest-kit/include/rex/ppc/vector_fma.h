#pragma once

#include <cstdint>
#include <simde/x86/sse2.h>

#include <rex/ppc/venom_fp.h>

namespace rex::ppc {
// Vectors are passed by value so guest destination/source register aliases
// cannot overwrite an operand before all lanes have been evaluated.
// Preserve the caller's FPSCR rounding and FTZ/DAZ policy.
//
// Venom M0.4: fused multiply-add with fixed results. VFMADD where the processor has it, the
// integer path of venom_fp.h otherwise and for NaN lanes; both give the same bits. It never calls UCRT fmaf (whose
// result depended on the installed UCRT and on CPU dispatch, and whose non-FMA3 path
// ignored FTZ/DAZ) and never depends on whether the build enabled -mfma.
inline simde__m128 vector_fma(simde__m128 a, simde__m128 b, simde__m128 c) {
  if (venom_fp::kHasFma3) [[likely]] {
    const __m128 r = venom_fp::hw_fma_ps(a, b, c);
    if (_mm_movemask_ps(_mm_cmpunord_ps(r, r)) == 0) [[likely]] return r;
  }
  alignas(16) float av[4], bv[4], cv[4], out[4];
  simde_mm_store_ps(av, a);
  simde_mm_store_ps(bv, b);
  simde_mm_store_ps(cv, c);
  const uint32_t csr = venom_fp::read_csr();
  for (unsigned i = 0; i < 4; ++i) {
    out[i] = venom_fp::venom_fmaf_live(av[i], bv[i], cv[i], csr);
  }
  return simde_mm_load_ps(out);
}

inline simde__m128 vector_fms(simde__m128 a, simde__m128 b, simde__m128 c) {
  // Fused a*b-c. vnmsubfp retains its existing outer sign-bit XOR, including
  // the signed-zero result of negating a rounded exact cancellation.
  return vector_fma(a, b, simde_mm_xor_ps(
      c, simde_mm_castsi128_ps(simde_mm_set1_epi32(int(0x80000000u)))));
}
}  // namespace rex::ppc
