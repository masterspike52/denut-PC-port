#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>

#include "core/array.h"
#include "core/asset_id.h"
#include "core/math.h"
#include "game/actor_mind.h"
#include "game/actor_strategy.h"
#include "game/entity.h"
#include "game/state_common.h"
#include "game/target_search.h"
#include "game/vehicle_spawn.h"
#include "game/worlds.h"

// Message types neither worlds.h nor state_common.h has, named by the type table's own strings (0x821051F8).
constexpr int32_t kMsgActorDieDeleteNotification = 77;          // objMsgId_Actor_DieDeleteNotification
constexpr int32_t kMsgActorFindAttackReaction = 82;             // objMsgId_Actor_FindAttackReaction
constexpr int32_t kMsgActorKnockBackImpact = 87;               // objMsgId_Actor_KnockBackImpact
constexpr int32_t kMsgActorMoodReaction = 88;                   // objMsgId_Actor_MoodReaction
constexpr int32_t kMsgActorWarped = 89;                         // objMsgId_Actor_Warped
constexpr int32_t kMsgActorNPCAccept = 90;                     // objMsgId_Actor_NPCAccept
constexpr int32_t kMsgActorNPCPreTalkTo = 91;                   // objMsgId_Actor_NPCPreTalkTo
constexpr int32_t kMsgActorNPCTalkTo = 92;                      // objMsgId_Actor_NPCTalkTo
constexpr int32_t kMsgActorPlayerTalkToQuery = 93;              // objMsgId_Actor_PlayerTalkToQuery
constexpr int32_t kMsgActorBodyHavokConstraintBroken = 107;     // objMsgId_ActorBody_HavokConstraintBroken
constexpr int32_t kMsgActorBodyHavokConstraintReattached = 108; // objMsgId_ActorBody_HavokConstraintReattached
constexpr int32_t kMsgSceneActorDied = 112;                     // objMsgId_Scene_ActorDied
constexpr int32_t kMsgBanjoActorDetachFromBuggy = 166;          // objMsgId_Banjo_Actor_DetachFromBuggy
constexpr int32_t kMsgBanjoActorDespawn = 167;                  // objMsgId_Banjo_Actor_Despawn
constexpr int32_t kMsgBanjoActorEnterBuggy = 168;               // objMsgId_Banjo_Actor_EnterBuggy
constexpr int32_t kMsgBanjoActorEnterVehicle = 169;             // objMsgId_Banjo_Actor_EnterVehicle
// objMsgId_Banjo_Actor_Gruntbot_ActivateDeathRoutine
constexpr int32_t kMsgBanjoActorGruntbotActivateDeathRoutine = 170;
constexpr int32_t kMsgBanjoActorGruntbotCoopUsesBuggy = 171;    // objMsgId_Banjo_Actor_Gruntbot_CoopUsesBuggy
constexpr int32_t kMsgBanjoActorGruntbotChallengeSetup = 172;   // objMsgId_Banjo_Actor_Gruntbot_ChallengeSetup
constexpr int32_t kMsgBanjoActorKnockedOutOfVehicle = 173;      // objMsgId_Banjo_Actor_KnockedOutOfVehicle
constexpr int32_t kMsgBanjoActorReorientDrivenVehicle = 175;    // objMsgId_Banjo_Actor_ReorientDrivenVehicle
constexpr int32_t kMsgBanjoActorRespondToCrime = 176;           // objMsgId_Banjo_Actor_RespondToCrime
constexpr int32_t kMsgBanjoActorReturnToPatrol = 177;           // objMsgId_Banjo_Actor_ReturnToPatrol
constexpr int32_t kMsgBanjoActorVehicleImpact = 181;            // objMsgId_Banjo_Actor_VehicleImpact
constexpr int32_t kMsgBanjoActorVehicleProximity = 182;         // objMsgId_Banjo_Actor_VehicleProximity
constexpr int32_t kMsgBanjoAvatarHitByVehicle = 183;            // objMsgId_Banjo_Avatar_HitByVehicle
constexpr int32_t kMsgBanjoAvatarInContainer = 197;             // objMsgId_Banjo_Avatar_InContainer
constexpr int32_t kMsgBanjoChallengeStart = 247;               // objMsgId_Banjo_Challenge_Start
constexpr int32_t kMsgBanjoChallengeFullyInitialised = 249;     // objMsgId_Banjo_Challenge_FullyInitialised
constexpr int32_t kMsgBanjoChallengeNotifyFinish = 250;         // objMsgId_Banjo_Challenge_NotifyFinish

