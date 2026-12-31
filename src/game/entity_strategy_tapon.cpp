#include "core/frame_timer.h"
#include "game/entity_math.h"
#include "game/entity_strategy_vehicle.h"
#include "game/vehicle_block.h"
#include "game/vehicle_block_jet.h"

using namespace entity_strategy;

namespace
{
constexpr int32_t kJetEngineKind = 8;
constexpr uint32_t kTargetKinds = 0x10; // the box kinds it carries off
constexpr int32_t kTargetType = 197;    // the object type
constexpr float kHalfPi = 1.5707964f;
constexpr float kLongest = 30.0f;       // how long a state may last
constexpr float kWaterOffset = -5.0f;   // flt_82D8F52C
// Nothing sets these.
float s_flyPitchOffset = 0.0f;    // 0x82E295DC
float s_dropBuoyancyScale = 0.0f; // 0x82E295E0
float s_dropWaveEasing = 0.0f;    // 0x82E295E4
float s_dropPitchOffset = 0.0f;   // 0x82E295E8
float s_swayHeight = 0.0f;        // 0x82E295EC
float s_jumpHeight = 0.0f;        // 0x82E295F0
float s_diveHeight = 0.0f;        // 0x82E295F4
float s_diveThrust = 0.0f;        // 0x82E295F8
float s_diveWaveEasing = 0.0f;    // 0x82E295FC
float s_diveLift = 0.0f;          // 0x82E29600

struct TapOnStrategy : BanjoActorStrategy // 480 bytes on the Xbox
{
    alignas(16) uint8_t actionParams[kActionParamsSize]; // 0xA0
    Vec4 destination;           // 0x150, where to
    float wantedAngles[3];      // 0x160, the angles it wants
    float previousAngles[3];    // 0x16C, its vehicle's, last step
    int32_t hasPreviousAngles;  // 0x178, set once previousAngles is
    float flyHeight;            // 0x17C, how high over the water it goes
    float smoothedLift;         // 0x180, how hard it lifts, smoothed
    float belowCheckDelay;      // 0x184, the time until isBelowDestination may change again
    float circleAngle;          // 0x188, the angle it circles by
    float stateTime;            // 0x18C, the time its state lasts, up or down by the state
    float jetThrust;            // 0x190, the most any of its controls asks for this step; its blocks of kind 8 get it
    int32_t stateStep;          // 0x194, how far its state has got
    float stepTimeLeft;         // 0x198, how long that still lasts
    int32_t isBelowDestination; // 0x19C, set while it is about to be below destination
    int32_t anglesFromAxes;     // 0x1A0, set, its angles come from the vehicle's axes
    int32_t startShapeId;       // 0x1A4, the id of the shape it starts in the middle of
    int32_t circleShapeId;      // 0x1A8, the id of the shape it circles its target in
    float minCircleTime;        // 0x1AC, how long it circles, from here
    float maxCircleTime;        // 0x1B0, to here
    float minKnockBackTime;     // 0x1B4, how long state 1015 lasts, from here
    float maxKnockBackTime;     // 0x1B8, to here
    float knockBackWeight;      // 0x1BC, the weight state 1015 is picked by
    float gunnerWeight;         // 0x1C0, 1014's
    float knockDownWeight;      // 0x1C4, 1016's
    int32_t buoyancyMode;       // 0x1C8, its vehicle's
    float buoyancyScale;        // 0x1CC, likewise
    int32_t isTarget;           // 0x1D0, set, it's a target itself
    AssetId splashCue;          // 0x1D4, the cue as it goes into the water
};

struct TapOnParams : BanjoActorStrategyParams
{
    AssetId actionParamsAsset; // 0x278
    int32_t startShapeId;      // 0x27C
    int32_t circleShapeId;     // 0x280
    float minCircleTime;       // 0x284
    float maxCircleTime;       // 0x288
    float minKnockBackTime;    // 0x28C
    float maxKnockBackTime;    // 0x290
    float knockBackWeight;     // 0x294
    float gunnerWeight;        // 0x298
    float knockDownWeight;     // 0x29C
    int32_t isTarget;          // 0x2A0
    AssetId splashCue;         // 0x2A4
};
static_assert(sizeof(TapOnParams) == 0x2A8);

// What it picks its next state from.
struct StateWeight
{
    int32_t state; // 0x00
    float weight;  // 0x04
};
StateWeight s_attackWeights[3] = { // 0x82D8F514
    {kActorStrategyAttackGunner, 1.0f},
    {kActorStrategyAttackKnockBack, 1.0f},
    {kActorStrategyAttackKnockDown, 1.0f},
};

TapOnStrategy* Self(Object* object)
{
    return static_cast<TapOnStrategy*>(object);
}

void SetWeights(const TapOnStrategy* self)
{
    s_attackWeights[0].weight = self->gunnerWeight;
    s_attackWeights[1].weight = self->knockBackWeight;
    s_attackWeights[2].weight = self->knockDownWeight;
}

// How high the water stands there, 0 without any.
float WaterHeight(const GameWorld* world, const Vec4& position)
{
    float height = 0.0f;
    if (!world->water || !LevelWater_GetHeight(world->water, &position.x, &height, nullptr, 0))
        return 0.0f;
    return height;
}

void AskFor(TapOnStrategy* self, float value)
{
    self->jetThrust = std::max(self->jetThrust, value);
}

// Ends the dive: a wave where it went in, and its cue.
void GoUnder(TapOnStrategy* self, GameWorld* world, const Vec4& position, float strength, float radius,
             float time, float easing)
{
    actorStrategy_SetState(self, kActorStrategyAttackFromVehicle);
    LevelWater* const water = world->water;
    if (water->bodyCount > 0 && water->bodies[0])
    {
        LevelWaterBody* const body = water->bodies[0];
        body->hasCurrent = 1;
        body->currentX = position.x;
        body->currentZ = position.z;
        body->currentStrength = strength;
        body->currentRadius = radius;
        body->currentDuration = time;
        body->currentTime = easing;
    }
    if (self->splashCue)
        World_PlayCue(world, &self->splashCue, &position, nullptr, 1.0f);
}
} // namespace

