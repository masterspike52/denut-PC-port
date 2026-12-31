#include "game/actor_mind.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstring>

#include "core/array.h"
#include "core/caff.h"
#include "core/io/file_requests.h"
#include "core/io/file_streamer.h"
#include "core/jobs.h"
#include "core/memory.h"
#include "core/string_util.h"
#include "game/actor_drone.h"
#include "game/anim_layers.h"
#include "game/animation.h"
#include "game/avatar_callouts.h"
#include "game/engine.h"
#include "game/entity.h"
#include "game/entity_math.h"
#include "game/entity_states.h"
#include "game/input.h"
#include "game/level_elements.h"
#include "game/level_script.h"
#include "game/level_shapes.h"
#include "game/object_grid.h"
#include "game/path_mesh.h"
#include "game/script_conditions.h"
#include "game/world_groups.h"
#include "libraries/path_engine.h"

const char* const kActorGoalNameTable[kActorGoalNames] = { // 0x82D9D834
    "actorMindGoalId_AimAtTarget",
    "actorMindGoalId_AttackTarget",
    "actorMindGoalId_AvatarCamAttachedToFocalActor",
    "actorMindGoalId_BeginScript",
    "actorMindGoalId_BeginScriptAid",
    "actorMindGoalId_CalloutExec",
    "actorMindGoalId_Celebrate",
    "actorMindGoalId_CelebrateIfFlag",
    "actorMindGoalId_CircleTarget",
    "actorMindGoalId_ClearGoals",
    "actorMindGoalId_ClearGoalsIfBodyFlag",
    "actorMindGoalId_ClearGoalsIfExitStatus",
    "actorMindGoalId_ClearGoalsIfFarFromTarget",
    "actorMindGoalId_DeleteFromScene",
    "actorMindGoalId_DisableDamage",
    "actorMindGoalId_DiveBombAtTarget",
    "actorMindGoalId_DriveAtTarget",
    "actorMindGoalId_DriveBuggyAroundCourse",
    "actorMindGoalId_DriveBuggyFaceTarget",
    "actorMindGoalId_DriveBuggyToCourse",
    "actorMindGoalId_DriveBuggyToPosition",
    "actorMindGoalId_DriveToDestination",
    "actorMindGoalId_DriveToPosition",
    "actorMindGoalId_EnterVehicle",
    "actorMindGoalId_Evade",
    "actorMindGoalId_EvadeFly",
    "actorMindGoalId_EvadeVehicle",
    "actorMindGoalId_ExitVehicle",
    "actorMindGoalId_FindTarget",
    "actorMindGoalId_FireWeapon",
    "actorMindGoalId_FlyAroundCourse",
    "actorMindGoalId_FlyToDestination",
    "actorMindGoalId_FlyToPoint",
    "actorMindGoalId_FlyToTarget",
    "actorMindGoalId_FollowFocalActor",
    "actorMindGoalId_GenerateEvasionDestination",
    "actorMindGoalId_GenerateRandomDestination",
    "actorMindGoalId_GenerateRandomDestinationInDirection",
    "actorMindGoalId_GenerateRandomDestinationInFront",
    "actorMindGoalId_GenerateRandomFlyDestination",
    "actorMindGoalId_GenerateRandomFlyDestinationCloseToTarget",
    "actorMindGoalId_GetClosestAvailableVehicle",
    "actorMindGoalId_GetInFrontOfTarget",
    "actorMindGoalId_GruntbotFlyEvadeTarget",
    "actorMindGoalId_HoverAtDestination",
    "actorMindGoalId_Interactive",
    "actorMindGoalId_JumpToDestinationPosition",
    "actorMindGoalId_JumpToPoint",
    "actorMindGoalId_NavigateCourse",
    "actorMindGoalId_ObserveTarget",
    "actorMindGoalId_PickDestinationFromMarkers",
    "actorMindGoalId_PopDestinationPosition",
    "actorMindGoalId_ReturnToSetupPosition",
    "actorMindGoalId_ReverseBuggy",
    "actorMindGoalId_ScaleActor",
    "actorMindGoalId_SceneActorSyncRegister",
    "actorMindGoalId_SceneActorSyncSetStatus",
    "actorMindGoalId_SceneActorSyncWaitAllReady",
    "actorMindGoalId_SceneActorSyncWaitBeforeMeReady",
    "actorMindGoalId_SceneActorSyncWaitNReady",
    "actorMindGoalId_SetAttackState",
    "actorMindGoalId_SetBodyFlag",
    "actorMindGoalId_SetGoalFlag",
    "actorMindGoalId_SetNoAttackTimer",
    "actorMindGoalId_SetRandomState",
    "actorMindGoalId_SetState",
    "actorMindGoalId_SetStateForWantedBasis",
    "actorMindGoalId_SetStateForWantedBasisIfFlag",
    "actorMindGoalId_SetStateIfFlag",
    "actorMindGoalId_SetStateIfFlagRnd",
    "actorMindGoalId_SimulateButtonPress",
    "actorMindGoalId_StandIdle",
    "actorMindGoalId_StepInDirection",
    "actorMindGoalId_SwimToDestination",
    "actorMindGoalId_TraverseClimbPole",
    "actorMindGoalId_TurnToFaceDestination",
    "actorMindGoalId_TurnToFaceInitialRot",
    "actorMindGoalId_TurnToFacePoint",
    "actorMindGoalId_TurnToFaceTarget",
    "actorMindGoalId_Wait",
    "actorMindGoalId_WaitForFlag",
    "actorMindGoalId_WaitForSafeStateChange",
    "actorMindGoalId_WaitUntilCanAttack",
    "actorMindGoalId_WaitUntilInputEnabled",
    "actorMindGoalId_WalkAroundCourse",
    "actorMindGoalId_WalkToCourse",
    "actorMindGoalId_WalkToDestination",
    "actorMindGoalId_WalkToPoint",
    "actorMindGoalId_WalkToTarget",
    "actorMindGoalId_WalkToVehicle",
    "actorMindGoalId_WarpToDestination",
    "actorMindGoalId_Worried",
};

