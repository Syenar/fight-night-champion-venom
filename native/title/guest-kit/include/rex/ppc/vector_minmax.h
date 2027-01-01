#pragma once

#include <simde/x86/sse.h>

namespace rex::ppc {
namespace detail {
inline simde__m128 select_fp_lanes(simde__m128 mask, simde__m128 yes, simde__m128 no) {
  return simde_mm_or_ps(simde_mm_and_ps(mask, yes), simde_mm_andnot_ps(mask, no));
}

inline simde__m128 vmx_propagate_nan(simde__m128 a, simde__m128 b, simde__m128 ordered) {
  const auto nan = select_fp_lanes(simde_mm_cmpunord_ps(a, a), a, b);
  return select_fp_lanes(simde_mm_cmpunord_ps(a, b), nan, ordered);
}
}  // namespace detail

// VMX keeps the first NaN operand and orders -0 below +0. SSE min/max
// select the second operand for these cases, so evaluate both orders.
inline simde__m128 vector_max_fp(simde__m128 a, simde__m128 b) {
  const auto ordered = simde_mm_and_ps(simde_mm_max_ps(a, b), simde_mm_max_ps(b, a));
  return detail::vmx_propagate_nan(a, b, ordered);
}

inline simde__m128 vector_min_fp(simde__m128 a, simde__m128 b) {
  const auto ordered = simde_mm_or_ps(simde_mm_min_ps(a, b), simde_mm_min_ps(b, a));
  return detail::vmx_propagate_nan(a, b, ordered);
}
}  // namespace rex::ppc