// 0x82492460
static void entityStrategyTapOn_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(TapOnStrategy);
    sizes->paramsSize = sizeof(TapOnParams);
}

// 0x82492508
static int32_t entityStrategyTapOn_Init(Object* object, const ObjCreateParams* objParams)
{
    TapOnStrategy* const self = Self(object);
    const auto* const params = static_cast<const TapOnParams*>(objParams);
    LoadActionParams(&params->actionParamsAsset, self->actionParams);
    self->startShapeId = params->startShapeId;
    self->circleShapeId = params->circleShapeId;
    self->minCircleTime = params->minCircleTime;
    self->maxCircleTime = params->maxCircleTime;
    self->minKnockBackTime = params->minKnockBackTime;
    self->maxKnockBackTime = params->maxKnockBackTime;
    self->knockBackWeight = params->knockBackWeight;
    self->gunnerWeight = params->gunnerWeight;
    self->knockDownWeight = params->knockDownWeight;
    self->isTarget = params->isTarget;
    self->splashCue = params->splashCue;
    SetWeights(self);
    return 1;
}

// 0x82492AE0. Picks the next state by the weights, without 1015 when its target is far out or has nothing by it.
static void entityStrategyTapOn_PickAttack(TapOnStrategy* self, const ActorMind* mind, const Entity* entity)
{
    constexpr float kFarthest = 200.0f;
    constexpr float kNear = 25.0f;
    constexpr float kRetry = 10.0f;
    SetWeights(self);
    const LevelShape* const shape = FindShape(entity, self->startShapeId);
    if (mind->target && Distance(BoxMiddle(mind->target), shape->center) > kFarthest)
        s_attackWeights[1].weight = 0.0f;
    float distance = 0.0f;
    Entity* const target = mind->target->entity;
    if (!TargetSearch_FindNearest(&target->world->targets, target, kNear, &distance, kTargetKinds, 0, entity->targetKind, -1,
                              kTargetType))
        s_attackWeights[1].weight = 0.0f;
    float sum = 0.0f;
    for (const StateWeight& entry : s_attackWeights)
        sum += entry.weight;
    if (sum == 0.0f)
    {
        self->stateTime = kRetry;
        return;
    }
    const float pick = actor_state::Random() * sum;
    float reached = 0.0f;
    for (const StateWeight& entry : s_attackWeights)
    {
        reached += entry.weight;
        if (pick <= reached)
        {
            actorStrategy_SetState(self, entry.state);
            return;
        }
    }
}