struct LevelElementFillerRegionEntry;
struct WorldMessageDespawn : WorldMessage // objMsgId_Banjo_Actor_Despawn, 20 bytes on the Xbox
{
    const LevelElementFillerRegionEntry* element; // 0x04, whose box it asks about
    int32_t limit;                 // 0x08, how many may go
    int32_t despawnCount;          // 0x0C, how many said they do
    int32_t remainingCount;        // 0x10, how many past that were in the box
};
struct WorldMessageNPCAccept : WorldMessage // objMsgId_Actor_NPCAccept
{
    Entity* acceptedBy;      // 0x04, set by who takes it
    int32_t hasChallengeBox; // 0x08, set while an NPC's challenge box is open
};
struct WorldMessageNPCPreTalkTo : WorldMessage // objMsgId_Actor_NPCPreTalkTo
{
    Entity* talker; // 0x04, who talks to it
    Vec4 facePoint; // 0x10, what it's to face
};
struct WorldMessagePlayerTalkToQuery : WorldMessage // objMsgId_Actor_PlayerTalkToQuery, 44 bytes used
{
    Entity* asker;    // 0x04, who asks
    float maxAngle;   // 0x08, how far off its facing whoever answers may be
    Entity* answerer; // 0x0C, who answered nearest its facing
    uint8_t unk10[0x10];
    float talkAngle;      // 0x20, these three from who answered
    int32_t hidesPrompt;  // 0x24
    int32_t talksInPlace; // 0x28
};
struct WorldMessageVehicleProximity : WorldMessage // objMsgId_Banjo_Actor_VehicleProximity, 48 bytes on the Xbox
{
    Entity* driver;          // 0x04, the driver
    Entity* vehicle;         // 0x08, the vehicle
    Vec4 velocity;           // 0x10, its velocity
    int32_t threatenedCount; // 0x20, how many it is about to run into
    uint8_t unk24[0xC];
};

// What every strategy past actorStrategy starts with, 160 bytes on the Xbox.
struct BanjoActorStrategy : ActorStrategy
{
    Entity* threateningVehicle; // 0x90, the vehicle about to run into it
    int32_t hasIndicator;       // 0x94, set while the local players have an indicator on its entity
    float startHealth;          // 0x98, above 0, its body's health
    AssetId hitDialog;          // 0x9C, its "actorhitdialog_" asset, or 0
};
struct BanjoActorStrategyParams : ActorStrategyParams
{
    float startHealth; // 0x274
};
static_assert(sizeof(BanjoActorStrategyParams) == 0x278);

