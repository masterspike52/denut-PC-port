#pragma once

#include <atomic>
#include <cstdint>

// A number that no resource header had before, for whoever changes one or what it points at. Never 0.
inline uint32_t NextRevision()
{
    static std::atomic<uint32_t> last{0};
    return ++last;
}
