#include "assets/record_types.h"

// Explosion effects, kind 2: ExplosionEffectAsset in game/gpu_particles.h.
namespace assets
{
void VisitExplosionEffect(Codec& c, uint32_t at)
{
    c.U32("effectKind", at); // the effect's kind, which EffectManager_CreateEffect picks its system by
    c.F32("thetaRate", at + 0x04);
    c.F32("thetaDuration", at + 0x08);
    c.F32("thetaLife", at + 0x0C);
    c.F32("thetaSpread", at + 0x10);
    c.F32("thetaSizeMin", at + 0x14);
    c.F32("thetaSizeMax", at + 0x18);
    c.F32("thetaSpeedMin", at + 0x1C);
    c.F32("thetaSpeedMax", at + 0x20);
    c.F32("thetaAngleSpread", at + 0x24);
    c.U8s("thetaColour", at + 0x28, 4);
    c.Aid("thetaTexture", at + 0x2C);
    c.Aid("thetaSecondTexture", at + 0x30);
    c.F32("colouredRate", at + 0x34);
    c.F32("colouredDuration", at + 0x38);
    c.F32("colouredLife", at + 0x3C);
    c.F32("colouredSpread", at + 0x40);
    c.F32("colouredSizeMin", at + 0x44);
    c.F32("colouredSizeMax", at + 0x48);
    c.F32("colouredSpeedMin", at + 0x4C);
    c.F32("colouredSpeedMax", at + 0x50);
    c.F32("colouredAngleSpread", at + 0x54);
    c.U8s("colouredColour", at + 0x58, 4);
    c.Aid("colouredTexture", at + 0x5C);
    c.F32("fallingRate", at + 0x60);
    c.F32("fallingDuration", at + 0x64);
    c.F32("fallingLife", at + 0x68);
    c.F32("fallingSpread", at + 0x6C);
    c.F32("fallingSizeMin", at + 0x70);
    c.F32("fallingSizeMax", at + 0x74);
    c.F32("fallingSpeedMin", at + 0x78);
    c.F32("fallingSpeedMax", at + 0x7C);
    c.Aid("fallingTexture", at + 0x80);
    c.F32("quadRate", at + 0x84);
    c.F32("quadDuration", at + 0x88);
    c.F32("quadLife", at + 0x8C);
    c.F32("quadSpread", at + 0x90);
    c.F32("quadSizeMin", at + 0x94);
    c.F32("quadSizeMax", at + 0x98);
    c.F32("quadSpeedMin", at + 0x9C);
    c.F32("quadSpeedMax", at + 0xA0);
    c.F32("quadSpinMin", at + 0xA4);
    c.F32("quadSpinMax", at + 0xA8);
    c.U8s("quadColour", at + 0xAC, 4);
    c.Aid("quadTexture", at + 0xB0);
    c.Aid("quadSecondTexture", at + 0xB4);
}
} // namespace assets
