#pragma once

#include <cstdint>

#include "core/asset_id.h"
#include "core/math.h"
#include "game/objects.h"
#include "game/worlds.h"

struct Entity;
struct ActorBody;
struct Navigation;
struct ActorMind;
struct EntityAnimEntry;
struct TargetBox;
struct WorldActorGroups;
struct WorldActorGroup;
struct NavigationHolder;
struct WorldPad;

// The goals an actor's mind works through, by the names' order in kActorGoalNameTable; a goal's type is the index
// plus 1.
constexpr int32_t kActorGoalNames = 92;
extern const char* const kActorGoalNameTable[kActorGoalNames];
// The actorBodyFlagId_ names; flag i + 1 is a bit of ActorBodyFlags, flag 0 being the Null name's.
constexpr int32_t kActorBodyFlagNames = 102;
extern const char* const kActorBodyFlagNameTable[kActorBodyFlagNames];
constexpr int32_t kActorGoalFlagNames = 5;
extern const char* const kActorGoalFlagNameTable[kActorGoalFlagNames]; // the actorGoalFlag_ names

enum ActorGoalType : int32_t
{
    kActorGoalAimAtTarget = 1,
    kActorGoalAttackTarget = 2,
    kActorGoalAvatarCamAttachedToFocalActor = 3,
    kActorGoalBeginScript = 4,
    kActorGoalBeginScriptAid = 5,
    kActorGoalCalloutExec = 6,
    kActorGoalCelebrate = 7,
    kActorGoalCelebrateIfFlag = 8,
    kActorGoalCircleTarget = 9,
    kActorGoalClearGoals = 10,
    kActorGoalClearGoalsIfBodyFlag = 11,
    kActorGoalClearGoalsIfExitStatus = 12,
    kActorGoalClearGoalsIfFarFromTarget = 13,
    kActorGoalDeleteFromScene = 14,
    kActorGoalDisableDamage = 15,
    kActorGoalDiveBombAtTarget = 16,
    kActorGoalDriveAtTarget = 17,
    kActorGoalDriveBuggyAroundCourse = 18,
    kActorGoalDriveBuggyFaceTarget = 19,
    kActorGoalDriveBuggyToCourse = 20,
    kActorGoalDriveBuggyToPosition = 21,
    kActorGoalDriveToDestination = 22,
    kActorGoalDriveToPosition = 23,
    kActorGoalEnterVehicle = 24,
    kActorGoalEvade = 25,
    kActorGoalEvadeFly = 26,
    kActorGoalEvadeVehicle = 27,
    kActorGoalExitVehicle = 28,
    kActorGoalFindTarget = 29,
    kActorGoalFireWeapon = 30,
    kActorGoalFlyAroundCourse = 31,
    kActorGoalFlyToDestination = 32,
    kActorGoalFlyToPoint = 33,
    kActorGoalFlyToTarget = 34,
    kActorGoalFollowFocalActor = 35,
    kActorGoalGenerateEvasionDestination = 36,
    kActorGoalGenerateRandomDestination = 37,
    kActorGoalGenerateRandomDestinationInDirection = 38,
    kActorGoalGenerateRandomDestinationInFront = 39,
    kActorGoalGenerateRandomFlyDestination = 40,
    kActorGoalGenerateRandomFlyDestinationCloseToTarget = 41,
    kActorGoalGetClosestAvailableVehicle = 42,
    kActorGoalGetInFrontOfTarget = 43,
    kActorGoalGruntbotFlyEvadeTarget = 44,
    kActorGoalHoverAtDestination = 45,
    kActorGoalInteractive = 46,
    kActorGoalJumpToDestinationPosition = 47,
    kActorGoalJumpToPoint = 48,
    kActorGoalNavigateCourse = 49,
    kActorGoalObserveTarget = 50,
    kActorGoalPickDestinationFromMarkers = 51,
    kActorGoalPopDestinationPosition = 52,
    kActorGoalReturnToSetupPosition = 53,
    kActorGoalReverseBuggy = 54,
    kActorGoalScaleActor = 55,
    kActorGoalSceneActorSyncRegister = 56,
    kActorGoalSceneActorSyncSetStatus = 57,
    kActorGoalSceneActorSyncWaitAllReady = 58,
    kActorGoalSceneActorSyncWaitBeforeMeReady = 59,
    kActorGoalSceneActorSyncWaitNReady = 60,
    kActorGoalSetAttackState = 61,
    kActorGoalSetBodyFlag = 62,
    kActorGoalSetGoalFlag = 63,
    kActorGoalSetNoAttackTimer = 64,
    kActorGoalSetRandomState = 65,
    kActorGoalSetState = 66,
    kActorGoalSetStateForWantedBasis = 67,
    kActorGoalSetStateForWantedBasisIfFlag = 68,
    kActorGoalSetStateIfFlag = 69,
    kActorGoalSetStateIfFlagRnd = 70,
    kActorGoalSimulateButtonPress = 71,
    kActorGoalStandIdle = 72,
    kActorGoalStepInDirection = 73,
    kActorGoalSwimToDestination = 74,
    kActorGoalTraverseClimbPole = 75,
    kActorGoalTurnToFaceDestination = 76,
    kActorGoalTurnToFaceInitialRot = 77,
    kActorGoalTurnToFacePoint = 78,
    kActorGoalTurnToFaceTarget = 79,
    kActorGoalWait = 80,
    kActorGoalWaitForFlag = 81,
    kActorGoalWaitForSafeStateChange = 82,
    kActorGoalWaitUntilCanAttack = 83,
    kActorGoalWaitUntilInputEnabled = 84,
    kActorGoalWalkAroundCourse = 85,
    kActorGoalWalkToCourse = 86,
    kActorGoalWalkToDestination = 87,
    kActorGoalWalkToPoint = 88,
    kActorGoalWalkToTarget = 89,
    kActorGoalWalkToVehicle = 90,
    kActorGoalWarpToDestination = 91,
    kActorGoalWorried = 92,
};

