#pragma once

#include <cstdint>

struct Array;

// Wraps an Array of AssetIds.
struct AssetIdList
{
    Array* array;
};

AssetIdList* AssetIdList_Create(uint32_t capacity);         // 0x8228E810
uint32_t AssetIdList_Add(AssetIdList* list, const uint32_t* id); // 0x8228E868, returns the index
int Compare_S32Ascending(const void* a, const void* b);          // 0x8228E8B8, qsort order for ids
int Compare_S32Descending(const void* a, const void* b);         // 0x8228E8E0
