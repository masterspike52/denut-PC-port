#include "game/target_search.h"

#include <cfloat>
#include <cmath>

#include "game/entity.h"
#include "game/entity_math.h"
#include "game/level_shapes.h"
#include "game/object_grid.h"
#include "game/script_conditions.h"
#include "game/worlds.h"

namespace
{
constexpr float kPi = 3.1415927f;       // flt_82109804
constexpr uint8_t kGridTypeTarget = 4; // the grid's type for TargetBox boxes

// What Common_util_8239E058's callbacks share, 0x44 bytes on the Xbox.
struct TargetQuery
{
    Entity* entity;                  // 0x00
    const LevelShape* excludedShape; // 0x04, nothing in it is taken; always null here
    uint32_t kinds;                  // 0x08, the kinds
    uint32_t flags;                  // 0x0C, the flags
    int32_t team;                    // 0x10
    Vec4 position;                   // 0x20, the entity's position
    float radiusSq;                  // 0x30, the radius squared
    int32_t targetType;              // 0x34, the type
    int32_t maxPursuers;             // 0x38, the limit
    TargetBox* nearest;              // 0x3C, the nearest so far
    float nearestDistanceSq;         // 0x40, its distance squared
};

// What entityStrategySidekick_util hands its callback.
struct ShapeTargetQuery
{
    Entity* entity;                  // 0x00
    const LevelShape* shape;         // 0x04, the shape
    const LevelShape* excludedShape; // 0x08, the one kept out of, or null
    uint32_t kinds;                  // 0x0C, the kinds
    uint32_t flags;                  // 0x10, the flags
    int32_t team;                    // 0x14
    Vec4 position;                   // 0x20, the entity's position
    int32_t targetType;              // 0x30, the type
    int32_t maxPursuers;             // 0x34, the limit
    float radiusSq;                  // 0x38, the radius squared
    TargetBox* nearest;              // 0x3C, the nearest so far
    float nearestDistanceSq;         // 0x40, its distance squared
};

float DistanceSq(const Vec4& a, const Vec4& b)
{
    const float x = a.x - b.x;
    const float y = a.y - b.y;
    const float z = a.z - b.z;
    return x * x + y * y + z * z;
}

// Takes the box as the query's nearest if it isn't further than the one it has and passes the tests.
void TakeIfNearer(TargetQuery* query, TargetBox* box, float distanceSq)
{
    if (query->nearest && !(distanceSq <= query->nearestDistanceSq))
        return;
    if (!entityAvatarProjectileTorpedile_util_8239E478(query->entity, box, query->kinds, query->flags, query->team, 0,
                                                       query->maxPursuers, query->targetType))
        return;
    if (query->excludedShape && LevelShape_ContainsPoint(&box->shape.base, query->excludedShape))
        return;
    if (!entityAvatarProjectileTorpedile_util_8239E6F0(query->entity, box, query->flags))
        return;
    query->nearestDistanceSq = distanceSq;
    query->nearest = box;
}
} // namespace

// 0x8239E538
int32_t entityAvatarProjectileTorpedile_util_helper(const Entity* entity, const TargetBox* box, uint32_t flags,
                                                    int32_t team, int32_t unk2)
{
    const Entity* const target = box->entity;
    const bool isKind0 = box->kind == 0;
    if (box->removedCount > 0)
        return 0;
    if ((flags & 4) && !(box->flags & 1))
        return 0;
    if (!(flags & 8) && box->untargetableCount)
        return 0;
    if ((flags & 0x10) && isKind0 && (target->entityKind == 2 || Common_util_82206CB0(target)))
        return 0;
    if ((flags & 0x200) && (box->flags & 4))
        return 0;
    if ((flags & 0x400) && isKind0 && target->droneShape)
        return 0;
    if ((flags & 0x800) && isKind0 && (target->body->flags->flags32 & 4))
        return 0;
    if ((flags & 0x1000) && isKind0)
    {
        const TargetBox* const other = target->mind ? target->mind->target : nullptr;
        if (!other || other->entity != entity)
            return 0;
    }
    if ((flags & 0x2000) && box->unk10 <= unk2)
        return 0;
    if ((flags & 0x4000) && box->unk10 >= unk2)
        return 0;
    if ((flags & 0x10000) && isKind0 && !(target->body->flags->flags56 & 4))
        return 0;
    if ((box->flags & 0x20) && !(flags & 0x40000))
        return 0;
    if (flags & 0x80000)
        return 1;
    return (box->allegiance & team) == 0;
}

