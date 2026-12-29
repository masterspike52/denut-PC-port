#include "core/array.h"

#include <cstddef>
#include <cstring>

#include "core/memory.h"
#include "core/sort.h"

void Array_Sort(const Array* array, int (*compare)(const void* a, const void* b))
{
    Sort_Elements(array->begin, Array_Count(array), array->elementSize, compare);
}

// 0x822ED5B8
Array* Array_Create(uint16_t elementSize, uint32_t capacity)
{
    auto* array = static_cast<Array*>(Mem_Alloc(sizeof(Array) + elementSize * capacity));
    if (capacity > 0x10000)
        capacity = 0x10000;

    uint8_t* storage = reinterpret_cast<uint8_t*>(array + 1);
    array->elementSize = elementSize;
    array->growBy = static_cast<uint16_t>(capacity ? capacity : 10);
    array->begin = storage;
    array->end = storage;
    array->capacityEnd = storage + elementSize * capacity;
    return array;
}

// 0x821D6320
void* Array_Push(Array** arrayRef)
{
    Array* array = *arrayRef;
    if (array->end == array->capacityEnd)
    {
        const uint32_t count = Array_Count(array);
        const uint32_t capacity = array->growBy + count;
        array = static_cast<Array*>(Mem_Realloc(array, array->elementSize * capacity + sizeof(Array)));
        uint8_t* storage = reinterpret_cast<uint8_t*>(array + 1);
        array->begin = storage;
        array->end = storage + array->elementSize * count;
        array->capacityEnd = storage + array->elementSize * capacity;
        *arrayRef = array;
    }

    void* element = array->end;
    array->end += array->elementSize;
    return element;
}

// 0x822ED758. Pushes, then moves the elements from index up one; returns the element at index.
void* Array_InsertAt(Array** arrayRef, uint32_t index)
{
    const uint32_t count = Array_Count(*arrayRef);
    uint8_t* element = static_cast<uint8_t*>(Array_Push(arrayRef));
    if (index != count)
    {
        Array* const array = *arrayRef;
        const uint32_t size = array->elementSize;
        element = array->begin + size * index;
        std::memmove(element + size, element, static_cast<size_t>(array->end - (index + 1) * size - array->begin));
    }
    return element;
}

// 0x822ED6E0. Same capacity and elements, in a new block.
Array* Array_Clone(const Array* source)
{
    const auto capacity = static_cast<size_t>(source->capacityEnd - source->begin);
    const auto used = static_cast<size_t>(source->end - source->begin);
    auto* const array = static_cast<Array*>(Mem_Alloc(static_cast<uint32_t>(capacity + sizeof(Array))));
    uint8_t* const storage = reinterpret_cast<uint8_t*>(array + 1);
    array->elementSize = source->elementSize;
    array->growBy = source->growBy;
    array->begin = storage;
    array->end = storage + used;
    array->capacityEnd = storage + capacity;
    std::memcpy(storage, source->begin, used);
    return array;
}

// 0x822ED640. Copies the elements into the target when they fit, else replaces it with a clone.
void Array_Assign(const Array* source, Array** target)
{
    Array* const array = *target;
    const auto used = static_cast<uint32_t>(source->end - source->begin);
    const auto room = static_cast<uint32_t>(array->capacityEnd - array->begin);
    if (room < used)
    {
        Mem_Free(array);
        *target = Array_Clone(source);
        return;
    }
    array->end = array->begin + used;
    array->elementSize = source->elementSize;
    array->capacityEnd = array->begin + source->elementSize * (room / source->elementSize);
    std::memcpy(array->begin, source->begin, used);
}

// 0x82228DD8. Moves the later elements down over it.
void Array_RemoveElement(Array* array, void* element)
{
    uint8_t* const target = static_cast<uint8_t*>(element);
    uint8_t* const last = array->end - array->elementSize;
    if (target < last)
        std::memmove(target, target + array->elementSize, static_cast<size_t>(last - target));
    array->end -= array->elementSize;
}

// 0x822ED7D8. Searches sorted elements from first to last, last included; nullptr when the key isn't there.
void* Array_BinarySearch(const Array* array, uint8_t* first, uint8_t* last,
                         int32_t (*compare)(const void* element, const void* key), const void* key)
{
    const ptrdiff_t size = array->elementSize;
    while ((last - first) / size != -1)
    {
        uint8_t* const middle = first + ((last - first) / size + 1) / 2 * size;
        const int32_t place = compare(middle, key);
        if (place == kSearchFound)
            return middle;
        if (place == kSearchBefore)
            last = middle - size;
        else if (place == kSearchAfter)
            first = middle + size;
        else
            return nullptr;
    }
    return nullptr;
}
