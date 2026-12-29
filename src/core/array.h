#pragma once

#include <cstdint>

// Growable array whose elements are stored right after this header.
struct Array
{
    uint16_t elementSize;
    uint16_t growBy; // the capacity it was created with, or 10 when that was 0
    uint8_t* begin;
    uint8_t* end;
    uint8_t* capacityEnd;
};

Array* Array_Create(uint16_t elementSize, uint32_t capacity); // 0x822ED5B8
void* Array_Push(Array** array); // 0x821D6320, may move the array; returns the new element
void* Array_InsertAt(Array** array, uint32_t index);  // 0x822ED758
void Array_RemoveElement(Array* array, void* element); // 0x82228DD8
Array* Array_Clone(const Array* source);               // 0x822ED6E0
void Array_Assign(const Array* source, Array** target); // 0x822ED640
void Array_Sort(const Array* array, int (*compare)(const void* a, const void* b)); // inlined on the Xbox

// What Array_BinarySearch's callback gives: where the key is from the element. -1 ends the search.
constexpr int32_t kSearchFound = 0;
constexpr int32_t kSearchBefore = 1;
constexpr int32_t kSearchAfter = 2;
void* Array_BinarySearch(const Array* array, uint8_t* first, uint8_t* last,
                         int32_t (*compare)(const void* element, const void* key), const void* key); // 0x822ED7D8

inline uint32_t Array_Count(const Array* array)
{
    return static_cast<uint32_t>((array->end - array->begin) / array->elementSize);
}

// Inlined at each use: index past the end gives nullptr.
inline void* Array_At(const Array* array, uint32_t index)
{
    if (Array_Count(array) <= index)
        return nullptr;
    return array->begin + array->elementSize * index;
}
