#include "core/frame_timer.h"
#include "core/memory.h"
#include "game/actor_drone.h"
#include "game/avatar_effects.h"
#include "game/entity_math.h"
#include "game/entity_strategy_vehicle.h"
#include "game/level_elements.h"
#include "game/level_shapes.h"
#include "game/script_conditions.h"
#include "game/vehicle_spawn.h"

using namespace entity_strategy;

namespace
{
constexpr float kSearchTime = 10.0f;  // flt_821089C0
constexpr float kSteepest = 0.8f;     // the pitch and roll it aims for
constexpr uint32_t kShapeAttack = 0x400;
constexpr uint16_t kElementPathPoint = 22;
constexpr int32_t kBlockKind9 = 9;
float s_courseRollScale = 0.0f; // 0x82E295D0, nothing sets it

struct BroomstickStrategy : BanjoActorStrategy // 480 bytes on the Xbox
{
    alignas(16) uint8_t actionParams[kActionParamsSize]; // 0xA0
    float courseSpeed;                                   // 0x150, its NavigateCourse goal's 0x1C
    float attackTimeLeft;                                // 0x154, how long it still attacks
    StrategyWeapon weapon;                               // 0x158, left as the allocation's zeros
    int32_t takesControls;                               // 0x17C, set, it takes the vehicle's controls
    const LevelShape* currentShape;                      // 0x180, the shape it's in
    const LevelShape* previousShape;                     // 0x184, the last it left
    Array* targets;                                      // 0x18C, its target, as a StrategyTarget
    float turnRates[3];                                  // 0x190, how fast its angles turn
    Vec4 attackPoint;                                    // 0x1A0, where it attacks from
    float wantedAngles[3];                               // 0x1B0, the angles it wants
    float previousAngles[3];                             // 0x1BC, the vehicle's, last step
    int32_t hasPreviousAngles;                           // 0x1C8, set once previousAngles is
    int32_t anglesFromAxes;                              // 0x1CC, set, its angles come from the vehicle's axes
    float verticalInput;                                 // 0x1D0, how it goes up or down
    float verticalDelay;                                 // 0x1D4, the time until it may look which again
    int32_t isBelowPoint;                                // 0x1D8, set while it's below attackPoint
};

struct BroomstickParams : BanjoActorStrategyParams
{
    AssetId actionParamsAsset; // 0x278
    float courseSpeed;         // 0x27C
    float unk280[6];
    int32_t takesControls; // 0x298
};
static_assert(sizeof(BroomstickParams) == 0x29C);

BroomstickStrategy* Self(Object* object)
{
    return static_cast<BroomstickStrategy*>(object);
}
} // namespace

// 0x8247B7A8
static void entityStrategyBroomstick_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(BroomstickStrategy);
    sizes->paramsSize = sizeof(BroomstickParams);
}

// 0x8247B850
static int32_t entityStrategyBroomstick_Init(Object* object, const ObjCreateParams* objParams)
{
    BroomstickStrategy* const self = Self(object);
    const auto* const params = static_cast<const BroomstickParams*>(objParams);
    if (params->actionParamsAsset)
        LoadActionParams(&params->actionParamsAsset, self->actionParams, kBuggyActionParams);
    self->courseSpeed = params->courseSpeed;
    self->takesControls = params->takesControls;
    self->targets = Array_Create(sizeof(StrategyTarget), 1);
    return 1;
}

// 0x8247B8C8
static void entityStrategyBroomstick_Destroy(Object* object)
{
    BroomstickStrategy* const self = Self(object);
    Common_util_8227E2C0(Mind(self), nullptr);
    Mem_Free(self->targets);
}

// 0x8247BF38. Steers the vehicle to the angles in wantedAngles; with noYaw its yaw is left alone.
static void entityStrategyBroomstick_Slot5_helper(const Entity_AC4* mind, BroomstickStrategy* self, int32_t noYaw)
{
    Entity* const entity = mind->entity;
    Entity* const vehicle = entity->ride;
    if (!vehicle)
        return;
    float angles[3];
    Common_util_82217FD0(vehicle, angles);
    Vec4 up;
    Common_util_82257258(vehicle, &up);
    Vec4 right;
    Common_util_822BA6C0(vehicle, &right);
    if (self->anglesFromAxes)
    {
        if (up.x != 0.0f || up.z != 0.0f)
            angles[1] = Math_Atan2(up.x, up.z);
        angles[0] = Math_Acos(up.y);
        angles[2] = Math_Asin(right.y);
    }
    if (self->hasPreviousAngles)
    {
        EulerAngles_Difference(self->turnRates, angles, self->previousAngles);
        const float scale = 0.5f / vehicle->frameTime;
        for (float& rate : self->turnRates)
            rate *= scale;
    }
    self->hasPreviousAngles = 1;
    float ahead[3];
    for (int i = 0; i < 3; ++i)
    {
        self->previousAngles[i] = angles[i];
        ahead[i] = self->turnRates[i] + angles[i];
    }
    float turn[3];
    EulerAngles_Difference(turn, self->wantedAngles, ahead);
    const float pitch = ClampUnit(turn[0] * 2.0f);
    const float yaw = ClampUnit(turn[1] * 2.0f);
    const float roll = ClampUnit(turn[2]);
    self->wantedAngles[2] = std::clamp(yaw * -0.5f, -kSteepest, kSteepest);
    SetStick(entity, ClampUnit(roll * 100.0f), 0.0f);
    Entity_156C* const action = Action(vehicle);
    action->pitch = pitch;
    if (self->anglesFromAxes)
    {
        action->yaw = roll;
        action->roll = 0.0f;
    }
    else
    {
        action->roll = roll;
        action->yaw = 0.0f;
    }
    if (!noYaw)
        action->worldYaw = yaw;
}