// 0x8239E478. Neither the entity itself nor what is attached to it is ever let through.
int32_t entityAvatarProjectileTorpedile_util_8239E478(Entity* entity, TargetBox* box, uint32_t kinds,
                                                      uint32_t flags, int32_t team, int32_t unk2, int32_t limit,
                                                      int32_t type)
{
    Entity* const target = box->entity;
    if (target == entity)
        return 0;
    EntityNode* const parent = target->node.parent;
    if (parent && parent->parent && Entity_FromNode(parent) == entity)
        return 0;
    if (type && target->tag != type)
        return 0;
    if (limit != -1 && box->targetedByCount > limit)
        return 0;
    if (!((1u << box->kind) & kinds))
        return 0;
    return entityAvatarProjectileTorpedile_util_helper(entity, box, flags, team, unk2) != 0;
}

// 0x8239E6F0
int32_t entityAvatarProjectileTorpedile_util_8239E6F0(Entity* entity, const TargetBox* box, uint32_t flags)
{
    if (flags & 0x20)
    {
        const Vec4 position = box->shape.base;
        const Vec4 toBox{position.x - entity->position.x, position.y - entity->position.y, position.z - entity->position.z,
                         position.w - entity->position.w};
        float yaw = 0.0f;
        Vector3_ToYaw(&yaw, toBox);
        const Vec4 point = Common_util_82208AE8(position, yaw + kPi, box->shape.radius);
        const int32_t how = ((flags & 0x100) ? 4 : 0) | ((flags & 0x40) ? 2 : 0);
        if (g_isReachableHook && !g_isReachableHook(entity, &point, how, nullptr))
            return 0;
    }
    if ((flags & 0x80) && !box->kind)
    {
        const LevelShape* const shape = box->entity->typeShape;
        const int32_t type = entity->tag;
        if (shape && (!type || !shape->objectType || shape->objectType == type))
            return 0;
    }
    return 1;
}

// 0x8239E970, Common_util_8239E058's grid callback
static int32_t Common_util_8239E970(void* entry, void* context)
{
    auto* const query = static_cast<TargetQuery*>(context);
    auto* const box = static_cast<TargetBox*>(static_cast<ObjectGridEntry*>(entry)->owner);
    const float distanceSq = DistanceSq(box->shape.base, query->position);
    if (distanceSq <= query->radiusSq)
        TakeIfNearer(query, box, distanceSq);
    return 1;
}

// 0x8239ECC8
void Common_util_helper_8239ECC8(const InlineArray* boxes, void* context)
{
    auto* const query = static_cast<TargetQuery*>(context);
    auto* const end = InlineArray_End<WorldTargetEntry>(*boxes);
    for (auto* it = InlineArray_Begin<WorldTargetEntry>(*boxes); it < end; ++it)
        TakeIfNearer(query, it->target, DistanceSq(it->target->shape.base, query->position));
}

// 0x8239E058
TargetBox* Common_util_8239E058(InlineArray* boxes, Entity* entity, float radius, float* distance,
                                     uint32_t kinds, uint32_t flags, int32_t team, int32_t limit, int32_t type)
{
    TargetQuery query{};
    query.entity = entity;
    query.kinds = kinds;
    query.flags = flags;
    query.team = team;
    query.position = entity->position;
    query.radiusSq = radius * radius;
    query.targetType = type;
    query.maxPursuers = limit;
    query.nearestDistanceSq = FLT_MAX;
    if (radius == 0.0f)
    {
        Common_util_helper_8239ECC8(boxes, &query);
    }
    else
    {
        ObjectGrid* const grid = &entity->world->objectGrid;
        const int32_t slot = Common_util_82230050(grid);
        Common_util_8222BB58(grid, &query.position, radius, kGridTypeTarget, Common_util_8239E970, slot, &query);
        grid->slotsInUse[slot] = 0;
    }
    if (query.nearest)
        *distance = std::sqrt(query.nearestDistanceSq);
    return query.nearest;
}

// 0x8239E140
TargetBox* entityStrategyTapOn_Slot5_helper_8239E140(Entity* entity, const Vec4* point, float* distance,
                                                          int32_t team)
{
    constexpr float kRadius = 10000000.0f;
    TargetQuery query{};
    query.entity = entity;
    query.kinds = 0x10;
    query.team = team;
    query.position = *point;
    query.radiusSq = kRadius * kRadius;
    query.targetType = 197;
    query.maxPursuers = -1;
    query.nearestDistanceSq = FLT_MAX;
    ObjectGrid* const grid = &entity->world->objectGrid;
    const int32_t slot = Common_util_82230050(grid);
    Common_util_8222BB58(grid, &query.position, kRadius, kGridTypeTarget, Common_util_8239E970, slot, &query);
    grid->slotsInUse[slot] = 0;
    if (query.nearest)
        *distance = std::sqrt(query.nearestDistanceSq);
    return query.nearest;
}

