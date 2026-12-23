#include "game/physics_sounds.h"

#include <cstring>

#include "core/asset_id.h"
#include "core/io/file_requests.h"
#include "core/io/file_streamer.h"
#include "core/memory.h"
#include "game/named_assets.h"

uint8_t* g_physicsSounds;
uint32_t g_physicsSoundCount;  // 0x82DF1E60
uint8_t* g_interactSounds;     // 0x82DF1E64
uint32_t g_interactSoundCount; // 0x82DF1E68
void* g_waterCues;             // 0x82DF1E6C

namespace
{
constexpr uint32_t kPhysicsSoundSize = 196;
constexpr uint32_t kInteractSoundSize = 72;
} // namespace

// 0x823507E8. havokphysics_sfx lists the tables; each is appended to g_physicsSounds and released.
void PhysicsSounds_Load()
{
    g_physicsSounds = nullptr;
    g_physicsSoundCount = 0;
    uint32_t total = 0;

    AssetId id;
    const AssetId* tables = nullptr;
    if (NamedAssets_Find("havokphysics_sfx", &id))
        tables = static_cast<const AssetId*>(Asset_Get(&id, 0));
    const uint32_t tableCount = Asset_GetSize(const_cast<AssetId*>(tables)) / sizeof(AssetId);
    for (uint32_t i = 0; i < tableCount; ++i)
    {
        void* table = Asset_Get(&tables[i], 0);
        const uint32_t size = Asset_GetSize(table);
        uint8_t* dest;
        if (g_physicsSounds)
        {
            // The Xbox copies through a temporary block it never frees.
            auto* copy = static_cast<uint8_t*>(Mem_AllocZeroed(total));
            std::memcpy(copy, g_physicsSounds, total);
            Mem_Free(g_physicsSounds);
            g_physicsSounds = static_cast<uint8_t*>(Mem_AllocZeroed(size + total));
            std::memcpy(g_physicsSounds, copy, total);
            dest = g_physicsSounds + total;
        }
        else
        {
            dest = static_cast<uint8_t*>(Mem_AllocZeroed(size));
            g_physicsSounds = dest;
        }
        std::memcpy(dest, table, size);
        total += size;
        g_physicsSoundCount += Asset_GetSize(table) / kPhysicsSoundSize;
        Asset_Release(table);
    }
    Asset_Release(const_cast<AssetId*>(tables));

    if (NamedAssets_Find("interactphysics_sfx", &id))
    {
        g_interactSounds = static_cast<uint8_t*>(Asset_Get(&id, 0));
        g_interactSoundCount = Asset_GetSize(g_interactSounds) / kInteractSoundSize;
    }
    else
    {
        g_interactSounds = nullptr;
        g_interactSoundCount = 0;
    }
    g_waterCues = nullptr;
    if (NamedAssets_Find("havokwater_sfx", &id))
        g_waterCues = Asset_Get(&id, 0);
}
