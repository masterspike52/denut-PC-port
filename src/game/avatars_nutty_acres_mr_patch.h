#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

#include "core/asset_id.h"
#include "core/inline_array.h"
#include "core/math.h"
#include "game/avatar.h"
#include "game/entity.h"
#include "game/object_grid.h"
#include "game/objects.h"
#include "game/worlds.h"
#include "libraries/havok.h"

class Actuator;
struct Effect;
struct EntityAnimEntry;
struct EntityAudioPoint10;

// Mr Patch's action (vtable 0x82123408, 80 bytes on the Xbox): carries his bodies' weight with two forces on top, or
// has them float and sway.
class MrPatchAction final : public HavokArrayAction
{
public:
    MrPatchAction(const std::vector<void*>& bodies, int32_t bearsWeight); // inlined on the Xbox
    static void operator delete(void* p, std::size_t size); // the deleting destructor is 0x8240A6C0
    void ApplyAction(const HavokStepInfo* step) override;   // 0x8240CB20

    float time;            // 0x24, the time so far
    int32_t carriesWeight; // 0x28, set to carry the weight, clear to sway
    Vec4 pushForce;        // 0x30, the two forces
    Vec4 hitForce;         // 0x40
};

struct EntityAvatarNuttyAcresMrPatchParams : AvatarParams
{
    AssetId tieAsset;     // 0x1C0, what ties him down
    int32_t isBanjolands; // 0x1C4, set for Banjoland's: he takes hits and has no patches
    uint8_t maxHits;      // 0x1C8, how many hits that one takes
    uint8_t unk1C9[3];
    float unk1CC;            // 0x1CC
    float patchStrength;     // 0x1D0, the damage a patch takes
    uint32_t minPatchesGone; // 0x1D4, how many patches have to be gone before he sends anyone out
    uint32_t maxSpawned;     // 0x1D8, how many he has out at the most
    float spawnInterval;     // 0x1DC, the time between two of them
    float fullLocatorScale;  // 0x1E0, the scale of his locators with all patches on
    float emptyLocatorScale; // 0x1E4, and with none
    uint32_t patchGoneCue;   // 0x1E8, the cue of a patch gone
    AssetId spawnedAsset;    // 0x1EC, what he sends out
    int32_t pathGroup;       // 0x1F0, the group of the paths they take
    AssetId companionAsset;  // 0x1F4, an object he makes, or 0
    uint8_t unk1F8[0xC];
    float restLinearDamping;  // 0x204, his ragdoll's linearDamping at rest
    float restAngularDamping; // 0x208, and its angularDamping
    uint8_t unk20C[8];
};
static_assert(sizeof(EntityAvatarNuttyAcresMrPatchParams) == 0x214);

// One of his patches, 240 bytes on the Xbox.
struct MrPatchPatch
{
    Effect* locator;              // 0x00, its locator
    CalloutEffects effects;       // 0x04, the effects once it's gone
    float health;                 // 0x6C, its health, 1 to 0
    int32_t number;               // 0x70, its number, 1 to 12
    int32_t isGone;               // 0x74, set once it's gone
    AudioEmitterHandle goneSound; // 0x78, the sound then
    int32_t goneAnimation;        // 0x84, the animations entry he plays then
    float damage;                 // 0x8C, the damage it was hit with
    TargetShape boxShape;         // 0x90, its grid box's shape
    TargetBox* box;               // 0xD0, its grid box, or null
    Vec4 lastPosition;            // 0xE0, where it was the step before
};
// Someone he sent out, 32 bytes on the Xbox.
struct MrPatchSpawned
{
    Entity* entity;    // 0x00
    int32_t isHeld;    // 0x04, set until its first two seconds are over
    int32_t wasPushed; // 0x08, set once it was pushed
    float time;        // 0x0C, the time so far
    Vec4 impulse;      // 0x10, the impulse it's pushed with
};

