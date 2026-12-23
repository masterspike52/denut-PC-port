#include "assets/types/misc.h"

// The garage's misc assets: the structs of game/garage_block_sets.h and .cpp, named by each visitor.
namespace assets
{
namespace
{
constexpr uint32_t kGarageName = 0x40;

// BlockListPair
void VisitBlockCount(Codec& c, uint32_t at)
{
    c.I32("count", at);
    c.Aid("block", at + 4);
}

// HumbaShopItem of game/humba_shop.h; UnlockableBlockSet is the same record, read only up to 0x44.
void VisitUnlock(Codec& c, uint32_t at)
{
    c.Aid("asset", at);
    c.Text("gameFlagName", at + 4, kGarageName);
    c.F32("price", at + 0x44);
    c.Record("hint", at + 0x48, VisitMiscHint);
}

// GarageClassGrouping
void VisitGrouping(Codec& c, uint32_t at)
{
    c.Text("name", at, kGarageName);
    c.Text("textKey", at + 0x40, kGarageName);
    c.Aid("subGroupings", at + 0x80);
    c.Record("hint", at + 0x84, VisitMiscHint);
}

// The 40 bytes AssetTable_FindEntry40ByName of game/garage_block_sets.cpp steps by; the colour is at 0x24.
void VisitPaintColour(Codec& c, uint32_t at)
{
    c.Text("unk00", at, 0x20);
    c.Aid("unk20", at + 0x20);
    c.U32("unk24", at + 0x24);
}

// "block_properties": the garage looks it up, but nothing reads what it holds.
void VisitBlockProperty(Codec& c, uint32_t at)
{
    c.I32("unk00", at);
    c.I32("unk04", at + 4);
    c.F32s("unk08", at + 8, 10);
}

// InfoPointRecord of game/info_point_display.h
void VisitInfoPoint(Codec& c, uint32_t at)
{
    c.I32("id", at);
    c.Aid("model", at + 4);
    c.Aid("locText", at + 8);
    c.Text("titleKey", at + 0xC, 0x20);
    c.Text("descriptionKey", at + 0x2C, 0x20);
}
} // namespace

void VisitBlockList(Codec& c, uint32_t at)
{
    VisitMiscRecords(c, at, 8, VisitBlockCount);
}

void VisitUnlocks(Codec& c, uint32_t at)
{
    VisitMiscRecords(c, at, 0x90, VisitUnlock);
}

void VisitGroupings(Codec& c, uint32_t at)
{
    VisitMiscRecords(c, at, 0xCC, VisitGrouping);
}

void VisitHints(Codec& c, uint32_t at)
{
    VisitMiscRecords(c, at, 0x48, VisitMiscHint);
}

void VisitPaintColours(Codec& c, uint32_t at)
{
    VisitMiscRecords(c, at, 0x28, VisitPaintColour);
}

void VisitBlockProperties(Codec& c, uint32_t at)
{
    VisitMiscRecords(c, at, 0x30, VisitBlockProperty);
}

void VisitInfoPoints(Codec& c, uint32_t at)
{
    VisitMiscRecords(c, at, 0x4C, VisitInfoPoint);
}
} // namespace assets