// 0x82492D38. Lifts while its vehicle is about to be below where it goes.
static void entityStrategyTapOn_UpdateLift(const ActorMind* mind, TapOnStrategy* self)
{
    const Entity* const entity = mind->entity;
    Entity* const vehicle = entity->ride;
    if (!vehicle)
        return;
    CountDown(&self->belowCheckDelay, entity->frameTime);
    if (self->belowCheckDelay == 0.0f)
    {
        const int32_t below = entity->position.y + entity->velocity.y < self->destination.y;
        if (below != self->isBelowDestination)
        {
            self->isBelowDestination = below;
            self->belowCheckDelay = 0.2f;
        }
    }
    float wanted = 0.0f;
    if (self->isBelowDestination)
        wanted = self->anglesFromAxes ? 0.3f : 1.0f;
    self->smoothedLift += (wanted - self->smoothedLift) * Frame_ShareOver(0.1f, entity->frameTime);
    Action(vehicle)->worldLift = self->smoothedLift;
    AskFor(self, self->smoothedLift);
}

// 0x82492E40. Turns the vehicle to the angles in wantedAngles.
static void entityStrategyTapOn_TurnToWantedAngles(const ActorMind* mind, TapOnStrategy* self)
{
    Entity* const entity = mind->entity;
    Entity* const vehicle = entity->ride;
    if (!vehicle)
        return;
    const float roll = TurnVehicle(vehicle, {self->wantedAngles, self->previousAngles, &self->hasPreviousAngles, &self->anglesFromAxes}, 0.5f);
    SetStick(entity, ClampUnit(roll * 100.0f), 0.0f);
}

// 0x824930B8. Has it fly to destination, flyHeight over the water.
static void entityStrategyTapOn_FlyToDestination(const ActorMind* mind, TapOnStrategy* self)
{
    const Entity* const entity = mind->entity;
    Entity* const vehicle = entity->ride;
    if (!vehicle)
        return;
    self->buoyancyMode = 2;
    self->buoyancyScale = 0.0f;
    const float water = WaterHeight(entity->world, entity->position);
    self->destination.y = self->flyHeight + water;
    Vector3_ToPitchYaw(&self->wantedAngles[0], &self->wantedAngles[1], Sub(self->destination, entity->position));
    self->wantedAngles[0] += s_flyPitchOffset + kHalfPi;
    const float up = entity->position.y > water ? 0.03f : 0.6f;
    Action(vehicle)->lift = up;
    AskFor(self, up);
}

// 0x824931C8
static void entityStrategyTapOn_MoveVehicleToDestination(const ActorMind* mind, const TapOnStrategy* self)
{
    MoveVehicleToward(mind->entity, mind->entity->ride, self->destination, 0.1f);
}

// 0x82493350. Circles its target, no farther out than its shape goes.
static void entityStrategyTapOn_CircleTarget(const ActorMind* mind, TapOnStrategy* self)
{
    constexpr float kCircle = 30.0f;
    const Entity* const entity = mind->entity;
    const Entity* const vehicle = entity->ride;
    if (!vehicle)
        return;
    const LevelShape* const shape = FindShape(entity, self->circleShapeId);
    const Vec4 middle = shape->center;
    Vec4 size;
    LevelShape_GetHalfSizes(shape, &size);
    if (!mind->target)
        return;
    Vec4 aim = BoxMiddle(mind->target);
    const Vec4 delta = Sub(aim, middle);
    if (std::sqrt(Dot3(delta, delta)) > size.x)
        aim = AddScaled(middle, Vec3_Normalize(delta), size.x);
    self->circleAngle = WrapAngle(vehicle->frameTime * 0.3f + self->circleAngle);
    float sin;
    float cos;
    Math_SinCos(self->circleAngle, &sin, &cos);
    aim.x += sin * kCircle;
    aim.z += cos * kCircle;
    self->destination = aim;
    entityStrategyTapOn_FlyToDestination(mind, self);
    entityStrategyTapOn_UpdateLift(mind, self);
    entityStrategyTapOn_TurnToWantedAngles(mind, self);
}

