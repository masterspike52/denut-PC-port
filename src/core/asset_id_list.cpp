#include "core/asset_id_list.h"

#include "core/array.h"
#include "core/asset_id.h"
#include "core/memory.h"

// 0x8228E810
AssetIdList* AssetIdList_Create(uint32_t capacity)
{
    auto* list = static_cast<AssetIdList*>(Mem_Alloc(sizeof(AssetIdList)));
    list->array = Array_Create(sizeof(AssetId), capacity);
    return list;
}

// 0x8228E868
uint32_t AssetIdList_Add(AssetIdList* list, const uint32_t* id)
{
    auto* element = static_cast<AssetId*>(Array_Push(&list->array));
    *element = *id;
    return static_cast<uint32_t>(element - reinterpret_cast<AssetId*>(list->array->begin));
}

// 0x8228E8B8. qsort order for ids, the lowest first; the Xbox compares by the sign of their difference.
int Compare_S32Ascending(const void* a, const void* b)
{
    const auto difference = static_cast<int32_t>(*static_cast<const uint32_t*>(a) - *static_cast<const uint32_t*>(b));
    return difference < 0 ? -1 : difference > 0 ? 1 : 0;
}

// 0x8228E8E0. The highest first.
int Compare_S32Descending(const void* a, const void* b)
{
    return -Compare_S32Ascending(a, b);
}
