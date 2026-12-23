#include <algorithm>

#include "game/avatar_projectile.h"
#include "game/entity_states.h"
#include "game/entity_strategy_townsfolk.h"
#include "game/level_shapes.h"
#include "game/scene_control_common.h"
#include "game/script_conditions.h"
#include "game/vehicle_block.h"
#include "game/vehicle_block_grid.h"
#include "game/vehicle_block_messages.h"
#include "game/vehicle_spawn.h"
#include "game/world_query.h"

using namespace entity_strategy;
using actor_state::Flag;

namespace
{
constexpr float kExploreTime = 1.5f;
constexpr float kBoardTime = 1.0f;

struct PassengerStrategy : BanjoActorStrategy // 224 bytes on the Xbox
{
    int32_t showsIndicator;               // 0xA0, set while it shows its indicator
    int32_t onlyTalks;                    // 0xA4, set, being collected only makes it talk
    StrategySetupReturn setupReturn;      // 0xA8
    int32_t isCollected;                  // 0xB4, set once it's collected
    int32_t isDelivered;                  // 0xB8, set once its place is in the region it was collected for
    const LevelShape* destinationRegion;  // 0xBC, that region
    int32_t boardsAtOnce;                 // 0xC0, set, it boards at once
    const EntityAnimEntry* collectedAnim; // 0xC4, what its body plays as it's collected, or null
    AssetId collectedDialog;              // 0xC8, the dialog for that, or 0
    int32_t hasQueuedDialog;              // 0xCC, set once that is queued
    AssetId waitingGoals;                 // 0xD0, its goals while it waits, or 0
    AssetId homeGoals;                    // 0xD4, and at home, or 0
    float boardDelay;                     // 0xD8, the time until it gets in or out
    float reboardDelay;                   // 0xDC, the time before it will board again
};
struct PassengerParams : BanjoActorStrategyParams
{
    int32_t onlyTalks;            // 0x278
    char collectedAnimName[0x40]; // 0x27C
    AssetId collectedDialog;      // 0x2BC
    AssetId waitingGoals;         // 0x2C0
    AssetId homeGoals;            // 0x2C4
    int32_t vehicleRulesAsset;    // 0x2C8, not 0, its entity's driveRulesId
};
static_assert(sizeof(PassengerParams) == 0x2CC);

PassengerStrategy* Self(Object* object)
{
    return static_cast<PassengerStrategy*>(object);
}

// The vehicle's driver when it's one a passenger rides with.
const Entity* RideDriver(const Entity* vehicle)
{
    constexpr uint8_t kEntityKind2 = 2;
    const Entity* const driver = Common_util_82200AA0(vehicle);
    return driver && (driver->entityKind == kEntityKind2 || Common_util_82206CB0(driver)) ? driver : nullptr;
}

// Whether the seat by it is free on a slow vehicle, upright as its driver's.
bool SeatWaits(const PassengerStrategy* self, const Entity* entity)
{
    constexpr uint32_t kBlockFlag1 = 1;
    constexpr float kMostSpeed = 10.0f;
    constexpr float kLeastUpDot = 0.95f;
    const Entity* const vehicle = entity->boardingVehicle;
    const Entity_C40* const seat = entity->boardingSeat;
    if (!vehicle || !seat || !seat->firstPoint || seat->isDriverSeat || (seat->flags & kBlockFlag1) || self->reboardDelay != 0.0f)
        return false;
    const Entity* const driver = RideDriver(vehicle);
    if (!driver || actor_state::Length3(vehicle->velocity) > kMostSpeed)
        return false;
    return Dot3(kBlockTurnYAxes[seat->turn], kBlockTurnYAxes[driver->seat->turn]) > kLeastUpDot;
}

// Queues the asset's goals, or the named action's when there is none.
void PlayAssetOrAction(Entity_AC4* mind, const AssetId* asset, const char* name)
{
    if (*asset)
        Common_util_8225B268(mind, asset);
    else
        PlayAction(mind, name);
}
} // namespace

// 0x8248CF60
static void entityStrategyPassenger_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(PassengerStrategy);
    sizes->paramsSize = sizeof(PassengerParams);
}

// 0x8248D008
static int32_t entityStrategyPassenger_Init(Object* object, const ObjCreateParams* params)
{
    constexpr uint32_t kObjectFlag1 = 1;
    PassengerStrategy* const self = Self(object);
    const auto* const own = static_cast<const PassengerParams*>(params);
    Entity* const entity = self->entity;
    const EntityAC8* const body = entity->body;
    self->onlyTalks = own->onlyTalks;
    self->collectedAnim = Common_util_8229BE40(body->entity, own->collectedAnimName, body->hasAnimationSuffix ? body->animationSuffix : nullptr);
    self->collectedDialog = own->collectedDialog;
    self->waitingGoals = own->waitingGoals;
    self->homeGoals = own->homeGoals;
    self->setupReturn = StrategySetupReturn{};
    entity->typeBits |= kObjectFlag1;
    if (own->vehicleRulesAsset)
        entity->driveRulesId = own->vehicleRulesAsset;
    return 1;
}

