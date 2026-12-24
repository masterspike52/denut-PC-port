#pragma once

#include <immintrin.h>

#include <cstdint>

namespace render
{
// Looks for a few hundredths of a millisecond: what's waited for often comes sooner than a sleeping thread could wake.
template <typename Condition>
void SpinUntil(Condition condition)
{
    constexpr uint32_t kSpins = 1000;
    for (uint32_t i = 0; i < kSpins && !condition(); ++i)
        _mm_pause();
}
} // namespace render
