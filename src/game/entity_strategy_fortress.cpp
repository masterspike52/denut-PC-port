#include "game/actor_drone.h"
#include "game/avatar_effects.h"
#include "game/entity_math.h"
#include "game/entity_strategy_vehicle.h"
#include "game/session.h"
#include "game/ui.h"
#include "game/vehicle_block.h"

using namespace entity_strategy;

namespace
{
constexpr int32_t kBlockKind26 = 26;
constexpr uint32_t kVehicleOnGround = 0x20; // in a vehicle's vehicleState
constexpr float kHalfPi = 1.5707964f;
constexpr float kQuarterPi = 0.7853982f;

struct FortressStrategy : BanjoActorStrategy // 448 bytes on the Xbox
{
    alignas(16) uint8_t actionParams[kActionParamsSize]; // 0xA0
    float springTime;          // 0x150, how long its blocks of kind 26 run
    float springInterval;      // 0x154, the time between two such runs
    int32_t isTarget;          // 0x158, set, it's a target itself
    float springDelay;         // 0x15C, the time until the next one
    Vec4 homePosition;         // 0x160, where it started, and stays
    float wantedAngles[3];     // 0x170, the angles it wants
    float previousAngles[3];   // 0x17C, its vehicle's, last step
    Array* targets;            // 0x188, its target, as a StrategyTarget
    float springTimeLeft;      // 0x18C, how long the blocks still run
    StrategyWeapon weapon;     // 0x190
    int32_t hasPreviousAngles; // 0x1B4, set once previousAngles is
};

struct FortressParams : BanjoActorStrategyParams
{
    AssetId actionParamsAsset; // 0x278
    float springTime;          // 0x27C
    float springInterval;      // 0x280
    float weaponTimes[6];      // 0x284, weapon's
    int32_t isTarget;          // 0x29C
};
static_assert(sizeof(FortressParams) == 0x2A0);

enum SpringBreakPhase : int32_t
{
    kPhaseGround = 0,
    kPhaseSprung = 1,
    kPhaseRising = 2,
    kPhaseFalling = 3,
};

struct SpringBreakStrategy : BanjoActorStrategy // 464 bytes on the Xbox
{
    alignas(16) uint8_t actionParams[kActionParamsSize]; // 0xA0
    AssetId outsideDialog;     // 0x150, the dialog it plays while its target is outside the entity's shape
    float chaseRange;          // 0x154, nearer than this it goes for its target
    float finalSpringTime;     // 0x158, how long its blocks of kind 26 run after cycleSpringCount runs
    float springTime;          // 0x15C, and after any other
    float springInterval;      // 0x160, the time between two runs
    int32_t cycleSpringCount;  // 0x164
    int32_t isTarget;          // 0x168, set, it's a target itself
    int32_t springCount;       // 0x16C, the runs so far
    int32_t phase;             // 0x170, a SpringBreakPhase
    Vec4 destination;          // 0x180, where to
    float dialogDelay;         // 0x190, the time until it may play its dialog again
    float springDelay;         // 0x194, the time until its next run
    float springTimeLeft;      // 0x198, how long this one still goes on
    int32_t isChasing;         // 0x1A0, set while it goes for its target
    int32_t staysPut;          // 0x1A4, set while it stays at destination
    int32_t hasPreviousAngles; // 0x1AC, set once previousAngles is
    int32_t anglesFromAxes;    // 0x1B0, set, its angles come from the vehicle's axes
    float wantedAngles[3];     // 0x1B4, the angles it wants
    float previousAngles[3];   // 0x1C0, its vehicle's, last step
};

struct SpringBreakParams : BanjoActorStrategyParams
{
    AssetId actionParamsAsset; // 0x278
    AssetId outsideDialog;     // 0x27C
    float chaseRange;          // 0x280
    float finalSpringTime;     // 0x284
    float springTime;          // 0x288
    float springInterval;      // 0x28C
    int32_t cycleSpringCount;  // 0x290
    int32_t isTarget;          // 0x294
};
static_assert(sizeof(SpringBreakParams) == 0x298);

FortressStrategy* Fortress(Object* object)
{
    return static_cast<FortressStrategy*>(object);
}
SpringBreakStrategy* SpringBreak(Object* object)
{
    return static_cast<SpringBreakStrategy*>(object);
}

// Whether the vehicle's action is there to be driven.
bool CanDrive(const Entity* vehicle)
{
    return vehicle && vehicle->specospyAction && vehicle->disabledCount <= 0;
}

// The messages both take: the start of the scene and their vehicle breaking up.
void HandleVehicleMessage(BanjoActorStrategy* strategy, const void* message, int32_t isTarget)
{
    Entity* const vehicle = strategy->entity->ride;
    const int32_t type = static_cast<const WorldMessage*>(message)->type;
    if (type == kObjMsgSceneBegin)
    {
        if (isTarget)
            EnsureTargetBox(strategy->entity);
        if (vehicle)
            Common_util_8253BC60(vehicle, 1);
    }
    else if (type == kObjMsgBanjoSceneVehicleBreakUp &&
             vehicle == static_cast<const WorldMessageObject*>(message)->object)
    {
        Common_util_8253BC60(vehicle, 1);
    }
}
} // namespace

