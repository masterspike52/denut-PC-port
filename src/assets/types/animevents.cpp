#include "assets/record_types.h"

// Anim event assets: AnimMixEvent in game/anim_layers.h, then what its type's handlers read.
namespace assets
{
namespace
{
constexpr uint32_t kHeaderBytes = 0x10;
constexpr uint32_t kNameBytes = 0x40;

void VisitEvent21(Codec& c, uint32_t at)
{
    c.U32("unk10", at + 0x10);
    c.F32("unk14", at + 0x14);
    c.F32("unk18", at + 0x18);
    c.I32("unk1C", at + 0x1C);
    c.F32("unk20", at + 0x20);
    c.F32("unk24", at + 0x24);
    c.I32("unk28", at + 0x28);
}

void VisitPayload(Codec& c, uint32_t at, uint32_t type)
{
    if (type == 6)
    {
        c.I32("unk10", at + 0x10);
        c.I32("unk14", at + 0x14);
        c.I32("unk18", at + 0x18);
    }
    else if (type == 13)
        c.Text("unk10", at + 0x10, 0x30);
    else if (type == 21)
        VisitEvent21(c, at);
    else if (type == 26 || type == 27 || type == 28 || type == 30 || type == 31 || type == 42 || type == 43)
    {
        c.I32("unk10", at + 0x10);
        c.U32("unk14", at + 0x14);
        c.F32("unk18", at + 0x18);
    }
    else if (type == 29)
        c.I32("unk10", at + 0x10);
    else if (type == 37)
    {
        c.Aid("unk10", at + 0x10);
        c.I32("unk14", at + 0x14);
        c.I32("unk18", at + 0x18);
    }
    else if (type == 44)
    {
        c.U32("unk10", at + 0x10);
        c.U32("unk14", at + 0x14);
    }
    else if (type == 46)
    {
        c.Text("unk10", at + 0x10, kNameBytes);
        c.I32("unk50", at + 0x50);
    }
    else if (type == 47)
    {
        c.Text("unk10", at + 0x10, kNameBytes);
        c.F32("unk50", at + 0x50);
        c.F32("unk54", at + 0x54);
    }
    else if (type == 48)
        c.Text("unk10", at + 0x10, kNameBytes);
    else if (type == 49)
    {
        c.Aid("unk10", at + 0x10);
        c.U16("unk14", at + 0x14);
    }
    else if (type != 0 && type != 1 && type != 14 && type != 18)
        c.Fail("an anim event of an unknown type");
}
} // namespace

void VisitAnimEvents(Codec& c, uint32_t at)
{
    c.BeginList("records");
    while (c.Ok() && at < c.Size())
    {
        c.BeginItem();
        const uint32_t size = c.U16("size", at);
        c.U16("skipsOnClear", at + 0x02);
        c.F32("startTime", at + 0x04);
        c.F32("endTime", at + 0x08);
        const uint32_t type = c.U16("type", at + 0x0C);
        c.U16("flags", at + 0x0E);
        VisitPayload(c, at, type);
        c.EndItem();
        if (size < kHeaderBytes)
            c.Fail("an anim event without a size");
        at += size;
    }
    c.EndList();
}
} // namespace assets
