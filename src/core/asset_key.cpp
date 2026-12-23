#include "core/asset_key.h"

#include <new>

// 0x82241AB0
int32_t AssetKey::Compare(const AssetKey* other) const
{
    return static_cast<int32_t>(id - other->id);
}

// 0x8228FCF8
uint32_t AssetKey::GetType() const
{
    return id ? id >> 24 : AssetType_Count;
}

// 0x8228FD10
AssetKey* AssetKey::CopyTo(uint32_t, void* memory) const
{
    if (!memory)
        return nullptr;
    return new (memory) AssetKey(id);
}

// 0x8228FC58
AssetKey* AssetKey::Clone(uint32_t unk) const
{
    return CopyTo(unk, IoAllocBlock(sizeof(AssetKey)));
}

// 0x82A6AA10; 8 on the Xbox, where callers use it to size copies.
uint32_t AssetKey::Size() const
{
    return sizeof(AssetKey);
}

// 0x828C35C8
AssetId AssetKey::Key() const
{
    return id;
}
