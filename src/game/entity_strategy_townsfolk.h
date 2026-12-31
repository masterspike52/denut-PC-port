#pragma once

#include <cstdint>

#include "core/asset_id.h"
#include "core/inline_array.h"
#include "core/math.h"
#include "game/actor_body.h"
#include "game/entity.h"
#include "game/entity_strategy.h"
#include "game/object_grid.h"
#include "game/scene_control_common.h"
#include "game/session.h"

// How far from where it was placed an actor may be, and the time until it goes back; 12 bytes on the Xbox.
struct StrategySetupReturn
{
    float timeLeft;        // 0x00, the time left
    float radius;          // 0x04, the radius, 4 when it's 0 or less
    uint32_t blockedCount; // 0x08, how often it was in the way there; each adds 5 to the radius
};

// Whether the strategy's entity is near where it was placed; extra gets what the record's count adds to the radius.
bool actorStrategy_IsNearSetupPosition(const ActorStrategy* strategy, const StrategySetupReturn* record, float* extra); // 0x82242B78
// Once the record's time runs out, sends the entity back if it's too far away; whether it did.
bool actorStrategy_ReturnToSetupWhenAway(ActorStrategy* strategy, StrategySetupReturn* record); // 0x82242AC8
// Steps kActorStrategyReturnToSetupPosition: walks back, then on to kActorStrategyFar.
void actorStrategy_StepReturnToSetupPosition(ActorStrategy* strategy, const StrategySetupReturn* record); // 0x823A54F0
// Queues its "actorhitdialog_" when the local player or its ride hit it; whether it did.
bool banjoactorStrategy_QueueHitDialog(BanjoActorStrategy* strategy); // 0x823D40A8
// Whether either is Showdown Town's local player, or the second their ride, while they have a target box.
bool Entity_WasHitByPlayerInShowdownTown(const Entity* entity, const Entity* by, const Entity* hitter); // 0x825423C8

namespace entity_strategy
{
// Whether the first player is there and has the progress flag; false for flag 0.
inline bool PlayerHasFlag(uint32_t flag)
{
    return flag && g_session.hasFirstPlayer && scene_control::HasFlag(g_session.players[0], flag);
}
// Gives the entity a target box with kBoxFlagHidden set unless it has one.
inline void Entity_EnsureHiddenTargetBox(const Entity* entity)
{
    constexpr int32_t kBoxFlagHidden = 0x20;
    if (entity->targetBox)
        return;
    ActorBody* const body = entity->body;
    body->targetFlags |= kBoxFlagHidden;
    if (body->entity->targetBox)
        body->entity->targetBox->flags |= kBoxFlagHidden;
    actorBody_AddTargetBox(body);
}
// Points the mind's destination there.
inline void SetDestination(ActorMind* mind, const Vec4& point)
{
    mind->destinations[mind->destinationIndex] = point;
    mind->unk180[mind->destinationIndex] = 0.0f;
}
// Where the entity was placed.
inline Vec4 SetupPosition(const Entity* entity)
{
    return Vec4{entity->placedPosition[0], entity->placedPosition[1], entity->placedPosition[2], 0.0f};
}
// The world's first object with the tag, or null.
inline Entity* FindByTag(const GameWorld* world, int32_t tag)
{
    auto* const end = InlineArray_End<WorldObjectEntry>(world->objects);
    for (auto* entry = InlineArray_Begin<WorldObjectEntry>(world->objects); entry < end; ++entry)
    {
        if (entry->type == tag)
            return reinterpret_cast<Entity*>(entry->object);
    }
    return nullptr;
}
// Puts property 0x201D on its body's hkpRigidBody.
void Entity_MarkForWarpPads(const Entity* entity);
// Whether it's off its own feet: something holds its body, or it's in a container.
inline bool IsHeld(const Entity* entity)
{
    return entity->isHeld || actor_state::Flag(entity->body, kActorBodyFlagIsInContainer);
}
// Down, frozen, being hit, zapped or sucked up, or in water its body isn't made for.
bool IsHelpless(const ActorBody* body);
} // namespace entity_strategy

const ObjectClass* EntityStrategyCoaster_GetClass();   // 0x821F4278
const ObjectClass* EntityStrategyCollector_GetClass(); // 0x8247D600
const ObjectClass* EntityStrategyGrunty_GetClass();    // 0x821D2900
const ObjectClass* EntityStrategyJinjo_GetClass();     // 0x82487D50
const ObjectClass* EntityStrategyMinjo_GetClass();     // 0x82489998
const ObjectClass* EntityStrategyNPC_GetClass();       // 0x82231850
const ObjectClass* EntityStrategyPassenger_GetClass(); // 0x8248CF78
const ObjectClass* EntityStrategyPlayer_GetClass();    // 0x8248DA00
const ObjectClass* EntityStrategyPolice_GetClass();    // 0x821F4DD0
const ObjectClass* EntityStrategySidekick_GetClass();  // 0x821F4698
const ObjectClass* EntityStrategyTownsfolk_GetClass(); // 0x822317C0
