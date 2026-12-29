#include "core/sort.h"

#include <algorithm>
#include <cstdint>

namespace
{
constexpr size_t kFewElements = 8;
constexpr int kMostWaiting = 64; // the larger part always waits, so there's at most one for each halving

// The elements from first to last, last included.
struct Part
{
    uint8_t* first;
    uint8_t* last;
};
} // namespace

// 0x82236350
void Sort_Elements(void* elements, size_t count, size_t elementSize, int (*compare)(const void* a, const void* b))
{
    if (count < 2 || !elementSize)
        return;
    const auto swap = [elementSize](uint8_t* a, uint8_t* b) {
        if (a != b)
            std::swap_ranges(a, a + elementSize, b);
    };

    Part waiting[kMostWaiting];
    int waitingCount = 0;
    auto* const start = static_cast<uint8_t*>(elements);
    waiting[waitingCount++] = {start, start + (count - 1) * elementSize};
    while (waitingCount)
    {
        const auto [first, last] = waiting[--waitingCount];
        const size_t partCount = static_cast<size_t>(last - first) / elementSize + 1;
        if (partCount <= kFewElements)
        {
            for (uint8_t* end = last; end > first; end -= elementSize)
            {
                uint8_t* most = first;
                for (uint8_t* each = first + elementSize; each <= end; each += elementSize)
                {
                    if (compare(each, most) > 0)
                        most = each;
                }
                swap(most, end);
            }
            continue;
        }

        uint8_t* middle = first + partCount / 2 * elementSize;
        if (compare(first, middle) > 0)
            swap(first, middle);
        if (compare(first, last) > 0)
            swap(first, last);
        if (compare(middle, last) > 0)
            swap(middle, last);

        uint8_t* up = first;
        uint8_t* down = last;
        for (;;)
        {
            if (middle > up)
            {
                do
                    up += elementSize;
                while (up < middle && compare(up, middle) <= 0);
            }
            if (middle <= up)
            {
                do
                    up += elementSize;
                while (up <= last && compare(up, middle) <= 0);
            }
            do
                down -= elementSize;
            while (down > middle && compare(down, middle) > 0);
            if (up > down)
                break;
            swap(up, down);
            if (middle == down)
                middle = up;
        }

        // Those equal to the middle one next to it are in place already.
        down += elementSize;
        if (middle < down)
        {
            do
                down -= elementSize;
            while (down > middle && compare(down, middle) == 0);
        }
        if (middle >= down)
        {
            do
                down -= elementSize;
            while (down > first && compare(down, middle) == 0);
        }

        const Part low{first, down};
        const Part high{up, last};
        const bool isLowLarger = down - first >= last - up;
        for (const Part& part : {isLowLarger ? low : high, isLowLarger ? high : low})
        {
            if (part.first < part.last)
                waiting[waitingCount++] = part;
        }
    }
}
