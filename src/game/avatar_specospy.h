#pragma once

#include <cstddef>
#include <cstdint>

#include "game/avatar.h"
#include "game/entity.h"
#include "game/objects.h"

// The Spec-O-Spy, which a vehicle's block launches and its driver flies by the camera in it. Its fields are its
// entity's specospy (game/entity.h), and its action is SpecospyAction (game/specospy_action.h).

struct EntityAvatarSpecospyParams : AvatarParams
{
    uint32_t unk1C0; // 0x1C0
    float unk1C4;    // 0x1C4, in degrees
    float unk1C8;    // 0x1C8
    float unk1CC;    // 0x1CC
    float unk1D0;    // 0x1D0
    float unk1D4;    // 0x1D4
};
static_assert(offsetof(EntityAvatarSpecospyParams, unk1C4) == 0x1C4);
static_assert(sizeof(EntityAvatarSpecospyParams) == 0x1D8);

const ObjectClass* EntityAvatarSpecospy_GetClass();                               // 0x824289F0
void EntityAvatarSpecospy_GetSize(ObjectSizes* sizes);                            // 0x824289D8
int32_t EntityAvatarSpecospy_Init(Object* object, const ObjCreateParams* params); // 0x82428A80
void EntityAvatarSpecospy_Destroy(Object* object);                                // 0x82428BB0
void EntityAvatarSpecospy_Slot5(Entity* entity, GameWorld* world);                // 0x82428C00
void EntityAvatarSpecospy_Slot6(Entity* entity, GameWorld* world);                // 0x82428C98
void EntityAvatarSpecospy_HandleMessage(Object* object, void* message);           // 0x82428CE8

// Starts it flying from the position under the pad (a WorldPad), or on its own with a null one. A user's pad gets
// its camera.
void EntityAvatarSpecospy_Launch(Entity* entity, Entity* vehicle, const Vec4* position, const Vec4* rotation,
                                 const Entity_18E8_08* steering); // 0x82428E98
void EntityAvatarSpecospy_GetClass_callback_helper(Entity* entity);          // 0x82429070, flags what its camera is in
void EntityAvatarSpecospy_GetClass_callback_helper_82429260(Entity* entity); // 0x82429260, steers it
void EntityAvatarSpecospy_SetState(Entity* entity, int32_t state);           // 0x82429540, 0 stops it, 1 has it fly
