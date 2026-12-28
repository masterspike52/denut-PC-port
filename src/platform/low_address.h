#pragma once

#include <cstdint>

// The game keeps many addresses in 32 bits, so its heap lies in one range of 4 GB: the first one, but on a Mac a higher
// one, as programs for Apple's processors get no memory below 4 GB. A test build can define another start.
#ifndef DENUT_LOW_RANGE_START
#ifdef __APPLE__
#define DENUT_LOW_RANGE_START 0x50000000000
#else
#define DENUT_LOW_RANGE_START 0
#endif
#endif

namespace platform
{
constexpr uintptr_t kLowRangeStart = DENUT_LOW_RANGE_START;
constexpr uintptr_t kLowRangeSize = uintptr_t{1} << 32;
static_assert(kLowRangeStart % kLowRangeSize == 0);

// 0 stands for null.
inline uint8_t* LowPointer(uint32_t address)
{
    if constexpr (kLowRangeStart != 0)
    {
        if (!address)
            return nullptr;
    }
    return reinterpret_cast<uint8_t*>(kLowRangeStart + address);
}

inline uint32_t LowAddress(const void* pointer)
{
    return static_cast<uint32_t>(reinterpret_cast<uintptr_t>(pointer));
}

inline bool IsLowPointer(const void* pointer)
{
    return reinterpret_cast<uintptr_t>(pointer) - kLowRangeStart < kLowRangeSize;
}
} // namespace platform
