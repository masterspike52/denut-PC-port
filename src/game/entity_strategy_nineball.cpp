#include "core/frame_timer.h"
#include "core/inline_array.h"
#include "game/actor_drone.h"
#include "game/avatar_effects.h"
#include "game/entity_math.h"
#include "game/entity_strategy_vehicle.h"
#include "game/script_conditions.h"
#include "game/vehicle_block.h"
#include "game/world_query.h"

using namespace entity_strategy;

namespace
{
constexpr int32_t kJetEngineKind = 8;
constexpr uint32_t kBlockPaired = 0x10000;     // in VehicleBlockEntry::flags
constexpr uint32_t kVehicleWheelsOnGround = 8; // in a vehicle's vehicleState
constexpr uint32_t kTargetKinds = 0x10;        // the box kinds it goes for
constexpr int32_t kTargetType = 197;           // the object type
constexpr uint32_t kFloorMask = 4;
constexpr float kSteepest = 0.45f;          // the pitch it aims for
constexpr float kReach = 10000000.0f;       // flt_82109D14
constexpr float kSettle = 5.0f;             // the time and the room it leaves

struct NineBallStrategy : BanjoActorStrategy // 544 bytes on the Xbox
{
    alignas(16) uint8_t actionParams[kActionParamsSize]; // 0xA0
    // By challengeIndex below middleSpeedChallenge, below lastSpeedChallenge or past it.
    float farExtraSpeed[3];       // 0x150, how much faster than its target it goes past farDistance
    float nearExtraSpeed[3];      // 0x15C, and past turnRange
    float farDistance[3];         // 0x168, a distance
    int32_t middleSpeedChallenge; // 0x174
    int32_t lastSpeedChallenge;   // 0x178
    float turnRange;              // 0x17C, nearer than this it turns to its target
    int32_t isTarget;             // 0x180, set, it's a target itself
    float leavePathDelay;         // 0x184, the time until it may leave its path again
    uint8_t unk188[4];
    Array* targets;        // 0x18C, its target, as a StrategyTarget
    StrategyWeapon weapon; // 0x190
    uint8_t unk1B4[0xC];
    Vec4 leavePoint;           // 0x1C0, where it headed as it left its path
    float smoothedSpeed;       // 0x1D0, its speed, smoothed
    float jetTimeLeft;         // 0x1D4, how long its blocks of kind 8 still run
    float jetDelay;            // 0x1D8, and how long they may not
    float flyHeight;           // 0x1DC, the height it flies at
    float flySpeed;            // 0x1E0, how fast
    int32_t challengeIndex;    // 0x1E4, 1 plus how far the level's gameRef is from its top bit, 10 at the most
    float floorHeight;         // 0x1E8, the floor below its vehicle
    float ceilingHeight;       // 0x1EC, the ceiling above it
    float sideOffset;          // 0x1F0, 90 or -90, how far beside a high target it stays along z
    float wantedAngles[3];     // 0x1F4, the angles it wants
    float previousAngles[3];   // 0x200, its vehicle's, last step
    int32_t hasPreviousAngles; // 0x20C, set once previousAngles is
    int32_t anglesFromAxes;    // 0x210, set, its angles come from the vehicle's axes
};

struct NineBallParams : BanjoActorStrategyParams
{
    AssetId actionParamsAsset;    // 0x278
    float weaponTimes[6];         // 0x27C, weapon's
    float speedRows[3][3];        // 0x294, rows of a farExtraSpeed, nearExtraSpeed and farDistance
    int32_t middleSpeedChallenge; // 0x2B8
    int32_t lastSpeedChallenge;   // 0x2BC
    float turnRange;              // 0x2C0
    int32_t isTarget;             // 0x2C4
};
static_assert(sizeof(NineBallParams) == 0x2C8);

NineBallStrategy* Self(Object* object)
{
    return static_cast<NineBallStrategy*>(object);
}

// Whether the vehicle's first block of kind 8 that pairs says it's on.
int32_t Block8On(const Entity* vehicle)
{
    for (VehicleBlockEntry* it = vehicle->blocks; it < vehicle->blocksEnd; ++it)
    {
        if (!(it->flags & kBlockPaired) || it->block->kind != kJetEngineKind)
            continue;
        int32_t pair[2] = {0, 0};
        reinterpret_cast<VehicleBlockClass*>(it->block)->FillNetPair(const_cast<Entity*>(vehicle), pair);
        return pair[0];
    }
    return 0;
}

void StepTime(float* time, float step)
{
    if (*time != 0.0f)
        *time = std::max(*time - step, 0.0f);
}
} // namespace

