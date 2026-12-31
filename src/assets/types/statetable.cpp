#include "assets/record_types.h"

// State tables: ActorBodyStateEntry rows, in game/entity.h, to the asset's end.
namespace assets
{
namespace
{
constexpr uint32_t kRowBytes = 0x88;

void VisitRow(Codec& c, uint32_t at)
{
    c.Text("name", at, 0x40);
    c.Aid("stateParams", at + 0x40);
    c.Aid("moveParams", at + 0x44);
    c.Text("animationName", at + 0x48, 0x40);
}
} // namespace

void VisitStateTable(Codec& c, uint32_t at)
{
    const uint32_t count = c.Size() / kRowBytes;
    if (count * kRowBytes != c.Size())
        c.Fail("a state table whose size isn't its rows'");
    c.List("entries", at, count, kRowBytes, VisitRow);
}
} // namespace assets