// What a goal's step comes to.
enum ActorGoalResult : int32_t
{
    kActorGoalRunning = 1,      // goes on next frame
    kActorGoalDone = 2,         // on to the next goal, in the same step
    kActorGoalDoneForNow = 3,   // the same, from the next frame
    kActorGoalClearAll = 4,     // drops every goal
    kActorGoalClearAsset = 5,   // drops those of its asset
    kActorGoalFailed = 6,       // on to the next
    kActorGoalRestart = 7,      // done, and starts over from the first
    kActorGoalKeepRestart = 8,  // starts over without being done
};

// A goal waiting on an actor's mind, linked on its goals. Its parameters and state follow it: ActorGoal_Param gives the
// one at an Xbox offset, 0x18 being the first.
struct ActorGoal
{
    WorldLink link;     // 0x00
    int32_t type;       // 0x08, its ActorGoalType
    int32_t hasStarted; // 0x0C, set once it has started
    float runTime;      // 0x10, how long it has run
    AssetId asset;      // 0x14, the asset it's from, 0 for one the code made
    const EntityAnimEntry* animation; // 0xA4, SetState's animation, kept out of the parameters for its size
};
static_assert((sizeof(ActorGoal) - 0x18) % 16 == 0); // keeps the vectors among the parameters aligned
template <typename T>
T& ActorGoal_Param(ActorGoal* goal, uint32_t offset)
{
    return *reinterpret_cast<T*>(reinterpret_cast<uint8_t*>(goal + 1) + offset - 0x18);
}

// A named list of goals, an entry of the asset the mind's params name; 68 bytes, sorted by name.
struct ActorMindAction
{
    char name[0x40];    // 0x00, a '?' in a name asked for stands for a number picked at random
    AssetId goalsAsset; // 0x40, an ActorGoals asset
};
static_assert(sizeof(ActorMindAction) == 0x44);

// The class table of an actorMind.
struct ActorMindClass : ObjectClass
{
    // 0x14, its step
    void (*step)(Object* mind, ActorBody* body, Entity* entity, GameWorld* world, WorldPad* pad);     // 0x14
    void (*lateStep)(Object* mind, ActorBody* body, Entity* entity, GameWorld* world, WorldPad* pad); // 0x18
    // 0x1C, a goal's step, then its start and its end
    int32_t (*stepGoal)(Object* mind, ActorGoal* goal, ActorBody* body, Entity* entity, WorldPad* pad, // 0x1C
                     GameWorld* world);
    int32_t (*startGoal)(Object* mind, ActorGoal* goal, ActorBody* body, Entity* entity, GameWorld* world); // 0x20
    void (*endGoal)(Object* mind, ActorGoal* goal);                                                         // 0x24
};

struct ActorMindParams : ObjCreateParams
{
    AssetId actionsAsset; // 0x98, its ActorMindAction list, or 0
    float unk9C;          // 0x9C, unk64 is picked from here
    float unkA0;          // 0xA0, to here
    uint32_t entity;      // 0xA4, its entity, as a 32-bit address
};
static_assert(sizeof(ActorMindParams) == 0xA8);