// 0x8248A890
static void entityStrategyNineBall_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(NineBallStrategy);
    sizes->paramsSize = sizeof(NineBallParams);
}

// 0x8248A938
static int32_t entityStrategyNineBall_Init(Object* object, const ObjCreateParams* objParams)
{
    NineBallStrategy* const self = Self(object);
    const auto* const params = static_cast<const NineBallParams*>(objParams);
    LoadActionParams(&params->actionParamsAsset, self->actionParams, kBuggyActionParams);
    self->isTarget = params->isTarget;
    for (int i = 0; i < 3; ++i)
    {
        self->farExtraSpeed[i] = params->speedRows[i][0];
        self->nearExtraSpeed[i] = params->speedRows[i][1];
        self->farDistance[i] = params->speedRows[i][2];
    }
    self->middleSpeedChallenge = params->middleSpeedChallenge;
    self->lastSpeedChallenge = params->lastSpeedChallenge;
    self->turnRange = params->turnRange;
    StrategyWeapon_Init(&self->weapon, params->weaponTimes);
    self->targets = Array_Create(sizeof(StrategyTarget), 1);
    self->sideOffset = -90.0f;
    return 1;
}

// 0x8248AA18
static void entityStrategyNineBall_Destroy(Object* object)
{
    Mem_Free(Self(object)->targets);
}

float entity_strategy::TurnVehicle(Entity* vehicle, const VehicleTurn& turn, float lead)
{
    float angles[3];
    Entity_GetWorldAngles(vehicle, angles);
    Vec4 up;
    Entity_GetUpAxis(vehicle, &up);
    Vec4 right;
    Entity_GetSideAxis(vehicle, &right);
    const bool useAxes = up.y < 0.8f;
    *turn.useAxes = useAxes;
    if (useAxes)
    {
        if (up.x != 0.0f || up.z != 0.0f)
            angles[1] = Math_Atan2(up.x, up.z);
        angles[0] = Math_Acos(up.y);
        angles[2] = Math_Asin(right.y);
    }
    float ahead[3] = {};
    if (*turn.lastSet)
    {
        EulerAngles_Difference(ahead, angles, turn.last);
        const float scale = lead / vehicle->frameTime;
        for (float& rate : ahead)
            rate *= scale;
    }
    *turn.lastSet = 1;
    for (int i = 0; i < 3; ++i)
    {
        ahead[i] += angles[i];
        turn.last[i] = angles[i];
    }
    float left[3];
    EulerAngles_Difference(left, turn.wanted, ahead);
    const float pitch = ClampUnit(left[0]);
    const float yaw = ClampUnit(left[1]);
    const float roll = ClampUnit(left[2]);
    turn.wanted[2] = std::clamp(yaw * -1.3f, -1.2f, 1.2f);
    SpecospyActionBase* const action = Action(vehicle);
    action->worldYaw = yaw;
    action->pitch = pitch;
    action->yaw = useAxes ? roll : 0.0f;
    action->roll = useAxes ? 0.0f : roll;
    return roll;
}

// 0x8248B488. Turns the vehicle to the angles in wantedAngles.
static void entityStrategyNineBall_TurnToWantedAngles(const ActorMind*, NineBallStrategy* self)
{
    if (Entity* const vehicle = self->entity->ride)
        TurnVehicle(vehicle, {self->wantedAngles, self->previousAngles, &self->hasPreviousAngles, &self->anglesFromAxes}, 0.2f);
}

