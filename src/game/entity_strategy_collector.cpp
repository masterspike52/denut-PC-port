#include "core/asset_id.h"
#include "game/avatars_world_of_sport.h"
#include "game/engine.h"
#include "game/entity.h"
#include "game/entity_strategy_townsfolk.h"
#include "game/hud_indicators.h"
#include "game/named_assets.h"
#include "game/object_grid.h"
#include "game/objects.h"
#include "game/scene_control_common.h"
#include "game/script_conditions.h"

using namespace entity_strategy;
using actor_state::Flag;
using actor_state::Random;

namespace
{
constexpr float kHomeRadius = 4.0f;

struct CollectorStrategy : BanjoActorStrategy // 200 bytes on the Xbox
{
    int32_t collectedType;   // 0xA0, the object type it collects
    float collectRange;      // 0xA4, how near one must be
    AssetId waitingGoals;    // 0xA8, what it does until it has one
    AssetId collectedGoals;  // 0xAC, and once it does
    AssetId finishedGoals;   // 0xB0, and after goal flag 2
    int32_t indicator;       // 0xB4, the indicator the local players have on it, 0 for none
    int32_t hasCollected;    // 0xB8, set once it has one
    int32_t hasFinished;     // 0xBC, set by goal flag 2
    AssetId collectedDialog; // 0xC0, the dialog for that, or 0
    float searchDelay;       // 0xC4, the time until it looks again
};
struct CollectorParams : BanjoActorStrategyParams
{
    AssetId waitingGoals;         // 0x278
    AssetId collectedGoals;       // 0x27C
    AssetId finishedGoals;        // 0x280
    char collectedTypeName[0x40]; // 0x284
    float collectRange;           // 0x2C4
    AssetId collectedDialog;      // 0x2C8
};
static_assert(sizeof(CollectorParams) == 0x2CC);

struct WorldMessageBeginCollecting : WorldMessage // objMsgId_Banjo_Challenge_BeginCollecting, 12 bytes on the Xbox
{
    int32_t indicatorType;       // 0x04, the indicators' type
    HudIndicatorSet* indicators; // 0x08, and the set they go in
};

// What it looks for its object with.
struct CollectorQuery
{
    const CollectorStrategy* strategy; // 0x00
    const Entity* entity;              // 0x04
    Entity* nearest;                   // 0x08, the nearest so far
    float nearestDistance;             // 0x0C, how far that is
};

CollectorStrategy* Self(Object* object)
{
    return static_cast<CollectorStrategy*>(object);
}
bool IsHome(const Entity* entity)
{
    return DistanceSq(entity->position, SetupPosition(entity)) < kHomeRadius * kHomeRadius;
}
} // namespace

// 0x8247D5E8
static void entityStrategyCollector_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(CollectorStrategy);
    sizes->paramsSize = sizeof(CollectorParams);
}

// 0x8247D690
static int32_t entityStrategyCollector_Init(Object* object, const ObjCreateParams* params)
{
    CollectorStrategy* const self = Self(object);
    const auto* const own = static_cast<const CollectorParams*>(params);
    Entity* const entity = self->entity;
    entity->skipsTargetShape = 1;
    entity->targetShape = nullptr;
    entity->avoidedShape = nullptr;
    entity->typeShape = nullptr;
    self->waitingGoals = own->waitingGoals;
    self->collectedGoals = own->collectedGoals;
    self->finishedGoals = own->finishedGoals;
    self->searchDelay = Random();
    self->collectedType = ObjType_FindByName(own->collectedTypeName);
    self->collectRange = own->collectRange;
    self->collectedDialog = own->collectedDialog;
    return 1;
}

// 0x8247DCB0. In the test track world only what isn't below it counts.
static int32_t entityStrategyCollector_KeepNearest(void* entry, void* context)
{
    constexpr uint32_t kCountsAsCollected = 1;
    auto* const query = static_cast<CollectorQuery*>(context);
    auto* const other = static_cast<Entity*>(static_cast<ObjectGridEntry*>(entry)->owner);
    if (!(other->typeBits & kCountsAsCollected) || other->tag != query->strategy->collectedType)
        return 1;
    const float distance = Distance(query->entity->position, other->position);
    const bool below = g_loadedDlcCount > 0 && Movie_SameAsset(&g_dlcTestTrackLevelId, other->world) &&
                       query->entity->position.y > other->position.y;
    if (distance >= query->strategy->collectRange || below || (query->nearest && distance >= query->nearestDistance))
        return 1;
    query->nearestDistance = distance;
    query->nearest = other;
    return 1;
}

// 0x8247DBA0. Looks for its object nearby and tells the world that it's collected; whether there was one.
static bool entityStrategyCollector_CollectNearest(const CollectorStrategy* self, const Entity* entity,
                                                 GameWorld* world)
{
    constexpr int32_t kGridTypeAny = 0;
    CollectorQuery query = {self, entity, nullptr, 0.0f};
    ObjectGrid* const grid = &world->objectGrid;
    const int32_t slot = ObjectGrid_ClaimQuerySlot(grid);
    ObjectGrid_QueryCube(grid, &entity->position, self->collectRange, kGridTypeAny, entityStrategyCollector_KeepNearest, slot,
                         &query);
    grid->slotsInUse[slot] = 0;
    if (!query.nearest)
        return false;
    // The Xbox leaves what follows the object unset.
    WorldMessageCollectedObject message{};
    WorldMessage_Init(&message, kObjMsgBanjoChallengeCollectedObject);
    message.object = reinterpret_cast<WorldEntityObject*>(query.nearest);
    WorldMessages_Post(world, &message);
    if (self->collectedDialog)
        scene_control::QueueDialog(world, &self->collectedDialog);
    return true;
}

