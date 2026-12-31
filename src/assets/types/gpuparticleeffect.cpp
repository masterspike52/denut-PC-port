#include "assets/record_types.h"

// GPU particle effects, kind 0: GpuParticleEmitterDef in game/gpu_particles.h.
namespace assets
{
void VisitGpuParticleEffect(Codec& c, uint32_t at)
{
    c.U32("effectKind", at); // the effect's kind, which EffectManager_CreateEffect picks its system by
    c.U32("soundCue", at + 0x04);
    c.U32("vertexKind", at + 0x08);
    c.I32("shadingMode", at + 0x0C);
    c.U32("vertexCount", at + 0x10);
    c.U32("undrawnCount", at + 0x14);
    c.I32("isSoftEdged", at + 0x18);
    c.U32("unk1C", at + 0x1C);
    c.I32("drawsOverSceneCopy", at + 0x20);
    c.I32("drawsEarly", at + 0x24);
    c.I32("drawsLate", at + 0x28);
    c.I32("isFourFrame", at + 0x2C);
    c.I32("turnsAlongVelocity", at + 0x30);
    c.Aid("textureId", at + 0x34);
    c.Aid("secondTextureId", at + 0x38);
    c.F32s("colour", at + 0x3C, 3);
    c.F32("colourScaleMin", at + 0x48);
    c.F32("colourScaleMax", at + 0x4C);
    c.F32("colourAddMin", at + 0x50);
    c.F32("colourAddMax", at + 0x54);
    c.I32("blendMode", at + 0x58);
    c.F32("blendFactorAlpha", at + 0x5C);
    c.U32("highlightColour", at + 0x60);
    c.F32("highlightPower", at + 0x64);
    c.F32("perturbationScale", at + 0x68);
    c.F32("softEdgeDistance", at + 0x6C);
    c.F32("framesPerSecond", at + 0x70);
    c.F32("pointSize", at + 0x74);
    c.F32s("offsetMin", at + 0x78, 3);
    c.F32s("offsetMax", at + 0x84, 3);
    c.I32("emitsAlongY", at + 0x90);
    c.F32("axisOffset", at + 0x94);
    c.F32("startAlphaMin", at + 0x98);
    c.F32("startAlphaMax", at + 0x9C);
    c.F32("fadeInEnd", at + 0xA0);
    c.F32("endAlphaMin", at + 0xA4);
    c.F32("endAlphaMax", at + 0xA8);
    c.F32("fadeOutStart", at + 0xAC);
    c.I32("flickers", at + 0xB0);
    c.F32("flickersPerSecond", at + 0xB4);
    c.F32("startSizeMin", at + 0xB8);
    c.F32("startSizeMax", at + 0xBC);
    c.F32("endSizeMin", at + 0xC0);
    c.F32("endSizeMax", at + 0xC4);
    c.F32("spread", at + 0xC8);
    c.F32("speedMin", at + 0xCC);
    c.F32("speedMax", at + 0xD0);
    c.F32("accelerationMin", at + 0xD4);
    c.F32("accelerationMax", at + 0xD8);
    c.F32("dragBase", at + 0xDC);
    c.I32("wobbles", at + 0xE0);
    c.F32s("wobbleFirst", at + 0xE4, 4);
    c.F32s("wobbleSecond", at + 0xF4, 4);
    c.I32("randomByteMin", at + 0x104);
    c.I32("randomByteMax", at + 0x108);
    c.F32("angleMin", at + 0x10C);
    c.F32("angleMax", at + 0x110);
    c.I32("hasRamp", at + 0x114);
    c.I32("rampsBeforeSplit", at + 0x118);
    c.F32("rampSplit", at + 0x11C);
    c.F32("gravity", at + 0x120);
    c.F32("lifeMin", at + 0x124);
    c.F32("lifeMax", at + 0x128);
    c.F32("startDelay", at + 0x12C);
    c.F32("emitDuration", at + 0x130);
    c.F32("pauseDuration", at + 0x134);
    c.F32("clockOffset", at + 0x138);
    c.F32("spawnRate", at + 0x13C);
    c.I32("emitsByDistance", at + 0x140);
    c.F32("distanceRate", at + 0x144);
    c.I32("emitsInBursts", at + 0x148);
    c.I32("emitsInCone", at + 0x14C);
    c.I32("skipsAxisDrag", at + 0x150);
    c.F32("axisSpeedMin", at + 0x154);
    c.F32("axisSpeedMax", at + 0x158);
    c.F32("axisAccelerationMin", at + 0x15C);
    c.F32("axisAccelerationMax", at + 0x160);
    c.F32("scale", at + 0x164);
    c.Aid("particleEffectId", at + 0x168);
    c.I32("inheritsMotion", at + 0x16C);
    c.U32("unk170", at + 0x170);
    c.I32("tintsByScreen", at + 0x174);
    c.U32("unk178", at + 0x178);
    c.I32("ignoresLight", at + 0x17C);
    c.I32("isShadowed", at + 0x180);
}
} // namespace assets
