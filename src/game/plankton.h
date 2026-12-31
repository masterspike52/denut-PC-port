#pragma once

#include "game/effect_manager.h"

// The effect manager's system at 0x78: two plankton effects per viewport that follow its camera, kept 15 under the
// water's surface. Vtable 0x8200330C, 24 bytes on the Xbox.
class Plankton final : public EffectSystem
{
public:
    explicit Plankton(EffectManager* manager); // 0x8232D1F0
    ~Plankton() override;                      // 0x8232D360, its deleting form 0x8232D308

    EffectInstance* CreateInstance(void*, Effect*, float, const AssetId*, void*) override { return nullptr; } // 0x826B9BC8
    bool RemoveInstance(Effect*) override { return true; }                                                     // 0x826B9BD0
    void Update(GameWorld* world, float time) override;                                       // 0x821CA2F0
    void DrawEarly(float, uint32_t) override {}                                                           // 0x824E3AD0
    void DrawMiddle(float, uint32_t) override {}                                                           // 0x824E3AD0
    void DrawLate(float, uint32_t) override {}                                                           // 0x824E3AD0

    Effect* firstEffects[2];  // 0x08, per viewport: "fxPlankton1Effect"
    Effect* secondEffects[2]; // 0x10, per viewport: "fxPlankton2Effect"
};