void entity_strategy::FireBlocks(Entity* vehicle, int32_t kind)
{
    constexpr uint32_t kFires = 4; // in Entity_1498::flags
    for (Entity_1498* it = vehicle->blocks; it < vehicle->blocksEnd; ++it)
    {
        if ((it->flags & kFires) && static_cast<int16_t>(it->block->kind) == kind)
            Common_util_8260FC20(it->block, vehicle, 0);
    }
}

void entity_strategy::MoveVehicleToward(const Entity* entity, Entity* vehicle, const Vec4& point, float scale)
{
    Vec4 delta = Sub(point, entity->position);
    delta.y = 0.0f;
    const float ahead = Dot3(delta, vehicle->transform.r[2]) / (vehicle->modelScale * vehicle->scaleZ);
    Vec4 right;
    Common_util_822BA6C0(vehicle, &right);
    Entity_156C* const action = Action(vehicle);
    action->hasInput = 1;
    action->stepsWithoutInput = 0;
    action->throttle = ClampUnit(ahead * scale);
    action->strafe = ClampUnit(Dot3(delta, right) * scale);
}

// 0x8247F050
static void entityStrategyFortress_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(FortressStrategy);
    sizes->paramsSize = sizeof(FortressParams);
}

// 0x8247F0F8
static int32_t entityStrategyFortress_Init(Object* object, const ObjCreateParams* objParams)
{
    FortressStrategy* const self = Fortress(object);
    const auto* const params = static_cast<const FortressParams*>(objParams);
    LoadActionParams(&params->actionParamsAsset, self->actionParams, kBuggyActionParams);
    self->springTime = params->springTime;
    self->springInterval = params->springInterval;
    self->isTarget = params->isTarget;
    self->homePosition = self->entity->position;
    self->springTimeLeft = 0.0f;
    Common_util_8253BCE8(&self->weapon, params->weaponTimes);
    self->targets = Array_Create(sizeof(StrategyTarget), 1);
    return 1;
}

// 0x8247F198
static void entityStrategyFortress_Destroy(Object* object)
{
    FortressStrategy* const self = Fortress(object);
    Common_util_8227E2C0(Mind(self), nullptr);
    if (self->targets)
        Mem_Free(self->targets);
}

// 0x8247F2A8
static void entityStrategyFortress_HandleMessage(Object* object, void* message)
{
    FortressStrategy* const self = Fortress(object);
    banjoactorStrategy_HandleMessage(object, message);
    HandleVehicleMessage(self, message, self->isTarget);
}

// 0x8247F330. Keeps the vehicle where it started.
static void entityStrategyFortress_Slot5_helper_8247F330(const Entity_AC4* mind, const FortressStrategy* self)
{
    MoveVehicleToward(mind->entity, mind->entity->ride, self->homePosition, 0.1f);
}

