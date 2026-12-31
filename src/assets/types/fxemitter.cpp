#include "assets/record_types.h"

// Emitter scripts: the records ParticleManager_RunEmitterScript (game/particles.cpp) runs, each a ParticleScriptRecord and more.
namespace assets
{
namespace
{
constexpr int32_t kEnd = 2;
constexpr int32_t kDraw25D = 8015;
constexpr int32_t kCreate = 8017;
constexpr int32_t kReleaseRate = 8018;
constexpr int32_t kLifeTime = 8019;
constexpr int32_t kVelocitySpray = 8024;
constexpr int32_t kJitter = 8025;
constexpr int32_t kScaleVariation = 8027;

// EmitterDrawRecord.
void VisitDraw25D(Codec& c, uint32_t at)
{
    c.Aid("drawAssetId", at + 0x08);
    c.Aid("secondTextureId", at + 0x0C);
    c.I32("usesDrawObject", at + 0x10);
    c.U32("depthMode", at + 0x14);
    c.I32("frameMode", at + 0x18);
    c.F32("frameSpeed", at + 0x1C);
    c.F32("frameSpeedVariation", at + 0x20);
    c.I32("startsAtRandomFrame", at + 0x24);
    c.I32("facesCamera", at + 0x28);
    c.I32("litByVelocity", at + 0x2C);
    c.I32("additive", at + 0x30);
    c.I32("sortsParticles", at + 0x34);
    c.U32("highlightColour", at + 0x38);
    c.F32("highlightPower", at + 0x3C);
    c.F32("displacementReach", at + 0x40);
    c.U32("secondColour", at + 0x44);
    c.I32("usesSpatialTexture", at + 0x48);
    c.F32("spatialSize", at + 0x4C);
    c.F32("unk50", at + 0x50);
    c.I32("isUnlit", at + 0x54);
}

// EmitterCreateRecord.
void VisitCreate(Codec& c, uint32_t at)
{
    c.U8("tableIndex", at + 0x08);
    c.U8("unk09", at + 0x09);
    c.U16("particleCount", at + 0x0A);
    c.Aid("particleScriptId", at + 0x0C);
    c.U32("soundCue", at + 0x10);
    c.I32("facesCamera", at + 0x14);
    c.F32("heightScale", at + 0x18);
}

// EmitterSprayRecord.
void VisitVelocitySpray(Codec& c, uint32_t at)
{
    c.U32("sprayMode", at + 0x08);
    c.F32("speedMin", at + 0x0C);
    c.F32("speedMax", at + 0x10);
    c.F32("velocityScale", at + 0x14);
    c.F32s("anglesMin", at + 0x18, 3);
    c.F32s("anglesMax", at + 0x24, 3);
    c.F32s("turnSpeed", at + 0x30, 3);
    c.F32s("turn", at + 0x3C, 3);
    c.I32("addsTurn", at + 0x48);
    c.U32("spawnShape", at + 0x4C);
    c.F32s("shapeSize", at + 0x50, 3);
    c.F32s("shapeAnglesMin", at + 0x5C, 3);
    c.F32s("shapeAnglesMax", at + 0x68, 3);
    c.I32("spawnsOnEdge", at + 0x74);
    c.I32("awayFromCentre", at + 0x78);
}

// Each type's bytes, as its case steps over them; 0 for a type no emitter script uses.
uint32_t RecordBytes(int32_t type)
{
    if (type == kEnd)
        return 0x08;
    if (type == kDraw25D)
        return 0x58;
    if (type == kCreate)
        return 0x1C;
    if (type == kReleaseRate || type == kLifeTime || type == kScaleVariation)
        return 0x10;
    if (type == kVelocitySpray)
        return 0x7C;
    if (type == kJitter)
        return 0x14;
    return 0;
}
} // namespace

void VisitFxEmitter(Codec& c, uint32_t at)
{
    c.BeginList("records");
    while (c.Ok() && at < c.Size())
    {
        c.BeginItem();
        const uint32_t size = c.U32("size", at);
        const int32_t type = c.I32("type", at + 0x04);
        if (type == kDraw25D)
            VisitDraw25D(c, at);
        else if (type == kCreate)
            VisitCreate(c, at);
        else if (type == kVelocitySpray)
            VisitVelocitySpray(c, at);
        else if (type == kJitter)
            c.F32s("values", at + 0x08, 3);
        else if (type == kScaleVariation)
            c.F32s("values", at + 0x08, 2);
        else if (type == kReleaseRate || type == kLifeTime)
        {
            c.F32("values0", at + 0x08);
            c.U32("values1", at + 0x0C);
        }
        c.EndItem();
        if (size == 0 || size != RecordBytes(type))
            c.Fail("an emitter record of an unknown type or size");
        at += size;
    }
    c.EndList();
}
} // namespace assets
