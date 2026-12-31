#include "assets/record_types.h"

// Callout assets: AvatarCallout in game/avatar_callouts.h, then what AvatarCallout_Run reads for its kind.
namespace assets
{
namespace
{
constexpr uint32_t kHeaderBytes = 0x48;

// Kind 10.
void VisitCueAndEffectCallout(Codec& c, uint32_t at)
{
    c.U32("cue", at + 0x48);
    c.I32("slot", at + 0x4C);
    c.I32("playsInWorld", at + 0x50);
    c.Aid("asset", at + 0x54);
    c.U32("nodeId", at + 0x58);
    c.I32("hasNode", at + 0x5C);
    c.I32("bone", at + 0x60);
    c.I32("hasBone", at + 0x64);
}

// Kind 11.
void VisitSpriteCallout(Codec& c, uint32_t at)
{
    c.Aid("texture", at + 0x48);
    c.Aid("texture2", at + 0x4C);
    c.I32("facesEye", at + 0x50);
    c.F32("spriteSize", at + 0x54);
    c.F32("growth", at + 0x58);
    c.F32("life", at + 0x5C);
    c.F32("pixelConstant", at + 0x60);
    c.F32("fadeStart", at + 0x64);
    c.F32("gravity", at + 0x68);
    c.F32("aspect", at + 0x6C);
    c.U32("colour", at + 0x70);
    // A colour like the one at 0x70 that 0x8229CAC8 doesn't read.
    c.U32("unk74", at + 0x74);
}

void VisitPayload(Codec& c, uint32_t at, uint32_t kind)
{
    if (kind == 0)
    {
        c.Aid("unk48", at + 0x48);
        c.U32("nextBlock", at + 0x4C);
    }
    else if (kind == 1)
    {
        c.U32("cue", at + 0x48);
        c.I32("slot", at + 0x4C);
        c.I32("playsInWorld", at + 0x50);
        c.Aid("particles", at + 0x54);
    }
    else if (kind == 2)
    {
        // The game runs nothing for this kind.
        c.U32("unk4C", at + 0x4C);
    }
    else if (kind == 4)
    {
        c.Aid("asset", at + 0x48);
        c.I32("hasBone", at + 0x4C);
        c.I32("bone", at + 0x50);
        c.U32("flags", at + 0x54);
    }
    else if (kind == 7)
    {
        c.Aid("asset", at + 0x48);
        c.I32("needsPad", at + 0x4C);
    }
    else if (kind == 8)
        c.Aid("asset", at + 0x48);
    else if (kind == 10)
        VisitCueAndEffectCallout(c, at);
    else if (kind == 11)
        VisitSpriteCallout(c, at);
    else if (kind == 12)
        c.I32("slot", at + 0x48);
    else
        c.Fail("a callout of an unknown kind");
}
} // namespace

void VisitCallout(Codec& c, uint32_t at)
{
    c.BeginList("records");
    while (c.Ok() && at < c.Size())
    {
        c.BeginItem();
        const uint32_t size = c.U16("size", at);
        c.U16("continuesToNextBlock", at + 0x02);
        const uint32_t kind = c.U16("kind", at + 0x04);
        c.Text("name", at + 0x08, 0x40);
        VisitPayload(c, at, kind);
        c.EndItem();
        if (size < kHeaderBytes)
            c.Fail("a callout without a size");
        at += size;
    }
    c.EndList();
}
} // namespace assets
