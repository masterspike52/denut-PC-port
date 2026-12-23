#include "assets/record_types.h"

// The assets a XUI package keeps loaded: CacheFileRecord in game/xui_packages.cpp, up to one of kind 0.
namespace assets
{
namespace
{
constexpr uint32_t kEnd = 0;
constexpr uint32_t kTexture = 1;
constexpr uint32_t kOther = 2;
} // namespace

void VisitXuiCacheFile(Codec& c, uint32_t at)
{
    c.BeginList("records");
    while (c.Ok() && at < c.Size())
    {
        c.BeginItem();
        const uint32_t kind = c.U32("kind", at);
        const uint32_t size = c.U32("nextOffset", at + 0x04);
        if (kind == kTexture || kind == kOther)
            c.Aid("assetId", at + 0x08);
        else if (kind != kEnd)
            c.Fail("a XUI cache file record of an unknown kind");
        c.EndItem();
        if (size == 0)
            c.Fail("a XUI cache file record without a size");
        at += size;
    }
    c.EndList();
}
} // namespace assets
