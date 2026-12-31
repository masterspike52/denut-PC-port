#include "game/actor_body_points.h"

#include <cstring>

#include "core/array.h"
#include "core/caff.h"
#include "core/inline_array.h"
#include "core/math.h"
#include "core/memory.h"
#include "game/asset_handlers.h"
#include "game/entity_math.h"
#include "game/model_instance.h"
#include "game/worlds.h"

namespace
{
constexpr int kModelSphereSlot = 10;      // ModelChunks 0x28
constexpr uint32_t kSphereListHeader = 8; // the entry count, then a word
constexpr uint32_t kSphereHitPoint = 1;   // an entry's flag

// The model's sphere list entries, or null.
const uint8_t* FirstSphere(const Entity* entity)
{
    const auto* const instance = reinterpret_cast<const ModelInstance*>(entity->model);
    if (!instance || !instance->asset)
        return nullptr;
    const auto* const chunks = reinterpret_cast<const ModelChunks*>(Caff_Pointer(instance->asset->parts));
    const auto* const list = static_cast<const uint8_t*>(chunks->chunks[kModelSphereSlot]);
    return list ? list + kSphereListHeader : nullptr;
}

// An entry's second byte is its size, 0 for the last.
const uint8_t* NextSphere(const uint8_t* entry)
{
    return entry[1] ? entry + entry[1] : nullptr;
}

bool IsHitPoint(const uint8_t* entry)
{
    uint32_t flags;
    std::memcpy(&flags, entry + 4, sizeof(flags));
    return entry[0] == 0 && (flags & kSphereHitPoint);
}

int16_t SphereId(const uint8_t* entry)
{
    int16_t id;
    std::memcpy(&id, entry + 2, sizeof(id));
    return id;
}
} // namespace

// 0x823AA0C8
ActorAttackPoints* actorBody_CreateAttackPoints(Entity* entity)
{
    const uint8_t* const first = FirstSphere(entity);
    int32_t count = 0;
    for (const uint8_t* entry = first; entry; entry = NextSphere(entry))
        count += IsHitPoint(entry);
    if (!count)
        return nullptr;

    // The items follow in the same block.
    auto* const points = static_cast<ActorAttackPoints*>(
        Mem_AllocZeroed(static_cast<uint32_t>(sizeof(ActorAttackPoints) + count * sizeof(ActorAttackPoints::Item))));
    if (!points)
        return nullptr;
    InlineArray_Init(&points->hits, sizeof(ActorAttackPointHit), 0, 0);
    points->pointCount = count;
    points->points = reinterpret_cast<ActorAttackPoints::Item*>(points + 1);
    ActorAttackPoints::Item* item = points->points;
    for (const uint8_t* entry = first; entry; entry = NextSphere(entry))
    {
        if (!IsHitPoint(entry))
            continue;
        item->isActive = 0;
        item->flags = 1;
        item->radiusScale = 1.0f;
        item->modelEntry = entry;
        ++item;
    }
    return points;
}

// 0x823AA230
void actorBody_StartAttackPoints(ActorAttackPoints* points, Entity* entity, int16_t kind, uint16_t flags, float scale)
{
    const EntityBones* bones = nullptr;
    if (entity->world && entity->model)
    {
        const auto* const instance = reinterpret_cast<const ModelInstance*>(entity->model);
        bones = static_cast<const EntityBones*>(instance->boneSlots[entity->world->frameIndex]);
    }
    for (int32_t i = 0; i < points->pointCount; ++i)
    {
        ActorAttackPoints::Item& item = points->points[i];
        if (SphereId(item.modelEntry) != kind)
            continue;
        if (!item.isActive)
        {
            Vec4 position;
            ModelSphere_GetCentreAndRadius(item.modelEntry, &entity->transform, bones, &position);
            Vector3_Store(item.position, position);
            item.isActive = 1;
            ++points->activeCount;
        }
        item.radiusScale = scale;
        item.flags = flags;
    }
}

// 0x823AA320
void actorBody_ForgetAttackPointHit(ActorAttackPoints* points, void* object)
{
    if (points->hits.end == points->hits.data)
        return;
    if (points->defersRemovals)
    {
        if (!points->deferredRemovals)
        {
            points->deferredRemovals = Array_Create(sizeof(void*), 4);
        }
        else
        {
            for (void** kept = reinterpret_cast<void**>(points->deferredRemovals->begin);
                 kept < reinterpret_cast<void**>(points->deferredRemovals->end); ++kept)
            {
                if (*kept == object)
                    return;
            }
        }
        *static_cast<void**>(Array_Push(&points->deferredRemovals)) = object;
        return;
    }
    for (auto* hit = InlineArray_Begin<ActorAttackPointHit>(points->hits);
         hit < InlineArray_End<ActorAttackPointHit>(points->hits); ++hit)
    {
        if (hit->entity == object)
        {
            InlineArray_RemoveUnordered(&points->hits, hit);
            return;
        }
    }
}

// 0x823AA400
int32_t actorBody_AddAttackPointHit(ActorAttackPoints* points, const Entity* entity, void* object)
{
    if (entity->world->background == object)
        return 1;
    for (auto* hit = InlineArray_Begin<ActorAttackPointHit>(points->hits);
         hit < InlineArray_End<ActorAttackPointHit>(points->hits); ++hit)
    {
        if (hit->entity == object)
            return 1;
    }
    auto* const hit = static_cast<ActorAttackPointHit*>(InlineArray_Push(&points->hits));
    hit->entity = static_cast<Entity*>(object);
    hit->time = 0.0f;
    return 1;
}

// 0x8227B290
void actorBody_EndAttackPoints(ActorBody* body, int16_t kind)
{
    ActorAttackPoints* const points = body->attackPoints;
    if (!points)
        return;
    for (int32_t i = 0; i < points->pointCount; ++i)
    {
        ActorAttackPoints::Item& item = points->points[i];
        if (SphereId(item.modelEntry) != kind || !item.isActive)
            continue;
        item.radiusScale = 1.0f;
        item.isActive = 0;
        item.flags = 1;
        --points->activeCount;
    }
    if (!points->activeCount)
    {
        points->hits.count = 0;
        points->hits.end = points->hits.data;
    }
}
