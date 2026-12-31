#pragma once

#include <cstdint>

#include "core/asset_id.h"
#include "core/math.h"
#include "game/objects.h"
#include "game/worlds.h"

struct Entity;
struct ActorBody;
struct ActorStrategy;
struct ActorMind;
struct ActorGoal;
struct LevelShape;
struct TargetBox;

// Strategy ids: 1000 for none, else 1001 plus the index in kActorStrategyActionNames's names.
enum ActorStrategyId : int32_t
{
    kActorStrategyNull = 1000,
    kActorStrategyActionEnabledDelay = 1001,
    kActorStrategyAlert = 1002,
    kActorStrategyAngry = 1003,
    kActorStrategyApproach = 1004,
    kActorStrategyApproachFly = 1005,
    kActorStrategyApproachSwim = 1006,
    kActorStrategyApproachWait = 1007,
    kActorStrategyAttack = 1008,
    kActorStrategyAttackAttachToVehicle = 1009,
    kActorStrategyAttackAttachedToVehicle = 1010,
    kActorStrategyAttackDiveBomb = 1011,
    kActorStrategyAttackFromVehicle = 1012,
    kActorStrategyAttackGuardGoal = 1013,
    kActorStrategyAttackGunner = 1014,
    kActorStrategyAttackKnockBack = 1015,
    kActorStrategyAttackKnockDown = 1016,
    kActorStrategyCarried = 1017,
    kActorStrategyCelebrate = 1018,
    kActorStrategyCelebrateLoop = 1019,
    kActorStrategyCoward = 1020,
    kActorStrategyCrowd = 1021,
    kActorStrategyDetachedFromVehicle = 1022,
    kActorStrategyDirectorFollowAvatar = 1023,
    kActorStrategyDirectorFollowPlayer = 1024,
    kActorStrategyDizzy = 1025,
    kActorStrategyDodge = 1026,
    kActorStrategyDriveBuggy = 1027,
    kActorStrategyDriveBuggyRoundCourse = 1028,
    kActorStrategyDroneAction = 1029,
    kActorStrategyDying = 1030,
    kActorStrategyEat = 1031,
    kActorStrategyEmerge = 1032,
    kActorStrategyEnterBuggy = 1033,
    kActorStrategyEnterDriverSeat = 1034,
    kActorStrategyEnterGunnerSeat = 1035,
    kActorStrategyEnterPassengerSeat = 1036,
    kActorStrategyEnterVehicle = 1037,
    kActorStrategyEvade = 1038,
    kActorStrategyEvadeVehicle = 1039,
    kActorStrategyExitExclusionRegion = 1040,
    kActorStrategyExitVehicle = 1041,
    kActorStrategyExplode = 1042,
    kActorStrategyExplore = 1043,
    kActorStrategyExploreDrive = 1044,
    kActorStrategyFar = 1045,
    kActorStrategyFollow = 1046,
    kActorStrategyGetHelp = 1047,
    kActorStrategyGetWeapon = 1048,
    kActorStrategyHelp = 1049,
    kActorStrategyHome = 1050,
    kActorStrategyIdle = 1051,
    kActorStrategyInteractive = 1052,
    kActorStrategyKnockedDown = 1053,
    kActorStrategyListen = 1054,
    kActorStrategyManGunTurret = 1055,
    kActorStrategyMutated = 1056,
    kActorStrategyNavigateCourse = 1057,
    kActorStrategyNear = 1058,
    kActorStrategyObserve = 1059,
    kActorStrategyPatrol = 1060,
    kActorStrategyPatrolWait = 1061,
    kActorStrategyPreIntro = 1062,
    kActorStrategyRetreat = 1063,
    kActorStrategyReturnToCourse = 1064,
    kActorStrategyReturnToSetupPosition = 1065,
    kActorStrategyScared = 1066,
    kActorStrategyScriptedAction = 1067,
    kActorStrategySit = 1068,
    kActorStrategySleep = 1069,
    kActorStrategySpin = 1070,
    kActorStrategyStall = 1071,
    kActorStrategySuck = 1072,
    kActorStrategyTalking = 1073,
    kActorStrategyWait = 1074,
    kActorStrategyWaitProxTrigger = 1075,
    kActorStrategyWake = 1076,
    kActorStrategyWorried = 1077,
};

// The class table of an actorStrategy; the object is an ActorStrategy.
struct ActorStrategyClass : ObjectClass
{
    // 0x14, its step
    void (*step)(Object* strategy, ActorMind* mind, ActorBody* body, Entity* entity, GameWorld* world); // 0x14
    void (*lateStep)(Object* strategy, ActorMind* mind, ActorBody* body, Entity* entity, GameWorld* world); // 0x18
    void (*onEnter)(Object* strategy, int32_t state, int32_t old); // 0x1C, a strategy is entered
    void (*onLeave)(Object* strategy, int32_t old, int32_t state); // 0x20, one is left
};

