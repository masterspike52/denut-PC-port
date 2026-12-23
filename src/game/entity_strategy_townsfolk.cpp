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
bool IsHelpless(const EntityAC8* body)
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

void AddProperty201D(const Entity* entity)
{
    constexpr uint32_t kProperty201D = 0x201D;
    const EntityAC8* const body = entity->body;
    if (void* const rigidBody = body->physicsKind ? entity->rigidBody : body->capsule->characterBody->rigidBody)
        hkpWorldObject_AddProperty(rigidBody, kProperty201D, 1);
}
} // namespace entity_strategy

// 0x82242B78
bool Group82242B78(const Entity_AC0* strategy, const StrategySetupReturn* record, float* extra)
{
    const float added = static_cast<float>(record->blockedCount) * kReturnRadiusPerCount;
    if (extra)
        *extra = added;
    const float radius = (record->radius <= 0.0f ? kReturnRadius : record->radius) + added;
    const Entity* const entity = strategy->entity;
    return DistanceSq(entity->position, SetupPosition(entity)) < radius * radius;
}

// 0x82242AC8
bool Common_util_82242AC8(Entity_AC0* strategy, StrategySetupReturn* record)
{
    if (CountDown(&record->timeLeft, strategy->entity->frameTime))
    {
        if (record->blockedCount)
            --record->blockedCount;
        record->timeLeft = kReturnTime;
    }
    if (Group82242B78(strategy, record, nullptr))
        return false;
    actorStrategy_SetState(strategy, kActorStrategyReturnToSetupPosition);
    return true;
}

// 0x823A54F0
void UsesStr_returntosetupposition(Entity_AC0* strategy, const StrategySetupReturn* record)
{
    Entity_AC4* const mind = Mind(strategy);
    if (HasGoals(mind))
        return;
    float extra;
    if (Group82242B78(strategy, record, &extra))
    {
        actorStrategy_SetState(strategy, kActorStrategyFar);
        return;
    }
    mind->extraReturnRadius = extra;
    PlayAction(mind, "returntosetupposition");
}

// 0x825423C8. None of its callers use the answer.
bool Common_util_825423C8(const Entity* entity, const Entity* by, const Entity* hitter)
{
    constexpr int32_t kShowdownTown = 1;
    if (entity->world->levelNumber != kShowdownTown)
        return false;
    const Entity* const local = Common_util_821F4D38(entity->world);
    if (!local)
        return false;
    const bool isLocal = by == local || hitter == local || (hitter && hitter == local->ride);
    return isLocal && local->targetBox;
}

// 0x823D40A8
bool Common_util_823D40A8(BanjoActorStrategy* strategy)
{
    Entity* const entity = strategy->entity;
    if (!strategy->hitDialog || !Common_util_822012A8(entity))
        return false;
    GameWorld* const world = entity->world;
    if (world->level->gameId || entity->isLeaving || entity->removalLink.prev)
        return false;
    const Entity* const hitter = entity->body->attacker;
    if (!hitter)
        return false;
    const Entity* const local = Common_util_821F4D38(world);
    if (!local || (hitter != local && hitter != local->ride))
        return false;
    DialogManager* const dialogs = world->level->dialogQueue;
    if (Common_util_821B4678(dialogs))
        return false;
    entity->leaveDelay = 1.0f;
    dialogs->levelLoadEntity = entity;
    scene_control::QueueDialog(world, &strategy->hitDialog);
    return true;
}
