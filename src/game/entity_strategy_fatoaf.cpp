#include "core/memory.h"
#include "game/actor_drone.h"
#include "game/audio.h"
#include "game/entity_math.h"
#include "game/entity_strategy_vehicle.h"
#include "game/level_script.h"
#include "game/level_shapes.h"
#include "game/script_conditions.h"
#include "game/vehicle_spawn.h"
#include "game/world_effects.h"

using namespace entity_strategy;

namespace
{
constexpr uint32_t kShapeScared = 0x400;
constexpr uint32_t kShapeAttack = 0x1000;
constexpr int32_t kChameleonKind = 16;
constexpr int32_t kHornKind = 21;
constexpr float kListTime = 0.5f; // how often it lists its targets again
float s_scaredSpeedShare = 0.0f;        // 0x82E295D4, nothing sets it

enum FatOafPhase : uint32_t
{
    kPhaseStart = 0, // waits to suck
    kPhaseSuck = 1,
    kPhaseEnd = 2,
};

struct FatOafStrategy : BanjoActorStrategy // 460 bytes on the Xbox
{
    alignas(16) uint8_t actionParams[kActionParamsSize]; // 0xA0
    float driveSpeed;                                    // 0x150, its NavigateCourse goal's 0x1C
    float blockStartDelay;                               // 0x154, the time until its blocks of kind 16 start again
    float chameleonSpeedShare;                                        // 0x158, the vehicle's chameleonSpeedShare, 0 leaves it alone
    float minWaitTime;                                   // 0x15C, how long it waits, from here
    float maxWaitTime;                                   // 0x160, to here
    float minSuckTime;                                   // 0x164, sucks, from here
    float maxSuckTime;                                   // 0x168, to here
    float minEndTime;                                    // 0x16C, and waits then
    float maxEndTime;                                    // 0x170
    float pullStrength;                                  // 0x174, the strength of the pull, 0 for none
    float pullLength;                                    // 0x178, its length
    uint32_t suckCue;                                    // 0x17C, the cue it plays, or 0
    StrategyWeapon weapon;                               // 0x180
    int32_t takesControls;                               // 0x1A4, set, it takes the vehicle's controls
    const LevelShape* currentShape;                      // 0x1A8, the shape it's in
    const LevelShape* previousShape;                     // 0x1AC, the last it left
    TargetBox* suckTarget;                               // 0x1B0, what it sucks at
    uint32_t phase;                                      // 0x1B4, its FatOafPhase
    float phaseTimeLeft;                                 // 0x1B8, the time left in it
    LevelPusher* pull;                                   // 0x1BC, the pull
    Array* targets;                                      // 0x1C0, its targets, or null
    float listDelay;                                     // 0x1C4, the time until it lists them again
    WindFunnelEffect* pullEffect;                        // 0x1C8, the effect along the pull
};

struct FatOafParams : BanjoActorStrategyParams
{
    AssetId actionParamsAsset; // 0x278
    float driveSpeed;          // 0x27C
    float blockStartDelay;     // 0x280
    float chameleonSpeedShare;              // 0x284
    float minWaitTime;         // 0x288
    float maxWaitTime;         // 0x28C
    float minSuckTime;         // 0x290
    float maxSuckTime;         // 0x294
    float minEndTime;          // 0x298
    float maxEndTime;          // 0x29C
    float pullStrength;        // 0x2A0
    float pullLength;          // 0x2A4
    uint32_t suckCue;          // 0x2A8
    float weaponTimes[6];      // 0x2AC, weapon's
    int32_t takesControls;     // 0x2C4
};
static_assert(sizeof(FatOafParams) == 0x2C8);

FatOafStrategy* Self(Object* object)
{
    return static_cast<FatOafStrategy*>(object);
}

// Has the pull and its effect follow the vehicle to the target.
void AimPull(FatOafStrategy* self, const Entity* vehicle, GameWorld* world)
{
    const Vec4 start = TransformPoint(vehicle->sphereCentre, vehicle->transform);
    const Vec4& target = self->suckTarget->shape.base;
    Vec4 from = start;
    from.y = std::min(start.y, target.y);
    const Vec4 delta = Sub(target, from);
    float angles[3];
    Vector3_ToPitchYaw(&angles[0], &angles[1], delta);
    angles[2] = 0.0f;
    self->pull->placementChanged = 1;
    self->pull->nextPosition = AddScaled(from, Vec3_Normalize(delta), vehicle->modelScale * vehicle->sphereRadius * vehicle->scaleZ);
    self->pull->nextRotation = Quat_Normalize(Quat_FromEuler(angles));
    const Vec4 direction = Vec3_Normalize(Sub(target, start));
    if (self->pullEffect)
    {
        self->pullEffect->center = start;
        self->pullEffect->axis = direction;
        return;
    }
    self->pullEffect = new WindFunnelEffect(world, &start, &direction, self->pullLength * 0.8f, 1.0f, 30.0f);
    if (self->pullEffect)
        self->pullEffect->blowsOut = 1;
}

void EndEffect(FatOafStrategy* self)
{
    if (self->pullEffect)
    {
        self->pullEffect->stopMode = 1;
        self->pullEffect = nullptr;
    }
}

void StepSuck(FatOafStrategy* self, ActorMind* mind, Entity* vehicle, GameWorld* world)
{
    const float step = vehicle->frameTime;
    switch (self->phase)
    {
    case kPhaseStart:
        if (!CountDown(&self->phaseTimeLeft, step))
            break;
        if (self->currentStrategy != kActorStrategyAttack)
        {
            self->phase = kPhaseEnd;
            self->phaseTimeLeft = RandomBetween(self->minEndTime, self->maxEndTime);
            break;
        }
        self->phase = kPhaseSuck;
        self->phaseTimeLeft = RandomBetween(self->minSuckTime, self->maxSuckTime);
        if (!vehicle->hornCount)
            break;
        Vehicle_SwitchPairedBlocks(vehicle, kHornKind, 1);
        self->pull->nextIsActive = 1;
        if (self->suckCue)
        {
            void* const handle = Audio_PlayCueHash(&self->suckCue, world->audioWorkspace, 1.0f);
            LevelScript_RecordCue(handle, &self->suckCue, nullptr, nullptr, world->audioWorkspace, false, nullptr, 1.0f);
        }
        break;
    case kPhaseSuck:
        if (self->pull->nextIsActive)
        {
            self->suckTarget = FindTarget(self, mind);
            if (self->suckTarget)
                AimPull(self, vehicle, world);
        }
        if (CountDown(&self->phaseTimeLeft, step))
        {
            self->phase = kPhaseEnd;
            self->phaseTimeLeft = RandomBetween(self->minEndTime, self->maxEndTime);
            Vehicle_SwitchPairedBlocks(vehicle, kHornKind, 0);
            self->pull->nextIsActive = 0;
            EndEffect(self);
        }
        break;
    case kPhaseEnd:
        if (!CountDown(&self->phaseTimeLeft, step))
            break;
        if (self->chameleonSpeedShare != 0.0f)
            vehicle->chameleonSpeedShare = std::clamp(self->chameleonSpeedShare, 0.0f, 1.0f);
        Vehicle_SwitchPairedBlocks(vehicle, kChameleonKind, 1);
        actorMind_ClearGoals(mind, nullptr);
        actorStrategy_SetState(self, kActorStrategyFar);
        break;
    default:
        break;
    }
}
} // namespace