// Has it fly after its target.
static void StepAttack(NineBallStrategy* self, ActorMind* mind, Entity* entity, Entity* vehicle)
{
    constexpr float kHigh = 100.0f;
    constexpr float kFar = 250.0f;
    constexpr float kLevel = 50.0f;
    const float step = entity->frameTime;
    const Vec4 position = self->entity->position;
    const int32_t on = Block8On(vehicle);
    const bool wheelsOffGround = !(vehicle->vehicleState & kVehicleWheelsOnGround);
    const TargetBox* const target = mind->target;
    if (!target)
    {
        actorStrategy_SetState(self, kActorStrategyFar);
        return;
    }

    Vec4 aim = BoxMiddle(target);
    const float distance = Distance(aim, position);
    Vec4 look = aim;
    look.y -= 2.0f;
    int32_t high = 0;
    if (self->challengeIndex == 5 || self->challengeIndex == 8 || aim.y >= 25.0f)
    {
        self->jetTimeLeft = kSettle;
        self->jetDelay = 0.0f;
        high = 1;
    }
    if (aim.y > kHigh && (distance > kFar || position.y < aim.y - kSettle))
    {
        if (std::fabs(position.z - aim.z) < kLevel)
            aim.x = std::clamp(aim.x, position.x - 40.0f, position.x + 40.0f);
        if (std::fabs(position.z) > 10.0f)
            self->sideOffset = position.z >= 0.0f ? 90.0f : -90.0f;
        aim.z += self->sideOffset;
        if (position.y < kHigh && std::fabs(position.z) < kLevel)
            aim.y = position.y;
    }
    if (entity->velocity.y > 0.0f)
        aim.y = std::min(aim.y, position.y + 20.0f);

    if (!HasGoals(Mind(self)))
    {
        ActorGoal* const goal = actorMind_AppendGoal(Mind(self), kActorGoalDriveToDestination);
        ActorGoal_Param<int32_t>(goal, 0x1C) = high;
        ActorGoal_Param<float>(goal, 0x18) = 0.0f;
        ActorGoal_Param<float>(goal, 0x20) = 150.0f;
    }
    StepTime(&self->leavePathDelay, step);
    if (Distance(aim, self->leavePoint) > 0.25f && self->leavePathDelay == 0.0f)
    {
        self->leavePathDelay = 1.0f;
        self->leavePoint = aim;
        actorMind_SetPath(mind, nullptr);
    }

    self->smoothedSpeed += (std::sqrt(Dot3(entity->velocity, entity->velocity)) - self->smoothedSpeed) *
                           Frame_ShareOver(0.05f, entity->frameTime);
    if (self->smoothedSpeed < 0.3f || distance < 80.0f)
        self->jetTimeLeft = kSettle;
    StepTime(&self->jetTimeLeft, step);
    StepTime(&self->jetDelay, step);
    const int32_t wanted = self->jetTimeLeft != 0.0f && self->jetDelay == 0.0f;
    if (wheelsOffGround && !wanted)
    {
        self->jetDelay = kSettle;
        self->smoothedSpeed = 30.0f;
    }
    if (wanted != on)
    {
        if (wanted)
        {
            Vehicle_TapBlocks(vehicle, kJetEngineKind);
            Vehicle_SetControllersOff(vehicle, 1);
            vehicle->wantsSpecospyAction = 1;
            Vehicle_SetSpecospyParams(vehicle, self->actionParams);
            actorMind_ClearGoals(mind, nullptr);
        }
        else if (!wheelsOffGround)
        {
            Vehicle_TapBlocks(vehicle, kJetEngineKind);
            actorMind_ClearGoals(mind, nullptr);
            Vehicle_SetControllersOff(vehicle, 0);
            vehicle->wantsSpecospyAction = 0;
        }
    }

    self->flyHeight = self->floorHeight;
    if (wanted)
    {
        const float lowest =
            vehicle->modelScale * vehicle->capsuleHeight * vehicle->scaleZ * 0.5f + self->floorHeight + kSettle;
        aim.y = std::min(std::max(aim.y, lowest), self->ceilingHeight - kSettle);
        self->flyHeight = aim.y;
    }
    if (WorldPathFollower* const block = mind->pathFollower)
    {
        block->aimsByDistance = 1;
        block->aimHeight = self->flyHeight;
    }

    const Vec4& targetVelocity = target->entity->velocity;
    const float targetSpeed = std::sqrt(Dot3(targetVelocity, targetVelocity));
    int32_t row = 2;
    if (self->challengeIndex < self->lastSpeedChallenge)
        row = self->challengeIndex >= self->middleSpeedChallenge;
    self->flySpeed = 0.001f;
    if (distance > self->farDistance[row])
    {
        self->flySpeed = self->farExtraSpeed[row] + targetSpeed;
    }
    else if (distance > self->turnRange)
    {
        self->flySpeed = self->nearExtraSpeed[row] + targetSpeed;
    }
    else if (Action(vehicle))
    {
        float pitch;
        Vector3_ToPitchYaw(&pitch, &self->wantedAngles[1], Sub(look, position));
        self->wantedAngles[0] = std::clamp(pitch, -kSteepest, kSteepest);
        entityStrategyNineBall_TurnToWantedAngles(mind, self);
    }
    mind->driveSpeed = self->flySpeed;
    mind->destinations[mind->destinationIndex] = aim;
    mind->unk180[mind->destinationIndex] = 0.0f;
    SetOnlyTarget(&self->targets, mind->target);
    StrategyWeapon_FireAtTargets(self, &self->weapon, self->targets);
}

