#include "assets/record_types.h"

// Dialog actors: DialogActorAsset in game/anim_events.h.
namespace assets
{
namespace
{
constexpr uint32_t kAnimsAt = 0xC0;
constexpr uint32_t kAnimBytes = 0x0C;

void VisitAnim(Codec& c, uint32_t at)
{
    c.U32("animSet", at);
    c.Aid("talkAnim", at + 0x04);
    c.Aid("afterAnim", at + 0x08);
}
} // namespace

void VisitCharData(Codec& c, uint32_t at)
{
    c.U32("usesTopRightBox", at);
    c.F32s("cameraOffset", at + 0x04, 3);
    c.F32s("lookAtPoint", at + 0x10, 3);
    c.F32("parentedHeightScale", at + 0x1C);
    c.Aid("standInObject", at + 0x20);
    c.Aid("listenAnim", at + 0x24);
    c.Aid("startAnim", at + 0x28);
    c.Aid("startAnimSet2", at + 0x2C);
    c.Aid("startAnimSets1And3", at + 0x30);
    c.Aid("unk34", at + 0x34);
    c.Aid("delayedAnim", at + 0x38);
    c.U32("modelSwitchBits", at + 0x3C);
    c.I32("boxLocatorNumber", at + 0x40);
    c.I32("boxCanMove", at + 0x44);
    c.F32("boxLocatorDistance", at + 0x48);
    c.F32s("boxPosition", at + 0x4C, 3);
    c.F32s("faceCameraPosition", at + 0x58, 3);
    c.F32("nearPlane", at + 0x64);
    c.F32("farPlane", at + 0x68);
    c.F32("horizontalFov", at + 0x6C);
    c.F32("verticalFov", at + 0x70);
    c.F32("modelHeightOffset", at + 0x74);
    c.F32s("unk78", at + 0x78, 6);
    c.U32s("voiceCuesSet0", at + 0x90, 3);
    c.U32s("voiceCuesSet2", at + 0x9C, 3);
    c.U32s("voiceCuesSet1", at + 0xA8, 3);
    c.U32s("voiceCuesSet3", at + 0xB4, 3);
    const uint32_t count = (c.Size() - kAnimsAt) / kAnimBytes;
    if (c.Size() != kAnimsAt + count * kAnimBytes)
        c.Fail("a dialog actor whose size isn't its anims'");
    c.List("talkAnims", at + kAnimsAt, count, kAnimBytes, VisitAnim);
}
} // namespace assets
