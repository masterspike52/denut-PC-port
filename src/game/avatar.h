#pragma once

#include <cstdint>

#include "core/array.h"
#include "core/math.h"
#include "game/objects.h"
#include "game/worlds.h"

struct Entity;
struct EntityBones;

// 0x82107864: the tints a params' tintIndex picks from, as RGBA; an entity's tintIndex keeps the one it has.
inline constexpr uint32_t kAvatarTints[7] = {0xFFFFFF00, 0x82A2F400, 0x7CF85800, 0xFDD24000,
                                               0xFF88FC00, 0xF8694500, 0xE9FF4800};

// The class table of an avatar, type 2, and of every class deriving from it; the object is an Entity.
struct AvatarClass : ObjectClass
{
    void (*step)(Entity* entity, GameWorld* world);             // 0x14, its step
    void (*stepAfterPhysics)(Entity* entity, GameWorld* world); // 0x18, its step after the physics

    // Queries against the model's spheres whose kind the mask lets through. Each moves to back to the hit; the ones
    // taking an Array add a CastHit to it for every sphere hit, the others fill hit, which may be null.
    int32_t (*castRay)(Entity* entity, const Vec4* from, Vec4* to, uint32_t mask, CastHit* hit);    // 0x1C
    int32_t (*castRayAll)(Entity* entity, const Vec4* from, Vec4* to, uint32_t mask, Array** hits); // 0x20
    int32_t (*castSphere)(Entity* entity, const Vec4* from, Vec4* to, float radius, uint32_t mask,  // 0x24
                     CastHit* hit);                                                                   // 0x24
    int32_t (*castSphereAll)(Entity* entity, const Vec4* from, Vec4* to, float radius, uint32_t mask, // 0x28
                     Array** hits);                                                                         // 0x28
    int32_t (*overlapSphere)(Entity* entity, const Vec4* point, float radius, uint32_t mask, Array** hits); // 0x2C
    // 0x30, adds its model to the draw list, unk holding the two local players' entities; null without a model.
    WorldDrawEntry* (*addToDrawList)(Entity* entity, void* const* unk, WorldDrawList* list); // 0x30
};

// The table of the entity's class.
inline const AvatarClass* Entity_Class(const Entity* entity)
{
    return static_cast<const AvatarClass*>(*reinterpret_cast<const ObjectClass* const*>(entity));
}

const AvatarClass* Avatar_GetClass();                     // 0x8229D210
void avatar_InitClass(AvatarClass* objectClass);          // 0x8229D258
void avatar_GetSize(ObjectSizes* sizes);                  // 0x822EF990, the Xbox's own is 2752 bytes
int32_t avatar_Init(Object* object, const ObjCreateParams* params); // 0x822B0420
void avatar_Destroy(Object* object);                                // 0x822B0900
void avatar_HandleMessage(Object* object, void* message);           // 0x8220B938
MultiplayerObject* avatar_CreateNetObject(MultiplayerSession* party);         // 0x8229D300
void avatar_Step(Entity* entity, GameWorld* world);                // 0x82218AC8
void avatar_StepAfterPhysics(Entity* entity, GameWorld* world);                // 0x82217398
int32_t avatar_CastRay(Entity* entity, const Vec4* from, Vec4* to, uint32_t mask,
                     CastHit* hit); // 0x822B0150
int32_t avatar_CastRayAll(Entity* entity, const Vec4* from, Vec4* to, uint32_t mask, Array** hits); // 0x822B0230
int32_t avatar_CastSphere(Entity* entity, const Vec4* from, Vec4* to, float radius, uint32_t mask,
                     CastHit* hit); // 0x822AFF80
int32_t avatar_CastSphereAll(Entity* entity, const Vec4* from, Vec4* to, float radius, uint32_t mask,
                      Array** hits); // 0x822B0068
int32_t avatar_OverlapSphere(Entity* entity, const Vec4* point, float radius, uint32_t mask, Array** hits); // 0x822B0310
WorldDrawEntry* avatar_AddToDrawList(Entity* entity, void* const* localPlayers,
                                                   WorldDrawList* list); // 0x82227628

// The avatar_Init and avatar_Destroy steps, in avatar.cpp.
bool avatar_SetModel(Entity* entity, const AssetId* id,
                     GameWorld* world); // 0x822B0BC8, false when the model can't be made
void avatar_InitBoundsFromModel(Entity* entity);  // 0x8229E100, the sizes its model gives
void avatar_InitTintAndModelFlags(Entity* entity); // 0x8229D350
void avatar_InitQueryMask(Entity* entity);  // 0x822AFD90, the kinds of its model's spheres
int32_t avatar_GetScriptHandlePool(const Entity* entity); // 0x825271C0, its script handle's pool
void avatar_InitAnimSet(Entity* entity, const AvatarParams* params); // 0x8229BD00, its named animations
void avatar_DestroyAnimation(Entity* entity);       // 0x8229AF28, drops its animation player and slots
int32_t avatar_PlayLoopedAnim(Entity* entity, const AssetId* animation,
                             const AssetId* events); // 0x8229AFD0, plays it in slot 0, looping

// Adds its model to the draw list, flagged for each viewport; localPlayers holds the two local players' entities.
WorldDrawEntry* Entity_AddToDrawList(Entity* entity, void* const* localPlayers,
                                                  WorldDrawList* list); // 0x82219FD8
// Whether the segment stays outside the entity's bounding sphere, the second's grown by radius.
bool avatar_IsOutOfRayReach(const Entity* entity, const Vec4* from, const Vec4* to); // 0x822AFE28
bool avatar_IsOutOfSphereCastReach(const Entity* entity, const Vec4* from, const Vec4* to, float radius); // 0x822AFED0
