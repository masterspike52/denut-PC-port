#include "assets/record_types.h"

// Cutscene event assets: CutsceneEvent in game/cutscene.h, then what its type's handler reads.
namespace assets
{
namespace
{
constexpr uint32_t kHeaderBytes = 0x10;
constexpr uint32_t kNameBytes = 0x40;
constexpr uint32_t kLongNameBytes = 0x100;

void VisitEvent12(Codec& c, uint32_t at)
{
    c.U32("unk10", at + 0x10);
    c.U32("unk14", at + 0x14);
    c.F32("unk18", at + 0x18);
    c.I32("unk20", at + 0x20);
}

void VisitEvent29(Codec& c, uint32_t at)
{
    c.U8("unk10", at + 0x10);
    c.U32("unk14", at + 0x14);
    c.F32("unk18", at + 0x18);
    c.F32("unk1C", at + 0x1C);
    c.U32("unk20", at + 0x20);
    c.F32("unk24", at + 0x24);
    c.F32("unk28", at + 0x28);
    c.U32("unk2C", at + 0x2C);
}

void VisitEvent54(Codec& c, uint32_t at)
{
    c.U32("unk10", at + 0x10);
    c.U32("unk14", at + 0x14);
    c.U32("unk18", at + 0x18);
    c.U32("unk1C", at + 0x1C);
    c.F32s("unk20", at + 0x20, 3);
    c.F32("unk2C", at + 0x2C);
    c.F32s("unk30", at + 0x30, 3);
    c.F32s("unk3C", at + 0x3C, 12);
}

// The types with a char array; 39's and 40's isn't aligned.
bool VisitNamed(Codec& c, uint32_t at, uint32_t type)
{
    if (type == 14)
    {
        c.Text("unk10", at + 0x10, kNameBytes);
        c.U32("unk50", at + 0x50);
    }
    else if (type == 38)
    {
        c.Text("unk10", at + 0x10, kNameBytes);
        c.Aid("unk50", at + 0x50);
        c.Aid("unk54", at + 0x54);
    }
    else if (type == 39 || type == 40)
    {
        c.U32("unk10", at + 0x10);
        c.U8("unk14", at + 0x14);
        c.Text("unk15", at + 0x15, kNameBytes);
        c.F32("unk58", at + 0x58);
        if (type == 39)
            c.F32("unk5C", at + 0x5C);
    }
    else if (type == 41)
        c.Text("unk10", at + 0x10, kLongNameBytes);
    else
        return false;
    return true;
}

// The types whose first field is a word or a byte.
bool VisitPlain(Codec& c, uint32_t at, uint32_t type)
{
    if (type == 1 || type == 2)
    {
        c.U32("unk10", at + 0x10);
        c.F32("unk14", at + 0x14);
        c.F32("unk18", at + 0x18);
        if (type == 2)
            c.U32("unk1C", at + 0x1C);
    }
    else if (type == 8 || type == 15 || type == 60)
        c.U32("unk10", at + 0x10);
    else if (type == 12)
        VisitEvent12(c, at);
    else if (type == 22)
    {
        c.U8("unk10", at + 0x10);
        c.Aid("unk14", at + 0x14);
    }
    else if (type == 26)
    {
        c.U32("unk10", at + 0x10);
        c.F32("unk14", at + 0x14);
    }
    else if (type == 29)
        VisitEvent29(c, at);
    else if (type == 37)
    {
        c.U8("unk10", at + 0x10);
        c.U32("unk14", at + 0x14);
        c.U32("unk18", at + 0x18);
    }
    else if (type == 48)
    {
        c.U8("unk10", at + 0x10);
        c.U8("unk11", at + 0x11);
    }
    else if (type == 50)
    {
        c.U32("unk10", at + 0x10);
        c.U8("unk14", at + 0x14);
    }
    else if (type == 51)
    {
        c.U8("unk10", at + 0x10);
        c.U32("unk14", at + 0x14);
    }
    else if (type == 53)
    {
        c.F32("unk10", at + 0x10);
        c.U32("unk14", at + 0x14);
    }
    else if (type == 54)
        VisitEvent54(c, at);
    else if (type == 57)
        c.U8("unk10", at + 0x10);
    else if (type == 59)
        c.I32("unk10", at + 0x10);
    else if (type == 61)
    {
        c.U32s("unk10", at + 0x10, 17);
        c.F32("unk54", at + 0x54);
    }
    else
        return false;
    return true;
}

bool VisitAssets(Codec& c, uint32_t at, uint32_t type)
{
    if (type == 16)
    {
        c.Aid("unk10", at + 0x10);
        c.F32("unk14", at + 0x14);
        c.I32("unk18", at + 0x18);
        c.I32("unk1C", at + 0x1C);
    }
    else if (type == 52)
    {
        c.Aid("unk10", at + 0x10);
        c.Aid("unk14", at + 0x14);
    }
    else if (type == 58)
    {
        c.Aid("unk10", at + 0x10);
        c.F32("unk14", at + 0x14);
        c.F32("unk18", at + 0x18);
    }
    else
        return false;
    return true;
}
} // namespace

void VisitCutsceneEvents(Codec& c, uint32_t at)
{
    c.BeginList("records");
    while (c.Ok() && at < c.Size())
    {
        c.BeginItem();
        // The game steps by its own table of sizes, kAnimEventSizes, which unk00 agrees with in every record.
        const uint32_t size = c.U32("unk00", at);
        c.F32("startTime", at + 0x04);
        c.F32("endTime", at + 0x08);
        const uint32_t type = c.U16("type", at + 0x0C);
        c.U16("unk0E", at + 0x0E);
        if (type != 0 && type != 56 && !VisitPlain(c, at, type) && !VisitNamed(c, at, type) &&
            !VisitAssets(c, at, type))
            c.Fail("a cutscene event of an unknown type");
        c.EndItem();
        if (size < kHeaderBytes)
            c.Fail("a cutscene event without a size");
        at += size;
    }
    c.EndList();
}
} // namespace assets