// 0x8247F4B0. Turns a quarter at a time to its target, and runs its blocks of kind 26.
static void entityStrategyFortress_Slot5_helper(const Entity_AC4* mind, FortressStrategy* self)
{
    Entity* const entity = mind->entity;
    if (!mind->target)
        return;
    Entity* const vehicle = entity->ride;
    const Vec4 aim = BoxMiddle(mind->target);
    if (!CanDrive(vehicle))
        return;
    entityStrategyFortress_Slot5_helper_8247F330(mind, self);

    float angles[3];
    Common_util_82217FD0(vehicle, angles);
    float ahead[3] = {};
    if (self->hasPreviousAngles)
    {
        EulerAngles_Difference(ahead, angles, self->previousAngles);
        const float scale = 0.2f / vehicle->frameTime;
        for (float& rate : ahead)
            rate *= scale;
    }
    self->hasPreviousAngles = 1;
    for (int i = 0; i < 3; ++i)
    {
        ahead[i] += angles[i];
        self->previousAngles[i] = angles[i];
    }
    float left[3];
    EulerAngles_Difference(left, self->wantedAngles, ahead);
    Entity_156C* const action = Action(vehicle);
    action->yaw = ClampUnit(left[1]);
    action->pitch = ClampUnit(left[0]);
    action->roll = ClampUnit(left[2]);

    CountDown(&self->springDelay, entity->frameTime);
    if (self->springTimeLeft != 0.0f)
    {
        if (CountDown(&self->springTimeLeft, entity->frameTime))
            entityStrategySpringBreak_util(vehicle, kBlockKind26);
        return;
    }
    if (self->springDelay != 0.0f || !(vehicle->vehicleState & kVehicleOnGround))
        return;
    self->springDelay = self->springInterval;
    FireBlocks(vehicle, kBlockKind26);
    self->springTimeLeft = self->springTime;
    float yaw = avatar_YawDeltaToPoint(entity, &aim);
    while (yaw < -kQuarterPi)
        yaw += kHalfPi;
    while (yaw > kQuarterPi)
        yaw -= kHalfPi;
    self->wantedAngles[1] = WrapAngle(yaw + self->wantedAngles[1] + kHalfPi);
}

// 0x8247F1E0
static void entityStrategyFortress_Slot5(Object* object, Entity_AC4* mind, EntityAC8* body, Entity* entity,
                                         GameWorld* world)
{
    FortressStrategy* const self = Fortress(object);
    if (!entity->ride)
        return;
    banjoactorStrategy_Slot5(object, mind, body, entity, world);
    if (self->currentStrategy == kActorStrategyAttackFromVehicle)
    {
        SetOnlyTarget(&self->targets, mind->target);
        Common_util_8253BD70(self, &self->weapon, self->targets);
        entityStrategyFortress_Slot5_helper(mind, self);
    }
    else if (self->currentStrategy == kActorStrategyFar)
    {
        if (FindTarget(self, mind))
            actorStrategy_SetState(self, kActorStrategyAttackFromVehicle);
    }
}

// 0x824916D8. actionParams is at the same offset in both strategies that use it.
void entityStrategyFortress_Slot7(Object* object, int32_t state, int32_t old)
{
    FortressStrategy* const self = Fortress(object);
    switch (state)
    {
    case kActorStrategyAttackFromVehicle:
        break;
    case kActorStrategyFar:
        self->entity->ride->wantsSpecospyAction = 1;
        Common_util_825E9890(self->entity->ride, self->actionParams);
        break;
    case kActorStrategyExitExclusionRegion:
        ++self->busyCount;
        break;
    default:
        actorStrategy_Slot7(object, state, old);
        break;
    }
}

// 0x8248B458
void entityStrategyFortress_Slot8(Object* object, int32_t old, int32_t)
{
    if (old != kActorStrategyAttackFromVehicle)
        LeaveState(static_cast<Entity_AC0*>(object), old);
}