// 0x8247D758
static void entityStrategyCollector_Step(Object* object, ActorMind* mind, ActorBody* body, Entity* entity,
                                          GameWorld* world)
{
    CollectorStrategy* const self = Self(object);
    banjoactorStrategy_Step(object, mind, body, entity, world);
    switch (self->currentStrategy)
    {
    case kActorStrategyFar:
        if (!IsHome(entity))
        {
            actorStrategy_SetState(self, kActorStrategyReturnToSetupPosition);
            break;
        }
        if (self->hasCollected)
        {
            actorStrategy_SetState(self, kActorStrategyNear);
            break;
        }
        self->searchDelay -= entity->frameTime;
        if (self->searchDelay <= 0.0f)
        {
            self->searchDelay += 1.0f;
            if (entityStrategyCollector_CollectNearest(self, entity, world))
            {
                actorStrategy_SetState(self, kActorStrategyNear);
                self->hasCollected = 1;
                break;
            }
        }
        if (!HasGoals(mind) && self->waitingGoals)
            actorMind_AppendGoalsFromAsset(mind, &self->waitingGoals);
        break;
    case kActorStrategyKnockedDown:
        if (Flag(body, kActorBodyFlagIsStanding) && !banjoactorStrategy_QueueHitDialog(self))
            actorStrategy_SetState(self, kActorStrategyFar);
        break;
    case kActorStrategyNear:
        if (self->indicator)
        {
            HudIndicators_RemoveForLocalPlayers(entity, nullptr, nullptr);
            self->indicator = 0;
        }
        if (!IsHome(entity))
            actorStrategy_SetState(self, kActorStrategyReturnToSetupPosition);
        else if (HasGoals(mind))
            break;
        else if (!self->hasFinished && self->collectedGoals)
            actorMind_AppendGoalsFromAsset(mind, &self->collectedGoals);
        else if (self->finishedGoals)
            actorMind_AppendGoalsFromAsset(mind, &self->finishedGoals);
        break;
    case kActorStrategyReturnToSetupPosition:
        if (HasGoals(mind))
            break;
        if (IsHome(entity))
            actorStrategy_SetState(self, kActorStrategyFar);
        else
            PlayAction(mind, "returntosetupposition");
        break;
    default:
        break;
    }
}

// 0x8247DA20
static void entityStrategyCollector_HandleMessage(Object* object, void* message)
{
    constexpr int32_t kGoalFlag = 2;
    CollectorStrategy* const self = Self(object);
    Entity* const entity = self->entity;
    banjoactorStrategy_HandleMessage(object, message);
    switch (static_cast<const WorldMessage*>(message)->type)
    {
    case kObjMsgActorGoalFlagSet:
        if (static_cast<const WorldMessageGoalFlagSet*>(message)->goalFlag == kGoalFlag)
            self->hasFinished = 1;
        break;
    case kObjMsgSceneActorHit:
        if (static_cast<const WorldMessageActorHit*>(message)->actor == entity && actorStrategy_CanChangeStrategy(self))
            actorStrategy_SetState(self, kActorStrategyKnockedDown);
        break;
    case kObjMsgSceneAvatarRemoved:
        if (static_cast<const WorldMessageObject*>(message)->object != entity)
            break;
        if (self->indicator)
            HudIndicators_RemoveForLocalPlayers(entity, nullptr, nullptr);
        self->indicator = 0;
        break;
    case kObjMsgBanjoChallengeBeginCollecting:
    {
        const auto* const begin = static_cast<const WorldMessageBeginCollecting*>(message);
        if (!(entity->world->level->gameRef & entity->gameRef))
            break;
        if (begin->indicatorType)
            HudIndicators_AddForLocalPlayers(entity, nullptr, begin->indicatorType, nullptr);
        self->indicator = begin->indicatorType;
        break;
    }
    default:
        break;
    }
}

// 0x8247DB48
static void entityStrategyCollector_OnEnter(Object* object, int32_t state, int32_t old)
{
    switch (state)
    {
    case kActorStrategyFar:
    case kActorStrategyNear:
        break;
    case kActorStrategyExitExclusionRegion:
        ++Self(object)->busyCount;
        break;
    default:
        actorStrategy_OnEnter(object, state, old);
        break;
    }
}

// 0x8247D600
const ObjectClass* EntityStrategyCollector_GetClass()
{
    static const ActorStrategyClass objectClass = {
        {entityStrategyCollector_GetSize, entityStrategyCollector_Init, ObjectClass_DoNothing,
         entityStrategyCollector_HandleMessage, nullptr},
        entityStrategyCollector_Step,
        ObjectClass_DoNothing,
        entityStrategyCollector_OnEnter,
        actorStrategy_OnLeave,
    };
    return &objectClass;
}