struct ActorStrategyParams : ObjCreateParams
{
    uint32_t entity;                     // 0x98, its entity, as a 32-bit address
    char startStrategyName[0x40];        // 0x9C, the actorStrategyId_ names of ActorStrategy's strategies
    char celebratedStrategyName[0x40];   // 0xDC
    char stalledStrategyName[0x40];      // 0x11C
    char targetLostStrategyName[0x40];   // 0x15C
    char targetHiddenStrategyName[0x40]; // 0x19C
    char enabledStrategyName[0x40];      // 0x1DC
    uint32_t searchFlags;                // 0x21C
    uint32_t targetKinds;                // 0x220
    int32_t team;                        // 0x224, set, its entity's targetKind and its box's allegiance
    char targetTypeName[0x40];           // 0x228, an object type's name
    uint32_t maxTargetPursuers;          // 0x268
    float searchRadius;                  // 0x26C
    float engageRange;                        // 0x270, its engageRange
};
static_assert(sizeof(ActorStrategyParams) == 0x274);

// An action in an actor's drone queue, its kind the index in kDroneActionNames's names; 32 bytes.
struct ActorDroneAction
{
    Vec4 destination; // 0x00, where to
    float angles[3];  // 0x10, angles
    uint16_t kind;    // 0x1C, the kind
    uint8_t runsOn;   // 0x1E, set while more points of a chain follow
    uint8_t unk1F;
};
static_assert(sizeof(ActorDroneAction) == 0x20);

void actorStrategy_GetSize(ObjectSizes* sizes);                            // 0x82281C48
int32_t actorStrategy_Init(Object* object, const ObjCreateParams* params); // 0x82281CF0
void actorStrategy_HandleMessage(Object* object, void* message);           // 0x82231B30
void Character_PlayCelebrate(Object* object, ActorMind* mind, ActorBody* body, Entity* entity,
                             GameWorld* world);           // 0x821F4840, its step
void actorStrategy_OnEnter(Object* object, int32_t state, int32_t old); // 0x82281F48
void actorStrategy_OnLeave(Object* object, int32_t old, int32_t state); // 0x8247DB78
const ObjectClass* ActorStrategy_GetClass();                          // 0x82281C60

void actorStrategy_SetState(ActorStrategy* strategy, int32_t state); // 0x82281EC8, drops the mind's goals too
// Whether it's free to change: busyCount 0, and its entity without a drone action and off the world's 0x8DC list.
bool actorStrategy_CanChangeStrategy(const ActorStrategy* strategy);     // 0x821EFE20
TargetBox* actorStrategy_FindAnyTarget(ActorStrategy* strategy);           // 0x82281B88, the target its search finds
int32_t actorStrategy_DieWhenOutOfHealth(ActorStrategy* strategy); // 0x823A49F0, starts dying once its body's health is gone
void actorStrategy_QueueDroneGoals(ActorStrategy* strategy);                  // 0x823A4BD8, queues the goals of its drone action
ActorGoal* actorMind_AppendWalkToPointGoal(ActorMind* mind, const Vec4* point); // 0x823A3EE0, a WalkToPoint goal
int32_t actorStrategy_StepDroneAction(ActorStrategy* strategy); // 0x823A4E20, the drone action's step
// Looks for a target in the shape unless it has one; the mind follows what it finds.
bool actorStrategy_FindTargetInShape(ActorStrategy* strategy, const LevelShape* shape,
                                             TargetBox** target); // 0x8253B480
bool Entity_IsDroneActionOver(Entity* entity);     // 0x823A3250, whether its drone action is over
int32_t actorStrategy_QueueDroneAction(ActorStrategy* strategy, const WorldMessageDroneAction* message); // 0x823A4AA0
void actorStrategy_OnActionEnabled(ActorStrategy* strategy); // 0x823A4F60, its action is enabled
void actorStrategy_RouseWhenHit(ActorStrategy* strategy, Entity* actor,
                                                 Entity* by); // 0x823A53D8, a hit rouses a waiting drone
// Starts the front drone action, waiting first when the level has a trigger shape for its entity.
int32_t actorStrategy_StartOrAwaitDroneAction(ActorStrategy* strategy, Entity* entity, GameWorld* world); // 0x823A5098
int32_t actorStrategy_NextDroneAction(ActorStrategy* strategy, Entity* entity); // 0x823A5208, on to the next drone action
int32_t actorStrategy_StartDroneAction(ActorStrategy* strategy, Entity* entity,
                                    GameWorld* world); // 0x823A5340, begins it, or drops them all
void Entity_StopDroneWait(Entity* entity);                    // 0x8227D008, stops waiting in its trigger shape
int32_t Entity_RouseDrone(Entity* entity, int32_t byPlayer); // 0x823A33B8, rouses it
void Entity_ShowSpawnEffects(Entity* entity, GameWorld* world); // 0x8227D060, shows its spawnEffects
int32_t World_SpawnParticlesAt(GameWorld* world, const AssetId* asset, const Vec4* position,
                                           const float* angles); // 0x823A9308, the particles' handle, or -1
// Changes the body's state for the drone action kind; false for kinds that have to be replaced by another action.
int32_t Entity_EnterDroneActionState(Entity* entity, uint16_t kind, int32_t* changed); // 0x823A3470
int32_t Entity_EnterDroneWaitState(Entity* entity, int32_t* changed); // 0x823A3320, the state it waits in
int32_t actorBody_ChangeStateOnceInWorld(ActorBody* body, int32_t state); // 0x823A35B0, at once, or kept until it's in a world
