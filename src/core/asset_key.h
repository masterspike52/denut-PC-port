#pragma once

#include <cstdint>

#include "core/asset_id.h"
#include "core/io/io_alloc.h"

// vtable 0x82001AF0, base 0x8210EFE8. Names one asset to the file manager and its databases.
class AssetKey : public IoBlockAllocated
{
public:
    explicit AssetKey(AssetId id_) : id(id_) {}
    virtual ~AssetKey() = default;                          // 0x8228FBD0
    virtual int32_t Compare(const AssetKey* other) const;   // 0x82241AB0
    virtual uint32_t GetType() const;                       // 0x8228FCF8
    virtual AssetKey* CopyTo(uint32_t unk, void* memory) const; // 0x8228FD10
    virtual AssetKey* Clone(uint32_t unk) const;            // 0x8228FC58
    virtual uint32_t Size() const;                          // 0x82A6AA10
    virtual AssetId Key() const;                            // 0x828C35C8

    AssetId id;
};
