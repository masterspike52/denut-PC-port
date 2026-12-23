#pragma once

#include <cstdint>

#include "core/asset_id.h"
#include "game/avatar.h"
#include "game/entity.h"
#include "game/objects.h"

// The avatars that only look like something: an animated emitter, a part an explosion throws off, a motion blur's
// copy, one that goes once its animation is over, and one that only hits the least.

struct EntityAvatarFxAnimEmitterParams : AvatarParams
{
    AssetId emitterModelId;     // 0x1C0, its model
    AssetId emitterAnimationId; // 0x1C4, and animation
};
static_assert(sizeof(EntityAvatarFxAnimEmitterParams) == 0x1C8);

struct EntityAvatarFxExplodePartsParams : AvatarParams
{
    uint32_t sourceEntityAddress; // 0x1C0, the entity it's a copy of, as a 32-bit address
    int32_t startCallout;         // 0x1C4, the callout it begins with
    float fadeDelay;              // 0x1C8, how long until it fades
    float fadeDuration;           // 0x1CC, and how long that takes
    int32_t neverFades;           // 0x1D0, set, it never does
    uint8_t unk1D4[8];
    float unk1DC;    // 0x1DC
    uint8_t unk1E0[4];
};
static_assert(sizeof(EntityAvatarFxExplodePartsParams) == 0x1E4);

struct EntityAvatarFxMotionBlurParams : AvatarParams
{
    Vec4 targetScale;             // 0x1C0, the scale it goes to
    uint32_t sourceEntityAddress; // 0x1D0, the entity it's a copy of, as a 32-bit address
    float duration;               // 0x1D4, how long it lasts
    uint8_t startOpacity;         // 0x1D8, its opacity at first
    uint8_t unk1D9[3];
    uint32_t unk1DC; // 0x1DC
};
static_assert(sizeof(EntityAvatarFxMotionBlurParams) == 0x1E0);

struct EntityAvatarMiscAnimDeleteParams : AvatarParams
{
    float animStart;    // 0x1C0, where its animation starts
    float animSpeed;    // 0x1C4, and its speed, below 0 for backwards
    float blurDuration; // 0x1C8, how long the motion blur it leaves lasts, 0 for none
};
static_assert(sizeof(EntityAvatarMiscAnimDeleteParams) == 0x1CC);

void avatar_HandleMessage_wrapper(Object* object, void* message); // 0x822EF6B8, keeps queryMask clear in a scene
// Makes the entity a copy of the source: its place, scale, model, opacity, grid shapes and callouts.
void EntityAvatarFxExplodeParts_util_823A5760(Entity* entity, Entity* source); // 0x823A5760

const ObjectClass* EntityAvatarFxAnimEmitter_GetClass();                               // 0x822EF048
void EntityAvatarFxAnimEmitter_GetSize(ObjectSizes* sizes);                            // 0x822EF030
int32_t EntityAvatarFxAnimEmitter_Init(Object* object, const ObjCreateParams* params); // 0x822EF0D0
void EntityAvatarFxAnimEmitter_Slot5(Entity* entity, GameWorld* world);                // 0x822EF140

const ObjectClass* EntityAvatarFxExplodeParts_GetClass();                               // 0x822EF220
void EntityAvatarFxExplodeParts_GetSize(ObjectSizes* sizes);                            // 0x822EF208
int32_t EntityAvatarFxExplodeParts_Init(Object* object, const ObjCreateParams* params); // 0x822EF2A8
void EntityAvatarFxExplodeParts_Destroy(Object* object);                                // 0x822EF338
void EntityAvatarFxExplodeParts_Slot5(Entity* entity, GameWorld* world);                // 0x822EF378
void EntityAvatarFxExplodeParts_HandleMessage(Object* object, void* message);           // 0x822EF3E0
void EntityAvatarFxExplodeParts_GetClass_callback_helper(Entity* entity, Entity* source); // 0x822BAA88, takes sounds
void EntityAvatarFxExplodeParts_GetClass_callback_helper_823A5980(
    Entity_AC0FxExplodeParts* own); // 0x823A5980, its opacity as it fades
int32_t EntityAvatarFxExplodeParts_GetClass_callback_helper_823A5A60(
    Entity_AC0FxExplodeParts* own); // 0x823A5A60, 1 once it has gone

const ObjectClass* EntityAvatarFxMotionBlur_GetClass();                               // 0x822EF480
void EntityAvatarFxMotionBlur_GetSize(ObjectSizes* sizes);                            // 0x822EF468
int32_t EntityAvatarFxMotionBlur_Init(Object* object, const ObjCreateParams* params); // 0x822EF508
void EntityAvatarFxMotionBlur_Destroy(Object* object);                                // 0x822EF598
void EntityAvatarFxMotionBlur_Slot5(Entity* entity, GameWorld* world);                // 0x822EF5B0

const ObjectClass* EntityAvatarMiscAnimDelete_GetClass();                               // 0x822EF7B8
int32_t EntityAvatarMiscAnimDelete_Init(Object* object, const ObjCreateParams* params); // 0x822EF840
void EntityAvatarMiscAnimDelete_Slot5(Entity* entity, GameWorld* world);                // 0x822EF8D8

const ObjectClass* EntityAvatarSimpleHits_GetClass();                     // 0x822EF9A8
void EntityAvatarSimpleHits_HandleMessage(Object* object, void* message); // 0x822EFA38