// 0x8247F068
const ObjectClass* EntityStrategyFortress_GetClass()
{
    static const ActorStrategyClass objectClass = {
        {entityStrategyFortress_GetSize, entityStrategyFortress_Init, entityStrategyFortress_Destroy,
         entityStrategyFortress_HandleMessage, nullptr},
        entityStrategyFortress_Slot5,
        ObjectClass_DoNothing,
        entityStrategyFortress_Slot7,
        entityStrategyFortress_Slot8};
    return &objectClass;
}

// 0x82491470
static void entityStrategySpringBreak_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(SpringBreakStrategy);
    sizes->paramsSize = sizeof(SpringBreakParams);
}

// 0x82491518
static int32_t entityStrategySpringBreak_Init(Object* object, const ObjCreateParams* objParams)
{
    SpringBreakStrategy* const self = SpringBreak(object);
    const auto* const params = static_cast<const SpringBreakParams*>(objParams);
    LoadActionParams(&params->actionParamsAsset, self->actionParams);
    self->outsideDialog = params->outsideDialog;
    self->chaseRange = params->chaseRange;
    self->finalSpringTime = params->finalSpringTime;
    self->springTime = params->springTime;
    self->springInterval = params->springInterval;
    self->cycleSpringCount = params->cycleSpringCount;
    self->isTarget = params->isTarget;
    self->springCount = 0;
    self->phase = kPhaseGround;
    self->springDelay = 0.0f;
    self->springTimeLeft = 0.0f;
    return 1;
}

// 0x824925C8
void entityStrategySpringBreak_Destroy(Object* object)
{
    Common_util_8227E2C0(Mind(static_cast<Entity_AC0*>(object)), nullptr);
}

// 0x82491650
static void entityStrategySpringBreak_HandleMessage(Object* object, void* message)
{
    SpringBreakStrategy* const self = SpringBreak(object);
    banjoactorStrategy_HandleMessage(object, message);
    HandleVehicleMessage(self, message, self->isTarget);
}

// 0x82491C10
static void entityStrategySpringBreak_Slot5_helper_82491C10(const Entity_AC4* mind, const SpringBreakStrategy* self)
{
    MoveVehicleToward(mind->entity, mind->entity->ride, self->destination, 0.05f);
}

// 0x82491D98
static void entityStrategySpringBreak_Slot5_helper_82491D98(const Entity_AC4* mind, SpringBreakStrategy* self)
{
    if (Entity* const vehicle = mind->entity->ride)
        TurnVehicle(vehicle, {self->wantedAngles, self->previousAngles, &self->hasPreviousAngles, &self->anglesFromAxes}, 0.5f);
}