// 0x82493578. Rises over its target and drops on it.
static void entityStrategyTapOn_RiseAndDrop(const ActorMind* mind, TapOnStrategy* self)
{
    constexpr float kHeight = 30.0f;
    const Entity* const entity = mind->entity;
    Entity* const vehicle = entity->ride;
    if (!vehicle)
        return;
    const Vec4 position = entity->position;
    GameWorld* const world = entity->world;
    const float water = WaterHeight(world, position);
    if (!mind->target)
        return;
    Vec4 aim = BoxMiddle(mind->target);
    bool flat = false;
    if (self->stateStep == 0)
    {
        if (self->previousAngles[0] < 0.1f)
            self->stateStep = 1;
        self->buoyancyScale = 0.0f;
        self->buoyancyMode = 3;
        aim.y = water - 20.0f;
    }
    else if (self->stateStep == 1)
    {
        self->buoyancyMode = 0;
        self->buoyancyScale = 1.0f;
        aim.y = water + kHeight;
        flat = position.y > aim.y - 25.0f;
        if (position.y > aim.y - 5.0f)
        {
            self->stepTimeLeft = 0.5f;
            self->stateStep = 2;
        }
    }
    else if (self->stateStep == 2)
    {
        self->buoyancyMode = 0;
        self->buoyancyScale = 1.0f;
        flat = true;
        CountDown(&self->stepTimeLeft, entity->frameTime);
        if (self->stepTimeLeft == 0.0f)
            self->stateStep = 3;
        aim.y = water + kHeight;
    }
    else if (self->stateStep == 3)
    {
        aim.y = self->flyHeight + water;
        flat = true;
        self->buoyancyMode = 3;
        self->buoyancyScale = s_dropBuoyancyScale;
        self->smoothedLift = -1.0f;
        if (position.y < water)
            GoUnder(self, world, position, 7.0f, 400.0f, 15.0f, s_dropWaveEasing);
    }
    self->destination = aim;
    Vector3_ToPitchYaw(&self->wantedAngles[0], &self->wantedAngles[1], Sub(aim, entity->position));
    self->wantedAngles[0] = flat ? s_dropPitchOffset + kHalfPi : 0.0f;
    Action(vehicle)->lift = 0.0f;
    entityStrategyTapOn_UpdateLift(mind, self);
    entityStrategyTapOn_TurnToWantedAngles(mind, self);
}

// 0x824938A0. Goes to the side of its shape its target is on, then faces it swaying.
static void entityStrategyTapOn_FaceTargetSwaying(const ActorMind* mind, TapOnStrategy* self)
{
    constexpr float kArrivedSq = 400.0f;
    const Entity* const entity = mind->entity;
    Entity* const vehicle = entity->ride;
    if (!vehicle)
        return;
    const float water = WaterHeight(entity->world, entity->position);
    const LevelShape* const shape = FindShape(entity, self->startShapeId);
    if (!mind->target)
        return;
    const Vec4 aim = BoxMiddle(mind->target);
    Vec4 delta = Sub(aim, shape->center);
    delta.y = 0.0f;
    const float distance = std::max(actor_state::Length3(delta) - 20.0f, 10.0f);
    self->destination = AddScaled(shape->center, Vec3_Normalize(delta), distance);
    Action(vehicle)->lift = 0.0f;
    if (self->stateStep == 0)
    {
        entityStrategyTapOn_FlyToDestination(mind, self);
        const float x = entity->position.x - self->destination.x;
        const float z = entity->position.z - self->destination.z;
        if (z * z + x * x < kArrivedSq)
            self->stateStep = 1;
    }
    else if (self->stateStep == 1)
    {
        self->buoyancyScale = 0.2f;
        self->buoyancyMode = 3;
        self->destination.y = s_swayHeight + water;
        entityStrategyTapOn_MoveVehicleToDestination(mind, self);
        Vector3_ToYaw(&self->wantedAngles[1], Sub(aim, entity->position));
        self->wantedAngles[0] = 0.0f;
        self->circleAngle = WrapAngle(vehicle->frameTime * 1.2f + self->circleAngle);
        self->wantedAngles[2] = Math_PolynomialSin(self->circleAngle) * 0.15f;
    }
    entityStrategyTapOn_UpdateLift(mind, self);
    entityStrategyTapOn_TurnToWantedAngles(mind, self);
}