struct EntityAvatarNuttyAcresMrPatch : Entity // 3152 bytes on the Xbox
{
    int32_t state;                         // 0xAC0, his state
    MrPatchAction* action;                 // 0xAC4
    float unhurtTimeLeft;                  // 0xAC8, the time no patch can be hurt, after a hit
    uint32_t patchesLeft;                  // 0xACC, the patches left
    uint32_t patchCount;                   // 0xAD0, and of how many
    float patchStrength;                   // 0xAD4, the damage a patch takes
    float unkAD8;                          // 0xAD8
    InlineArray patches;                   // 0xADC, MrPatchPatches
    InlineArray spawned;                   // 0xAF0, MrPatchSpawneds
    uint32_t minPatchesGone;               // 0xB04, how many patches have to be gone before he sends anyone out
    uint32_t maxSpawned;                   // 0xB08, how many he has out at the most
    float spawnInterval;                   // 0xB10, the time between two of them
    float locatorScale;                    // 0xB14, the scale of his locators
    float fullLocatorScale;                // 0xB18, with all patches on
    float emptyLocatorScale;               // 0xB1C, and with none
    int32_t isBanjolands;                  // 0xB20, set for Banjoland's
    Vec4 hitterPosition;                   // 0xB30, where the last thing that hit him was
    uint32_t hitCount;                     // 0xB40, the hits so far
    uint32_t maxHits;                      // 0xB44, and how many he takes
    float pushTimeLeft;                    // 0xB48, how long he's still pushed away from hitterPosition
    float timeSincePatchGone;              // 0xB4C, the time since a patch went
    float stateTime;                       // 0xB50, the time in his state
    float timeSinceSpawn;                  // 0xB54, the time since he last sent someone out
    int32_t keepsTiePoint;                 // 0xB58, set, tiePoint stays as it is
    Vec4 tiePoint;                         // 0xB60, his model's node 4
    Effect* mouthLocator;                  // 0xB70, his mouth's locator
    const EntityAudioPoint10* tieNode;     // 0xB74, the node
    Entity* tie;                           // 0xB78, what ties him down, or null
    AssetId tieAsset;                      // 0xB7C, its asset
    int32_t isTieMade;                     // 0xB80, set once it was made
    int32_t cannotBeHurt;                  // 0xB84, set while no patch can be hurt
    int32_t damageTableColumn;             // 0xB88, his column of the damage table
    uint32_t patchGoneCue;                 // 0xB8C, the cue of a patch gone
    AssetId unkB90;                        // 0xB90, cleared each step
    AssetId spawnedAsset;                  // 0xB94, what he sends out
    int32_t hasListeners;                  // 0xB9C, set once Banjoland's has his listeners
    int32_t pathGroup;                     // 0xBA0, the group of the paths they take
    const EntityAnimEntry* animations[14]; // 0xBA4, his animations
    AssetId companionAsset;                // 0xBDC, an object he makes, or 0
    Entity* companion;                     // 0xBE0, and it
    float linearDamping;                   // 0xBE4, his ragdoll's, eased
    float angularDamping;                  // 0xBE8, likewise
    float restLinearDamping;               // 0xBEC, the two at rest
    float restAngularDamping;              // 0xBF0
    Vec4 hitPoint;                         // 0xC00, the point of the last hit that hurt
    Vec4 hitDirection;                     // 0xC10, its direction
    float hitDamage;                       // 0xC20, and its damage
    float timeSinceHit;                    // 0xC24, the time since
    float idleCalloutDelay;                // 0xC30, the time to his next idle callout
    float hurtCalloutDelay;                // 0xC34, the time until a hit makes him call out again
    int32_t isInChallenge;                 // 0xC38, set while his challenge runs
    int32_t isUntied;                      // 0xC3C, set, nothing ties him down
    Actuator* uprightActuator;             // 0xC40, what holds Banjoland's upright
};

const ObjectClass* EntityAvatarNuttyAcresMrPatch_GetClass();                               // 0x8240A748
void EntityAvatarNuttyAcresMrPatch_GetSize(ObjectSizes* sizes);                            // 0x8240A730
int32_t EntityAvatarNuttyAcresMrPatch_Init(Object* object, const ObjCreateParams* params); // 0x8240A7D8
void EntityAvatarNuttyAcresMrPatch_Destroy(Object* object);                                // 0x8240A948
void EntityAvatarNuttyAcresMrPatch_Slot5(Entity* entity, GameWorld* world);                // 0x8240A980
void EntityAvatarNuttyAcresMrPatch_Slot6(Entity* entity, GameWorld* world);                // 0x8240B060
void EntityAvatarNuttyAcresMrPatch_HandleMessage(Object* object, void* message);           // 0x8240B530
// Makes what ties him down, from the place his linkedElementId names or 50 metres under him.
void EntityAvatarNuttyAcresMrPatch_GetClass_callback_helper(Entity* entity, GameWorld* world); // 0x8240B9F8
void EntityAvatarNuttyAcresMrPatch_AddPhysicsAction(Entity* entity, GameWorld* world);     // 0x8240BBD0
void EntityAvatarNuttyAcresMrPatch_ReleasePhysicsAction(Entity* entity, GameWorld* world); // 0x8240BDC8
void EntityAvatarNuttyAcresMrPatch_util_8240BE98(Entity* entity, Vec4* out); // 0x8240BE98, his model's node 4
int32_t EntityAvatarNuttyAcresMrPatch_GetClass_callback_helper_8240BFE0(Entity* entity); // 0x8240BFE0, his listeners
int32_t EntityAvatarNuttyAcresMrPatch_BuildPatchesFromLocators(Entity* entity,
                                                               GameWorld* world); // 0x8240C0F0
float Group8240C2E8(Entity* entity); // 0x8240C2E8, the scale of his locators
void EntityAvatarNuttyAcresMrPatch_GetClass_callback_helper_8240C3E0(Entity* entity,
                                                                     MrPatchPatch* patch); // 0x8240C3E0, it goes
// Whether the player is within 45 degrees of +z from him, in pitch and yaw; so without a player.
int32_t EntityAvatarNuttyAcresMrPatch_GetClass_callback_helper_8240C510(Entity* entity); // 0x8240C510
void EntityAvatarNuttyAcresMrPatch_shared(Entity* entity); // 0x8240C688, sends someone out of his mouth
int32_t EntityAvatarNuttyAcresMrPatch_SetState(Entity* entity, int32_t state);        // 0x8240C800
void EntityAvatarNuttyAcresMrPatch_GetClass_callback_helper_8240C8E8(Entity* entity); // 0x8240C8E8, he's hit
void EntityAvatarNuttyAcresMrPatch_GetClass_callback_helper_8240C9C0(Entity* entity); // 0x8240C9C0, what hurt him
// Moves what callouts started for the entity to the position and angles.
void EntityAvatarNuttyAcresMrPatch_util(Entity* entity, CalloutEffects* effects, const Vec4* position,
                                        const float* angles); // 0x823A7EC8
