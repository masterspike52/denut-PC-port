#pragma once

#if defined(_M_X64) || defined(__x86_64__)
#include <immintrin.h>
#endif

#include <cstdint>

namespace render
{
// Tells the processor that this thread is only waiting.
inline void PauseProcessor()
{
#if defined(_M_X64) || defined(__x86_64__)
    _mm_pause();
#else
    __asm__ __volatile__("yield");
#endif
}

// Brings the cache line in early.
inline void PrefetchLine(const char* address)
{
#if defined(_M_X64) || defined(__x86_64__)
    _mm_prefetch(address, _MM_HINT_T0);
#else
    __builtin_prefetch(address);
#endif
}

// Looks for a few hundredths of a millisecond: what's waited for often comes sooner than a sleeping thread could wake.
template <typename Condition>
void SpinUntil(Condition condition)
{
    constexpr uint32_t kSpins = 1000;
    for (uint32_t i = 0; i < kSpins && !condition(); ++i)
        PauseProcessor();
}
} // namespace render
