#include "assets/record_types.h"

// Script tables: ActorMindAction rows, in game/actor_mind.h, to the asset's end.
namespace assets
{
namespace
{
constexpr uint32_t kRowBytes = 0x44;

void VisitRow(Codec& c, uint32_t at)
{
    c.Text("name", at, 0x40);
    c.Aid("goalsAsset", at + 0x40);
}
} // namespace

void VisitScriptTable(Codec& c, uint32_t at)
{
    const uint32_t count = c.Size() / kRowBytes;
    if (count * kRowBytes != c.Size())
        c.Fail("a script table whose size isn't its rows'");
    c.List("entries", at, count, kRowBytes, VisitRow);
}
} // namespace assets