// 0x82493BA8. Flies to what is nearest the middle of its shape, jumps and dives on it.
static void entityStrategyTapOn_JumpAndDive(const ActorMind* mind, TapOnStrategy* self)
{
    constexpr float kNearSq = 3600.0f;
    constexpr float kFast = 5000.0f; // distances squared
    constexpr float kFar = 8000.0f;
    Entity* const entity = mind->entity;
    Entity* const vehicle = entity->ride;
    if (!vehicle)
        return;
    const Vec4 position = entity->position;
    const Vec4 middle = FindShape(entity, self->startShapeId)->center;
    const float water = WaterHeight(entity->world, position);
    float distance = 0.0f;
    const TargetBox* const box =
        TargetSearch_FindTapOnTargetNear(entity, &middle, &distance, entity->targetKind);
    if (!box)
    {
        actorStrategy_SetState(self, kActorStrategyAttackFromVehicle);
        return;
    }
    self->destination = BoxMiddle(box);
    SpecospyActionBase* const action = Action(vehicle);
    action->lift = 0.0f;
    if (self->stateStep == 0)
    {
        const float x = position.x - self->destination.x;
        const float z = position.z - self->destination.z;
        const float distanceSq = z * z + x * x;
        float up = 0.7f;
        self->flyHeight = distanceSq >= kFar ? kWaterOffset : -15.0f;
        if (distanceSq < kFast)
        {
            up = 1.0f;
            self->flyHeight = 10.0f;
        }
        action->lift = up;
        AskFor(self, up);
        entityStrategyTapOn_FlyToDestination(mind, self);
        if (distanceSq > kNearSq && std::fabs(WrapAngle(self->previousAngles[1] - self->wantedAngles[1])) > 0.5f)
            action->lift = 0.0f;
        if (distanceSq < kNearSq)
            self->stateStep = 1;
        entityStrategyTapOn_UpdateLift(mind, self);
    }
    else if (self->stateStep == 1)
    {
        self->wantedAngles[0] = 1.3707963f;
        self->buoyancyMode = 3;
        self->destination.y = s_jumpHeight + water;
        self->buoyancyScale = 0.2f;
        action->lift = 0.5f;
        AskFor(self, 0.5f);
        if (position.y > self->destination.y)
            self->stateStep = 2;
        action->worldLift = 0.5f;
    }
    else if (self->stateStep == 2)
    {
        self->wantedAngles[0] = 1.1707964f;
        self->buoyancyMode = 3;
        self->destination.y = s_diveHeight + water;
        self->buoyancyScale = 0.2f;
        action->lift = s_diveThrust;
        AskFor(self, s_diveThrust);
        if (position.y < self->destination.y)
            GoUnder(self, entity->world, position, 2.0f, 100.0f, 10.0f, s_diveWaveEasing);
        self->destination.y = self->flyHeight + water;
        action->worldLift = s_diveLift;
        AskFor(self, s_diveLift);
    }
    entityStrategyTapOn_TurnToWantedAngles(mind, self);
}