// 0x82491720. Springs around the middle of the entity's shape, or at its target when that is near.
static void entityStrategySpringBreak_Slot5_helper(const Entity_AC4* mind, SpringBreakStrategy* self)
{
    constexpr float kDialogTime = 10.0f;
    constexpr float kLeaveMargin = 5.0f;
    constexpr float kCircle = 40.0f; // how far from the middle it goes around
    Entity* const entity = mind->entity;
    if (!mind->target)
        return;
    const float rise = entity->velocity.y;
    Vec4 look{};
    Vec4 aim = BoxMiddle(mind->target);
    const float height = aim.y;
    Entity* const vehicle = entity->ride;
    if (!CanDrive(vehicle))
        return;
    const LevelShape* const shape = entity->targetShape;
    const Vec4 middle = shape->center;
    if (!LevelShape_ContainsPoint(&aim, shape))
    {
        CountDown(&self->dialogDelay, entity->frameTime);
        if (self->dialogDelay == 0.0f)
        {
            Common_util_823F0890(entity->world->level->dialogQueue, &self->outsideDialog, nullptr, g_session.players[0], "", 1,
                                 nullptr, 0, nullptr, 0, 0, 0, 0);
            self->dialogDelay = kDialogTime;
        }
        self->isChasing = 0;
    }
    else
    {
        const float distance = DistanceXZ(entity->position, aim);
        if (self->isChasing)
        {
            if (distance > self->chaseRange + kLeaveMargin)
                self->isChasing = 0;
        }
        else if (distance < self->chaseRange)
        {
            self->isChasing = 1;
        }
    }

    const bool isGrounded = (vehicle->vehicleState & kVehicleOnGround) != 0;
    if (self->phase == kPhaseSprung)
    {
        if (!isGrounded && rise > 0.0f)
            self->phase = kPhaseRising;
    }
    else if (self->phase == kPhaseRising)
    {
        if (rise < 0.0f)
            self->phase = kPhaseFalling;
    }
    else if (self->phase == kPhaseFalling && isGrounded)
    {
        self->phase = kPhaseGround;
    }

    if (!self->isChasing)
    {
        const Vec4 delta = Sub(middle, entity->position);
        float aimYaw = 0.0f;
        float lookYaw = 0.0f;
        if (delta.x != 0.0f || delta.z != 0.0f)
        {
            aimYaw = Math_Atan2(-delta.x, -delta.z);
            lookYaw = aimYaw + 0.5f;
            if (!self->staysPut)
                aimYaw += 0.3f;
        }
        float sin;
        float cos;
        Math_SinCos(aimYaw, &sin, &cos);
        aim.x = sin * kCircle + middle.x;
        aim.z = cos * kCircle + middle.z;
        Math_SinCos(lookYaw, &sin, &cos);
        look.x = sin * kCircle + middle.x;
        look.y = height;
        look.z = cos * kCircle + middle.z;
    }
    Vector3_ToYaw(&self->wantedAngles[1], Sub(look, entity->position));
    self->wantedAngles[0] = 0.0f;
    if (!self->staysPut)
    {
        self->destination = aim;
        if (self->phase == kPhaseRising || self->phase == kPhaseFalling)
        {
            const bool behind = std::fabs(avatar_YawDeltaToPoint(entity, &look)) >= kHalfPi;
            self->wantedAngles[0] = behind == (rise > 0.0f) ? -0.5f : 0.5f;
        }
    }
    entityStrategySpringBreak_Slot5_helper_82491C10(mind, self);
    entityStrategySpringBreak_Slot5_helper_82491D98(mind, self);

    CountDown(&self->springDelay, entity->frameTime);
    if (self->springTimeLeft != 0.0f)
    {
        if (CountDown(&self->springTimeLeft, entity->frameTime))
            entityStrategySpringBreak_util(vehicle, kBlockKind26);
        return;
    }
    if (self->springDelay != 0.0f || !(vehicle->vehicleState & kVehicleOnGround))
        return;
    self->springDelay = self->springInterval;
    FireBlocks(vehicle, kBlockKind26);
    self->phase = kPhaseSprung;
    self->staysPut = 0;
    if (++self->springCount <= self->cycleSpringCount)
    {
        self->springTimeLeft = self->springTime;
        return;
    }
    self->springCount = 0;
    self->springTimeLeft = self->finalSpringTime;
    self->staysPut = 1;
    self->destination = entity->position;
}

// 0x824915B8
static void entityStrategySpringBreak_Slot5(Object* object, Entity_AC4* mind, EntityAC8* body, Entity* entity,
                                            GameWorld* world)
{
    SpringBreakStrategy* const self = SpringBreak(object);
    if (!entity->ride)
        return;
    banjoactorStrategy_Slot5(object, mind, body, entity, world);
    if (self->currentStrategy == kActorStrategyAttackFromVehicle)
    {
        entityStrategySpringBreak_Slot5_helper(mind, self);
    }
    else if (self->currentStrategy == kActorStrategyFar)
    {
        if (FindTarget(self, mind))
            actorStrategy_SetState(self, kActorStrategyAttackFromVehicle);
    }
}

// 0x82491488
const ObjectClass* EntityStrategySpringBreak_GetClass()
{
    static const ActorStrategyClass objectClass = {
        {entityStrategySpringBreak_GetSize, entityStrategySpringBreak_Init, entityStrategySpringBreak_Destroy,
         entityStrategySpringBreak_HandleMessage, nullptr},
        entityStrategySpringBreak_Slot5,
        ObjectClass_DoNothing,
        entityStrategyFortress_Slot7,
        entityStrategyFortress_Slot8};
    return &objectClass;
}
