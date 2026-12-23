#include "assets/record_types.h"

// Composite effects, kind 4: the ids of the effects EffectListInstance's constructor (game/effect_lists.cpp) spawns.
namespace assets
{
namespace
{
constexpr uint32_t kEntryBytes = 8;

// The first entry's unk00 is the effect's kind, and nothing reads the others'.
void VisitEntry(Codec& c, uint32_t at)
{
    c.U32("unk00", at);
    c.Aid("effectId", at + 0x04);
}
} // namespace

void VisitCompositeEffect(Codec& c, uint32_t at)
{
    c.List("entries", at, c.Size() / kEntryBytes, kEntryBytes, VisitEntry);
}
} // namespace assets