// 0x8247C198. Moves the vehicle level toward attackPoint.
static void entityStrategyBroomstick_Slot5_helper_8247C198(const Entity_AC4* mind, const BroomstickStrategy* self)
{
    const Entity* const entity = mind->entity;
    const Entity* const vehicle = entity->ride;
    Vec4 delta = Sub(self->attackPoint, AddScaled(entity->position, entity->velocity, 0.5f));
    delta.y = 0.0f;
    const Vec4& z = vehicle->transform.r[2];
    const float scale = 1.0f / (vehicle->modelScale * vehicle->scaleZ);
    const Vec4 forward{z.x * scale, z.y * scale, z.z * scale, z.w * scale};
    Vec4 right;
    Common_util_822BA6C0(vehicle, &right);
    Entity_156C* const action = Action(vehicle);
    action->throttle = ClampUnit(Dot3(delta, forward) * 0.1f);
    action->strafe = ClampUnit(Dot3(delta, right) * 0.1f);
    action->hasInput = 1;
    action->stepsWithoutInput = 0;
}

// 0x8247C338. Moves it up or down to attackPoint, looking which five times a second.
static void entityStrategyBroomstick_Slot5_helper_8247C338(const Entity_AC4* mind, BroomstickStrategy* self)
{
    const Entity* const entity = mind->entity;
    CountDown(&self->verticalDelay, entity->frameTime);
    if (self->verticalDelay == 0.0f)
    {
        const int32_t below = entity->position.y + entity->velocity.y < self->attackPoint.y;
        if (below != self->isBelowPoint)
        {
            self->isBelowPoint = below;
            self->verticalDelay = 0.2f;
        }
    }
    self->verticalInput +=
        ((self->isBelowPoint ? 1.0f : -1.0f) - self->verticalInput) * Frame_ShareOver(0.1f, entity->frameTime);
    Action(entity->ride)->worldLift = self->verticalInput;
}

// 0x8247B910
static void entityStrategyBroomstick_Slot5(Object* object, Entity_AC4* mind, EntityAC8* body, Entity* entity,
                                           GameWorld* world)
{
    BroomstickStrategy* const self = Self(object);
    Entity* const vehicle = entity->ride;
    if (!vehicle)
        return;
    banjoactorStrategy_Slot5(object, mind, body, entity, world);
    switch (self->currentStrategy)
    {
    case kActorStrategyAttack:
    {
        if (mind->target)
        {
            const Entity* const target = mind->target->entity;
            Vec4 aim = AddScaled(target->position, target->velocity, 0.25f);
            aim.y += 1.0f;
            float pitch;
            float yaw;
            Vector3_ToPitchYaw(&pitch, &yaw, Sub(aim, vehicle->position));
            self->wantedAngles[1] = yaw;
            self->wantedAngles[0] = std::clamp(pitch, -kSteepest, kSteepest);
        }
        entityStrategyBroomstick_Slot5_helper(mind, self, 0);
        entityStrategyBroomstick_Slot5_helper_8247C198(mind, self);
        entityStrategyBroomstick_Slot5_helper_8247C338(mind, self);
        SetOnlyTarget(&self->targets, mind->target);
        Common_util_8253BD70(self, &self->weapon, self->targets);
        if (CountDown(&self->attackTimeLeft, entity->frameTime) || !vehicle->canBroomstickAttack)
        {
            self->attackTimeLeft = kSearchTime;
            actorStrategy_SetState(self, kActorStrategyNavigateCourse);
        }
        break;
    }
    case kActorStrategyFar:
        if (mind->path)
        {
            actorStrategy_SetState(self, kActorStrategyNavigateCourse);
            self->attackTimeLeft = kSearchTime;
        }
        break;
    case kActorStrategyNavigateCourse:
    {
        if (!HasGoals(Mind(self)))
            actorStrategy_SetState(self, self->startStrategy);
        self->wantedAngles[0] = 0.0f;
        self->wantedAngles[2] = Action(vehicle)->yaw * s_courseRollScale - self->turnRates[1];
        entityStrategyBroomstick_Slot5_helper(mind, self, 1);
        if (self->currentShape)
        {
            if (!LevelShape_ContainsPoint(&entity->position, self->currentShape))
            {
                self->previousShape = self->currentShape;
                self->currentShape = nullptr;
            }
            return;
        }
        const LevelShape* const shape =
            Common_util_82206B70(&entity->world->levelShapes, &entity->position, kShapeQueryFlags, 0);
        if (!shape || shape == self->previousShape)
            return;
        self->currentShape = shape;
        if (!(shape->flags & kShapeAttack) || !vehicle->canBroomstickAttack || !FindTarget(self, Mind(self)))
            return;
        self->attackTimeLeft = kSearchTime;
        actorStrategy_SetState(self, kActorStrategyAttack);
        break;
    }
    default:
        break;
    }
}

