#include "platform/low_memory.h"

#include <sys/mman.h>

#include <algorithm>
#include <cstdint>

#include "platform/low_address.h"

namespace platform::low_memory
{
// Without MAP_FIXED the system takes the address only when the whole range is free there, and else gives another.
void* Reserve(size_t most, size_t* size)
{
    constexpr uintptr_t kLimit = kLowRangeStart + kLowRangeSize;
    constexpr uintptr_t kStart = kLowRangeStart + 0x1000000;
    constexpr size_t kStep = size_t{64} << 20;
    for (size_t wanted = most; wanted >= kStep; wanted -= kStep)
    {
        for (uintptr_t end = kLimit; end >= kStart + wanted; end -= kStep)
        {
            void* const place = reinterpret_cast<void*>(end - wanted);
            void* const base = ::mmap(place, wanted, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
            if (base == place)
            {
                *size = wanted;
                return base;
            }
            if (base != MAP_FAILED)
                ::munmap(base, wanted);
        }
    }
    return nullptr;
}

bool Commit(void* start, size_t size)
{
    return ::mprotect(start, size, PROT_READ | PROT_WRITE) == 0;
}
} // namespace platform::low_memory