const char* const kActorBodyFlagNameTable[kActorBodyFlagNames] = { // 0x82D9DCCC
    "actorBodyFlagId_CanBeFlipped",
    "actorBodyFlagId_CouldStartFlocking",
    "actorBodyFlagId_DisableDamage",
    "actorBodyFlagId_DroneAppear",
    "actorBodyFlagId_ForceStepAssist",
    "actorBodyFlagId_ForceWalkQueryStandState",
    "actorBodyFlagId_HasBeenSuckedUp",
    "actorBodyFlagId_HitByBootInBox",
    "actorBodyFlagId_IgnoreAir",
    "actorBodyFlagId_IgnorePathFinding",
    "actorBodyFlagId_InVehicleRepairAvailable",
    "actorBodyFlagId_IntoStand",
    "actorBodyFlagId_IntoStandCanBreakOut",
    "actorBodyFlagId_IntoStandTimedLoopAnim",
    "actorBodyFlagId_IsAdjustingPositionForFloor",
    "actorBodyFlagId_IsAirBased",
    "actorBodyFlagId_IsAtWaterTop",
    "actorBodyFlagId_IsAttachedToAttachAvatar",
    "actorBodyFlagId_IsAttacking",
    "actorBodyFlagId_IsAttackingAttachAvatar",
    "actorBodyFlagId_IsBeingHit",
    "actorBodyFlagId_IsBeingZapped",
    "actorBodyFlagId_IsCarrying",
    "actorBodyFlagId_IsCheering",
    "actorBodyFlagId_IsChewing",
    "actorBodyFlagId_IsCloaked",
    "actorBodyFlagId_IsContactingStep",
    "actorBodyFlagId_IsContactingWall",
    "actorBodyFlagId_IsCringing",
    "actorBodyFlagId_IsCrouching",
    "actorBodyFlagId_IsDizzy",
    "actorBodyFlagId_IsDriver",
    "actorBodyFlagId_IsDropping",
    "actorBodyFlagId_IsDying",
    "actorBodyFlagId_IsEditingVehicle",
    "actorBodyFlagId_IsFalling",
    "actorBodyFlagId_IsFlockLeader",
    "actorBodyFlagId_IsFlocking",
    "actorBodyFlagId_IsFlying",
    "actorBodyFlagId_IsFrightened",
    "actorBodyFlagId_IsFrozen",
    "actorBodyFlagId_IsGettingUp",
    "actorBodyFlagId_IsGrabbingLedge",
    "actorBodyFlagId_IsGruntbotExploder",
    "actorBodyFlagId_IsGruntbotNudger",
    "actorBodyFlagId_IsGuardingSetupPosition",
    "actorBodyFlagId_IsGunner",
    "actorBodyFlagId_IsHelpingOfficerInTrouble",
    "actorBodyFlagId_IsHoldingWeapon",
    "actorBodyFlagId_IsHoppingOnOrOffSeat",
    "actorBodyFlagId_IsHovering",
    "actorBodyFlagId_IsIdle",
    "actorBodyFlagId_IsInBuggy",
    "actorBodyFlagId_IsInContainer",
    "actorBodyFlagId_IsInDialog",
    "actorBodyFlagId_IsInKnockDown",
    "actorBodyFlagId_IsInLongGrass",
    "actorBodyFlagId_IsInVehicle",
    "actorBodyFlagId_IsInVehicleSeat",
    "actorBodyFlagId_IsJumping",
    "actorBodyFlagId_IsLyingOnTheFloor",
    "actorBodyFlagId_IsOnClimbPole",
    "actorBodyFlagId_IsOnTheFloor",
    "actorBodyFlagId_IsOnTightRope",
    "actorBodyFlagId_IsPassenger",
    "actorBodyFlagId_IsPickingUp",
    "actorBodyFlagId_IsPolice",
    "actorBodyFlagId_IsPoliceSergeant",
    "actorBodyFlagId_IsPushing",
    "actorBodyFlagId_IsReorienting",
    "actorBodyFlagId_IsRetreating",
    "actorBodyFlagId_IsRolling",
    "actorBodyFlagId_IsScared",
    "actorBodyFlagId_IsShooting",
    "actorBodyFlagId_IsSitting",
    "actorBodyFlagId_IsSleeping",
    "actorBodyFlagId_IsSliding",
    "actorBodyFlagId_IsStanding",
    "actorBodyFlagId_IsStandingOnCharacter",
    "actorBodyFlagId_IsStunned",
    "actorBodyFlagId_IsSucking",
    "actorBodyFlagId_IsSummoningVehicle",
    "actorBodyFlagId_IsSwimming",
    "actorBodyFlagId_IsSwimmingSurface",
    "actorBodyFlagId_IsTakingOff",
    "actorBodyFlagId_IsTeleportingToDestination",
    "actorBodyFlagId_IsThrowing",
    "actorBodyFlagId_IsTurning",
    "actorBodyFlagId_IsWaking",
    "actorBodyFlagId_IsWalking",
    "actorBodyFlagId_IsWaterBased",
    "actorBodyFlagId_LockTargetCylinder",
    "actorBodyFlagId_NoAttackUntilLanded",
    "actorBodyFlagId_PreventManualVehicleGetOut",
    "actorBodyFlagId_PushAgainstContactAvatars",
    "actorBodyFlagId_SavingBlueprint",
    "actorBodyFlagId_SupressAlert",
    "actorBodyFlagId_SupressAlertInOthers",
    "actorBodyFlagId_SupressAttackReactions",
    "actorBodyFlagId_SupressWater",
    "actorBodyFlagId_UnderSuckUpControl",
    "actorBodyFlagId_WrenchItActive",
};

const char* const kActorGoalFlagNameTable[kActorGoalFlagNames] = { // 0x82D9D9A8
    "actorGoalFlag_AttackDone",
    "actorGoalFlag_AttackPrepareDone",
    "actorGoalFlag_CantFindWeapon",
    "actorGoalFlag_DestinationReached",
    "actorGoalFlag_TeleportToDestinationFailed",
};