// 0x8247BBF8
static void entityStrategyBroomstick_HandleMessage(Object* object, void* message)
{
    BroomstickStrategy* const self = Self(object);
    Entity* const vehicle = self->entity->ride;
    banjoactorStrategy_HandleMessage(object, message);
    switch (static_cast<const WorldMessage*>(message)->type)
    {
    case kObjMsgSceneBegin:
        entityStrategyBroomstick_util(self);
        EnsureTargetBox(self->entity);
        if (vehicle)
        {
            Common_util_8253BC60(vehicle, 1);
            if (self->takesControls)
                entity_strategy_TakeControls(vehicle, self->actionParams);
            entityStrategyFatOaf_util(vehicle, kBlockKind9, 1);
        }
        break;
    case kObjMsgSceneTargetRemoved:
        RemoveTarget(self->targets, static_cast<const WorldMessageTargetRemoved*>(message)->target);
        break;
    case kMsgBanjoChallengeFullyInitialised:
        entityStrategyBroomstick_util(self);
        break;
    case kObjMsgBanjoSceneVehicleBreakUp:
        if (vehicle == static_cast<const WorldMessageObject*>(message)->object)
            Common_util_8253BC60(vehicle, 1);
        break;
    default:
        break;
    }
}

// 0x8247BD30
static void entityStrategyBroomstick_Slot7(Object* object, int32_t state, int32_t old)
{
    BroomstickStrategy* const self = Self(object);
    const Entity* const entity = self->entity;
    Entity_AC4* const mind = entity->mind;
    const Entity* const vehicle = entity->ride;
    switch (state)
    {
    case kActorStrategyAttack:
        self->attackPoint = mind->pathFollower ? mind->pathFollower->aimPoint : entity->position;
        Common_util_8227E078(mind, nullptr);
        Action(vehicle)->lift = 0.0f;
        break;
    case kActorStrategyExitExclusionRegion:
        ++self->busyCount;
        break;
    case kActorStrategyNavigateCourse:
    {
        ActorGoal* const goal = Common_util_8225B318(mind, kActorGoalNavigateCourse);
        ActorGoal_Param<float>(goal, 0x1C) = self->courseSpeed;
        ActorGoal_Param<float>(goal, 0x20) = 0.0f;
        Entity_156C* const action = Action(vehicle);
        action->strafe = 0.0f;
        action->worldYaw = 0.0f;
        action->worldLift = 0.0f;
        break;
    }
    default:
        actorStrategy_Slot7(object, state, old);
        break;
    }
}

// 0x8247BE10
void entityStrategyBroomstick_Slot8(Object* object, int32_t old, int32_t)
{
    if (old != kActorStrategyNavigateCourse && old != kActorStrategyPatrol)
        LeaveState(static_cast<Entity_AC0*>(object), old);
}

// 0x8247BE48
void entityStrategyBroomstick_util(Entity_AC0* strategy)
{
    Entity* owner = strategy->entity;
    Entity_AC4* const mind = owner->mind;
    if (mind->path)
        return;
    if (!owner->elementId)
        owner = Common_util_822179F0(owner);
    if (owner)
        JoinElementPath(mind, owner);
}

void entity_strategy::JoinElementPath(Entity_AC4* mind, const Entity* owner)
{
    if (!owner->elementId)
        return;
    const GameWorld* const world = owner->world;
    const LevelElement* const element = LevelElements_FindById(world->elementLists, owner->linkedElementId);
    if (!element || element->type != kElementPathPoint)
        return;
    const auto* const point = static_cast<const LevelElement22*>(element);
    WorldPath* path = world->paths;
    while (path && (((point->gameRef || path->groupMask) && !(path->groupMask & point->gameRef)) || path->group != point->group))
        path = path->next;
    Common_util_8227E2C0(mind, path);
}

// 0x8247B7C0
const ObjectClass* EntityStrategyBroomstick_GetClass()
{
    static const ActorStrategyClass objectClass = {
        {entityStrategyBroomstick_GetSize, entityStrategyBroomstick_Init, entityStrategyBroomstick_Destroy,
         entityStrategyBroomstick_HandleMessage, nullptr},
        entityStrategyBroomstick_Slot5,
        ObjectClass_DoNothing,
        entityStrategyBroomstick_Slot7,
        entityStrategyBroomstick_Slot8};
    return &objectClass;
}