// 0x8248D0A8
static void entityStrategyPassenger_Destroy(Object* object)
{
    Common_util_823D4038(Self(object));
}

// 0x8248D938. Queues its dialog, once, and has the strategy follow it; whether it did.
static bool entityStrategyPassenger_shared(PassengerStrategy* self, int32_t state)
{
    if (!self->collectedDialog || self->hasQueuedDialog)
        return false;
    self->stalledStrategy = state;
    scene_control::QueueDialog(self->entity->world, &self->collectedDialog);
    self->hasQueuedDialog = 1;
    return true;
}

// 0x8248D0B0
static void entityStrategyPassenger_Slot5(Object* object, Entity_AC4* mind, EntityAC8* body, Entity* entity,
                                          GameWorld* world)
{
    PassengerStrategy* const self = Self(object);
    self->showsIndicator = 0;
    banjoactorStrategy_Slot5(object, mind, body, entity, world);
    if (Common_util_821EFE20(self) && self->isCollected && entity->ride && self->currentStrategy != kActorStrategyExitVehicle)
        actorStrategy_SetState(self, kActorStrategyExitVehicle);
    Entity* const ride = entity->ride;
    switch (self->currentStrategy)
    {
    case kActorStrategyEnterPassengerSeat:
        if (HasGoals(mind) && entity->targetVehicle)
            self->showsIndicator = 1;
        else
            actorStrategy_SetState(self, kActorStrategyExploreDrive);
        break;
    case kActorStrategyExitVehicle:
        if (ride && !self->isCollected && RideDriver(ride))
            actorStrategy_SetState(self, kActorStrategyExploreDrive);
        else if (HasGoals(mind))
            break;
        else if (ride)
            PlayAction(mind, "passenger_getout");
        else if (!self->isCollected || !entityStrategyPassenger_shared(self, kActorStrategyFar))
            actorStrategy_SetState(self, kActorStrategyFar);
        break;
    case kActorStrategyExploreDrive:
        if (!ride)
            actorStrategy_SetState(self, kActorStrategyFar);
        else if (RideDriver(ride))
            self->boardDelay = std::max(self->boardDelay, kExploreTime);
        else if (CountDown(&self->boardDelay, entity->frameTime))
            actorStrategy_SetState(self, kActorStrategyExitVehicle);
        break;
    case kActorStrategyFar:
        if (self->isCollected)
        {
            actorStrategy_SetState(self, kActorStrategyHome);
            break;
        }
        if (ride)
        {
            actorStrategy_SetState(self, kActorStrategyExploreDrive);
            break;
        }
        CountDown(&self->reboardDelay, entity->frameTime);
        if (!SeatWaits(self, entity))
        {
            self->boardDelay = std::max(self->boardDelay, kBoardTime);
        }
        else if (self->boardsAtOnce || CountDown(&self->boardDelay, entity->frameTime))
        {
            entity->targetVehicle = entity->boardingVehicle;
            actorStrategy_SetState(self, kActorStrategyEnterPassengerSeat);
            break;
        }
        if (!HasGoals(mind))
            PlayAssetOrAction(mind, &self->waitingGoals, "passenger_wait");
        self->showsIndicator = 1;
        break;
    case kActorStrategyHome:
        if (self->isDelivered && !Flag(body, kActorBodyFlagIsInVehicle) && Common_util_82242AC8(self, &self->setupReturn))
            break;
        if (!HasGoals(mind))
            PlayAssetOrAction(mind, &self->homeGoals, "passenger_home");
        break;
    case kActorStrategyKnockedDown:
        if (Flag(body, kActorBodyFlagIsStanding) && !Common_util_823D40A8(self))
            actorStrategy_SetState(self, kActorStrategyFar);
        break;
    case kActorStrategyReturnToSetupPosition:
        UsesStr_returntosetupposition(self, &self->setupReturn);
        break;
    default:
        break;
    }
}