// Port-only helpers for the code the strategies inline.
namespace entity_strategy
{
inline ActorMind* Mind(const ActorStrategy* strategy)
{
    return strategy->entity->mind;
}
inline bool HasGoals(const ActorMind* mind)
{
    return mind->goals.next != nullptr;
}
// Queues the goals of the mind's named action; false when it has none by the name or they don't load.
inline bool PlayAction(ActorMind* mind, const char* name)
{
    const AssetId* const asset = actorMind_FindActionGoals(mind, name);
    return asset && actorMind_AppendGoalsFromAsset(mind, asset) != 0;
}
// Lowers a running time by the step; true as it comes to 0.
inline bool CountDown(float* time, float step)
{
    if (*time == 0.0f)
        return false;
    *time = std::max(*time - step, 0.0f);
    return *time == 0.0f;
}
inline float Dot3(const Vec4& a, const Vec4& b)
{
    return a.x * b.x + a.y * b.y + a.z * b.z;
}
inline Vec4 Sub(const Vec4& a, const Vec4& b)
{
    return Vec4{a.x - b.x, a.y - b.y, a.z - b.z, a.w - b.w};
}
// a + b * scale
inline Vec4 AddScaled(const Vec4& a, const Vec4& b, float scale)
{
    return Vec4{a.x + b.x * scale, a.y + b.y * scale, a.z + b.z * scale, a.w + b.w * scale};
}
inline float DistanceSq(const Vec4& a, const Vec4& b)
{
    const Vec4 delta = Sub(a, b);
    return Dot3(delta, delta);
}
inline float Distance(const Vec4& a, const Vec4& b)
{
    return std::sqrt(DistanceSq(a, b));
}
inline float DistanceXZ(const Vec4& a, const Vec4& b)
{
    const float x = a.x - b.x;
    const float z = a.z - b.z;
    return std::sqrt(x * x + z * z);
}
inline Vec4 TransformPoint(const Vec4& v, const Matrix44& m)
{
    return AddScaled(Vec3_TransformNormal(v, m), m.r[3], 1.0f);
}
inline float RandomBetween(float min, float max)
{
    return (max - min) * actor_state::Random() + min;
}
// How tall its body stands, and how wide.
inline float Height(const Entity* entity)
{
    return entity->modelScale * entity->scaleY * entity->body->height;
}
inline float Radius(const Entity* entity)
{
    return entity->modelScale * entity->body->radius * entity->scaleZ;
}
// The next state once it can act, else none.
inline void SetStateIfActive(ActorStrategy* strategy, int32_t state)
{
    actorStrategy_SetState(strategy, Entity_IsGroupReleased(strategy->entity) ? state : kActorStrategyNull);
}
// A strategy's target dropped with its reference.
inline void DropTarget(ActorMind* mind)
{
    if (mind->target)
        --mind->target->targetedByCount;
    mind->target = nullptr;
}
void SetAlpha(Entity* entity, float alpha); // blends its colour fully, flagged translucent below 1
inline void Send(Object* object, void* message)
{
    object->objectClass->handleMessage(object, message);
}
inline void Send(Entity* entity, void* message)
{
    Send(reinterpret_cast<Object*>(entity), message);
}
inline SpecospyActionBase* Action(const Entity* vehicle) // a vehicle's hkpAction
{
    return reinterpret_cast<SpecospyActionBase*>(vehicle->specospyAction);
}
inline float ClampUnit(float value)
{
    return std::clamp(value, -1.0f, 1.0f);
}
// The middle of what a box holds.
inline Vec4 BoxMiddle(const TargetBox* box)
{
    Vec4 middle = box->shape.base;
    middle.y += box->shape.axis.y * 0.5f;
    return middle;
}
} // namespace entity_strategy

void banjoactorStrategy_GetSize(ObjectSizes* sizes);                            // 0x823D3E50
int32_t banjoactorStrategy_Init(Object* object, const ObjCreateParams* params); // 0x823D3EF8
void banjoactorStrategy_HandleMessage(Object* object, void* message);           // 0x822318E0
void banjoactorStrategy_Step(Object* object, ActorMind* mind, ActorBody* body, Entity* entity,
                              GameWorld* world);                       // 0x821F4BC0
void banjoactorStrategy_OnEnter(Object* object, int32_t state, int32_t old);      // 0x823D3F90
const ObjectClass* BanjoactorStrategy_GetClass();                              // 0x823D3E68

// Whether the other entity, going on as it does for two seconds, meets it; time gets when, or 9999.9 for never.
bool Entity_IsInWayOf(const Entity* entity, const Entity* other, float* time); // 0x821B5EC0
void banjoactorStrategy_RemoveIndicator(BanjoActorStrategy* strategy); // 0x823D4038, takes the local players' indicators off it
void banjoactorStrategy_SetIndicator(BanjoActorStrategy* strategy, int32_t indicator); // 0x823D3FB0, puts one on, 0 none
TargetBox* actorStrategy_FindTarget(ActorStrategy* strategy); // 0x82274130, the box its targetKinds and searchFlags find
// Answers a talk query for the entity unless someone else is nearer the way whoever asks faces.
void Entity_AnswerTalkQuery(Entity* entity, WorldMessagePlayerTalkToQuery* query, int32_t hidesPrompt, int32_t talksInPlace,
                          float talkAngle); // 0x823AC3F0
