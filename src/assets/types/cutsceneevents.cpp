#include "assets/record_types.h"

// Cutscene event assets: CutsceneEvent in game/cutscene.h, then what its type's handler reads.
namespace assets
{
namespace
{
constexpr uint32_t kHeaderBytes = 0x10;
constexpr uint32_t kNameBytes = 0x40;
constexpr uint32_t kLongNameBytes = 0x100;

// Event type 12.
void VisitSoundCutsceneEvent(Codec& c, uint32_t at)
{
    c.U32("slot", at + 0x10);
    c.U32("cue", at + 0x14);
    c.F32("volume", at + 0x18);
    c.I32("actorId", at + 0x20);
}

// Event type 29.
void VisitCameraShakeCutsceneEvent(Codec& c, uint32_t at)
{
    c.U8("actorId", at + 0x10);
    c.U32("kind", at + 0x14);
    c.F32("offset", at + 0x18);
    c.F32("decay", at + 0x1C);
    c.U32("hasPosition", at + 0x20);
    c.F32("nearDistance", at + 0x24);
    c.F32("farDistance", at + 0x28);
    c.U32("scalesByModel", at + 0x2C);
}

// Event type 54.
void VisitLightingCutsceneEvent(Codec& c, uint32_t at)
{
    c.U32("ambientColor", at + 0x10);
    c.U32("lightColor", at + 0x14);
    c.U32("secondLightColor", at + 0x18);
    c.U32("fogColor", at + 0x1C);
    c.F32s("lightAngles", at + 0x20, 3);
    c.F32("lightIntensity", at + 0x2C);
    c.F32s("unk30", at + 0x30, 3);
    c.F32("secondLightIntensity", at + 0x3C);
    c.F32("fogStart", at + 0x40);
    c.F32("fogEnd", at + 0x44);
    c.F32("fogAmount", at + 0x48);
    c.F32("desaturation", at + 0x4C);
    c.F32("desaturateStart", at + 0x50);
    c.F32("desaturateEnd", at + 0x54);
    c.F32s("bloomValues", at + 0x58, 5);
}

// The types with a char array; 39's and 40's isn't aligned.
bool VisitNamed(Codec& c, uint32_t at, uint32_t type)
{
    if (type == 14)
    {
        c.Text("objectTypeName", at + 0x10, kNameBytes);
        c.U32("elementId", at + 0x50);
    }
    else if (type == 38)
    {
        c.Text("objectTypeName", at + 0x10, kNameBytes);
        c.Aid("animationId", at + 0x50);
        c.Aid("animationEventsId", at + 0x54);
    }
    else if (type == 39 || type == 40)
    {
        c.U32("usesScenery", at + 0x10);
        c.U8("actorId", at + 0x14);
        c.Text("effectName", at + 0x15, kNameBytes);
        c.F32("chance", at + 0x58);
        if (type == 39)
            c.F32("strength", at + 0x5C);
    }
    else if (type == 41)
        c.Text("attachmentName", at + 0x10, kLongNameBytes);
    else
        return false;
    return true;
}

// The types whose first field is a word or a byte.
bool VisitPlain(Codec& c, uint32_t at, uint32_t type)
{
    if (type == 1 || type == 2)
    {
        c.U32("cue", at + 0x10);
        c.F32("volume", at + 0x14);
        c.F32("unk18", at + 0x18);
        if (type == 2)
            c.U32("actorId", at + 0x1C);
    }
    else if (type == 8)
        c.U32("sceneId", at + 0x10);
    else if (type == 15)
        c.U32("message", at + 0x10);
    else if (type == 60)
        c.U32("elementId", at + 0x10);
    else if (type == 12)
        VisitSoundCutsceneEvent(c, at);
    else if (type == 22)
    {
        c.U8("actorId", at + 0x10);
        c.Aid("rumble", at + 0x14);
    }
    else if (type == 26)
    {
        c.U32("cue", at + 0x10);
        c.F32("volume", at + 0x14);
    }
    else if (type == 29)
        VisitCameraShakeCutsceneEvent(c, at);
    else if (type == 37)
    {
        c.U8("actorId", at + 0x10);
        c.U32("modelValueIndex", at + 0x14);
        c.U32("modelValue", at + 0x18);
    }
    else if (type == 48)
    {
        c.U8("fromActorId", at + 0x10);
        c.U8("toActorId", at + 0x11);
    }
    else if (type == 50)
    {
        c.U32("color", at + 0x10);
        c.U8("actorId", at + 0x14);
    }
    else if (type == 51)
    {
        c.U8("actorId", at + 0x10);
        c.U32("showsAtEnd", at + 0x14);
    }
    else if (type == 53)
    {
        c.F32("scale", at + 0x10);
        c.U32("rises", at + 0x14);
    }
    else if (type == 54)
        VisitLightingCutsceneEvent(c, at);
    else if (type == 57)
        c.U8("actorId", at + 0x10);
    else if (type == 59)
        c.I32("usesUnderwaterView", at + 0x10);
    else if (type == 61)
    {
        c.U32s("cues", at + 0x10, 17);
        c.F32("volume", at + 0x54);
    }
    else
        return false;
    return true;
}

bool VisitAssets(Codec& c, uint32_t at, uint32_t type)
{
    if (type == 16)
    {
        c.Aid("dialog", at + 0x10);
        c.F32("seekTime", at + 0x14);
        c.I32("holdsCutscene", at + 0x18);
        c.I32("endsCutscene", at + 0x1C);
    }
    else if (type == 52)
    {
        c.Aid("vehicleId", at + 0x10);
        c.Aid("blockAssetId", at + 0x14);
    }
    else if (type == 58)
    {
        c.Aid("movie", at + 0x10);
        c.F32("fadeInTime", at + 0x14);
        c.F32("fadeOutTime", at + 0x18);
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
        // The game steps by its own table of sizes, kAnimEventSizes, which size agrees with in every record.
        const uint32_t size = c.U32("size", at);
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