// 0x8247DDE0
static void entityStrategyFatOaf_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(FatOafStrategy);
    sizes->paramsSize = sizeof(FatOafParams);
}

// 0x8247DE88
static int32_t entityStrategyFatOaf_Init(Object* object, const ObjCreateParams* objParams)
{
    FatOafStrategy* const self = Self(object);
    const auto* const params = static_cast<const FatOafParams*>(objParams);
    if (params->actionParamsAsset)
        LoadActionParams(&params->actionParamsAsset, self->actionParams, kBuggyActionParams);
    self->driveSpeed = params->driveSpeed;
    self->blockStartDelay = params->blockStartDelay;
    self->chameleonSpeedShare = params->chameleonSpeedShare;
    self->minWaitTime = params->minWaitTime;
    self->maxWaitTime = params->maxWaitTime;
    self->minSuckTime = params->minSuckTime;
    self->maxSuckTime = params->maxSuckTime;
    self->minEndTime = params->minEndTime;
    self->maxEndTime = params->maxEndTime;
    self->pullStrength = params->pullStrength;
    self->pullLength = params->pullLength;
    self->suckCue = params->suckCue;
    StrategyWeapon_Init(&self->weapon, params->weaponTimes);
    self->takesControls = params->takesControls;
    self->listDelay = kListTime;
    return 1;
}

// 0x8247DF60
static void entityStrategyFatOaf_Destroy(Object* object)
{
    FatOafStrategy* const self = Self(object);
    actorMind_SetPath(Mind(self), nullptr);
    if (self->targets)
        Mem_Free(self->targets);
    EndEffect(self);
}

