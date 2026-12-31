#include "game/actor_drone.h"

#include "core/block_pool.h"
#include "core/memory.h"
#include "game/entity.h"
#include "game/script_conditions.h"
#include "game/world_path.h"
#include "game/worlds.h"

namespace
{
constexpr int32_t kObjMsgActorNoLongerInvulnerable = 94; // objMsgId_Actor_NoLongerInvulnerable
constexpr int32_t kObjMsgSceneActorStoppedDroning = 116; // objMsgId_Scene_ActorStoppedDroning
constexpr uint32_t kAllCounters = 63;
constexpr int kCounters = 6;

struct EntityMessage : WorldMessage
{
    Entity* entity;
};

// Whether the drone action kind leaves the counters alone.
bool KeepsCounters(uint16_t kind)
{
    return (kind >= 2 && kind <= 4) || kind == 6 || kind == 9 || kind == 11 || kind == 14;
}

// The entity's world.
GameWorld* EntityWorld(const Entity* entity)
{
    return reinterpret_cast<GameWorld*>(entity->world);
}

void SendToTargets(GameWorld* world, void* message)
{
    for (WorldActorEntry* entry = world->actors; entry < world->actorsEnd; ++entry)
        entry->actor->HandleMessage(message);
}

int32_t CountSet(const ActorBody* block)
{
    int32_t count = 0;
    for (int i = 0; i < kCounters; ++i)
    {
        if (block->invulnerableCounts[i])
            ++count;
    }
    return count;
}

// The Xbox counts the counters that are set but compares the count with the 63 mask, so the message never goes.
void StepCounters(ActorBody* block, uint32_t mask, int step)
{
    const int32_t before = CountSet(block);
    for (int i = 0; i < kCounters; ++i)
    {
        if (mask & 1)
            block->invulnerableCounts[i] = static_cast<uint8_t>(block->invulnerableCounts[i] + step);
    }
    const int32_t after = CountSet(block);
    if (before != static_cast<int32_t>(kAllCounters) || after == static_cast<int32_t>(kAllCounters))
        return;
    EntityMessage message;
    WorldMessage_Init(&message, kObjMsgActorNoLongerInvulnerable);
    message.entity = block->entity;
    SendToTargets(EntityWorld(block->entity), &message);
}
} // namespace

// 0x8227CE90
void Entity_PopDroneAction(Entity* entity)
{
    if (!entity->droneActions)
        return;
    if (!KeepsCounters(Entity_GetDroneActionKind(entity)))
        actorBody_RemoveInvulnerability(entity->body, kAllCounters);
    RingQueue_PopFront(entity->droneActions);
    RingQueue* const queue = entity->droneActions;
    if (queue->tail != queue->capacity)
    {
        if (!KeepsCounters(Entity_GetDroneActionKind(entity)))
            actorBody_AddInvulnerability(entity->body, kAllCounters);
        return;
    }
    Mem_Free(queue);
    entity->droneActions = nullptr;
    entity->isDroneDone = 0;
    EntityMessage message;
    WorldMessage_Init(&message, kObjMsgSceneActorStoppedDroning);
    message.entity = entity;
    SendToTargets(EntityWorld(entity), &message);
}

// 0x8227B060
void actorBody_RemoveInvulnerability(ActorBody* block, uint32_t mask)
{
    StepCounters(block, mask, -1);
}

// 0x8227B178
void actorBody_AddInvulnerability(ActorBody* block, uint32_t mask)
{
    StepCounters(block, mask, 1);
}

// 0x8227C4F0
Vec4 VelocityHistory_GetAverage(const ActorVelocityHistory* ring, int32_t count)
{
    constexpr int32_t kSize = 25;
    if (!ring->isFull && count > ring->nextIndex)
        count = ring->nextIndex;
    Vec4 sum{};
    if (count <= 0)
        return sum;
    int32_t index = ring->nextIndex - count;
    if (index < 0)
        index += kSize;
    for (int32_t i = 0; i < count; ++i)
    {
        sum.x += ring->velocities[index][0];
        sum.y += ring->velocities[index][1];
        sum.z += ring->velocities[index][2];
        index = index + 1 < kSize ? index + 1 : 0;
    }
    const float scale = 1.0f / static_cast<float>(count);
    return Vec4{sum.x * scale, sum.y * scale, sum.z * scale, 0.0f};
}

// 0x822D0A58. Starts the block at the path's first node, its point taken just short of the node's second point.
void WorldPathFollower_Init(WorldPathFollower* block, Entity* key, WorldPath* path)
{
    constexpr float kNearEnd = 0.999f; // flt_82109ACC
    WorldPathSegment* const node = *InlineArray_Begin<WorldPathSegment*>(path->segments);
    block->distance = 0.0f;
    block->entity = key;
    block->rank = 1;
    block->path = path;
    block->levelBlend = 0.5f;
    block->segment = node;
    block->levelPathBlend = 0.5f;
    block->lastFoundSegment = node;
    block->pathBlend = 0.0f;
    block->lapCount = 0;
    block->behindRange = 100.0f;
    block->isOnPath = 0;
    block->aimHeight = 0.0f;
    block->hasStarted = 0;
    block->segmentFraction = 0.0f;
    block->hasFinished = 0;
    block->aimFraction = kNearEnd;
    block->keepsLevelWithPlayers = 0;
    block->aimDistance = 2.5f;
    block->overtaking = 0;
    block->overtakenBy = 0;
    block->isRanked = 0;
    block->aimSegment = node;
    const WorldPathPoint* const after = node->next ? node->next->endPoint : node->endPoint;
    block->aimPoint =
        Vec4_CatmullRom(node->startPoint->innerPoint, node->startPoint->innerPoint, node->endPoint->innerPoint, after->innerPoint, kNearEnd);
    const float along = node->length * kNearEnd;
    const Vec4& start = node->startPoint->position;
    block->aimsByDistance = 0;
    block->aimPointOnSegment = Vec4{node->direction.x * along + start.x, node->direction.y * along + start.y,
                        node->direction.z * along + start.z, node->direction.w * along + start.w};
}

// 0x8227E2C0
void actorMind_SetPath(ActorMind* actor, WorldPath* path)
{
    WorldPath* const old = actor->path;
    if (old && old != path)
    {
        for (auto* it = InlineArray_Begin<WorldPathFollower*>(old->followers); it < InlineArray_End<WorldPathFollower*>(old->followers);
             ++it)
        {
            if ((*it)->entity == actor->entity)
            {
                Mem_Free(*it);
                InlineArray_Remove(&old->followers, it);
                --old->followerCount;
                break;
            }
        }
        actor->pathFollower = nullptr;
    }
    if (path)
    {
        auto* const slot = static_cast<WorldPathFollower**>(InlineArray_Push(&path->followers));
        *slot = static_cast<WorldPathFollower*>(Mem_Alloc(sizeof(WorldPathFollower)));
        WorldPathFollower_Init(*slot, actor->entity, path);
        ++path->followerCount;
        actor->pathFollower = *slot;
    }
    actor->path = path;
}
