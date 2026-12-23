#pragma once

#include <cstdint>

#include "core/array.h"
#include "core/asset_id.h"
#include "game/entity_strategy.h"
#include "game/model_instance.h"

// The gruntbots' strategies: entityStrategyGruntbot, and those that derive from it.
const ObjectClass* EntityStrategyGruntbot_GetClass();             // 0x8247F7C8
const ObjectClass* EntityStrategyGruntbotCharger_GetClass();      // 0x82482700
const ObjectClass* EntityStrategyGruntbotExploder_GetClass();     // 0x824827B8
const ObjectClass* EntityStrategyGruntbotGoalkeeper_GetClass();   // 0x82482E20
const ObjectClass* EntityStrategyGruntbotJinjoCombat_GetClass();  // 0x82483448
const ObjectClass* EntityStrategyGruntbotMine_GetClass();         // 0x82483BB0
const ObjectClass* EntityStrategyGruntbotMrPatch_GetClass();      // 0x82483F38
const ObjectClass* EntityStrategyGruntbotNudger_GetClass();       // 0x82484168
const ObjectClass* EntityStrategyGruntbotRuster_GetClass();       // 0x82485040
const ObjectClass* EntityStrategyGruntbotSaveOurStatue_GetClass(); // 0x824852A8
const ObjectClass* EntityStrategyGruntbotScoffer_GetClass();      // 0x82485928
const ObjectClass* EntityStrategyGruntbotStealer_GetClass();      // 0x82486298
const ObjectClass* EntityStrategyGruntbotSwallower_GetClass();    // 0x82486A48
const ObjectClass* EntityStrategyGruntbotWeightModifier_GetClass(); // 0x82486AF8

// How a gruntbot is about, its phase. The approach strategies and the named actions of its mind go by it.
enum GruntbotPhase : int32_t
{
    kGruntbotPhaseNone = 0,  // in its params, it picks one itself
    kGruntbotPhaseWalk = 1,  // "approach", "wander" and the like
    kGruntbotPhaseWater = 2, // "approachwater"
    kGruntbotPhaseAir = 3,   // "approachair"
};

// Something it touches that isn't one of the contacts it may push against; 48 bytes on the Xbox.
struct GruntbotContact
{
    Entity* entity;  // 0x00
    Vec4 normal;     // 0x10, the contact's normal along x and z
    void* rigidBody; // 0x20, the rigid body
};

struct GruntbotStrategy : BanjoActorStrategy // 608 bytes on the Xbox
{
    float attackRange;        // 0xA0, how near its target it attacks, less what both take up
    int32_t attackLimit;      // 0xA4, how many attacks it makes in a row, -1 for any number
    int32_t attackCount;      // 0xA8, how many it has
    float attackDuration;     // 0xAC, how long it goes on attacking, below 0 for no limit
    float attackTimeLeft;     // 0xB0, how much of that is left
    float knockOutTime;       // 0xB4, how long after being let go of it stays knocked out
    float knockOutTimeLeft;   // 0xB8, how much of that is left; an EMP adds to it
    int32_t holderCount;      // 0xBC, how many hold it
    int32_t hasLoweredCount;  // 0xC0, set while its entity's noCarryCount is lowered for being out
    int32_t hangsInAir;       // 0xC4, set while it hangs in the air for not being active
    float targetDelay;        // 0xC8, how long after an attack it looks for no target
    float targetDelayLeft;    // 0xCC, how much of that is left
    float minAlertDelay;      // 0xD0, how long it takes to act on another's alert, from here
    float maxAlertDelay;      // 0xD4, to here
    float alertDelayLeft;     // 0xD8, how much of that is left
    float alertRange;         // 0xDC, how far its own alert reaches
    int32_t isAlertedByOther; // 0xE0, set, its next alert is another's and isn't passed on
    float searchDelay;        // 0xE4, the time until it looks for a target again
    float retreatRangeSq;     // 0xE8, a target nearer than this squared makes it retreat after an attack
    float maxDistanceSq;      // 0xEC, how far it may get from where it was placed, squared; 0 for any distance
    float returnLimit;        // 0xF0, how often it goes back before it warps, -1 for always
    int32_t returnCount;      // 0xF4, how often it has
    int32_t isWarpingBack;    // 0xF8, set as it warps back
    int32_t fixedPhase;       // 0xFC, the GruntbotPhase it keeps to, 0 for none
    int32_t phase;            // 0x100, its GruntbotPhase
    float phaseInterval;      // 0x104, the least time between two phases
    float phaseDelay;         // 0x108, how much of that is left
    int32_t lookBelowSteps;   // 0x10C, the steps since it last looked at what is below, every 30
    float lookBelowDistance;  // 0x110, how far below it looks
    float takeOffDelay;       // 0x114, how long it approaches in the air before it flies
    float takeOffDelayLeft;   // 0x118, how much of that is left
    int32_t keepsAttacking;   // 0x11C, set, it can't be thrown off its own attack
    int32_t attackTimedOut;   // 0x120, set once its attackTimeLeft has run out
    int32_t alertStrategy;    // 0x124, the strategy an alert leads to
    int32_t attackStrategy;   // 0x128, and the one for being near enough
    InlineArray contacts; // 0x12C, GruntbotContacts
    float pushStrength;        // 0x140, how hard it pushes what it touches
    float throwSpeed;          // 0x144, how fast it throws it back
    float otherThrowSpeed;     // 0x148, another such, the larger counts
    float bootHitTime;         // 0x14C, how long flag HitByBootInBox stays
    float heldCalloutDelay;    // 0x150, the time until callout 230 plays again while it's held or down
    int32_t guardsSetup;       // 0x154, set, it keeps to where it was placed
    int32_t isEnding;          // 0x158, set once its end has begun
    int32_t diesWithoutHealth; // 0x15C, set, it dies even without health of its own
    AssetId pulseCue;          // 0x160, the cue of each pulse as it ends
    float previousPulse;       // 0x164, where its model's pulse was, in turns
    float pulseScale;          // 0x168, how much it grows with one
    float startScale;          // 0x16C, the scale it does from
    float pulseTime;           // 0x170, how long one takes
    float endStageTimeLeft;    // 0x174, how long the stage lasts yet
    int32_t endStage;          // 0x178, the stage of its end: 0 slow, 1 faster and faster, 2 fast, then it explodes
    CalloutEffects endEffects; // 0x17C, its end's effects
    AssetId healthBadge;      // 0x1E4, the texture of its health badge, or 0
    int32_t showsHealthBadge; // 0x1E8, set while it has that
    float flyRange;           // 0x1EC, a target nearer than this
    float flyHeight;          // 0x1F0, and higher over it than this makes it fly
    int32_t fliesAfterFliers; // 0x1F4, set, a target that flies does too
    CalloutEffects phaseEffects; // 0x1F8, its hovering's effects, or its swimming's
};