float avatar_YawDeltaToAvatar(Entity* entity, const Entity* other); // 0x822BA768
float avatar_YawDeltaToTarget(Entity* entity, const TargetBox* box);   // 0x822BA7F0, the same to a box

// An element of the target lists the strategies keep, 8 bytes on the Xbox (4 in lists only ever given one target).
struct StrategyTarget
{
    TargetBox* box; // 0x00
    float distance; // 0x04, how far it is
};
namespace entity_strategy
{
inline StrategyTarget* TargetsBegin(const Array* targets)
{
    return reinterpret_cast<StrategyTarget*>(targets->begin);
}
inline StrategyTarget* TargetsEnd(const Array* targets)
{
    return reinterpret_cast<StrategyTarget*>(targets->end);
}
void SetOnlyTarget(Array** targets, TargetBox* box); // empties the list, then adds the box
void RemoveTarget(Array* targets, const void* box);  // takes a removed box off the list
void PushTarget(Array** targets, TargetBox* box, float distance);
} // namespace entity_strategy

// How a strategy fires its vehicle's weapon blocks, 36 bytes.
struct StrategyWeapon
{
    float minFireTime;       // 0x00, how long it fires, from here
    float maxFireTime;       // 0x04, to here
    float minWaitTime;       // 0x08, how long it then waits, from here
    float maxWaitTime;       // 0x0C, to here
    float closeRange;        // 0x10, a target nearer than this starts its kind 23 blocks, smoke spheres
    float farRange;          // 0x14, with none nearer than this they stop again
    float fireTimeLeft;      // 0x18, the time left to fire
    float waitTimeLeft;      // 0x1C, and to wait
    int32_t runsCloseBlocks; // 0x20, set while the kind 23 blocks run
};
static_assert(sizeof(StrategyWeapon) == 0x24);
void StrategyWeapon_Init(StrategyWeapon* weapon, const float* times); // 0x8253BCE8, from its six params
// Fires the vehicle's blocks that have one of the targets in reach; whether any did.
bool StrategyWeapon_FireAtTargets(ActorStrategy* strategy, StrategyWeapon* weapon, const Array* targets); // 0x8253BD70
void Vehicle_SetUpForStrategy(Entity* vehicle, int32_t on); // 0x8253BC60, sets the vehicle up to be driven by a strategy

// The boxes within radius of the entity that the target tests let through, as StrategyTarget; null for none.
Array* World_ListTargetsInRadius(GameWorld* world, Entity* entity, uint32_t kinds, uint32_t flags, float radius,
                            int32_t unk, int32_t ownSideBits, int32_t limit, int32_t type); // 0x8239E390

// Each starts or stops the vehicle's blocks of a kind: fires them again, stops them, or hands them on as a pair.
void Vehicle_TapBlocks(Entity* vehicle, int32_t kind);         // 0x825D8BF0
void Vehicle_StopBlocks(Entity* vehicle, int32_t kind);               // 0x825D8C80
void Vehicle_SwitchPairedBlocks(Entity* vehicle, int32_t kind, int32_t on);        // 0x825D8D00
void Vehicle_UpdateStrategyGrip(Entity* vehicle); // 0x8253BB78, sets its cars and boat up again each frame
// Keeps the last three places and angles of its vehicle.
void Entity_RecordPastPosition(Entity* entity, const Vec4& position, const float* angles); // 0x823D1118
void Vehicle_SetSpecospyParams(Entity* vehicle, const void* params); // 0x825E9890, gives it its own copy of the 176 bytes
extern uint8_t g_lastActionParams[0xB0]; // the last of those copied; nothing reads it

// Whether the local player is within distance of its entity (100 for a negative one), as isPlayerNear then says.
bool actorStrategy_UpdatePlayerNear(ActorStrategy* strategy, float distance); // 0x821F4728
void World_SendMessageInRadius(GameWorld* world, float radius, void* message, const Vec4* point,
                          int32_t type); // 0x82395158, sends it to the entities of the grid type within radius
// Puts the entity's navigation agent on its obstacle set, or takes it off.
void Entity_SetNavigationObstacle(Entity* entity, int32_t on); // 0x8220D470

void actorStrategy_JoinElementPath(ActorStrategy* strategy); // 0x8247BE48, puts its mind on its element's path
