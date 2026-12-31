#include "assets/record_types.h"

// Anim event assets: AnimMixEvent in game/anim_layers.h, then what its type's handlers read.
namespace assets
{
namespace
{
constexpr uint32_t kHeaderBytes = 0x10;
constexpr uint32_t kNameBytes = 0x40;

// Event type 21.
void VisitCameraShakeAnimEvent(Codec& c, uint32_t at)
{
    c.U32("kind", at + 0x10);
    c.F32("offset", at + 0x14);
    c.F32("decay", at + 0x18);
    c.I32("hasPosition", at + 0x1C);
    c.F32("nearDistance", at + 0x20);
    c.F32("farDistance", at + 0x24);
    c.I32("scalesByModel", at + 0x28);
}

void VisitPayload(Codec& c, uint32_t at, uint32_t type)
{
    if (type == 6)
    {
        c.I32("isRightFoot", at + 0x10);
        c.I32("scalesByModel", at + 0x14);
        c.I32("footstepKind", at + 0x18);
    }
    else if (type == 13)
        c.Text("flagName", at + 0x10, 0x30);
    else if (type == 21)
        VisitCameraShakeAnimEvent(c, at);
    else if (type == 26 || type == 27 || type == 28 || type == 30 || type == 31 || type == 42 || type == 43)
    {
        c.I32("soundSlot", at + 0x10);
        c.U32("cue", at + 0x14);
        c.F32("chance", at + 0x18);
    }
    else if (type == 29)
        c.I32("soundSlot", at + 0x10);
    else if (type == 37)
    {
        c.Aid("rumble", at + 0x10);
        c.I32("scalesByModel", at + 0x14);
        c.I32("onlyOwnPad", at + 0x18);
    }
    else if (type == 44)
    {
        c.U32("modelValueIndex", at + 0x10);
        c.U32("modelValue", at + 0x14);
    }
    else if (type == 46)
    {
        c.Text("calloutName", at + 0x10, kNameBytes);
        c.I32("usesAngles", at + 0x50);
    }
    else if (type == 47)
    {
        c.Text("effectName", at + 0x10, kNameBytes);
        c.F32("strength", at + 0x50);
        c.F32("chance", at + 0x54);
    }
    else if (type == 48)
        c.Text("effectName", at + 0x10, kNameBytes);
    else if (type == 49)
    {
        c.Aid("texture", at + 0x10);
        c.U16("nodeId", at + 0x14);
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