// 0x8247DFC8
static void entityStrategyFatOaf_Step(Object* object, ActorMind* mind, ActorBody* body, Entity* entity,
                                       GameWorld* world)
{
    FatOafStrategy* const self = Self(object);
    Entity* const vehicle = entity->ride;
    banjoactorStrategy_Step(object, mind, body, entity, world);
    switch (self->currentStrategy)
    {
    case kActorStrategyExploreDrive:
        if (vehicle)
            vehicle->vehicleState &= ~kVehicleHandbrakeOn;
        if (!HasGoals(mind))
            actorStrategy_SetState(self, kActorStrategyWait);
        break;
    case kActorStrategyFar:
        if (vehicle)
            actorStrategy_SetState(self, mind->path ? kActorStrategyNavigateCourse : kActorStrategyExploreDrive);
        break;
    case kActorStrategyNavigateCourse:
    {
        if (!HasGoals(Mind(self)))
            actorStrategy_SetState(self, self->startStrategy);
        if (!vehicle)
            break;
        if (CountDown(&self->blockStartDelay, vehicle->frameTime))
            Vehicle_SwitchPairedBlocks(vehicle, kChameleonKind, 1);
        if (self->currentShape)
        {
            if (!LevelShape_ContainsPoint(&entity->position, self->currentShape))
            {
                self->previousShape = self->currentShape;
                self->currentShape = nullptr;
            }
            break;
        }
        const LevelShape* const shape =
            LevelShapes_FindByFlagsContainingPoint(&entity->world->levelShapes, &entity->position, kShapeQueryFlags, 0);
        if (!shape || shape == self->previousShape)
            break;
        self->currentShape = shape;
        if (shape->flags & kShapeScared)
            actorStrategy_SetState(self, kActorStrategyScared);
        else if (shape->flags & kShapeAttack)
            actorStrategy_SetState(self, kActorStrategyAttack);
        break;
    }
    case kActorStrategyWait:
        if (!vehicle)
            break;
        FireAtTargets(self, &self->weapon, &self->targets, &self->listDelay, kListTime, entity->frameTime);
        vehicle->vehicleState |= kVehicleHandbrakeOn;
        if (!HasGoals(mind))
        {
            vehicle->vehicleState &= ~kVehicleHandbrakeOn;
            actorStrategy_SetState(self, kActorStrategyFar);
        }
        break;
    case kActorStrategyAttack:
    case kActorStrategyScared:
        if (vehicle)
            StepSuck(self, mind, vehicle, world);
        break;
    default:
        break;
    }
}

// 0x82492188
void entityStrategyFatOaf_LateStep(Object*, ActorMind*, ActorBody*, Entity* entity, GameWorld*)
{
    if (entity->ride)
        Vehicle_UpdateStrategyGrip(entity->ride);
}

// 0x8247EB90
static void entityStrategyFatOaf_HandleMessage(Object* object, void* message)
{
    FatOafStrategy* const self = Self(object);
    Entity* const entity = self->entity;
    Entity* const vehicle = entity->ride;
    banjoactorStrategy_HandleMessage(object, message);
    switch (static_cast<const WorldMessage*>(message)->type)
    {
    case kObjMsgSceneBegin:
        actorStrategy_JoinElementPath(self);
        EnsureTargetBox(entity);
        if (self->pullStrength != 0.0f)
            self->pull = LevelPusher_Create(entity->world->level, 0, self->pullStrength, self->pullLength, 5.0f, 30.0f,
                                                Entity_GetParent(entity), nullptr, Vec4{},
                                                Vec4{0.0f, 0.0f, 0.0f, 1.0f}, 0, 0, 0);
        if (!vehicle)
            break;
        Vehicle_SetUpForStrategy(vehicle, 1);
        vehicle->keepsChameleonCharge = 1;
        if (self->chameleonSpeedShare != 0.0f)
            vehicle->chameleonSpeedShare = std::clamp(self->chameleonSpeedShare, 0.0f, 1.0f);
        if (self->takesControls)
            entity_strategy_TakeControls(vehicle, self->actionParams);
        break;
    case kObjMsgSceneEnd:
        if (self->pull)
        {
            self->pull->isReleased = 1;
            self->pull = nullptr;
        }
        break;
    case kObjMsgSceneRigidBodyRemoved:
    {
        void* const removed = static_cast<const WorldMessageRigidBody*>(message)->body;
        if (self->pull && self->pull->phantom && removed)
            LevelPusherPhantom_RemoveEntity(self->pull->phantom, removed);
        break;
    }
    case kObjMsgSceneTargetRemoved:
        if (self->targets)
            RemoveTarget(self->targets, static_cast<const WorldMessageTargetRemoved*>(message)->target);
        break;
    case kMsgBanjoActorVehicleImpact:
        if (self->currentStrategy == kActorStrategyWait &&
            static_cast<const WorldMessageVehicleImpact*>(message)->vehicle == vehicle)
        {
            vehicle->vehicleState &= ~kVehicleHandbrakeOn;
            actorStrategy_SetState(self, kActorStrategyFar);
        }
        break;
    case kMsgBanjoChallengeFullyInitialised:
        actorStrategy_JoinElementPath(self);
        break;
    case kObjMsgBanjoSceneVehicleBreakUp:
        if (vehicle == static_cast<const WorldMessageObject*>(message)->object)
            Vehicle_SetUpForStrategy(vehicle, 1);
        break;
    default:
        break;
    }
}