// 0x8248D540. Puts its place on the ground of the region it was collected for.
static void entityStrategyPassenger_Slot6(Object* object, Entity_AC4*, EntityAC8*, Entity*, GameWorld* world)
{
    constexpr float kMargin = 6.0f;
    constexpr uint32_t kLayers = 26;
    constexpr uint32_t kMask = 4;
    PassengerStrategy* const self = Self(object);
    if (!self->destinationRegion || self->isDelivered)
        return;
    Vec4 min;
    Vec4 max;
    LevelShape_GetAabb(self->destinationRegion, &min, &max);
    Vec4 from = self->destinationRegion->center;
    from.y += kMargin;
    Vec4 to = from;
    to.y = min.y - kMargin;
    projectile::Query query(world);
    query.entry->collisionLayers = kLayers;
    if (Common_util_82241C30(query.entry, &from, &to, kMask, 1, 0) != 1)
    {
        self->destinationRegion = nullptr;
        return;
    }
    Entity* const entity = self->entity;
    entity->placedPosition[0] = to.x;
    entity->placedPosition[1] = to.y;
    entity->placedPosition[2] = to.z;
    self->isDelivered = 1;
}

// 0x8248D678
static void entityStrategyPassenger_HandleMessage(Object* object, void* message)
{
    constexpr int32_t kGoalFlag = 5;
    constexpr uint32_t kMostReturns = 3;
    constexpr float kReturnTime = 5.0f;
    constexpr int32_t kPassengerScene = 8;
    PassengerStrategy* const self = Self(object);
    Entity* const entity = self->entity;
    banjoactorStrategy_HandleMessage(object, message);
    switch (static_cast<const WorldMessage*>(message)->type)
    {
    case kObjMsgAvatarGetDrawIndicator:
    {
        auto* const ask = static_cast<BlockMessageDrawIndicator*>(message);
        ask->drawsArrow = self->showsIndicator || ask->showsHealth;
        break;
    }
    case kObjMsgActorGoalFlagSet:
        if (!self->isDelivered || static_cast<const WorldMessageGoalFlagSet*>(message)->goalFlag != kGoalFlag)
            break;
        if (self->setupReturn.blockedCount < kMostReturns)
            ++self->setupReturn.blockedCount;
        self->setupReturn.timeLeft = kReturnTime;
        break;
    case kObjMsgSceneActorHit:
        if (static_cast<const WorldMessageActorHit*>(message)->actor == entity && Common_util_821EFE20(self))
            actorStrategy_SetState(self, kActorStrategyKnockedDown);
        break;
    case kObjMsgSceneBegin:
        entity->unkC9C_actor = kPassengerScene;
        break;
    case kMsgBanjoActorKnockedOutOfVehicle:
        self->boardsAtOnce = 0;
        self->reboardDelay = kExploreTime;
        break;
    case kMsgBanjoChallengeStart:
        if (entity->world->level->gameRef & entity->gameRef)
            self->boardsAtOnce = 1;
        break;
    case kObjMsgBanjoChallengeCollectedObject:
        if (!self->onlyTalks)
        {
            self->isCollected = 1;
            self->destinationRegion = static_cast<const WorldMessageCollectedObject*>(message)->region;
        }
        if (self->collectedAnim)
        {
            WorldMessageCustomStateAnim play{};
            WorldMessage_Init(&play, kObjMsgActorPlayCustomStateAnimation);
            play.animEntry = self->collectedAnim;
            Send(entity->body, &play);
        }
        if (self->onlyTalks)
            entityStrategyPassenger_shared(self, kActorStrategyExploreDrive);
        break;
    default:
        break;
    }
}

// 0x8248D850
static void entityStrategyPassenger_Slot7(Object* object, int32_t state, int32_t old)
{
    PassengerStrategy* const self = Self(object);
    switch (state)
    {
    case kActorStrategyEnterPassengerSeat:
        self->boardsAtOnce = 0;
        PlayAction(Mind(self), "passenger_entervehicle");
        break;
    case kActorStrategyExitExclusionRegion:
        ++self->busyCount;
        break;
    case kActorStrategyExploreDrive:
        self->boardsAtOnce = 0;
        self->boardDelay = std::max(self->boardDelay, kExploreTime);
        break;
    case kActorStrategyFar:
        self->boardDelay = std::max(self->boardDelay, kBoardTime);
        break;
    case kActorStrategyReturnToSetupPosition:
        if (self->setupReturn.blockedCount)
            --self->setupReturn.blockedCount;
        break;
    default:
        actorStrategy_Slot7(object, state, old);
        break;
    }
}

// 0x8248CF78
const ObjectClass* EntityStrategyPassenger_GetClass()
{
    static const ActorStrategyClass objectClass = {
        {entityStrategyPassenger_GetSize, entityStrategyPassenger_Init, entityStrategyPassenger_Destroy,
         entityStrategyPassenger_HandleMessage, nullptr},
        entityStrategyPassenger_Slot5,
        entityStrategyPassenger_Slot6,
        entityStrategyPassenger_Slot7,
        actorStrategy_Slot8,
    };
    return &objectClass;
}
