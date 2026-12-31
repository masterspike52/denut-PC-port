#include "game/entity_math.h"
#include "game/entity_states.h"
#include "game/entity_strategy_vehicle.h"
#include "game/script_conditions.h"
#include "game/world_query.h"

using namespace entity_strategy;

namespace
{
constexpr int32_t kStateStand = 118; // the actorBodyStateId_ actorBody_ChangeState is given
constexpr uint32_t kBodyPlaced = 4;

// An entity it has been in, 12 bytes on the Xbox.
struct UsedVehicle : WorldLink
{
    Entity* vehicle; // 0x08
};

struct TestPCStrategy : BanjoActorStrategy // 200 bytes on the Xbox
{
    float targetRange;    // 0xA0, how near a target has to be
    int32_t exploreLimit; // 0xA4, how often it explores before it looks for a vehicle
    int32_t exploreCount; // 0xA8, and how often it has
    int32_t driveLimit;   // 0xAC, how often it stops driving before it goes on
    int32_t driveCount;   // 0xB0, and how often it has
    uint8_t unkB4[4];
    Entity* vehicle; // 0xB8, the vehicle it goes to
    uint8_t unkBC[4];
    WorldLink usedVehicles; // 0xC0, its next is the first UsedVehicle; nothing adds any
};

struct TestPCParams : BanjoActorStrategyParams
{
    float targetRange;  // 0x278
    float exploreLimit; // 0x27C
    float unk280;
};
static_assert(sizeof(TestPCParams) == 0x284);

TestPCStrategy* Self(Object* object)
{
    return static_cast<TestPCStrategy*>(object);
}

void ForgetUsed(TestPCStrategy* self)
{
    while (WorldLink* const link = self->usedVehicles.next)
    {
        UnlinkWorldLink(link);
        Mem_Free(link);
    }
}

// The level's first entity it hasn't been in that Vehicle_CountRiders lets through.
Entity* FindUnused(const TestPCStrategy* self, const Entity* entity)
{
    const InlineArray& entities = entity->world->level->vehicles;
    for (auto* it = InlineArray_Begin<Entity*>(entities); it < InlineArray_End<Entity*>(entities); ++it)
    {
        const WorldLink* link = self->usedVehicles.next;
        while (link && static_cast<const UsedVehicle*>(link)->vehicle != *it)
            link = link->next;
        if (!link && !Vehicle_CountRiders(*it, 2))
            return *it;
    }
    return nullptr;
}

bool HasGoal(const ActorMind* mind, int32_t type)
{
    for (const WorldLink* it = mind->goals.next; it; it = it->next)
    {
        if (reinterpret_cast<const ActorGoal*>(it)->type == type)
            return true;
    }
    return false;
}
} // namespace

// 0x82494448
static void entityStrategyTestPC_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(TestPCStrategy);
    sizes->paramsSize = sizeof(TestPCParams);
}

// 0x824944F0
static int32_t entityStrategyTestPC_Init(Object* object, const ObjCreateParams* objParams)
{
    TestPCStrategy* const self = Self(object);
    const auto* const params = static_cast<const TestPCParams*>(objParams);
    self->targetRange = params->targetRange;
    self->exploreLimit = static_cast<int32_t>(params->exploreLimit);
    self->exploreCount = 0;
    return 1;
}

// 0x82494518. The Xbox only frees the first, as it reads the next one after clearing the link.
static void entityStrategyTestPC_Destroy(Object* object)
{
    ForgetUsed(Self(object));
}

// 0x82494950. Finds a new target, near enough for targetRange and its search's radius.
static TargetBox* entityStrategyTestPC_FindNewTarget(const TestPCStrategy* self, ActorMind* mind, Entity* entity)
{
    constexpr float kRadius = 50.0f;
    DropTarget(mind);
    float distance;
    TargetBox* const found = TargetSearch_FindNearest(&entity->world->targets, entity, kRadius, &distance, self->targetKinds,
                                                       self->searchFlags, 0, -1, 0);
    if (!found)
        return nullptr;
    if ((self->searchRadius > 0.0f && distance > self->searchRadius) || distance > self->targetRange)
        return nullptr;
    actorMind_SetTarget(mind, found, 0);
    return found;
}