namespace
{
constexpr float kDegreesToRadians = 0.017453292f;
constexpr float kTwoPi = 6.2831855f;
constexpr float kInverseTwoPi = 0.15915494f;
constexpr float kQuarterPi = 0.78539819f; // flt_82DA32F4
constexpr int kMaxGoalSteps = 100;
constexpr uint32_t kGoalHeaderSize = 0x18; // a goal's bytes on the Xbox before its parameters
constexpr uint32_t kGoalRecordHeaderSize = 0x44;
constexpr int32_t kStateCount = 161;
constexpr int32_t kStateStandIdle = 120;
constexpr int32_t kStateTurning = 142; // an actor with an entry for it turns by its state

constexpr uint8_t kBodyIntoStand = 0x10;         // in ActorBodyFlags::flags8
constexpr uint8_t kBodyIntoStandCanBreak = 0x20; // likewise
constexpr uint8_t kBodyIntoStandTimed = 0x40;    // likewise
constexpr uint8_t kBodyDisableDamage = 0x8;      // in flags0
constexpr uint8_t kBodyFlockLeader = 0x20;       // in flags32
constexpr uint8_t kBodyFlocking = 0x40;          // likewise
constexpr uint8_t kBodyStanding = 0x40;          // in flags72

// 0x82108530: how many bytes a goal of each type takes on the Xbox, its header included.
constexpr uint16_t kGoalSizes[kActorGoalNames + 1] = {
    0x20,  0x2C, 0x24, 0x44, 0x4C,  0x24, 0x5C, 0x20, 0x60, 0x40, 0x20, 0x60, 0x24, 0x24, 0x20, 0x20,
    0x24,  0xB4, 0xC0, 0xC0, 0xAC,  0xAC, 0xE0, 0xB4, 0x28, 0x88, 0x7C, 0x54, 0x20, 0x2C, 0x2C, 0x38,
    0x70,  0x90, 0x80, 0x20, 0x2C,  0x3C, 0x30, 0x2C, 0x34, 0x38, 0x40, 0x2C, 0x2C, 0xB4, 0x20, 0xF0,
    0x100, 0xE0, 0x20, 0x2C, 0x20,  0x24, 0x2C, 0x20, 0x20, 0x20, 0x20, 0x20, 0x20, 0x5C, 0x5C, 0x4C,
    0x24,  0x1B4, 0xA8, 0xDC, 0x124, 0xA4, 0xA8, 0x20, 0x20, 0x34, 0x70, 0x40, 0x28, 0x28, 0x30, 0x24,
    0x24,  0x60, 0x20, 0x20, 0x20,  0x40, 0x80, 0x70, 0x78, 0x100, 0x6C, 0x20, 0x20,
};

struct WorldMessageCourseRemoved : WorldMessage // objMsgId_Actor_CourseRemoved
{
    WorldPath* path;
};

// A goal in an ActorGoals asset; the next is size bytes on, and one without a known name ends them.
struct ActorGoalRecord
{
    uint16_t size;
    uint8_t unk02[2];
    char name[0x40]; // 0x04, its actorMindGoalId_ name
};
static_assert(sizeof(ActorGoalRecord) == kGoalRecordHeaderSize);

float RandomUnit()
{
    g_randomSeed = g_randomSeed * 1664525u + 1013904223u;
    return std::bit_cast<float>((g_randomSeed & 0x7FFFFF) | 0x3F800000) - 1.0f;
}

const ActorMindClass* MindClass(const Object* mind)
{
    return reinterpret_cast<const ActorMindClass*>(mind->objectClass);
}

ActorGoal* FirstGoal(const ActorMind* mind)
{
    return reinterpret_cast<ActorGoal*>(mind->goals.next);
}

ActorGoal* NextGoal(const ActorGoal* goal)
{
    return reinterpret_cast<ActorGoal*>(goal->link.next);
}

// 1 plus the name's index, 0 when it isn't there.
int32_t GoalType(const ActorGoalRecord* record)
{
    return WorldChallenges_FindSortedName(kActorGoalNames, kActorGoalNameTable, record->name) + 1;
}

int32_t StateFromName(const char* name)
{
    return WorldChallenges_FindSortedName(kStateCount, kActorBodyStateNames + 1, name) + 1;
}

const char* GoalName(ActorGoal* goal, uint32_t offset)
{
    return &ActorGoal_Param<char>(goal, offset);
}

int32_t GoalInt(ActorGoal* goal, uint32_t offset)
{
    return ActorGoal_Param<int32_t>(goal, offset);
}

float GoalFloat(ActorGoal* goal, uint32_t offset)
{
    return ActorGoal_Param<float>(goal, offset);
}

// The body's byte and bit for the flag named.
uint8_t* BodyFlag(const ActorBody* body, const char* name, uint8_t* bit)
{
    const int32_t flag = WorldChallenges_FindSortedName(kActorBodyFlagNames, kActorBodyFlagNameTable, name) + 1;
    *bit = static_cast<uint8_t>(1 << (flag & 7));
    return &body->flags->flags0 + (flag >> 3);
}

bool HasBodyFlag(const ActorBody* body, const char* name)
{
    uint8_t bit;
    const uint8_t* const flags = BodyFlag(body, name, &bit);
    return (*flags & bit) != 0;
}

ActorGoal* NewGoal(int32_t type)
{
    auto* const goal =
        static_cast<ActorGoal*>(Mem_AllocZeroed(sizeof(ActorGoal) + kGoalSizes[type] - kGoalHeaderSize));
    goal->type = type;
    return goal;
}

void ReadGoal(ActorGoal* goal, const AssetId* asset, const ActorGoalRecord* record)
{
    goal->asset = *asset;
    std::memcpy(&ActorGoal_Param<uint8_t>(goal, kGoalHeaderSize), record + 1, record->size - kGoalRecordHeaderSize);
}

const ActorGoalRecord* NextRecord(const ActorGoalRecord* record)
{
    return reinterpret_cast<const ActorGoalRecord*>(reinterpret_cast<const uint8_t*>(record) + record->size);
}

void AppendLink(WorldLink* head, WorldLink* link)
{
    while (head->next)
        head = head->next;
    head->next = link;
    link->prev = head;
    link->next = nullptr;
}

void InsertLinkAfter(WorldLink* where, WorldLink* link)
{
    WorldLink* const after = where->next;
    where->next = link;
    link->prev = where;
    link->next = after;
    if (after)
        after->prev = link;
}

void SendMessageTo(Entity* entity, void* message)
{
    static_cast<WorldEntityObject*>(entity)->HandleMessage(message);
}

// Changes to the state named, when there is one by that name.
int32_t ChangeStateByName(ActorBody* body, const char* name)
{
    if (const int32_t state = StateFromName(name))
        actorBody_ChangeState(body, state);
    return kActorGoalDone;
}

// The one of the goal's three state names the body's wanted basis picks.
const char* WantedBasisStateName(ActorGoal* goal, const ActorBody* body)
{
    if (body->wantedBasis == 1)
        return GoalName(goal, 0x98);
    return GoalName(goal, body->wantedBasis == 3 || body->wantedBasis == 4 ? 0x58 : 0x18);
}

// Counts a goal's time limit down by the frame, 0 being none.
int32_t StepTimeLimit(float* limit, const Entity* entity)
{
    if (std::bit_cast<uint32_t>(*limit) == 0)
        return kActorGoalRunning;
    const float left = *limit - entity->frameTime;
    *limit = left > 0.0f ? left : 0.0f;
    return *limit != 0.0f ? kActorGoalRunning : kActorGoalFailed;
}

ActorSyncEntry* SyncEntry(WorldLink* link)
{
    return reinterpret_cast<ActorSyncEntry*>(link);
}

// Whether those before the entry in its list are ready; the last link back is the list's own.
bool SyncReadyBefore(const ActorSyncEntry* entry)
{
    for (WorldLink* link = entry->link.prev; link && link->prev; link = link->prev)
    {
        if (SyncEntry(link)->status != 1)
            return false;
    }
    return true;
}

bool SyncReadyAfter(const ActorSyncEntry* entry)
{
    for (WorldLink* link = entry->link.next; link; link = link->next)
    {
        if (SyncEntry(link)->status != 1)
            return false;
    }
    return true;
}

int32_t SyncCountReady(const ActorSyncEntry* entry)
{
    int32_t count = entry->status == 1 ? 1 : 0;
    for (WorldLink* link = entry->link.prev; link && link->prev; link = link->prev)
        count += SyncEntry(link)->status == 1 ? 1 : 0;
    for (WorldLink* link = entry->link.next; link; link = link->next)
        count += SyncEntry(link)->status == 1 ? 1 : 0;
    return count;
}

int32_t RunSetState(ActorGoal* goal, ActorBody* body, Entity* entity)
{
    const int32_t state = GoalInt(goal, 0xA0);
    if (!state)
        return kActorGoalDone;
    const bool stateDiffers = body->state != state;
    bool animDiffers = false;
    if (goal->animation)
    {
        const uint32_t playing =
            entity->animSlots ? static_cast<uint32_t>(entity->animSlots->slots[0]->animEntry) : 0u;
        animDiffers = playing != Caff_Address(goal->animation);
    }
    const uint32_t flags = ActorGoal_Param<uint32_t>(goal, 0x9C);
    if (GoalInt(goal, 0x98))
    {
        if (!actorBody_CanSafelyChangeState(entity, body, flags, stateDiffers || animDiffers))
            return kActorGoalRunning;
        body->awaitsSafeChange = 0;
    }
    if (!stateDiffers && !animDiffers && !(flags & 4))
        return kActorGoalDone;
    if (actorBody_ChangeState(body, state) && goal->animation)
        Entity_PlayAnimEntry(body->entity, goal->animation);
    return kActorGoalDone;
}

// Whether the entity is farther from its target than the two's radii and the goal's distance.
bool IsFarFromTarget(ActorGoal* goal, const TargetBox* target, const ActorBody* body, const Entity* entity)
{
    const float x = entity->position.x - target->shape.base.x;
    const float z = entity->position.z - target->shape.base.z;
    const Entity* const owner = body->entity;
    float radius = owner->modelScale * body->radius * owner->scaleZ;
    if (GoalInt(goal, 0x1C))
        radius += owner->scaleZ * body->reachPastRadius;
    radius += target->shape.radius + GoalFloat(goal, 0x18);
    return x * x + z * z > radius * radius;
}

// The mind's group, when it's in one.
void LeaveGroup(Entity* entity)
{
    WorldActorGroups* const groups = &entity->world->actorGroups;
    if (WorldActorGroup* const group = WorldActorGroups_FindGroupOf(groups, entity))
        WorldActorGroups_LeaveGroup(groups, entity, group);
}
} // namespace

