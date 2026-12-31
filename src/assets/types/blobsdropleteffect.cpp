#include "assets/record_types.h"

// Blob effects, kind 1: FxBlobsEffectAsset in game/fx_blobs.h. Nothing reads unk10, unk14 or unk24 to unk2C.
namespace assets
{
void VisitBlobsDropletEffect(Codec& c, uint32_t at)
{
    c.U32("effectKind", at); // the effect's kind, which EffectManager_CreateEffect picks its system by
    c.U32("soundCue", at + 0x04);
    c.U32("blobType", at + 0x08);
    c.U32("slotCount", at + 0x0C);
    c.U32("unk10", at + 0x10);
    c.U32("unk14", at + 0x14);
    c.I32("blobsCollide", at + 0x18);
    c.I32("inheritsMotion", at + 0x1C);
    c.I32("isBurst", at + 0x20);
    c.F32("unk24", at + 0x24);
    c.F32("unk28", at + 0x28);
    c.F32("unk2C", at + 0x2C);
    c.F32s("offsetMin", at + 0x30, 3);
    c.F32s("offsetMax", at + 0x3C, 3);
    c.F32("sizeMin", at + 0x48);
    c.F32("sizeMax", at + 0x4C);
    c.F32s("velocityMin", at + 0x50, 3);
    c.F32s("velocityMax", at + 0x5C, 3);
    c.F32("gravity", at + 0x68);
    c.F32("bounce", at + 0x6C);
    c.F32("minBounceSpeed", at + 0x70);
    c.F32("durationMin", at + 0x74);
    c.F32("durationMax", at + 0x78);
    c.F32("spawnRate", at + 0x7C);
}
} // namespace assets
