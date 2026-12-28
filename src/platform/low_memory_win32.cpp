#include "platform/low_memory.h"

#include <windows.h>

#include <algorithm>
#include <cstdint>

namespace platform::low_memory
{
void* Reserve(size_t most, size_t* size)
{
    constexpr uintptr_t kLowLimit = 0x100000000ull;
    constexpr uintptr_t kLowStart = 0x10000;
    constexpr size_t kGranularity = 0x10000;
    for (int attempt = 0; attempt < 4; ++attempt)
    {
        uintptr_t bestBase = 0;
        size_t bestSize = 0;
        uintptr_t address = kLowStart;
        MEMORY_BASIC_INFORMATION info;
        while (address < kLowLimit && ::VirtualQuery(reinterpret_cast<void*>(address), &info, sizeof(info)))
        {
            const uintptr_t regionBase = reinterpret_cast<uintptr_t>(info.BaseAddress);
            const uintptr_t regionEnd = regionBase + info.RegionSize;
            if (info.State == MEM_FREE)
            {
                const uintptr_t start = (regionBase + kGranularity - 1) & ~(kGranularity - 1);
                const uintptr_t end = std::min(regionEnd, kLowLimit);
                if (end > start && end - start > bestSize)
                {
                    bestBase = start;
                    bestSize = end - start;
                }
            }
            address = regionEnd;
        }

        if (!bestSize)
            return nullptr;
        bestSize = std::min(bestSize, most);
        // Another thread can take the range between the scan and this call, so scan again on failure.
        if (void* const base =
                ::VirtualAlloc(reinterpret_cast<void*>(bestBase), bestSize, MEM_RESERVE, PAGE_READWRITE))
        {
            *size = bestSize;
            return base;
        }
    }
    return nullptr;
}

bool Commit(void* start, size_t size)
{
    return ::VirtualAlloc(start, size, MEM_COMMIT, PAGE_READWRITE) != nullptr;
}
} // namespace platform::low_memory