// 0x8227DEA8. The Xbox gives its own 416 bytes.
void actorMind_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(ActorMind);
    sizes->paramsSize = sizeof(ActorMindParams);
}

// 0x8227DEC0
const ObjectClass* ActorMind_GetClass()
{
    static const ActorMindClass objectClass = {
        {actorMind_GetSize, actorMind_Init, actorMind_Destroy, actorMind_HandleMessage, nullptr},
        actorMind_Step,
        ObjectClass_DoNothing,
        actorMind_StepGoal,
        actorMind_StartGoal,
        actorMind_EndGoal};
    return &objectClass;
}

// 0x8227E120
int32_t actorMind_Init(Object* object, const ObjCreateParams* createParams)
{
    auto* const mind = static_cast<ActorMind*>(object);
    const auto* const params = static_cast<const ActorMindParams*>(createParams);
    mind->entity = reinterpret_cast<Entity*>(Caff_Pointer(params->entity));
    mind->lastGoalResult = 0;
    mind->unk64 = (params->unkA0 - params->unk9C) * RandomUnit() + params->unk9C;
    if (params->actionsAsset)
    {
        void* const actions = Asset_Get(&params->actionsAsset, 0);
        mind->actions = static_cast<const ActorMindAction*>(actions);
        if (actions)
            mind->actionCount = static_cast<int32_t>(Asset_GetSize(actions) / sizeof(ActorMindAction));
    }
    mind->groupId = -1;
    return 1;
}

// 0x8227E1E8
void actorMind_Destroy(Object* object)
{
    auto* const mind = static_cast<ActorMind*>(object);
    actorMind_ClearGoals(mind, nullptr);
    if (!mind->actions)
        return;
    Asset_Release(const_cast<ActorMindAction*>(mind->actions));
    mind->actions = nullptr;
    mind->actionCount = 0;
}

// 0x821C4430
void actorMind_HandleMessage(Object* object, void* message)
{
    auto* const mind = static_cast<ActorMind*>(object);
    switch (static_cast<const WorldMessage*>(message)->type)
    {
    case kObjMsgActorCourseRemoved:
        if (static_cast<const WorldMessageCourseRemoved*>(message)->path == mind->path)
            actorMind_SetPath(mind, nullptr);
        break;
    case kObjMsgSceneAvatarRemoved:
        if (mind->focusEntity == static_cast<const WorldMessageObject*>(message)->object)
            mind->focusEntity = nullptr;
        break;
    case kObjMsgSceneEnd:
        actorMind_SetTarget(mind, nullptr, 0);
        actorMind_SetPath(mind, nullptr);
        LeaveGroup(mind->entity);
        break;
    case kObjMsgSceneTargetRemoved:
    {
        const auto* const removed = static_cast<const WorldMessageTargetRemoved*>(message);
        const auto* const target = static_cast<const TargetBox*>(removed->target);
        if (mind->target == target)
        {
            actorMind_SetTarget(mind, nullptr, removed->wasHidden);
            if (removed->wasHidden && mind->focusEntity && mind->focusEntity == target->entity)
                mind->focusEntity = nullptr;
        }
        if (mind->secondTarget == target)
            mind->secondTarget = nullptr;
        break;
    }
    default:
        break;
    }
}

// 0x8222B5B8
void actorMind_Step(Object* object, ActorBody* body, Entity* entity, GameWorld* world, WorldPad* pad)
{
    auto* const mind = static_cast<ActorMind*>(object);
    body->awaitsSafeChange = 0;
    actorMind_RunGoals(mind, body, entity, pad, world, entity->frameTime);
    if (mind->leavesWorld)
        Entity_RemoveWithChildren(entity, 0);
}

// 0x8222B620
void actorMind_RunGoals(ActorMind* mind, ActorBody* body, Entity* entity, WorldPad* pad,
                            GameWorld* world, float time)
{
    const ActorMindClass* const objectClass = MindClass(mind);
    int steps = 0;
    ActorGoal* goal = FirstGoal(mind);
    while (goal)
    {
        if (++steps > kMaxGoalSteps)
            return;
        if (!goal->hasStarted)
        {
            const int32_t started = objectClass->startGoal(mind, goal, body, entity, world);
            ++goal->hasStarted;
            if (started == kActorGoalDoneForNow)
                return;
            if (started == kActorGoalClearAll)
            {
                actorMind_ClearGoals(mind, nullptr);
                return;
            }
            if (started == kActorGoalClearAsset)
            {
                const AssetId asset = goal->asset;
                actorMind_ClearGoals(mind, &asset);
                goal = FirstGoal(mind);
                continue;
            }
            if (started == kActorGoalFailed || started == kActorGoalRestart)
            {
                ActorGoal* const next = started == kActorGoalFailed ? NextGoal(goal) : FirstGoal(mind);
                actorMind_RemoveGoal(mind, goal);
                goal = next;
                continue;
            }
            if (started == kActorGoalKeepRestart)
            {
                goal = FirstGoal(mind);
                continue;
            }
        }

        const int32_t result = objectClass->stepGoal(mind, goal, body, entity, pad, world);
        if (result == kActorGoalClearAll)
        {
            mind->lastGoalResult = result;
            actorMind_ClearGoals(mind, nullptr);
            return;
        }
        if (result == kActorGoalClearAsset)
        {
            mind->lastGoalResult = result;
            const AssetId asset = goal->asset;
            actorMind_ClearGoals(mind, &asset);
            goal = FirstGoal(mind);
            continue;
        }
        goal->runTime += time;
        if (result == kActorGoalRunning)
            return;
        if (result == kActorGoalKeepRestart)
        {
            goal = FirstGoal(mind);
            continue;
        }
        mind->lastGoalResult = result;
        ActorGoal* const next = NextGoal(goal);
        actorMind_RemoveGoal(mind, goal);
        goal = result == kActorGoalRestart ? FirstGoal(mind) : next;
        if (result == kActorGoalDoneForNow)
            return;
    }
}

