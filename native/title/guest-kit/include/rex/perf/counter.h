#pragma once
#include <cstdint>
namespace rex::perf {
// Same values as ReXGlue's rex/perf/counter.h.
enum class CounterId : uint16_t { kFunctionsDispatched = 8 };
void IncrementCounter(CounterId id, int64_t delta = 1);
}  // namespace rex::perf
#define PROFILE_FUNCTION_DISPATCHED() rex::perf::IncrementCounter(rex::perf::CounterId::kFunctionsDispatched)