// An actor in an ActorSyncList, 16 bytes on the Xbox.
struct ActorSyncEntry
{
    WorldLink link; // 0x00
    Entity* entity; // 0x08
    int32_t status; // 0x0C, 1 once it's ready
};
// The actors that wait for one another under a key, on the world's actorSyncLists; 20 bytes on the Xbox.
struct ActorSyncList
{
    WorldLink link;    // 0x00
    WorldLink entries; // 0x08, its next is the first ActorSyncEntry
    int32_t key;       // 0x10, the key
};
ActorSyncEntry* ActorSync_Register(WorldLink* head, int32_t key, Entity* entity); // 0x82383E20, null on failure
void ActorSync_Unregister(ActorSyncEntry* entry); // 0x82383F40, takes it out; the last one takes its list along

void actorMind_GetSize(ObjectSizes* sizes);                            // 0x8227DEA8
int32_t actorMind_Init(Object* object, const ObjCreateParams* params); // 0x8227E120
void actorMind_Destroy(Object* object);                                // 0x8227E1E8
void actorMind_HandleMessage(Object* object, void* message);           // 0x821C4430
void actorMind_Step(Object* object, ActorBody* body, Entity* entity, GameWorld* world,
                     WorldPad* pad); // 0x8222B5B8
int32_t actorMind_StepGoal(Object* object, ActorGoal* goal, ActorBody* body, Entity* entity, WorldPad* pad,
                        GameWorld* world); // 0x821E5D88
int32_t actorMind_StartGoal(Object* object, ActorGoal* goal, ActorBody* body, Entity* entity,
                        GameWorld* world); // 0x822764D0
void actorMind_EndGoal(Object* object, ActorGoal* goal); // 0x8227E3A8
const ObjectClass* ActorMind_GetClass();               // 0x8227DEC0

// Runs the mind's goals for the frame, at most 100 of them.
void actorMind_RunGoals(ActorMind* mind, ActorBody* body, Entity* entity, WorldPad* pad,
                            GameWorld* world, float time);         // 0x8222B620
void actorMind_RemoveGoal(ActorMind* mind, ActorGoal* goal);            // 0x8227DFF8, ends a goal and frees it
void actorMind_ClearGoals(ActorMind* mind, const AssetId* asset); // 0x8227E078, drops the asset's goals, all for null
// Moves the mind's reference to the target; losing it for null tells its entity, with wasHidden.
void actorMind_SetTarget(ActorMind* mind, TargetBox* target, int32_t wasHidden); // 0x8227E238
ActorGoal* actorMind_AppendGoal(ActorMind* mind, int32_t type);         // 0x8225B318, a cleared one, last in the queue
ActorGoal* actorMind_PrependGoal(ActorMind* mind, int32_t type); // 0x8227DF60, one ahead of the others
int32_t actorMind_AppendGoalsFromAsset(ActorMind* mind, const AssetId* asset);    // 0x8225B268, queues an asset's goals
int32_t actorMind_PrependGoalsFromAsset(ActorMind* mind, const AssetId* asset); // 0x8227E720, puts them ahead of the others
const AssetId* actorMind_FindActionGoals(const ActorMind* mind, const char* name); // 0x821B2CA8, a named action's asset
const ActorMindAction* ActorMindAction_Find(int32_t count, const ActorMindAction* actions,
                                              const char* name); // 0x8227E840
const ActorMindAction* ActorMindAction_FindRandomVariant(int32_t count, const ActorMindAction* actions, const char* name,
                                                   const char* mark); // 0x8227E8C0, a numbered one picked at random

// Turns the actor toward the point through its pad: Done once it faces within the threshold, else Running.
int32_t actorMind_TurnToFacePoint(Entity* entity, WorldPad* pad, const Vec4* point, float threshold); // 0x8227DC40
// Whether the body may change its state now, by flags: 1 not into a stand, 2 even in a timed loop, 8 only when it's
// asked to, 0x10 even as it comes into a stand.
bool actorBody_CanSafelyChangeState(const Entity* entity, ActorBody* body, uint32_t flags, bool forced); // 0x8227DDC8
void actorMind_LeaveFlock(ActorMind* mind, const uint32_t* params); // 0x8227E538, ends flying in a group
void Navigation_ReleaseWhenFree(Navigation* navigation);          // 0x823976B0, lets go of its path
void Navigation_CancelQueries(Navigation* navigation);                  // 0x82397620, takes its items off the job
void NavigationHolder_DestroyPath(NavigationHolder* holder);          // 0x8236EB78, destroys the path it's on
// Takes the entity out of its group; an emptied group goes too, and a leader hands over to the first left.
void WorldActorGroups_LeaveGroup(WorldActorGroups* groups, Entity* entity,
                                   WorldActorGroup* group);            // 0x825115D0
float avatar_YawDeltaToPoint(Entity* entity, const Vec4* point);       // 0x822BA878
void Entity_SetWantedAngles(Entity* entity, const float* angles);        // 0x822276F0, sets wantedRotation from them
void Entity_SetScale(Entity* entity, float scale, int32_t later); // 0x822BA900, later leaves its transform stale