// 0x821E5D88
int32_t actorMind_StepGoal(Object* object, ActorGoal* goal, ActorBody* body, Entity* entity, WorldPad* pad,
                        GameWorld* world)
{
    auto* const mind = static_cast<ActorMind*>(object);
    switch (goal->type)
    {
    case kActorGoalBeginScript:
        if (const AssetId* const asset = actorMind_FindActionGoals(mind, GoalName(goal, 0x18)))
            actorMind_AppendGoalsFromAsset(mind, asset);
        return kActorGoalDoneForNow;
    case kActorGoalBeginScriptAid:
        if (GoalInt(goal, 0x1C))
            actorMind_PrependGoalsFromAsset(mind, &ActorGoal_Param<AssetId>(goal, 0x18));
        else
            actorMind_AppendGoalsFromAsset(mind, &ActorGoal_Param<AssetId>(goal, 0x18));
        return kActorGoalDoneForNow;
    case kActorGoalCalloutExec:
        Entity_RunCallouts(entity, AvatarCallout_FindId(GoalName(goal, 0x18)), nullptr);
        return kActorGoalDone;
    case kActorGoalClearGoals: // by chance
        return RandomUnit() > GoalFloat(goal, 0x18) ? kActorGoalDone : kActorGoalClearAll;
    case kActorGoalClearGoalsIfBodyFlag:
        return HasBodyFlag(body, GoalName(goal, 0x18)) == (GoalInt(goal, 0x58) != 0) ? kActorGoalClearAll
                                                                                    : kActorGoalDone;
    case kActorGoalClearGoalsIfExitStatus:
        if (mind->lastGoalResult != GoalInt(goal, 0x18))
            return kActorGoalDone;
        return GoalInt(goal, 0x1C) ? kActorGoalClearAsset : kActorGoalClearAll;
    case kActorGoalClearGoalsIfFarFromTarget:
        return !mind->target || IsFarFromTarget(goal, mind->target, body, entity) ? kActorGoalClearAll : kActorGoalDone;
    case kActorGoalDeleteFromScene:
        mind->leavesWorld = 1;
        return kActorGoalDone;
    case kActorGoalDisableDamage:
        if (GoalInt(goal, 0x18))
            body->flags->flags0 |= kBodyDisableDamage;
        else
            body->flags->flags0 &= static_cast<uint8_t>(~kBodyDisableDamage);
        return kActorGoalDone;
    case kActorGoalPopDestinationPosition:
        if (mind->destinationIndex > 0)
            --mind->destinationIndex;
        return kActorGoalDone;
    case kActorGoalScaleActor:
    {
        Entity_SetScale(entity, entity->scaleZ * GoalFloat(goal, 0x18), 0);
        WorldMessage message;
        WorldMessage_Init(&message, kObjMsgActorPushOut);
        SendMessageTo(entity, &message);
        return kActorGoalDone;
    }
    case kActorGoalSceneActorSyncRegister:
    {
        if (!entity->syncKey)
            return kActorGoalFailed;
        ActorSyncEntry* const entry = ActorSync_Register(&world->actorSyncLists, entity->syncKey, entity);
        if (entity->syncEntry)
            ActorSync_Unregister(entity->syncEntry);
        entity->syncEntry = entry;
        return entry ? kActorGoalDone : kActorGoalFailed;
    }
    case kActorGoalSceneActorSyncSetStatus:
        if (!entity->syncEntry)
            return kActorGoalFailed;
        entity->syncEntry->status = GoalInt(goal, 0x18);
        return kActorGoalDone;
    case kActorGoalSceneActorSyncWaitAllReady:
        if (!entity->syncEntry)
            return kActorGoalFailed;
        return SyncReadyBefore(entity->syncEntry) && SyncReadyAfter(entity->syncEntry) ? kActorGoalDone
                                                                                          : kActorGoalRunning;
    case kActorGoalSceneActorSyncWaitBeforeMeReady:
        if (!entity->syncEntry)
            return kActorGoalFailed;
        return SyncReadyBefore(entity->syncEntry) ? kActorGoalDone : kActorGoalRunning;
    case kActorGoalSceneActorSyncWaitNReady:
    {
        if (!entity->syncEntry)
            return kActorGoalFailed;
        // It's only compared as one is counted, so a goal for none waits for one.
        const int32_t ready = SyncCountReady(entity->syncEntry);
        return ready > 0 && ready >= GoalInt(goal, 0x18) ? kActorGoalDone : kActorGoalRunning;
    }
    case kActorGoalSetAttackState:
    {
        const int32_t state = StateFromName(GoalName(goal, 0x18));
        return state && actorBody_ChangeState(body, state) ? kActorGoalDone : kActorGoalFailed;
    }
    case kActorGoalSetBodyFlag:
    {
        uint8_t bit;
        uint8_t* const flags = BodyFlag(body, GoalName(goal, 0x18), &bit);
        *flags |= bit;
        return kActorGoalDone;
    }
    case kActorGoalSetGoalFlag:
    {
        WorldMessageGoalFlagSet message;
        WorldMessage_Init(&message, kObjMsgActorGoalFlagSet);
        message.goalFlag =
            WorldChallenges_FindSortedName(kActorGoalFlagNames, kActorGoalFlagNameTable, GoalName(goal, 0x18)) + 1;
        SendMessageTo(entity, &message);
        return message.clearsGoals ? kActorGoalClearAll : kActorGoalDone;
    }
    case kActorGoalSetNoAttackTimer:
    {
        const float least = GoalFloat(goal, 0x18);
        body->noAttackTime = (GoalFloat(goal, 0x1C) - least) * RandomUnit() + least;
        return kActorGoalDone;
    }
    case kActorGoalSetState:
        return RunSetState(goal, body, entity);
    case kActorGoalSetStateForWantedBasis:
        return ChangeStateByName(body, WantedBasisStateName(goal, body));
    case kActorGoalSetStateForWantedBasisIfFlag:
        if (GoalInt(goal, 0x118) != static_cast<int32_t>(HasBodyFlag(body, GoalName(goal, 0xD8))))
            return GoalInt(goal, 0x11C) ? kActorGoalRunning : kActorGoalDone;
        return ChangeStateByName(body, WantedBasisStateName(goal, body));
    case kActorGoalSetStateIfFlag:
        if (GoalInt(goal, 0x98) != static_cast<int32_t>(HasBodyFlag(body, GoalName(goal, 0x58))))
            return GoalInt(goal, 0x9C) ? kActorGoalRunning : kActorGoalDone;
        return ChangeStateByName(body, GoalName(goal, 0x18));
    case kActorGoalSetStateIfFlagRnd:
        if (GoalInt(goal, 0x98) != static_cast<int32_t>(HasBodyFlag(body, GoalName(goal, 0x58))))
            return GoalInt(goal, 0xA0) ? kActorGoalRunning : kActorGoalDone;
        if (RandomUnit() > GoalFloat(goal, 0x9C))
            return kActorGoalDone;
        return ChangeStateByName(body, GoalName(goal, 0x18));
    case kActorGoalSimulateButtonPress:
        PadState_OrButtons(pad, ActorGoal_Param<uint32_t>(goal, 0x18));
        return kActorGoalDone;
    case kActorGoalStandIdle:
        if (!body->states.states || !actorBody_FindState(&body->states, kStateStandIdle))
            return kActorGoalFailed;
        actorBody_ChangeState(body, kStateStandIdle);
        return kActorGoalDone;
    case kActorGoalTurnToFaceDestination:
    {
        const Vec4* const point = &mind->destinations[mind->destinationIndex];
        const float distance = GoalFloat(goal, 0x1C);
        if (distance > 0.0f)
        {
            const float x = entity->position.x - point->x;
            const float y = entity->position.y - point->y;
            const float z = entity->position.z - point->z;
            if (x * x + y * y + z * z >= distance * distance)
                return kActorGoalDone;
        }
        return actorMind_TurnToFacePoint(entity, pad, point, GoalFloat(goal, 0x18) * kDegreesToRadians);
    }
    case kActorGoalTurnToFaceInitialRot:
    {
        if (GoalInt(goal, 0x1C) && mind->lastGoalResult == kActorGoalFailed)
            return kActorGoalFailed;
        const Vec4 ahead = Vector3_MoveAlongYaw(Vec4{}, entity->placedAngles[1], 1.0f);
        const Vec4 point{entity->position.x + ahead.x, entity->position.y + ahead.y, entity->position.z + ahead.z,
                         entity->position.w + ahead.w};
        return actorMind_TurnToFacePoint(entity, pad, &point, GoalFloat(goal, 0x18) * kDegreesToRadians);
    }
    case kActorGoalTurnToFacePoint:
    {
        const Vec4 point{GoalFloat(goal, 0x18), GoalFloat(goal, 0x1C), GoalFloat(goal, 0x20), 0.0f};
        return actorMind_TurnToFacePoint(entity, pad, &point, GoalFloat(goal, 0x24) * kDegreesToRadians);
    }
    case kActorGoalTurnToFaceTarget:
        if (!mind->target)
            return kActorGoalDone;
        return actorMind_TurnToFacePoint(entity, pad, &mind->target->shape.base,
                                       GoalFloat(goal, 0x18) * kDegreesToRadians);
    case kActorGoalWait: // for good without a time
        if (GoalFloat(goal, 0x18) == 0.0f && GoalFloat(goal, 0x1C) == 0.0f)
            return kActorGoalRunning;
        return goal->runTime < GoalFloat(goal, 0x20) ? kActorGoalRunning : kActorGoalDone;
    case kActorGoalWaitForFlag:
        if (GoalInt(goal, 0x58) == static_cast<int32_t>(HasBodyFlag(body, GoalName(goal, 0x18))))
            return kActorGoalDone;
        return StepTimeLimit(&ActorGoal_Param<float>(goal, 0x5C), entity);
    case kActorGoalWaitForSafeStateChange:
        if (actorBody_CanSafelyChangeState(entity, body, ActorGoal_Param<uint32_t>(goal, 0x18), true))
        {
            body->awaitsSafeChange = 0;
            return kActorGoalDone;
        }
        return StepTimeLimit(&ActorGoal_Param<float>(goal, 0x1C), entity);
    case kActorGoalWaitUntilCanAttack:
        return ActorBody_CanAttack(body) ? kActorGoalDone : kActorGoalRunning;
    case kActorGoalWaitUntilInputEnabled:
        return body->noInputThisStep || body->noInputCount || body->noInputTime > 0.0f ? kActorGoalRunning : kActorGoalDone;
    default:
        return kActorGoalDone;
    }
}

