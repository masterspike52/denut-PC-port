#include "assets/record_types.h"

// Anim tables: AnimTableAsset in game/asset_handlers.h, then its EntityAnimEntry rows, in game/entity_states.h.
namespace assets
{
namespace
{
constexpr uint32_t kRowsAt = 0x08;
constexpr uint32_t kRowBytes = 0x5C;

void VisitRow(Codec& c, uint32_t at)
{
    c.Text("name", at, 0x40);
    c.Aid("animation", at + 0x40);
    c.Aid("events", at + 0x44);
    c.F32("speed", at + 0x48);
    c.F32("startTime", at + 0x4C);
    c.F32("playFadeTime", at + 0x50);
    c.F32("layerFadeTime", at + 0x54);
    c.I8("playMode", at + 0x58);
    c.I8("endMode", at + 0x59);
    c.I8("blendMode", at + 0x5A);
    c.I8("slot", at + 0x5B);
}
} // namespace

// The game keeps the rows' address in AnimTableAsset::entries, which is 0 in every asset.
void VisitAnimTable(Codec& c, uint32_t at)
{
    const uint32_t count = c.U32("entryCount", at);
    if (c.Size() != kRowsAt + count * kRowBytes)
        c.Fail("an anim table whose size isn't its rows'");
    c.List("entries", at + kRowsAt, count, kRowBytes, VisitRow);
}
} // namespace assets
