#include "assets/record_types.h"

// Dialog assets: DialogRecord and the records derived from it in game/anim_events.h.
namespace assets
{
namespace
{
constexpr uint32_t kEnd = 0;
constexpr uint32_t kHeader = 1;
constexpr uint32_t kSpeech = 2;
constexpr uint32_t kCutscene = 3;
constexpr uint32_t kCutCam = 5;
constexpr uint32_t kPair = 7;
constexpr uint32_t kObjects = 8;
constexpr uint32_t kBareBytes = 8; // kinds 4 and 6 are only their two words

void VisitHeader(Codec& c, uint32_t at)
{
    c.Aid("locText", at + 0x08);
    c.U32("holdsWorld", at + 0x0C);
    c.U32("slowsWorld", at + 0x10);
    c.U32("usesCamera", at + 0x14);
    c.U32("takesInput", at + 0x18);
    c.U32("holdsOpen", at + 0x1C);
    c.U32("priority", at + 0x20);
    c.U32("replacesQueued", at + 0x24);
    c.U32("playsTalkAnims", at + 0x28);
    c.I32("followUpDelay", at + 0x2C);
    c.Aid("followUpDialog", at + 0x30);
    c.I32("isInterruptible", at + 0x34);
}

void VisitSpeech(Codec& c, uint32_t at)
{
    c.U32("speakerSlot", at + 0x08);
    c.U32("listenerSlot", at + 0x0C);
    c.U32("unk10", at + 0x10);
    c.U32("choiceButtons", at + 0x14);
    c.Text("textKey", at + 0x18, 0x40);
    c.U32("messageId", at + 0x58);
    c.U32("cameraFraming", at + 0x5C);
    c.F32("cameraDistance", at + 0x60);
    c.I32("cameraAngle", at + 0x64);
}

void VisitPair(Codec& c, uint32_t at)
{
    c.Text("firstName", at + 0x08, 0x40);
    c.I32("firstElementId", at + 0x48);
    c.Text("secondName", at + 0x4C, 0x40);
    c.I32("secondElementId", at + 0x8C);
    c.I32("actorsMeet", at + 0x90);
}

void VisitObjects(Codec& c, uint32_t at)
{
    c.Text("typeName", at + 0x08, 0x40);
    c.I32("showsObjects", at + 0x48);
}
} // namespace

void VisitDialog(Codec& c, uint32_t at)
{
    c.BeginList("records");
    while (c.Ok() && at < c.Size())
    {
        c.BeginItem();
        const uint32_t kind = c.U32("kind", at);
        const uint32_t size = c.U32("size", at + 0x04);
        if (kind == kHeader)
            VisitHeader(c, at);
        else if (kind == kSpeech)
            VisitSpeech(c, at);
        else if (kind == kCutscene || kind == kCutCam)
            c.Aid("kindValue", at + 0x08);
        else if (kind == kPair)
            VisitPair(c, at);
        else if (kind == kObjects)
            VisitObjects(c, at);
        else if (kind != kEnd && size != kBareBytes)
            c.Fail("a dialog record of an unknown kind");
        c.EndItem();
        if (size == 0)
            c.Fail("a dialog record without a size");
        at += size;
    }
    c.EndList();
}
} // namespace assets