// 0x8239EB88, entityStrategySidekick_util's grid callback
static int32_t entityStrategySidekick_util_callback(void* entry, void* context)
{
    auto* const query = static_cast<ShapeTargetQuery*>(context);
    auto* const box = static_cast<TargetBox*>(static_cast<ObjectGridEntry*>(entry)->owner);
    if (!entityAvatarProjectileTorpedile_util_8239E478(query->entity, box, query->kinds, query->flags, query->team, 0,
                                                       query->maxPursuers, query->targetType))
        return 1;
    Vec4 middle = box->shape.base;
    middle.y += box->shape.axis.y * 0.5f;
    if (!LevelShape_ContainsPoint(&middle, query->shape))
        return 1;
    if (query->excludedShape && LevelShape_ContainsPoint(&middle, query->excludedShape))
        return 1;
    if (!entityAvatarProjectileTorpedile_util_8239E6F0(query->entity, box, query->flags))
        return 1;
    const float distanceSq = DistanceSq(middle, query->position);
    if (distanceSq <= query->radiusSq && (!query->nearest || distanceSq < query->nearestDistanceSq))
    {
        query->nearestDistanceSq = distanceSq;
        query->nearest = box;
    }
    return 1;
}

// 0x8239E2F0
TargetBox* entityStrategySidekick_util(Entity* entity, const LevelShape* shape, const LevelShape* excluded,
                                            float radius, float* distance, uint32_t kinds, uint32_t flags, int32_t team,
                                            int32_t limit, int32_t type)
{
    ShapeTargetQuery query{};
    query.entity = entity;
    query.shape = shape;
    query.excludedShape = excluded;
    query.kinds = kinds;
    query.flags = flags;
    query.team = team;
    query.position = entity->position;
    query.targetType = type;
    query.maxPursuers = limit;
    query.radiusSq = radius * radius;
    query.nearestDistanceSq = FLT_MAX;
    ObjectGrid_QueryLevelShape(entity->world, shape, kGridTypeTarget, entityStrategySidekick_util_callback, &query);
    if (query.nearest)
        *distance = std::sqrt(query.nearestDistanceSq);
    return query.nearest;
}

namespace
{
// What entityAvatarProjectileTorpedile_util hands its callback.
struct AimTargetQuery
{
    Entity* entity;                  // 0x00
    const LevelShape* excludedShape; // 0x04, nothing in it is taken; always null here
    uint32_t kinds;                  // 0x08, the kinds
    uint32_t flags;                  // 0x0C, the flags
    int32_t team;                    // 0x10
    Vec4 position;                   // 0x20, the position
    Vec4 direction;                  // 0x30, the direction
    float minCosine;                 // 0x40, the cosine of the angle
    int32_t targetType;              // 0x44, the type
    int32_t maxPursuers;             // 0x48, the limit
    TargetBox* best;                 // 0x4C, the best so far
    float bestCosine;                // 0x50, the cosine it's at
};
} // namespace

// 0x8239EA48
static int32_t entityAvatarProjectileTorpedile_util_callback(void* entry, void* context)
{
    auto* const query = static_cast<AimTargetQuery*>(context);
    auto* const box = static_cast<TargetBox*>(static_cast<ObjectGridEntry*>(entry)->owner);
    Vec4 middle = box->shape.base;
    middle.y += box->shape.axis.y * 0.5f;
    const Vec4 way = Vec3_Normalize(Vec4{middle.x - query->position.x, middle.y - query->position.y,
                                         middle.z - query->position.z, 0.0f});
    const float dot = way.x * query->direction.x + way.y * query->direction.y + way.z * query->direction.z;
    if (!(dot >= query->minCosine) || (query->best && !(dot >= query->bestCosine)))
        return 1;
    if (!entityAvatarProjectileTorpedile_util_8239E478(query->entity, box, query->kinds, query->flags, query->team, 0,
                                                       query->maxPursuers, query->targetType))
        return 1;
    if (query->excludedShape && LevelShape_ContainsPoint(&box->shape.base, query->excludedShape))
        return 1;
    if (!entityAvatarProjectileTorpedile_util_8239E6F0(query->entity, box, query->flags))
        return 1;
    query->bestCosine = dot;
    query->best = box;
    return 1;
}

// 0x8239E208
TargetBox* entityAvatarProjectileTorpedile_util(Entity* entity, const Vec4* position, const Vec4* direction,
                                                     float radius, float angle, float* found, uint32_t kinds,
                                                     uint32_t flags, int32_t team)
{
    AimTargetQuery query{};
    query.entity = entity;
    query.kinds = kinds;
    query.flags = flags;
    query.team = team;
    query.position = *position;
    query.direction = *direction;
    query.minCosine = Math_Cos_8221C298(angle);
    query.maxPursuers = -1;
    ObjectGrid* const grid = &entity->world->objectGrid;
    const int32_t slot = Common_util_82230050(grid);
    Common_util_8222BB58(grid, &query.position, radius, kGridTypeTarget, entityAvatarProjectileTorpedile_util_callback,
                         slot, &query);
    grid->slotsInUse[slot] = 0;
    if (query.best)
        *found = Math_Acos(query.bestCosine);
    return query.best;
}