struct GruntbotStrategyParams : BanjoActorStrategyParams
{
    float attackRange;       // 0x278
    int32_t attackLimit;     // 0x27C
    float attackDuration;    // 0x280
    float targetDelay;       // 0x284
    float retreatRange;      // 0x288, retreatRangeSq's root
    float knockOutTime;      // 0x28C
    float phaseInterval;     // 0x290
    float takeOffDelay;      // 0x294
    float lookBelowDistance; // 0x298
    int32_t keepsAttacking;  // 0x29C
    int32_t fixedPhase;      // 0x2A0
    int32_t guardsSetup;     // 0x2A4
    float maxDistance;       // 0x2A8, maxDistanceSq's root
    int32_t returnLimit;     // 0x2AC
    // 0x2B0, by its body's sizeKind: pushStrength, then throwSpeed and otherThrowSpeed in hundredths
    float pushSettings[5][3];
    float minAlertDelay; // 0x2EC
    float maxAlertDelay; // 0x2F0
    float alertRange;    // 0x2F4
    char alertStrategyName[0x40];  // 0x2F8
    char attackStrategyName[0x40]; // 0x338
    AssetId pulseCue;         // 0x378
    AssetId healthBadge;      // 0x37C
    float flyRange;           // 0x380
    float flyHeight;          // 0x384
    int32_t fliesAfterFliers; // 0x388
};
static_assert(sizeof(GruntbotStrategyParams) == 0x38C);

constexpr int32_t kMsgBanjoSceneGruntbotActivated = 276; // objMsgId_Banjo_Scene_GruntbotActivated
struct GruntbotActivatedMessage : WorldMessage // objMsgId_Banjo_Scene_GruntbotActivated, 12 bytes on the Xbox
{
    Entity* finder;    // 0x04, who found it
    TargetBox* target; // 0x08, the target
};

void entityStrategyGruntbot_GetSize(ObjectSizes* sizes);                            // 0x8247F7B0
int32_t entityStrategyGruntbot_Init(Object* object, const ObjCreateParams* params); // 0x8247F858
void entityStrategyGruntbot_Destroy(Object* object);                                // 0x8247FB30
void entityStrategyGruntbot_HandleMessage(Object* object, void* message);           // 0x82480738
void entityStrategyGruntbot_Slot5(Object* object, Entity_AC4* mind, EntityAC8* body, Entity* entity,
                                  GameWorld* world);                        // 0x8247FB88
void entityStrategyGruntbot_Slot6(Object* object, Entity_AC4* mind, EntityAC8* body, Entity* entity,
                                  GameWorld* world);                             // 0x824805E0
void entityStrategyGruntbot_Slot7(Object* object, int32_t state, int32_t old);   // 0x82480C70
void entityStrategyGruntbot_Slot8(Object* object, int32_t old, int32_t state);   // 0x82481130
void entityStrategyGruntbotCharger_HandleMessage(Object* object, void* message); // 0x82482FF0
void entityStrategyGruntbotNudger_GetSize(ObjectSizes* sizes);                   // 0x82483F20
void entityStrategyGruntbotNudger_HandleMessage(Object* object, void* message);  // 0x824845D0
void entityStrategyGruntbotNudger_Slot5(Object* object, Entity_AC4* mind, EntityAC8* body, Entity* entity,
                                        GameWorld* world);                  // 0x82484320
