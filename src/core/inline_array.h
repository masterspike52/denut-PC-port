#pragma once

#include <cstdint>

// Packed array of fixed-size elements; end points one past the last element.
struct InlineArray
{
    uint8_t* data;
    uint8_t* end;
    uint8_t* storageEnd; // 0x08, one past the storage
    uint16_t elementSize;
    uint16_t capacity; // 0x0E, the capacity; 16 for an array made without storage
    uint16_t count;
};

// The elements as T, first and one past the last.
template <typename T>
T* InlineArray_Begin(const InlineArray& array)
{
    return reinterpret_cast<T*>(array.data);
}
template <typename T>
T* InlineArray_End(const InlineArray& array)
{
    return reinterpret_cast<T*>(array.end);
}

void InlineArray_Init(InlineArray* array, uint16_t elementSize, uint32_t capacity, uint32_t filled); // 0x821E2F48
void InlineArray_Grow(InlineArray* array, uint32_t count);   // 0x822ED910
void* InlineArray_Push(InlineArray* array);                  // 0x82216C18
void* InlineArray_PushZeroed(InlineArray* array);            // 0x822ED978
void InlineArray_Remove(InlineArray* array, void* element); // 0x8224D708
void InlineArray_Remove_822ED9F0(InlineArray* array, void* element); // 0x822ED9F0
void InlineArray_Free(InlineArray* array);                           // 0x8223D7B8
void InlineArray_Assign(const InlineArray* source, InlineArray* target); // 0x822ED870, copies the elements
void InlineArray_Sort(const InlineArray* array, int (*compare)(const void* a, const void* b)); // inlined on the Xbox
