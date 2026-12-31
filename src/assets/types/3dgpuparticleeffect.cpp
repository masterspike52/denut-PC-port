#include "assets/record_types.h"

// 3D GPU particle effects, kind 3: QuadParticleDef in game/gpu_particles.h.
namespace assets
{
void Visit3dGpuParticleEffect(Codec& c, uint32_t at)
{
    c.U32("effectKind", at); // the effect's kind, which EffectManager_CreateEffect picks its system by
    c.U32("soundCue", at + 0x04);
    c.U32("keptCount", at + 0x08);
    c.U32("undrawnCount", at + 0x0C);
    c.I32("keepsOwnParticles", at + 0x10);
    c.Aid("textureId", at + 0x14);
    c.Aid("secondTextureId", at + 0x18);
    c.U8s("colour", at + 0x1C, 4);
    c.F32("colourScaleMin", at + 0x20);
    c.F32("colourScaleMax", at + 0x24);
    c.F32("colourAddMin", at + 0x28);
    c.F32("colourAddMax", at + 0x2C);
    c.I32("blendMode", at + 0x30);
    c.F32("blendFactorAlpha", at + 0x34);
    c.U8s("pixelColour", at + 0x38, 4);
    c.F32("pixelAlpha", at + 0x3C);
    c.F32s("offsetMin", at + 0x40, 3);
    c.F32s("offsetMax", at + 0x4C, 3);
    c.F32("alphaReference", at + 0x58);
    c.F32("startAlphaMin", at + 0x5C);
    c.F32("startAlphaMax", at + 0x60);
    c.F32("fadeInEnd", at + 0x64);
    c.F32("endAlphaMin", at + 0x68);
    c.F32("endAlphaMax", at + 0x6C);
    c.F32("fadeOutStart", at + 0x70);
    c.F32("widthMin", at + 0x74);
    c.F32("widthMax", at + 0x78);
    c.F32("heightMin", at + 0x7C);
    c.F32("heightMax", at + 0x80);
    c.F32("lean", at + 0x84);
    c.F32("spread", at + 0x88);
    c.F32("speedMin", at + 0x8C);
    c.F32("speedMax", at + 0x90);
    c.F32("dragBase", at + 0x94);
    c.F32("spinMin", at + 0x98);
    c.F32("spinMax", at + 0x9C);
    c.F32("gravity", at + 0xA0);
    c.F32("lifeMin", at + 0xA4);
    c.F32("lifeMax", at + 0xA8);
    c.F32("emitDuration", at + 0xAC);
    c.F32("spawnRate", at + 0xB0);
    c.I32("isBurst", at + 0xB4);
    c.I32("emitsInCone", at + 0xB8);
    c.I32("inheritsMotion", at + 0xBC);
    c.U32("unkC0", at + 0xC0);
    c.I32("tintsByScreen", at + 0xC4);
    c.U32("unkC8", at + 0xC8);
    c.I32("usesPfvShader", at + 0xCC);
    c.I32("usesYfvShader", at + 0xD0);
    c.I32("isUnlit", at + 0xD4);
}
} // namespace assets