// 0x822764D0
int32_t actorMind_StartGoal(Object*, ActorGoal* goal, ActorBody*, Entity* entity, GameWorld*)
{
    if (goal->type == kActorGoalSetState)
    {
        ActorGoal_Param<int32_t>(goal, 0xA0) = StateFromName(GoalName(goal, 0x18));
        const char* const animation = GoalName(goal, 0x58);
        if (*animation)
            goal->animation = Entity_PickAnim(entity, animation, nullptr);
        return kActorGoalDone;
    }
    if (goal->type == kActorGoalWait)
    {
        const float least = GoalFloat(goal, 0x18);
        ActorGoal_Param<float>(goal, 0x20) = (GoalFloat(goal, 0x1C) - least) * RandomUnit() + least;
        return kActorGoalDone;
    }
    return kActorGoalRunning;
}

// 0x8227E3A8
void actorMind_EndGoal(Object* object, ActorGoal* goal)
{
    auto* const mind = static_cast<ActorMind*>(object);
    Entity* const entity = mind->entity;
    switch (goal->type)
    {
    case kActorGoalDiveBombAtTarget:
    {
        Entity* const parent = Entity_GetParent(entity);
        Entity* const mover = parent ? parent : entity;
        mover->hasNewTarget = 0;
        mover->stopsActuator = 1;
        mover->holdsTarget = 0;
        break;
    }
    case kActorGoalDriveToPosition:
        if (mind->path)
        {
            WorldPath_Destroy(mind->path);
            actorMind_SetPath(mind, nullptr);
        }
        break;
    case kActorGoalDriveToDestination:
        if (mind->path)
        {
            WorldPath_Destroy(mind->path);
            actorMind_SetPath(mind, nullptr);
        }
        if (entity->navigation)
            Navigation_ReleaseWhenFree(entity->navigation);
        break;
    case kActorGoalEvadeVehicle:
    case kActorGoalWalkToCourse:
    case kActorGoalWalkToDestination:
    case kActorGoalWalkToPoint:
    case kActorGoalWalkToTarget:
        if (entity->navigation)
            Navigation_ReleaseWhenFree(entity->navigation);
        break;
    case kActorGoalFlyToPoint:
        actorMind_LeaveFlock(mind, &ActorGoal_Param<uint32_t>(goal, 0x30));
        break;
    case kActorGoalFlyToDestination:
    case kActorGoalFlyToTarget:
        actorMind_LeaveFlock(mind, &ActorGoal_Param<uint32_t>(goal, 0x18));
        break;
    case kActorGoalHoverAtDestination:
        if (entity->ride && entity->ride->specospyAction)
            reinterpret_cast<SpecospyActionBase*>(entity->ride->specospyAction)->strafe = 0.0f;
        break;
    case kActorGoalReverseBuggy:
        if (entity->buggy)
            entity->buggy->buggyParts.isReversing = 0;
        break;
    case kActorGoalWalkAroundCourse:
        entity->body->speedLimitScale = 1.0f;
        break;
    default:
        break;
    }
}