// 0x8248AA30
static void entityStrategyNineBall_Step(Object* object, ActorMind* mind, ActorBody* body, Entity* entity,
                                         GameWorld* world)
{
    NineBallStrategy* const self = Self(object);
    Entity* const vehicle = entity->ride;
    banjoactorStrategy_Step(object, mind, body, entity, world);
    float angles[3];
    Entity_GetWorldAngles(vehicle, angles);
    Entity_RecordPastPosition(entity, vehicle->position, angles);
    vehicle->hasUnlimitedFuel = 1;
    vehicle->hasUnlimitedAmmo = 1;
    if (self->currentStrategy == kActorStrategyAttackFromVehicle)
    {
        StepAttack(self, mind, entity, vehicle);
    }
    else if (self->currentStrategy == kActorStrategyFar)
    {
        if (!mind->target)
        {
            float distance = 0.0f;
            TargetBox* const found = TargetSearch_FindNearest(&entity->world->targets, entity, kReach, &distance,
                                                               kTargetKinds, 0, 0, -1, kTargetType);
            if (!found)
                return;
            actorMind_SetTarget(mind, found, 0);
        }
        actorStrategy_SetState(self, kActorStrategyAttackFromVehicle);
    }
}

// 0x8248B1F0. Looks for the floor 50 below and the ceiling 10 above.
static void entityStrategyNineBall_LateStep(Object* object, ActorMind*, ActorBody*, Entity* entity,
                                         GameWorld* world)
{
    NineBallStrategy* const self = Self(object);
    Entity* const vehicle = entity->ride;
    if (!vehicle)
        return;
    Vehicle_UpdateStrategyGrip(vehicle);
    WorldQuery* const query = WorldQueries_ClaimQuery(world->queries);
    *static_cast<Entity**>(InlineArray_Push(&query->ignored)) = entity;
    *static_cast<Entity**>(InlineArray_Push(&query->ignored)) = vehicle;
    const Vec4 from = entity->position;
    Vec4 to = from;
    to.y -= 50.0f;
    self->floorHeight = WorldQuery_CastRay(query, &from, &to, kFloorMask, 1, 0) ? to.y : -1000000.0f;
    to = from;
    to.y += 10.0f;
    const int32_t above = WorldQuery_CastRay(query, &from, &to, kFloorMask, 0, 0);
    query->ignored.count = 0;
    query->ignored.end = query->ignored.data;
    query->world->objectGrid.slotsInUse[query->slot] = 0;
    self->ceilingHeight = above ? to.y : kReach;
}

// 0x8248B340
static void entityStrategyNineBall_HandleMessage(Object* object, void* message)
{
    NineBallStrategy* const self = Self(object);
    Entity* const vehicle = self->entity->ride;
    banjoactorStrategy_HandleMessage(object, message);
    const int32_t type = static_cast<const WorldMessage*>(message)->type;
    if (type == kObjMsgSceneBegin)
    {
        if (self->isTarget)
            EnsureTargetBox(self->entity);
        if (vehicle)
            Vehicle_SetUpForStrategy(vehicle, 0);
    }
    else if (type == kObjMsgBanjoSceneVehicleBreakUp &&
             vehicle == static_cast<const WorldMessageObject*>(message)->object)
    {
        Vehicle_SetUpForStrategy(vehicle, 0);
    }
}

// 0x8248B3C8
static void entityStrategyNineBall_OnEnter(Object* object, int32_t state, int32_t old)
{
    constexpr uint32_t kTopBit = 0x80000000;
    NineBallStrategy* const self = Self(object);
    const Entity* const entity = self->entity;
    switch (state)
    {
    case kActorStrategyAttackFromVehicle:
    {
        uint32_t bits = static_cast<uint32_t>(entity->world->level->gameRef);
        self->challengeIndex = 1;
        for (; self->challengeIndex < 10 && bits != kTopBit; ++self->challengeIndex)
            bits *= 2;
        self->jetDelay = 0.0f;
        self->smoothedSpeed = 30.0f;
        self->jetTimeLeft = 0.0f;
        break;
    }
    case kActorStrategyFar:
        Vehicle_SetSpecospyParams(entity->ride, self->actionParams);
        break;
    case kActorStrategyExitExclusionRegion:
        ++self->busyCount;
        break;
    default:
        actorStrategy_OnEnter(object, state, old);
        break;
    }
}

// 0x8248A8A8
const ObjectClass* EntityStrategyNineBall_GetClass()
{
    static const ActorStrategyClass objectClass = {
        {entityStrategyNineBall_GetSize, entityStrategyNineBall_Init, entityStrategyNineBall_Destroy,
         entityStrategyNineBall_HandleMessage, nullptr},
        entityStrategyNineBall_Step,
        entityStrategyNineBall_LateStep,
        entityStrategyNineBall_OnEnter,
        entityStrategyFortress_OnLeave};
    return &objectClass;
}