// 0x824946E0
static void entityStrategyTestPC_Step(Object* object, ActorMind* mind, ActorBody* body, Entity* entity,
                                       GameWorld* world)
{
    constexpr float kReach = 1.5f;
    TestPCStrategy* const self = Self(object);
    banjoactorStrategy_Step(object, mind, body, entity, world);
    switch (self->currentStrategy)
    {
    case kActorStrategyApproach:
    {
        const Entity* const vehicle = self->vehicle;
        if (HasGoals(mind) || !vehicle)
            break;
        const float reach = (vehicle->modelScale * vehicle->capsuleRadius * vehicle->scaleZ +
                             entity->modelScale * entity->capsuleRadius * entity->scaleZ) *
                            kReach;
        actorStrategy_SetState(self, DistanceSq(entity->position, vehicle->position) > reach ? kActorStrategyFar
                                                                                       : kActorStrategyExploreDrive);
        break;
    }
    case kActorStrategyExplore:
        if (!HasGoals(mind))
            actorStrategy_SetState(self, ++self->exploreCount > self->exploreLimit ? kActorStrategyApproach : kActorStrategyFar);
        break;
    case kActorStrategyExploreDrive:
        if (!HasGoals(mind))
            actorStrategy_SetState(self, ++self->driveCount > self->driveLimit ? kActorStrategyExploreDrive : kActorStrategyFar);
        break;
    case kActorStrategyFar:
        if (!HasGoals(mind))
            actorStrategy_SetState(self, kActorStrategyExplore);
        break;
    case kActorStrategyNear:
        if (actor_state::Flag(entity->body, kActorBodyFlagIsJumping) ||
            HasGoal(entity->mind, kActorGoalJumpToPoint) || HasGoal(entity->mind, kActorGoalTraverseClimbPole))
            break;
        if (entityStrategyTestPC_FindNewTarget(self, mind, entity))
            actorStrategy_SetState(self, kActorStrategyAttackKnockDown);
        else if (!HasGoals(mind))
            actorStrategy_SetState(self, kActorStrategyFar);
        break;
    }
}

// 0x824948F8
static void entityStrategyTestPC_HandleMessage(Object* object, void* message)
{
    TestPCStrategy* const self = Self(object);
    banjoactorStrategy_HandleMessage(object, message);
    if (static_cast<const WorldMessage*>(message)->type == kMsgBanjoChallengeNotifyFinish)
    {
        actorStrategy_SetState(self, kActorStrategyFar);
        self->enabledStrategy = kActorStrategyFar;
    }
}

// 0x82494A10. A vehicle it hasn't been in; once it has been in all, any.
static Entity* entityStrategyTestPC_ChooseUnusedVehicle(TestPCStrategy* self, const Entity* entity)
{
    if (Entity* const found = FindUnused(self, entity))
        return found;
    ForgetUsed(self);
    return FindUnused(self, entity);
}

// 0x82494598
static void entityStrategyTestPC_OnEnter(Object* object, int32_t state, int32_t old)
{
    TestPCStrategy* const self = Self(object);
    Entity* const entity = self->entity;
    ActorMind* const mind = entity->mind;
    switch (state)
    {
    case kActorStrategyApproach:
        self->vehicle = entityStrategyTestPC_ChooseUnusedVehicle(self, entity);
        if (!self->vehicle)
        {
            actorStrategy_SetState(self, kActorStrategyFar);
            break;
        }
        mind->destinations[mind->destinationIndex] = self->vehicle->position;
        mind->unk180[mind->destinationIndex] = 0.0f;
        PlayAction(mind, "approach");
        break;
    case kActorStrategyExplore:
        PlayAction(mind, "explore");
        break;
    case kActorStrategyExploreDrive:
        if (self->vehicle)
            PlayAction(mind, "drive");
        else
            actorStrategy_SetState(self, kActorStrategyFar);
        break;
    case kActorStrategyFar:
        if (actor_state::Flag(entity->body, kActorBodyFlagIsInVehicle))
            actorBody_ChangeState(entity->body, kStateStand);
        PlayAction(mind, "far");
        break;
    case kActorStrategyNear:
        PlayAction(mind, "near");
        break;
    case kActorStrategyExitExclusionRegion:
        ++self->busyCount;
        break;
    default:
        actorStrategy_OnEnter(object, state, old);
        break;
    }
}

