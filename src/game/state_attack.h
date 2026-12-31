#pragma once

#include <cstdint>

#include "core/inline_array.h"
#include "core/math.h"

struct ActorState;
struct AnimClip;
struct AvatarCallout;
struct CalloutEffects;
struct Entity;
struct ActorBody;
struct ObjectClass;
struct ParticleSpawnParams;

const ObjectClass* EntityStateAttack_GetClass();        // 0x82452CD0
const ObjectClass* EntityStateAttackVehicle_GetClass(); // 0x824540E0
const ObjectClass* EntityStateExplode_GetClass();       // 0x8245EC58

// Changes to the class's state for walking off or standing, or to Die once the body's health has run out.
void actorState_ChangeToDieWalkOrStand(ActorState* state, ActorBody* body, int32_t walking); // 0x823A2A80

float AnimClip_GetDuration(const AnimClip* clip);             // 0x82275998, its asset's length over its own
float Actor_GetAnimSlotDuration(const Entity* entity, int32_t slot); // 0x82275940, the slot's, 0 without a clip

int32_t actorBody_GetSizeIndex(const ActorBody* body); // 0x82548628, sizeKind from 0 on, or -1
// The world's 0xEA0 entry of the name for the body's sizeKind, or else the entity's own.
int32_t actorBody_FindDamageRowForSize(ActorBody* body, const char* name1, const char* name2, const char* name3,
                             const char* name4, const char* name5); // 0x823A2B30

// An entity an explosion or a projectile leaves alone, 8 bytes on the Xbox.
struct IgnoredEntity // 0x823AA040
{
    Entity* entity; // 0x00
    float unk04;    // 0x04, 0 when added
};

// An explosion a projectile, bomb or state runs, 148 bytes on the Xbox.
struct Explosion // 0x825425F0
{
    Entity* owner;         // 0x00
    Vec4 position;         // 0x10, where it is
    float duration;        // 0x20, how long it lasts
    float startRadius;     // 0x24, its radius at the start
    float endRadius;       // 0x28, and at the end
    float endStrength;     // 0x2C, its strength at the end
    float startStrength;   // 0x30, and at the start
    int32_t isRunning;     // 0x34, set while it runs
    float timeLeft;        // 0x38, the time left
    uint32_t queryFlags;   // 0x3C, flags
    uint32_t contactFlags; // 0x40, flags
    int32_t damageRow;     // 0x44, its entry in the world's 0xEA0 table, or -1
    float strengthShare;   // 0x48
    float currentRadius;   // 0x4C
    InlineArray reachedEntities; // 0x50, IgnoredEntity entries
    InlineArray unk64;           // 0x64, 8-byte entries on the Xbox
    InlineArray reachedBlocks;   // 0x78, 4-byte entries on the Xbox
    void (*reachOverride)(Entity* entity, Entity* owner); // 0x8C, called for what it reaches
    void (*onReach)(Entity* entity, Entity* owner);       // 0x90, likewise
};
// Sets it up with its arrays empty; flags get 0x40000 too.
void Explosion_Init(Explosion* explosion, Entity* entity, float duration, float startRadius, float endRadius, float endStrength,
                          float startStrength, int32_t damageRow, uint32_t flags); // 0x825425F0

bool Entity_ReturnToPhysicalList(Entity* entity, int32_t unk); // 0x823A5E70

// The attached effects and emitters callouts started for an entity.
void CalloutEffects_Stop(Entity* entity, CalloutEffects* effects); // 0x821B6020, ends them
// AvatarCallout_RunWithId's callback that keeps what the callout starts in the context, a CalloutEffects.
int32_t AvatarCallout_RunKeepingEffects(AvatarCallout* callout, ParticleSpawnParams* params, Entity* entity,
                               void* context); // 0x823A8098
// Runs the callback, or the usual one for null, on the first block's callouts with the id; whether there was any.
int32_t AvatarCallout_RunWithId(AvatarCallout* first, int32_t id,
                             int32_t (*callback)(AvatarCallout*, ParticleSpawnParams*, Entity*, void*),
                             ParticleSpawnParams* params, Entity* entity, void* context); // 0x8229C850
