#include "game/entity_strategy_townsfolk.h"

#include "game/game_callback3.h"
#include "game/scene_control_common.h"
#include "game/ui.h"
#include "game/vehicle_spawn.h"

using namespace entity_strategy;
using actor_state::Flag;

// What the strategies of the people share.
namespace
{
constexpr float kReturnRadius = 4.0f;
constexpr float kReturnRadiusPerCount = 5.0f;
constexpr float kReturnTime = 5.0f;
} // namespace

namespace entity_strategy
{
bool IsHelpless(const ActorBody* body)
{
    constexpr uint8_t kPlaceWater = 2;
    constexpr uint8_t kPlaceAir = 3;
    if (Flag(body, kActorBodyFlagIsBeingHit) || Flag(body, kActorBodyFlagIsInKnockDown) ||
        Flag(body, kActorBodyFlagUnderSuckUpControl) || Flag(body, kActorBodyFlagIsBeingZapped) ||
        Flag(body, kActorBodyFlagIsFrozen))
    {
        return true;
    }
    const Entity* const entity = body->entity;
    return (entity->isProbeInWater || entity->isPartlySubmerged) && entity->navigationPlace != kPlaceWater && entity->navigationPlace != kPlaceAir;
}

void Entity_MarkForWarpPads(const Entity* entity)
{
    constexpr uint32_t kWarpsProperty = 0x201D;
    const ActorBody* const body = entity->body;
    if (void* const rigidBody = body->physicsKind ? entity->rigidBody : body->capsule->characterBody->rigidBody)
        hkpWorldObject_AddProperty(rigidBody, kWarpsProperty, 1);
}
} // namespace entity_strategy

// 0x82242B78
bool actorStrategy_IsNearSetupPosition(const ActorStrategy* strategy, const StrategySetupReturn* record, float* extra)
{
    const float added = static_cast<float>(record->blockedCount) * kReturnRadiusPerCount;
    if (extra)
        *extra = added;
    const float radius = (record->radius <= 0.0f ? kReturnRadius : record->radius) + added;
    const Entity* const entity = strategy->entity;
    return DistanceSq(entity->position, SetupPosition(entity)) < radius * radius;
}

// 0x82242AC8
bool actorStrategy_ReturnToSetupWhenAway(ActorStrategy* strategy, StrategySetupReturn* record)
{
    if (CountDown(&record->timeLeft, strategy->entity->frameTime))
    {
        if (record->blockedCount)
            --record->blockedCount;
        record->timeLeft = kReturnTime;
    }
    if (actorStrategy_IsNearSetupPosition(strategy, record, nullptr))
        return false;
    actorStrategy_SetState(strategy, kActorStrategyReturnToSetupPosition);
    return true;
}

// 0x823A54F0
void actorStrategy_StepReturnToSetupPosition(ActorStrategy* strategy, const StrategySetupReturn* record)
{
    ActorMind* const mind = Mind(strategy);
    if (HasGoals(mind))
        return;
    float extra;
    if (actorStrategy_IsNearSetupPosition(strategy, record, &extra))
    {
        actorStrategy_SetState(strategy, kActorStrategyFar);
        return;
    }
    mind->extraReturnRadius = extra;
    PlayAction(mind, "returntosetupposition");
}

// 0x825423C8. None of its callers use the answer.
bool Entity_WasHitByPlayerInShowdownTown(const Entity* entity, const Entity* by, const Entity* hitter)
{
    constexpr int32_t kShowdownTown = 1;
    if (entity->world->levelNumber != kShowdownTown)
        return false;
    const Entity* const local = World_GetLocalPlayerActor(entity->world);
    if (!local)
        return false;
    const bool isLocal = by == local || hitter == local || (hitter && hitter == local->ride);
    return isLocal && local->targetBox;
}

// 0x823D40A8
bool banjoactorStrategy_QueueHitDialog(BanjoActorStrategy* strategy)
{
    Entity* const entity = strategy->entity;
    if (!strategy->hitDialog || !Entity_IsGroupReleased(entity))
        return false;
    GameWorld* const world = entity->world;
    if (world->level->gameId || entity->isLeaving || entity->removalLink.prev)
        return false;
    const Entity* const hitter = entity->body->attacker;
    if (!hitter)
        return false;
    const Entity* const local = World_GetLocalPlayerActor(world);
    if (!local || (hitter != local && hitter != local->ride))
        return false;
    DialogManager* const dialogs = world->level->dialogQueue;
    if (Dialog_IsLinePlaying(dialogs))
        return false;
    entity->leaveDelay = 1.0f;
    dialogs->levelLoadEntity = entity;
    scene_control::QueueDialog(world, &strategy->hitDialog);
    return true;
}