// 0x8227DFF8
void actorMind_RemoveGoal(ActorMind* mind, ActorGoal* goal)
{
    if (goal->hasStarted)
        MindClass(mind)->endGoal(mind, goal);
    UnlinkWorldLink(&goal->link);
    Mem_Free(goal);
}

// 0x8227E078. With an asset it stops at the first goal that's from another.
void actorMind_ClearGoals(ActorMind* mind, const AssetId* asset)
{
    ActorGoal* goal = FirstGoal(mind);
    while (goal && (!asset || Movie_SameAsset(asset, &goal->asset)))
    {
        ActorGoal* const next = NextGoal(goal);
        UnlinkWorldLink(&goal->link);
        actorMind_RemoveGoal(mind, goal);
        goal = next;
    }
    mind->destinationIndex = 0;
    mind->entity->body->awaitsSafeChange = 0;
}

// 0x8227E238
void actorMind_SetTarget(ActorMind* mind, TargetBox* target, int32_t wasHidden)
{
    if (mind->target)
    {
        --mind->target->targetedByCount;
        mind->target = nullptr;
        if (!target)
        {
            WorldMessageTargetLost message;
            WorldMessage_Init(&message, kObjMsgActorMindTargetLost);
            message.wasHidden = wasHidden;
            SendMessageTo(mind->entity, &message);
        }
    }
    mind->target = target;
    if (target)
        ++target->targetedByCount;
}

// 0x8225B318
ActorGoal* actorMind_AppendGoal(ActorMind* mind, int32_t type)
{
    ActorGoal* const goal = NewGoal(type);
    AppendLink(&mind->goals, &goal->link);
    return goal;
}

// 0x8227DF60
ActorGoal* actorMind_PrependGoal(ActorMind* mind, int32_t type)
{
    ActorGoal* const goal = NewGoal(type);
    InsertLinkAfter(&mind->goals, &goal->link);
    return goal;
}

// 0x8225B268
int32_t actorMind_AppendGoalsFromAsset(ActorMind* mind, const AssetId* asset)
{
    void* const data = Asset_Get(asset, 0);
    if (!data)
        return 0;
    const auto* record = static_cast<const ActorGoalRecord*>(data);
    while (const int32_t type = GoalType(record))
    {
        ReadGoal(actorMind_AppendGoal(mind, type), asset, record);
        record = NextRecord(record);
    }
    Asset_Release(data);
    return 1;
}

// 0x8227E720
int32_t actorMind_PrependGoalsFromAsset(ActorMind* mind, const AssetId* asset)
{
    void* const data = Asset_Get(asset, 0);
    if (!data)
        return 0;
    const auto* record = static_cast<const ActorGoalRecord*>(data);
    WorldLink* where = &mind->goals;
    while (const int32_t type = GoalType(record))
    {
        ActorGoal* const goal = NewGoal(type);
        InsertLinkAfter(where, &goal->link);
        ReadGoal(goal, asset, record);
        record = NextRecord(record);
        where = &goal->link;
    }
    Asset_Release(data);
    return 1;
}

// 0x821B2CA8
const AssetId* actorMind_FindActionGoals(const ActorMind* mind, const char* name)
{
    const char* const mark = std::strchr(name, '?');
    const ActorMindAction* const action =
        mark ? ActorMindAction_FindRandomVariant(mind->actionCount, mind->actions, name, mark)
             : ActorMindAction_Find(mind->actionCount, mind->actions, name);
    return action ? &action->goalsAsset : nullptr;
}

// 0x8227E840
const ActorMindAction* ActorMindAction_Find(int32_t count, const ActorMindAction* actions, const char* name)
{
    int32_t low = 0;
    int32_t high = count - 1;
    while (low <= high)
    {
        const int32_t middle = (low + high) >> 1;
        const int order = String_CompareNoCase(actions[middle].name, name);
        if (order == 0)
            return &actions[middle];
        if (order < 0)
            low = middle + 1;
        else
            high = middle - 1;
    }
    return nullptr;
}

// 0x8227E8C0
const ActorMindAction* ActorMindAction_FindRandomVariant(int32_t count, const ActorMindAction* actions, const char* name,
                                                   const char* mark)
{
    char buffer[2048];
    const size_t length = std::min(static_cast<size_t>(mark - name), sizeof(buffer) - 1);
    std::memcpy(buffer, name, length);
    char* const number = buffer + length;
    const size_t room = sizeof(buffer) - length;

    int32_t found = 0;
    for (;; ++found)
    {
        *number = 0;
        String_AppendInt(number, room, found + 1);
        if (!ActorMindAction_Find(count, actions, buffer))
            break;
    }
    if (!found)
        return nullptr;
    *number = 0;
    String_AppendInt(number, room, static_cast<int32_t>(RandomUnit() * static_cast<float>(found)) + 1);
    return ActorMindAction_Find(count, actions, buffer);
}

// 0x8227DC40
int32_t actorMind_TurnToFacePoint(Entity* entity, WorldPad* pad, const Vec4* point, float threshold)
{
    float yaw;
    Vector3_ToYaw(&yaw, Vec4{point->x - entity->position.x, point->y - entity->position.y, point->z - entity->position.z,
                             point->w - entity->position.w});
    const float delta = avatar_YawDeltaToPoint(entity, point);
    const ActorBody* const body = entity->body;
    PadSample& sample = pad->state.samples[pad->state.latestIndex];
    if (body->bodyMode == 4 && entity->entityKind == 2)
    {
        const float turn = Math_Remap(std::fabs(delta), 0.0f, kQuarterPi, 0.0f, 1.0f);
        sample.leftX = delta < 0.0f ? turn : -turn;
        sample.leftY = 0.0f;
    }
    else
    {
        constexpr float kPush = 0.075f; // flt_820FF51C
        const Vec4 direction = Vector3_MoveAlongYaw(Vec4{}, yaw, kPush);
        sample.leftX = direction.z;
        sample.leftY = direction.x;
        if ((body->flags->flags72 & kBodyStanding) &&
            (!body->states.states || !actorBody_FindState(&body->states, kStateTurning)))
        {
            const float angles[3] = {0.0f, yaw, 0.0f};
            Entity_SetWantedAngles(body->entity, angles);
        }
    }
    return std::fabs(delta) < threshold ? kActorGoalDone : kActorGoalRunning;
}

