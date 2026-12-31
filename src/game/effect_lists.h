#pragma once

#include <cstdint>

#include "game/effect_manager.h"

// An effect of kind 4: one effect per id in its asset, each following it. 28 bytes on the Xbox.
class EffectListInstance final : public EffectInstance // 0x82000EA0
{
public:
    // 12 bytes on the Xbox.
    struct Child
    {
        Effect* effect;           // 0x00, the effect spawned
        EffectInstance* instance; // 0x04, its instance
        Child* next;              // 0x08, the next
    };

    // 0x822FFA08
    EffectListInstance(Effect* effect, void* asset, float time, const AssetId* id, EffectManager* manager);
    ~EffectListInstance() override; // 0x822FFC08, its deleting form 0x822FFBB0
    // Passes the parameter to each child; 5 restarts the effect's clock.
    int32_t SetParameter(int32_t param, uintptr_t value) override; // 0x822FFC68
    void Update(float time); // 0x82266D88

    EffectManager* childManager; // 0x08, the manager the children are on
    float startTime;             // 0x0C, the time it was made, or last restarted
    float lastUpdateTime;        // 0x10, the time of the last update
    int32_t childrenActive;      // 0x14, the effect's isActive as the children last had it
    Child* firstChild;           // 0x18
};

// The effect manager's system 4 (0x3C), whose instances are EffectListInstances. 12 bytes on the Xbox.
class EffectListSystem final : public EffectRenderer // 0x820032E4
{
public:
    using EffectRenderer::EffectRenderer;
    ~EffectListSystem() override; // 0x822FFD58, its deleting form 0x822FFD00
    EffectInstance* CreateInstance(void* asset, Effect* effect, float time, const AssetId* id, void* extra) override; // 0x822FFDD0
    // Updates each instance, removing the effects that are done and not held.
    void Update(GameWorld* world, float time) override; // 0x82266D00
    void DrawEarly(float, uint32_t) override {}
    void DrawMiddle(float, uint32_t) override {}
    void DrawLate(float, uint32_t) override {}
};