// 0x82494460
const ObjectClass* EntityStrategyTestPC_GetClass()
{
    static const ActorStrategyClass objectClass = {
        {entityStrategyTestPC_GetSize, entityStrategyTestPC_Init, entityStrategyTestPC_Destroy,
         entityStrategyTestPC_HandleMessage, nullptr},
        entityStrategyTestPC_Step,
        ObjectClass_DoNothing,
        entityStrategyTestPC_OnEnter,
        actorStrategy_OnLeave};
    return &objectClass;
}

// 0x824940D8. Starts its state's action again each time it's through.
static void entityStrategyTestPathEngine_Step(Object* object, ActorMind* mind, ActorBody* body, Entity* entity,
                                               GameWorld* world)
{
    auto* const self = static_cast<ActorStrategy*>(object);
    banjoactorStrategy_Step(object, mind, body, entity, world);
    const int32_t state = self->currentStrategy;
    if (state != kActorStrategyEvade && state != kActorStrategyFar && state != kActorStrategyFollow &&
        state != kActorStrategyWait)
        return;
    if (state != kActorStrategyFar)
        FindTarget(self, Mind(self));
    if (!HasGoals(Mind(self)))
        actorStrategy_SetState(self, self->currentStrategy);
}

// 0x824941A0
static void entityStrategyTestPathEngine_OnEnter(Object* object, int32_t state, int32_t old)
{
    auto* const self = static_cast<ActorStrategy*>(object);
    switch (state)
    {
    case kActorStrategyEvade:
        PlayAction(Mind(self), "evade");
        break;
    case kActorStrategyFar:
        PlayAction(Mind(self), "far");
        break;
    case kActorStrategyFollow:
        PlayAction(Mind(self), "follow");
        break;
    case kActorStrategyWait:
        PlayAction(Mind(self), "wait");
        break;
    case kActorStrategyExitExclusionRegion:
        ++self->busyCount;
        break;
    default:
        actorStrategy_OnEnter(object, state, old);
        break;
    }
}

// 0x82494250. Puts the position on what is between just below it and 100 above, if that is elsewhere.
static bool entityStrategyTestPathEngine_LiftToSurface(const ActorStrategy* self, GameWorld* world, Vec4* position)
{
    constexpr float kLift = 0.05f;
    constexpr float kSame = 0.01f; // flt_821051C0
    Entity* const entity = self->entity;
    Vec4 from = *position;
    from.y -= kLift;
    Vec4 to = *position;
    to.y += 100.0f;
    bool moved = false;
    WorldQuery* const query = WorldQueries_ClaimQuery(world->queries);
    query->ignored.count = 0;
    query->ignored.end = query->ignored.data;
    *static_cast<Entity**>(InlineArray_Push(&query->ignored)) = entity;
    if (WorldQuery_CastRay(query, &from, &to, 0xFFFFFFFF, 0, 0))
    {
        const Vec4 hit = reinterpret_cast<const CastHit*>(query->results[0].hits->begin)->position;
        const Vec4 delta = Sub(*position, hit);
        if (std::fabs(delta.x) > kSame || std::fabs(delta.y) > kSame || std::fabs(delta.z) > kSame)
        {
            *position = hit;
            position->y += kLift;
            moved = true;
        }
    }
    query->ignored.count = 0;
    query->ignored.end = query->ignored.data;
    query->world->objectGrid.slotsInUse[query->slot] = 0;
    return moved;
}

// 0x82494378
static void entityStrategyTestPathEngine_LateStep(Object* object, ActorMind*, ActorBody*, Entity* entity,
                                               GameWorld* world)
{
    if (!(entity->bodyFlags & kBodyPlaced))
        return;
    Vec4 position = entity->position;
    if (!entityStrategyTestPathEngine_LiftToSurface(static_cast<ActorStrategy*>(object), world, &position))
        return;
    if (Entity_GetParentKind(entity))
        position = TransformPoint(position, entity->attachment->inverseParentFrame);
    entity->translation = position;
    entity->wantedPosition = position;
    entity->hasTransform = 0;
    Entity_UpdateTransform(entity);
}

// 0x82494048
const ObjectClass* EntityStrategyTestPathEngine_GetClass()
{
    static const ActorStrategyClass objectClass = {
        {banjoactorStrategy_GetSize, ObjectClass_ReturnOne, ObjectClass_DoNothing, banjoactorStrategy_HandleMessage,
         nullptr},
        entityStrategyTestPathEngine_Step,
        entityStrategyTestPathEngine_LateStep,
        entityStrategyTestPathEngine_OnEnter,
        actorStrategy_OnLeave};
    return &objectClass;
}