// 0x8227DDC8
bool actorBody_CanSafelyChangeState(const Entity* entity, ActorBody* body, uint32_t flags, bool forced)
{
    body->awaitsSafeChange = 1;
    if ((flags & 8) && !forced)
        return false;
    const ActorBodyFlags* const state = body->flags;
    if (state->flags72 & kBodyStanding)
        return true;
    if (!(state->flags8 & kBodyIntoStand))
        return false;
    if ((flags & 0x10) || (!(flags & 1) && (state->flags8 & kBodyIntoStandCanBreak)))
        return true;
    const Animation* const animation = entity->animSlots ? entity->animSlots->slots[0]->animation : nullptr;
    if (animation && AnimClip_GetWrapMode(&animation->clip))
        return false;
    return !(state->flags8 & kBodyIntoStandTimed) || (flags & 2);
}

// 0x8227E538
void actorMind_LeaveFlock(ActorMind* mind, const uint32_t* params)
{
    if (!params[5])
        return;
    Entity* const entity = mind->entity;
    entity->body->flags->flags32 &= static_cast<uint8_t>(~(kBodyFlocking | kBodyFlockLeader));
    InlineArray* const fliers = &entity->world->level->fliers;
    for (uint8_t* flier = fliers->data; flier < fliers->end; flier += fliers->elementSize)
    {
        if (*reinterpret_cast<Entity* const*>(flier) == entity)
        {
            InlineArray_Remove(fliers, flier);
            break;
        }
    }
    LeaveGroup(entity);
}

// 0x823976B0
void Navigation_ReleaseWhenFree(Navigation* navigation)
{
    WorldNavigation* const job = navigation->jobHolder->job;
    if (!job)
        return;
    if (!job->queriesDone)
    {
        navigation->releasesWhenFree = 1;
        return;
    }
    NavigationHolder* const holder = navigation->holder;
    if (holder)
    {
        Navigation_CancelQueries(navigation);
        if (holder->walk->path)
            NavigationHolder_DestroyPath(holder);
    }
    navigation->releasesWhenFree = 0;
    if (holder && holder->walk->secondAgent)
    {
        PathEngineAgent_Destroy(holder->walk->secondAgent);
        holder->walk->secondAgent = nullptr;
    }
}

// 0x82397620
void Navigation_CancelQueries(Navigation* navigation)
{
    if (!navigation->jobHolder)
        return;
    WorldNavigation* const job = navigation->jobHolder->job;
    if (navigation->stepQueryIndex >= 0)
        WorldNavigation_RemoveQuery(job, InlineArray_Begin<PathStepQuery>(job->stepQueries) + navigation->stepQueryIndex, 1);
    if (navigation->findQueryIndex >= 0)
        WorldNavigation_RemoveQuery(job, InlineArray_Begin<PathFindQuery>(job->findQueries) + navigation->findQueryIndex, 1);
}

// 0x8236EB78
void NavigationHolder_DestroyPath(NavigationHolder* holder)
{
    if (holder->walk->path)
    {
        PathEnginePath_Destroy(holder->walk->path);
        holder->walk->path = nullptr;
    }
    holder->walk->timeSinceStep = 0.0f;
}

// 0x825115D0
void WorldActorGroups_LeaveGroup(WorldActorGroups* groups, Entity* entity, WorldActorGroup* group)
{
    entity->mind->groupId = -1;
    Array* const members = group->members;
    for (uint8_t* it = members->begin; it < members->end; it += sizeof(WorldActorGroupMember))
    {
        if (reinterpret_cast<const WorldActorGroupMember*>(it)->entity == entity)
        {
            Array_RemoveElement(members, it);
            break;
        }
    }
    if (members->end == members->begin)
    {
        Mem_Free(members);
        group->members = nullptr;
        InlineArray_Remove(&groups->groups, group);
    }
    else if (group->leader == entity)
    {
        group->leader = reinterpret_cast<const WorldActorGroupMember*>(members->begin)->entity;
    }
}

// 0x82383E20
ActorSyncEntry* ActorSync_Register(WorldLink* head, int32_t key, Entity* entity)
{
    auto* list = reinterpret_cast<ActorSyncList*>(head->next);
    while (list && list->key != key)
        list = reinterpret_cast<ActorSyncList*>(list->link.next);
    if (!list)
    {
        list = static_cast<ActorSyncList*>(Mem_Alloc(sizeof(ActorSyncList)));
        if (!list)
            return nullptr;
        *list = ActorSyncList{};
        list->key = key;
    }
    auto* const entry = static_cast<ActorSyncEntry*>(Mem_Alloc(sizeof(ActorSyncEntry)));
    if (!entry)
    {
        Mem_Free(list); // even one already in use, as on the Xbox
        return nullptr;
    }
    *entry = ActorSyncEntry{};
    entry->entity = entity;
    if (!list->link.prev)
        InsertLinkAfter(head, &list->link);
    AppendLink(&list->entries, &entry->link);
    return entry;
}

// 0x82383F40
void ActorSync_Unregister(ActorSyncEntry* entry)
{
    WorldLink* head = &entry->link;
    while (head->prev)
        head = head->prev;
    auto* const list = reinterpret_cast<ActorSyncList*>(reinterpret_cast<uint8_t*>(head) -
                                                        offsetof(ActorSyncList, entries));
    UnlinkWorldLink(&entry->link);
    Mem_Free(entry);
    if (list->entries.next)
        return;
    UnlinkWorldLink(&list->link);
    Mem_Free(list);
}

// 0x822BA878
float avatar_YawDeltaToPoint(Entity* entity, const Vec4* point)
{
    float yaw;
    Vector3_ToYaw(&yaw, Vec4{point->x - entity->position.x, point->y - entity->position.y, point->z - entity->position.z,
                             point->w - entity->position.w});
    float angles[3];
    Entity_GetWorldAngles(entity, angles);
    const float turns = (yaw - angles[1]) * kInverseTwoPi;
    return (turns - std::nearbyint(turns)) * kTwoPi;
}

// 0x822276F0
void Entity_SetWantedAngles(Entity* entity, const float* angles)
{
    entity->wantedRotation = Quat_Normalize(Quat_FromEuler(angles));
}

// 0x822BA900
void Entity_SetScale(Entity* entity, float scale, int32_t later)
{
    if (entity->scaleX != scale || entity->scaleY != scale || entity->scaleZ != scale)
    {
        entity->scaleX = scale;
        entity->scaleY = scale;
        entity->scaleZ = scale;
        entity->hasTransform = 0;
        if (!later)
            Entity_UpdateTransform(entity);
    }
    LevelScript* const script = entity->world ? &entity->world->level->script : Level_CurrentScript();
    if (!script || !script->isRecording || script->isReplay)
        return;
    if (ScriptHandle* const handle = ScriptHandles_Find(&script->handles, entity, 0))
        LevelScript_SendScale(script, handle, false);
}
