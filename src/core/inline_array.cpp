#include "core/inline_array.h"

#include <cstring>

#include "core/memory.h"
#include "core/sort.h"

namespace
{
constexpr uint32_t kMaxCapacity = 0x10000;
constexpr uint16_t kNoStorageCapacity = 16;
} // namespace

void InlineArray_Sort(const InlineArray* array, int (*compare)(const void* a, const void* b))
{
    Sort_Elements(array->data, array->count, array->elementSize, compare);
}

// 0x821E2F48. A filled array starts with every element present and zeroed; otherwise it starts empty.
void InlineArray_Init(InlineArray* array, uint16_t elementSize, uint32_t capacity, uint32_t filled)
{
    if (capacity > kMaxCapacity)
        capacity = kMaxCapacity;
    array->elementSize = elementSize;
    if (!capacity)
    {
        array->data = nullptr;
        array->end = nullptr;
        array->storageEnd = nullptr;
        array->capacity = kNoStorageCapacity;
        array->count = 0;
        return;
    }

    const uint32_t size = elementSize * capacity;
    array->capacity = static_cast<uint16_t>(capacity);
    if (filled)
    {
        array->data = static_cast<uint8_t*>(Mem_AllocZeroed(size));
        array->count = static_cast<uint16_t>(capacity);
        array->storageEnd = array->data + size;
        array->end = array->data + size;
        return;
    }
    array->data = static_cast<uint8_t*>(Mem_Alloc(size));
    array->end = array->data;
    array->storageEnd = array->data + size;
    array->count = 0;
}

// 0x822ED910. Adds room for count more elements; data and end move with the block.
void InlineArray_Grow(InlineArray* array, uint32_t count)
{
    const size_t used = static_cast<size_t>(array->end - array->data);
    const uint32_t size = static_cast<uint32_t>(used + array->elementSize * count);
    uint8_t* data = static_cast<uint8_t*>(array->data ? Mem_Realloc(array->data, size) : Mem_Alloc(size));
    array->data = data;
    array->end = data + used;
    array->storageEnd = data + size;
}

// 0x82216C18. The new element isn't cleared.
void* InlineArray_Push(InlineArray* array)
{
    if (array->end == array->storageEnd)
        InlineArray_Grow(array, array->capacity);
    uint8_t* element = array->end;
    ++array->count;
    array->end = element + array->elementSize;
    return element;
}

// 0x822ED978
void* InlineArray_PushZeroed(InlineArray* array)
{
    if (array->end == array->storageEnd)
        InlineArray_Grow(array, array->capacity);
    uint8_t* element = array->end;
    ++array->count;
    array->end = element + array->elementSize;
    std::memset(element, 0, array->elementSize);
    return element;
}

// 0x8224D708
void InlineArray_Remove(InlineArray* array, void* element)
{
    uint8_t* target = static_cast<uint8_t*>(element);
    uint8_t* last = array->end - array->elementSize;
    if (target < last)
        std::memmove(target, target + array->elementSize, static_cast<size_t>(last - target));

    --array->count;
    array->end -= array->elementSize;
}

// 0x8223D7B8. Frees the storage and leaves the array empty.
void InlineArray_Free(InlineArray* array)
{
    if (array->data)
        Mem_Free(array->data);
    array->data = nullptr;
    array->end = nullptr;
    array->storageEnd = nullptr;
    array->count = 0;
}

// 0x822ED870. The target takes the source's elements and capacity, in new storage only when its own is smaller.
void InlineArray_Assign(const InlineArray* source, InlineArray* target)
{
    const size_t capacity = static_cast<size_t>(source->storageEnd - source->data);
    const size_t used = static_cast<size_t>(source->end - source->data);
    if (capacity > static_cast<size_t>(target->storageEnd - target->data))
    {
        if (target->data)
            Mem_Free(target->data);
        target->data = static_cast<uint8_t*>(Mem_Alloc(static_cast<uint32_t>(capacity)));
    }
    target->end = target->data + used;
    target->storageEnd = target->data + capacity;
    if (used)
        std::memcpy(target->data, source->data, used);
    target->elementSize = source->elementSize;
    target->capacity = source->capacity;
    target->count = source->count;
}

// 0x822ED9F0. Moves the last element into the removed one's place, so order isn't kept.
void InlineArray_Remove_822ED9F0(InlineArray* array, void* element)
{
    uint8_t* target = static_cast<uint8_t*>(element);
    uint8_t* last = array->end - array->elementSize;
    if (target < last)
        std::memcpy(target, last, array->elementSize);

    --array->count;
    array->end -= array->elementSize;
}
