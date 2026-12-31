#pragma once

#include <cstdint>

#include "core/asset_id.h"
#include "core/math.h"
#include "game/animation.h"
#include "game/worlds.h"

struct Entity;
struct InlineArray;
struct ParticleEmitter;
struct ParticleSpawnAttach;
struct ParticleSpawnParams;
struct QuadList;
namespace actor_state
{
struct StateAnimationEventMessage;
}

struct WorldMessageSetAnim : WorldMessage // objMsgId_Avatar_SetAnim, 64 bytes on the Xbox
{
    int32_t slot;            // 0x04, the slot
    AnimMixParams mixParams; // 0x08
    AssetId animation;       // 0x3C, the animation
};
struct WorldMessageSetPos : WorldMessage // objMsgId_Avatar_SetPos, 32 bytes on the Xbox
{
    Vec4 position; // 0x10
};
struct WorldMessageSetRot : WorldMessage // objMsgId_Avatar_SetRot, 16 bytes on the Xbox
{
    float angles[3]; // 0x04, angles
};

// avatar_HandleMessage's steps.
void avatar_RunAnimationEvent(Entity* entity,
                                 const actor_state::StateAnimationEventMessage* message); // 0x822623A8, runs the event
// The shared spawn params at the entity: its place, what the emitter goes along with, its size over modelScale, or
// times it when scaled, and its angles when set.
ParticleSpawnParams* avatar_FillAttachedSpawnParams(Entity* entity, const ParticleSpawnAttach* attach,
                                                          int32_t scaled, int32_t angles); // 0x8229B7C0
void avatar_CreateRagdoll(Entity* entity); // 0x822A9590, makes its ragdoll in its world
bool avatar_UpdateGridBox(Entity* entity); // 0x822B9E30, its grid entry's box; false when unmoved
// Gives the entries' bodies property 0x201E, the entry, and has the bones without hasBone follow the entry.
void avatar_LinkMovingParts(InlineArray* entries); // 0x82349870
void avatar_RestoreBrokenBodies(Entity* entity);       // 0x822ADB18, makes its broken bodies whole
void avatar_JoinLevelScript(Entity* entity);       // 0x825170A0, the level script's part of joining
void avatar_LeaveLevelScript(Entity* entity);       // 0x82516F98, and of leaving
void avatar_ClonePhysicsSystems(Entity* entity);                // 0x822ADEE0, its asset's physics systems
void avatar_CreateWorldPhysics(Entity* entity);                       // 0x8229ED40
// The emitter of the entity's attached effect with the id, or null.
ParticleEmitter* avatar_FindAttachedFx(Entity* entity, int32_t id); // 0x8229DB88

// The world's list of level boundary decals, made the first time; null when it can't be.
QuadList* Decals_GetHitLevelBoundaryBatch(GameWorld* world); // 0x82301250

// Leaving a parent and joining one.
void Entity_JoinAttachmentParent(Entity* entity);                        // 0x8229C1C8, goes under attachment's parent
void Entity_MoveUnderParent(Entity* entity, Entity* parent); // 0x8229C530, its children stay with it
void Entity_DetachFromParentNode(Entity* entity, Entity* parent); // 0x8229C788, becomes the parent's last sibling
void Entity_PlaceWithScale(Entity* entity, const Vec4* position, const float* angles,
                                 float scale);                    // 0x8229C690, placed there
void Entity_LeaveParent(Entity* entity, int32_t stop);          // 0x8229C0B8, leaves its parent where it is
