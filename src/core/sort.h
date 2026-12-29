#pragma once

#include <cstddef>

// Use this, never std::qsort: equal elements end up in the Xbox's order on every system, and the game counts on it.
// For the same reason the game uses std::stable_sort rather than std::sort where elements can be equal.
void Sort_Elements(void* elements, size_t count, size_t elementSize,
                   int (*compare)(const void* a, const void* b)); // 0x82236350, the Xbox's qsort
