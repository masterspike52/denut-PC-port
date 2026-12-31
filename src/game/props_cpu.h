#pragma once

#include <cstddef>
#include <cstdint>

#include "core/asset_id.h"
#include "game/avatar.h"
#include "game/entity.h"
#include "game/objects.h"
#include "game/props.h"
#include "game/worlds.h"

// The CPU level's props.

// EntityPropsCPUChip: garbles the sound and picture for a while once it's hit.
struct EntityPropsCPUChipParams : PropsParams
{
    float glitchImpulse;       // 0x2AC, the impulse that sets it off
    int32_t garblesSound;      // 0x2B0, set to garble the sound
    int32_t playsFirstEffect;  // 0x2B4, set for firstEffectCue and effect 0
    int32_t playsSecondEffect; // 0x2B8, set for secondEffectCue and effect 1
    float glitchTime;          // 0x2BC, how long that lasts
    uint32_t secondEffectCue;  // 0x2C0, cues
    uint32_t firstEffectCue;   // 0x2C4
};
static_assert(sizeof(EntityPropsCPUChipParams) == 0x2C8);

const ObjectClass* EntityPropsCPUChip_GetClass();                               // 0x824401A0
void EntityPropsCPUChip_GetSize(ObjectSizes* sizes);                            // 0x82440188
int32_t EntityPropsCPUChip_Init(Object* object, const ObjCreateParams* params); // 0x82440230
void EntityPropsCPUChip_Step(Entity* entity, GameWorld* world);                // 0x824402E8
void EntityPropsCPUChip_HandleMessage(Object* object, void* message);           // 0x82440440
void EntityPropsCPUChip_UpdateBitQuantiseEffect(Entity* entity);                // 0x824405D8

// EntityPropsCPUFanUnit: a fan with two winds, which some challenges overheat until water cools it.
struct EntityPropsCPUFanUnitParams : AvatarParams
{
    float blowDirection[3];    // 0x1C0, the way it blows
    float windRadius;          // 0x1CC, the winds' numbers
    float windLength;          // 0x1D0
    uint32_t glowColour;       // 0x1D4, the colour it glows in
    float coolTime;            // 0x1D8, the seconds water takes to cool it
    float heatTime;            // 0x1DC, and flames to heat it
    float bladeRunUpTime;      // 0x1E0, how long its blades take to run up
    AssetId bladeAnimation;    // 0x1E4, their animation
    float windStrength;        // 0x1E8, the winds' strength
    char indicatorName[0x40];  // 0x1EC, an indicator's name
    uint32_t hotChallengeBits; // 0x22C, the challenges it's hot in
    uint32_t offChallengeBits; // 0x230, and off in
};
static_assert(sizeof(EntityPropsCPUFanUnitParams) == 0x234);

const ObjectClass* EntityPropsCPUFanUnit_GetClass();                               // 0x82440880
void EntityPropsCPUFanUnit_GetSize(ObjectSizes* sizes);                            // 0x82440868
int32_t EntityPropsCPUFanUnit_Init(Object* object, const ObjCreateParams* params); // 0x82440910
void EntityPropsCPUFanUnit_Step(Entity* entity, GameWorld* world);                // 0x82440A80
void EntityPropsCPUFanUnit_HandleMessage(Object* object, void* message);           // 0x82440D90
void EntityPropsCPUFanUnit_UpdateGlowAndBlades(Entity* entity); // 0x824412B8, its glow, sound and blades
// Shows the effects of its state: "windLocator1" while it blows, the "effectLocator"s while it's hot.
void EntityPropsCPUFanUnit_ShowStateLocators(Entity* entity, int32_t state); // 0x82441440