// 0x824925D8
static void entityStrategyTapOn_Step(Object* object, ActorMind* mind, ActorBody* body, Entity* entity,
                                      GameWorld* world)
{
    constexpr uint32_t kVehicleRunsBodyPhysics = 0x40000;
    TapOnStrategy* const self = Self(object);
    Entity* const vehicle = entity->ride;
    if (!vehicle)
        return;
    vehicle->ignoresWaterPush = 1;
    banjoactorStrategy_Step(object, mind, body, entity, world);
    self->jetThrust = 0.0f;
    if (vehicle->disabledCount > 0)
        return;
    if (!vehicle->specospyAction)
    {
        vehicle->wantsSpecospyAction = 1;
        Vehicle_SetSpecospyParams(vehicle, self->actionParams);
        return;
    }
    if (!vehicle->buoyancyListener)
    {
        vehicle->wantsBuoyancyListener = 1;
        return;
    }
    Vehicle_SetControllersOff(vehicle, 1);
    vehicle->vehicleState = (vehicle->vehicleState & ~kVehicleStateBits17To20) | kVehicleRunsBodyPhysics;
    vehicle->buoyancyScale = self->buoyancyScale;
    vehicle->buoyancyMode = self->buoyancyMode;
    self->flyHeight = kWaterOffset;
    const int32_t state = self->currentStrategy;
    if (state == kActorStrategyAttackFromVehicle || state == kActorStrategyAttackGunner ||
        state == kActorStrategyAttackKnockBack || state == kActorStrategyAttackKnockDown)
    {
        SpecospyActionBase* const action = Action(vehicle);
        action->throttle = 0.0f;
        action->hasInput = 1;
        action->stepsWithoutInput = 0;
    }
    bool done = false;
    switch (state)
    {
    case kActorStrategyAttackFromVehicle:
        entityStrategyTapOn_CircleTarget(mind, self);
        CountDown(&self->stateTime, entity->frameTime);
        if (self->stateTime == 0.0f)
            entityStrategyTapOn_PickAttack(self, mind, entity);
        break;
    case kActorStrategyAttackGunner:
        entityStrategyTapOn_RiseAndDrop(mind, self);
        self->stateTime += entity->frameTime;
        done = self->stateTime > kLongest;
        break;
    case kActorStrategyAttackKnockBack:
        entityStrategyTapOn_FaceTargetSwaying(mind, self);
        CountDown(&self->stateTime, entity->frameTime);
        done = self->stateTime == 0.0f;
        break;
    case kActorStrategyAttackKnockDown:
        entityStrategyTapOn_JumpAndDive(mind, self);
        self->stateTime += entity->frameTime;
        done = self->stateTime > kLongest;
        break;
    case kActorStrategyFar:
        done = FindTarget(self, mind) != nullptr;
        break;
    }
    if (done)
        actorStrategy_SetState(self, kActorStrategyAttackFromVehicle);
    for (VehicleBlockEntry* it = vehicle->blocks; it < vehicle->blocksEnd; ++it)
    {
        if (it->block->kind == kJetEngineKind)
            static_cast<VehicleBlockJetEngine*>(it->block)->driverThrustShare = self->jetThrust;
    }
}

// 0x82492888
static void entityStrategyTapOn_HandleMessage(Object* object, void* message)
{
    TapOnStrategy* const self = Self(object);
    Entity* const vehicle = self->entity->ride;
    banjoactorStrategy_HandleMessage(object, message);
    switch (static_cast<const WorldMessage*>(message)->type)
    {
    case kMsgActorWarped:
        actorStrategy_SetState(self, kActorStrategyAttackFromVehicle);
        break;
    case kObjMsgSceneBegin:
        if (self->isTarget)
            EnsureTargetBox(self->entity);
        if (vehicle)
            Vehicle_SetUpForStrategy(vehicle, 0);
        break;
    case kObjMsgBanjoSceneVehicleBreakUp:
        if (vehicle == static_cast<const WorldMessageObject*>(message)->object)
            Vehicle_SetUpForStrategy(vehicle, 0);
        break;
    }
}

// 0x82492928
static void entityStrategyTapOn_OnEnter(Object* object, int32_t state, int32_t old)
{
    TapOnStrategy* const self = Self(object);
    Entity* const entity = self->entity;
    switch (state)
    {
    case kActorStrategyAttackFromVehicle:
        self->stateTime = RandomBetween(self->minCircleTime, self->maxCircleTime);
        break;
    case kActorStrategyAttackGunner:
    case kActorStrategyAttackKnockDown:
        self->stateStep = 0;
        self->stateTime = 0.0f;
        break;
    case kActorStrategyAttackKnockBack:
        self->stateStep = 0;
        self->stateTime = RandomBetween(self->minKnockBackTime, self->maxKnockBackTime);
        break;
    case kActorStrategyFar:
        if (Entity* const vehicle = entity->ride)
        {
            entity_strategy_TakeControls(vehicle, self->actionParams);
            vehicle->wantsBuoyancyListener = 1;
            const float angles[3] = {0.0f, -kHalfPi, 0.0f};
            Entity_RecordPastPosition(entity, FindShape(entity, self->startShapeId)->center, angles);
        }
        break;
    case kActorStrategyExitExclusionRegion:
        ++self->busyCount;
        break;
    default:
        actorStrategy_OnEnter(object, state, old);
        break;
    }
}

// 0x82492478
const ObjectClass* EntityStrategyTapOn_GetClass()
{
    static const ActorStrategyClass objectClass = {
        {entityStrategyTapOn_GetSize, entityStrategyTapOn_Init, entityStrategySpringBreak_Destroy,
         entityStrategyTapOn_HandleMessage, nullptr},
        entityStrategyTapOn_Step,
        ObjectClass_DoNothing,
        entityStrategyTapOn_OnEnter,
        entityStrategyFortress_OnLeave};
    return &objectClass;
}