void entityStrategyGruntbotNudger_Slot7(Object* object, int32_t state, int32_t old); // 0x82484780
void entityStrategyGruntbotNudger_Slot8(Object* object, int32_t old, int32_t state); // 0x824849B0

// Has its mind follow what its search finds unless it won't take it; gives its target then.
TargetBox* entityStrategyGruntbot_util_824812F8(GruntbotStrategy* self, Entity_AC4* mind); // 0x824812F8
void entityStrategyGruntbot_Slot5_helper_82481410(GruntbotStrategy* self); // 0x82481410, that six times a second
void entityStrategyGruntbot_Slot5_helper_82481498(GruntbotStrategy* self); // 0x82481498, being held or knocked out
bool entityStrategyGruntbot_Slot5_helper_824815D0(const GruntbotStrategy* self); // 0x824815D0, whether it attacks again
void entityStrategyGruntbot_Slot5_helper_82481668(GruntbotStrategy* self); // 0x82481668, fills contacts
// Throws what it ran into back.
void entityStrategyGruntbot_Slot6_helper(GruntbotStrategy* self, const GruntbotContact* contact); // 0x82481830
// Pushes what it ran into away.
void entityStrategyGruntbot_Slot6_helper_82481900(GruntbotStrategy* self, const GruntbotContact* contact); // 0x82481900
void entityStrategyGruntbot_Slot5_helper_824819E0(GruntbotStrategy* self); // 0x824819E0, its end
void entityStrategyGruntbot_Slot5_helper_82481D18(GruntbotStrategy* self); // 0x82481D18, its health badge
void entityStrategyGruntbot_Slot6_helper_82481E40(GruntbotStrategy* self); // 0x82481E40, on to another phase
void entityStrategyGruntbot_Slot5_helper_82482110(GruntbotStrategy* self); // 0x82482110, an approach's step
void entityStrategyGruntbot_SetPhase(GruntbotStrategy* self, int32_t phase); // 0x824822A8
// Queues the goals of the action that goes with the phase, or with the buggy the actor drives; null for none.
void entityStrategyGruntbot_Slot7_helper(Entity_AC4* mind, int32_t phase, const char* walk, const char* air,
                                         const char* water, const char* buggy, const char* boat,
                                         const char* plane); // 0x82482400
void entityStrategyGruntbot_shared_helper(GruntbotStrategy* self, int32_t on); // 0x824824C8, its phase's effects
bool entityStrategyGruntbot_Slot5_helper_82482590(GruntbotStrategy* self); // 0x82482590, whether its attack is over
int32_t entityStrategyGruntbot_SelectPhase(GruntbotStrategy* self); // 0x82482650, the GruntbotPhase it should be in
void entityStrategyGruntbot_Slot5_helper(Entity_AC0* strategy); // 0x82281A80, drops a target that got away
// Whether its target is near enough to attack.
bool entityStrategyGruntbot_util_8253B530(const Entity* entity, const GruntbotStrategy* self); // 0x8253B530
bool entityStrategyGruntbot_shared_8253B640(GruntbotStrategy* self); // 0x8253B640, whether it has to fly
// Whether it's over something solid; only looks now and then unless forced.
bool entityStrategyGruntbot_shared_helper_8253B838(GruntbotStrategy* self, bool force); // 0x8253B838
// Attacks its target once it faces it within the angle; whether it did.
bool entityStrategyGruntbotNudger_Slot5_helper_8253B9F8(Entity* entity, float angle); // 0x8253B9F8

// Port-only helpers for the code the gruntbots inline.
namespace gruntbot
{
inline GruntbotStrategy* Self(Object* object)
{
    return static_cast<GruntbotStrategy*>(object);
}
inline ModelInstance* Model(const Entity* entity)
{
    return reinterpret_cast<ModelInstance*>(entity->model);
}
// How far out it reaches, as a scale of its size.
inline float Reach(const Entity* entity)
{
    return entity->modelScale * entity->capsuleRadius * entity->scaleZ;
}
// Changes to the state unless it isn't free to or is dying.
inline bool SetStateUnlessDying(GruntbotStrategy* self, int32_t state)
{
    if (!Common_util_821EFE20(self) || self->currentStrategy == kActorStrategyDying)
        return false;
    actorStrategy_SetState(self, state);
    return true;
}
void EndEffects(GruntbotStrategy* self); // those of its phase, with callout 69 when any still run
bool IsKnocked(const EntityAC8* body);   // down, frozen, being hit or sucked up
bool OnFoot(const TargetBox* box);       // whether it's the box of an actor that isn't in a vehicle
bool IsDown(const TargetBox* box);       // whether it's the box of an actor that is down or dizzy
void ReleaseHold(Entity* entity);        // lets go of the place its targetPosition holds it at
int32_t StrategyByName(const char* name); // the id an "actorStrategyId_" name gives, kActorStrategyNull when unknown
void TakeOut(Entity* entity);             // off its world, with callout 77
} // namespace gruntbot