// 0x8247EE10
static void entityStrategyFatOaf_OnEnter(Object* object, int32_t state, int32_t old)
{
    FatOafStrategy* const self = Self(object);
    const Entity* const entity = self->entity;
    ActorMind* const mind = entity->mind;
    Entity* const vehicle = entity->ride;
    switch (state)
    {
    case kActorStrategyAttack:
    case kActorStrategyScared:
    {
        ActorGoal* const goal = actorMind_PrependGoal(mind, kActorGoalHoverAtDestination);
        ActorGoal_Param<float>(goal, 0x18) = 0.0f;
        // The Xbox leaves the point unset for a shape of any other type.
        const Vec4 point = self->currentShape->type <= kLevelShapePolygon ? self->currentShape->center : Vec4{};
        mind->destinations[mind->destinationIndex] = point;
        mind->unk180[mind->destinationIndex] = 0.0f;
        self->phase = kPhaseStart;
        self->phaseTimeLeft = RandomBetween(self->minWaitTime, self->maxWaitTime);
        if (!vehicle)
            break;
        if (state == kActorStrategyAttack)
            Vehicle_SwitchPairedBlocks(vehicle, kChameleonKind, 0);
        else
            vehicle->chameleonSpeedShare = std::clamp(s_scaredSpeedShare, 0.0f, 1.0f);
        break;
    }
    case kActorStrategyExitExclusionRegion:
        ++self->busyCount;
        break;
    case kActorStrategyExploreDrive:
    {
        ActorGoal* goal = actorMind_AppendGoal(mind, kActorGoalPickDestinationFromMarkers);
        ActorGoal_Param<float>(goal, 0x18) = 50.0f;
        ActorGoal_Param<float>(goal, 0x1C) = 5000.0f;
        ActorGoal_Param<float>(goal, 0x20) = 0.0f;
        ActorGoal_Param<int32_t>(goal, 0x24) = 1;
        goal = actorMind_AppendGoal(mind, kActorGoalClearGoalsIfExitStatus);
        ActorGoal_Param<int32_t>(goal, 0x18) = kActorGoalFailed;
        goal = actorMind_AppendGoal(mind, kActorGoalDriveToDestination);
        ActorGoal_Param<float>(goal, 0x18) = 5.0f;
        ActorGoal_Param<float>(goal, 0x20) = self->driveSpeed;
        if (vehicle)
            Vehicle_SwitchPairedBlocks(vehicle, kChameleonKind, 1);
        break;
    }
    case kActorStrategyNavigateCourse:
    {
        ActorGoal* const goal = actorMind_AppendGoal(mind, kActorGoalNavigateCourse);
        ActorGoal_Param<float>(goal, 0x1C) = self->driveSpeed;
        ActorGoal_Param<float>(goal, 0x20) = 0.0f;
        break;
    }
    case kActorStrategyWait:
    {
        ActorGoal* const goal = actorMind_AppendGoal(mind, kActorGoalWait);
        ActorGoal_Param<float>(goal, 0x18) = self->minWaitTime;
        ActorGoal_Param<float>(goal, 0x1C) = self->maxWaitTime;
        if (vehicle)
            Vehicle_SwitchPairedBlocks(vehicle, kChameleonKind, 0);
        break;
    }
    default:
        actorStrategy_OnEnter(object, state, old);
        break;
    }
}

// 0x8247DDF8
const ObjectClass* EntityStrategyFatOaf_GetClass()
{
    static const ActorStrategyClass objectClass = {
        {entityStrategyFatOaf_GetSize, entityStrategyFatOaf_Init, entityStrategyFatOaf_Destroy,
         entityStrategyFatOaf_HandleMessage, nullptr},
        entityStrategyFatOaf_Step,
        entityStrategyFatOaf_LateStep,
        entityStrategyFatOaf_OnEnter,
        entityStrategyBroomstick_OnLeave};
    return &objectClass;
}
