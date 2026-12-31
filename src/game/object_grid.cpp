#include "game/object_grid.h"

#include <atomic>
#include <cmath>
#include <cstring>

#include "core/math.h"
#include "core/memory.h"
#include "game/entity.h"
#include "game/entity_math.h"
#include "game/level_shapes.h"
#include "game/script_conditions.h"
#include "game/worlds.h"

int32_t g_objectGridCellSize[3] = {10, 0, 0}; // 0x82D99034

namespace
{
// The avatar's own entry, which queries see whatever cells they cover.
ObjectGridEntry* AvatarEntry(void* avatar)
{
    return &static_cast<Entity*>(avatar)->gridEntry;
}

// Values below the origin round down a cell, then the cell is clamped to the range.
int32_t CellIndex(float position, int32_t origin, int32_t size, int32_t first, int32_t last)
{
    const float offset = position - static_cast<float>(origin);
    const float cells = (1.0f / static_cast<float>(size)) * offset;
    int32_t cell = static_cast<int32_t>(offset >= 0.0f ? cells : cells - 1.0f);
    if (cell < first)
        cell = first;
    if (cell >= last)
        cell = last;
    return cell - first;
}

int32_t PackCell(int32_t x, int32_t y, int32_t z)
{
    return static_cast<int32_t>((static_cast<uint32_t>(x) << 21) | ((static_cast<uint32_t>(y) & 0x3FF) << 11) |
                                (static_cast<uint32_t>(z) & 0x7FF));
}

ObjectGridBucket** Cell(ObjectGrid* grid, int32_t x, int32_t y, int32_t z)
{
    return &grid->cells[grid->range.yStride * y + grid->range.zStride * z + x];
}

// Takes the bucket's first free slot; the free count drops even when no slot was found.
void PlaceInBucket(ObjectGridBucket* bucket, ObjectGridEntry* entry)
{
    for (ObjectGridEntry*& slot : bucket->entries)
    {
        if (!slot)
        {
            slot = entry;
            break;
        }
    }
    --bucket->freeCount;
}

void AddToCell(ObjectGrid* grid, ObjectGridBucket** link, ObjectGridEntry* entry)
{
    for (ObjectGridBucket* bucket = *link; bucket; bucket = *link)
    {
        if (bucket->freeCount)
        {
            PlaceInBucket(bucket, entry);
            return;
        }
        link = &bucket->next;
    }
    auto* const bucket = static_cast<ObjectGridBucket*>(FixedPool_Alloc(&grid->bucketPool));
    std::memset(bucket, 0, sizeof(ObjectGridBucket));
    bucket->entries[0] = entry;
    bucket->freeCount = kObjectGridBucketSlots - 1;
    *link = bucket;
}

// A bucket left empty is unlinked and freed, which ends the cell's walk.
void RemoveFromCell(ObjectGrid* grid, ObjectGridBucket** link, const ObjectGridEntry* entry)
{
    for (ObjectGridBucket* bucket = *link; bucket; bucket = bucket->next)
    {
        for (ObjectGridEntry*& slot : bucket->entries)
        {
            if (slot == entry)
            {
                slot = nullptr;
                ++bucket->freeCount;
                break;
            }
        }
        if (bucket->freeCount == kObjectGridBucketSlots)
        {
            *link = bucket->next;
            bucket->freeCount = 0;
            FixedPool_Free(&grid->bucketPool, bucket);
            return;
        }
        link = &bucket->next;
    }
}

// The cell a coordinate falls in, unclamped; values below the origin round down a cell.
int32_t CellOf(float position, int32_t origin, int32_t size)
{
    const float offset = position - static_cast<float>(origin);
    const float cells = (1.0f / static_cast<float>(size)) * offset;
    return static_cast<int32_t>(offset < 0.0f ? cells - 1.0f : cells);
}
} // namespace

// 0x82395BA0. Without the world's bounds the grid covers -100 to 100 on each axis.
void ObjectGrid_ComputeCellExtents(GameWorld* world, int32_t* minCell, int32_t* maxCell, int32_t* counts,
                                   int32_t* origin)
{
    Vec4 min = world->lowCorner;
    Vec4 max = world->highCorner;
    if (!world->bounds.hasGridBounds)
    {
        min = {-100.0f, -100.0f, -100.0f, 0.0f};
        max = {100.0f, 100.0f, 100.0f, 0.0f};
    }
    for (int i = 0; i < 3; ++i)
        origin[i] = -(g_objectGridCellSize[i] / 2);
    const float minCoords[3] = {min.x, min.y, min.z};
    const float maxCoords[3] = {max.x, max.y, max.z};
    for (int i = 0; i < 3; ++i)
        minCell[i] = CellOf(minCoords[i], origin[i], g_objectGridCellSize[i]);
    for (int i = 0; i < 3; ++i)
        maxCell[i] = CellOf(maxCoords[i], origin[i], g_objectGridCellSize[i]);
    counts[0] = maxCell[0] - minCell[0] + 1;
    counts[1] = (maxCell[1] - minCell[1] + 1) * counts[0];
    counts[2] = (maxCell[2] - minCell[2] + 1) * counts[1];
}

// 0x823956F8. The Xbox's buckets are 128 bytes.
void ObjectGrid_Init(ObjectGrid* grid, GameWorld* world)
{
    ObjectGrid_ComputeCellExtents(world, grid->range.firstCell, grid->range.lastCell, &grid->range.yStride,
                                  grid->range.origin);
    const int32_t count = grid->range.cellCount;
    grid->cells = static_cast<ObjectGridBucket**>(Mem_AllocZeroed(sizeof(ObjectGridBucket*) * count));
    FixedPool_Init(&grid->bucketPool, sizeof(ObjectGridBucket), count / 4 + 16);
    grid->queryStamp = 0;
    grid->isInitialized = 1;
}

// 0x82201570. Touching boxes overlap.
bool Aabb_Overlaps(const Vec4* min, const Vec4* max, const Vec4* otherMin, const Vec4* otherMax)
{
    return !(max->x < otherMin->x || max->y < otherMin->y || max->z < otherMin->z || min->x > otherMax->x ||
             min->y > otherMax->y || min->z > otherMax->z);
}

// 0x82395768. The cells of the box's corners, relative to the range's first cell.
void ObjectGrid_AabbToCellRange(const ObjectGridRange* range, const Vec4* min, const Vec4* max, int32_t* minCode,
                                int32_t* maxCode)
{
    const float lows[3] = {min->x, min->y, min->z};
    const float highs[3] = {max->x, max->y, max->z};
    int32_t low[3];
    int32_t high[3];
    for (int axis = 0; axis < 3; ++axis)
    {
        const int32_t origin = range->origin[axis];
        const int32_t size = g_objectGridCellSize[axis];
        low[axis] = CellIndex(lows[axis], origin, size, range->firstCell[axis], range->lastCell[axis]);
        high[axis] = CellIndex(highs[axis], origin, size, range->firstCell[axis], range->lastCell[axis]);
    }
    *minCode = PackCell(low[0], low[1], low[2]);
    *maxCode = PackCell(high[0], high[1], high[2]);
}

// 0x823959D0. Each entry is seen once per query; the world's avatar is offered last, whatever its cells.
// False when the callback ended the query.
bool ObjectGrid_QueryAabb(ObjectGrid* grid, const Vec4* min, const Vec4* max, const int32_t* minCode,
                          const int32_t* maxCode, uint32_t types, ObjectGridCallback callback, int32_t slot,
                          void* context)
{
    const int32_t stamp = std::atomic_ref<int32_t>(grid->queryStamp).fetch_add(1) + 1;
    if (!grid->cells)
        return true;

    for (int32_t z = ObjectGrid_CellZ(*minCode); z <= ObjectGrid_CellZ(*maxCode); ++z)
    {
        for (int32_t y = ObjectGrid_CellY(*minCode); y <= ObjectGrid_CellY(*maxCode); ++y)
        {
            for (int32_t x = ObjectGrid_CellX(*minCode); x <= ObjectGrid_CellX(*maxCode); ++x)
            {
                for (ObjectGridBucket* bucket = *Cell(grid, x, y, z); bucket; bucket = bucket->next)
                {
                    for (ObjectGridEntry* entry : bucket->entries)
                    {
                        if (!entry || !(entry->typeBits & types) || entry->queryStamps[slot] == stamp)
                            continue;
                        entry->queryStamps[slot] = stamp;
                        if (Aabb_Overlaps(min, max, &entry->min, &entry->max) && !callback(entry, context))
                            return false;
                    }
                }
            }
        }
    }

    void* const avatar = grid->world->background;
    if (avatar && (AvatarEntry(avatar)->typeBits & types))
        return callback(AvatarEntry(avatar), context) != 0;
    return true;
}

// 0x82395EC8. Empty and out of the grid.
void ObjectGridEntry_Init(ObjectGridEntry* entry, void* owner)
{
    std::memset(entry, 0, sizeof(ObjectGridEntry));
    for (int32_t& stamp : entry->queryStamps)
        stamp = -1;
    entry->owner = owner;
    entry->minCode = -1;
    entry->maxCode = -1;
}

// 0x8222B7D0. Takes the entry out of the cells the codes cover.
void ObjectGrid_RemoveEntry(ObjectGrid* grid, ObjectGridEntry* entry, int32_t* minCode, int32_t* maxCode)
{
    if (ObjectGrid_CellX(*minCode) < 0)
        return;
    for (int32_t z = ObjectGrid_CellZ(*minCode); z <= ObjectGrid_CellZ(*maxCode); ++z)
    {
        for (int32_t y = ObjectGrid_CellY(*minCode); y <= ObjectGrid_CellY(*maxCode); ++y)
        {
            for (int32_t x = ObjectGrid_CellX(*minCode); x <= ObjectGrid_CellX(*maxCode); ++x)
                RemoveFromCell(grid, Cell(grid, x, y, z), entry);
        }
    }
    entry->minCode = -1;
    entry->maxCode = -1;
}

// 0x8222B950. Moves the entry to the cells its box covers now.
void ObjectGrid_UpdateEntry(ObjectGrid* grid, ObjectGridEntry* entry)
{
    int32_t minCode = 0;
    int32_t maxCode = 0;
    ObjectGrid_AabbToCellRange(&grid->range, &entry->min, &entry->max, &minCode, &maxCode);
    ObjectGrid_RemoveEntry(grid, entry, &entry->minCode, &entry->maxCode);
    for (int32_t z = ObjectGrid_CellZ(minCode); z <= ObjectGrid_CellZ(maxCode); ++z)
    {
        for (int32_t y = ObjectGrid_CellY(minCode); y <= ObjectGrid_CellY(maxCode); ++y)
        {
            for (int32_t x = ObjectGrid_CellX(minCode); x <= ObjectGrid_CellX(maxCode); ++x)
                AddToCell(grid, Cell(grid, x, y, z), entry);
        }
    }
    entry->minCode = minCode;
    entry->maxCode = maxCode;
}

// 0x8222BB58. The entries of the type whose boxes touch the cube around the point.
void ObjectGrid_QueryCube(ObjectGrid* grid, const Vec4* point, float radius, int32_t type, ObjectGridCallback callback,
                          int32_t slot, void* context)
{
    const Vec4 min{point->x - radius, point->y - radius, point->z - radius, 0.0f};
    const Vec4 max{point->x + radius, point->y + radius, point->z + radius, 0.0f};
    int32_t minCode = 0;
    int32_t maxCode = 0;
    ObjectGrid_AabbToCellRange(&grid->range, &min, &max, &minCode, &maxCode);
    ObjectGrid_QueryAabb(grid, &min, &max, &minCode, &maxCode, 1u << type, callback, slot, context);
}

// 0x82399258. Passes on the entries whose box centre is inside the polygon; the others keep the query going.
int32_t LevelShape_PolygonQueryFilter(void* entry, void* context)
{
    const auto* const box = static_cast<const ObjectGridEntry*>(entry);
    const auto* const query = static_cast<const LevelShapeQuery*>(context);
    const Vec4 centre{(box->max.x - box->min.x) * 0.5f + box->min.x, (box->max.y - box->min.y) * 0.5f + box->min.y,
                      (box->max.z - box->min.z) * 0.5f + box->min.z, (box->max.w - box->min.w) * 0.5f + box->min.w};
    if (!LevelShape_PolygonContainsPoint(query->shape, &centre, false))
        return 1;
    return query->callback(entry, query->context);
}

// 0x82398F20. Calls back for the grid entries of the type the shape may hold: those near a cylinder, inside a
// box's bounds, or near a polygon with their centre inside it.
void ObjectGrid_QueryLevelShape(GameWorld* world, const LevelShape* shape, uint8_t type,
                                ObjectGridCallback callback, void* context)
{
    ObjectGrid* const grid = &world->objectGrid;
    const int32_t slot = ObjectGrid_ClaimQuerySlot(grid);
    if (shape->type == kLevelShapeCylinder)
    {
        ObjectGrid_QueryCube(grid, &shape->center, shape->extents[2], type, callback, slot, context);
    }
    else if (shape->type == kLevelShapeBox)
    {
        const Vec4 half{shape->extents[0], shape->extents[1], shape->extents[2], 0.0f};
        const Vec4& centre = shape->center;
        const Vec4 min{centre.x - half.x, centre.y - half.y, centre.z - half.z, centre.w - half.w};
        const Vec4 max{centre.x + half.x, centre.y + half.y, centre.z + half.z, centre.w + half.w};
        int32_t minCode = 0;
        int32_t maxCode = 0;
        ObjectGrid_AabbToCellRange(&grid->range, &min, &max, &minCode, &maxCode);
        ObjectGrid_QueryAabb(grid, &min, &max, &minCode, &maxCode, 1u << type, callback, slot, context);
    }
    else if (shape->type == kLevelShapePolygon)
    {
        LevelShapeQuery query{shape, callback, context};
        ObjectGrid_QueryCube(grid, &shape->center, shape->boundingRadius, type, LevelShape_PolygonQueryFilter, slot, &query);
    }
    grid->slotsInUse[slot] = 0;
}

namespace
{
GameWorld* EntityWorld(const Entity* entity)
{
    return reinterpret_cast<GameWorld*>(entity->world);
}
} // namespace

// 0x8222BC70. Copies the shape and fits the box to it: radius across x and z, height axis.y up.
void TargetBox_SetShape(TargetBox* box, const TargetShape* shape, const Vec4* velocity)
{
    std::memcpy(&box->shape, shape, sizeof(TargetShape));
    box->velocity = *velocity;
    box->gridEntry.min = shape->base;
    box->gridEntry.max = shape->base;
    const float radius = shape->radius;
    box->gridEntry.min.z -= radius;
    box->gridEntry.min.x -= radius;
    box->gridEntry.max.x += radius;
    box->gridEntry.max.y += shape->axis.y;
    box->gridEntry.max.z += radius;
    ObjectGrid_UpdateEntry(&EntityWorld(box->entity)->objectGrid, &box->gridEntry);
}

// 0x823A0A78. Tells the world the box is going, takes it out of the grid and the list, then frees it.
void TargetBox_Destroy(InlineArray* boxes, TargetBox* box)
{
    GameWorld* world = EntityWorld(box->entity);
    WorldMessageTargetRemoved message;
    WorldMessage_Init(&message, kObjMsgSceneTargetRemoved);
    message.target = box;
    message.wasHidden = 0;
    World_SendToObjects(world, &message);
    WorldMessages_Post(world, &message);
    ObjectGrid_RemoveEntry(&world->objectGrid, &box->gridEntry, &box->gridEntry.minCode, &box->gridEntry.maxCode);

    auto* const end = InlineArray_End<WorldTargetEntry>(*boxes);
    for (auto* item = InlineArray_Begin<WorldTargetEntry>(*boxes); item < end; ++item)
    {
        if (item->target == box)
        {
            InlineArray_RemoveUnordered(boxes, item);
            break;
        }
    }
    Mem_Free(box);
}

// 0x823A0B18. Raises the box's removedCount; going up from 0 tells the world the target is gone, with wasHidden set.
void TargetBox_RaiseRemovedCount(TargetBox* box)
{
    if (!box->removedCount)
    {
        GameWorld* const world = EntityWorld(box->entity);
        WorldMessageTargetRemoved message;
        WorldMessage_Init(&message, kObjMsgSceneTargetRemoved);
        message.target = box;
        message.wasHidden = 1;
        World_SendToObjects(world, &message);
        WorldMessages_Post(world, &message);
    }
    ++box->removedCount;
}

// 0x823A0968. Makes a grid box for the entity and lists it; with setsEntityTarget set it replaces the entity's
// targetBox. An allegiance of 1 takes the entity's targetKind when that is set.
TargetBox* TargetBox_Create(InlineArray* boxes, Entity* entity, int32_t kind, int32_t unk, int32_t flags,
                                     const TargetShape* shape, int32_t setsEntityTarget, int32_t allegiance)
{
    auto* box = static_cast<TargetBox*>(Mem_Alloc(sizeof(TargetBox)));
    if (allegiance == 1 && entity->targetKind)
        allegiance = entity->targetKind;
    std::memset(box, 0, sizeof(TargetBox));
    box->entity = entity;
    box->kind = kind;
    box->unk10 = unk;
    box->flags = flags;
    box->targetedByCount = 0;
    box->allegiance = allegiance;
    ObjectGridEntry_Init(&box->gridEntry, box);
    box->gridEntry.typeBits |= 0x10;

    auto* item = static_cast<WorldTargetEntry*>(InlineArray_Push(boxes));
    item->target = box;
    item->kind = kind;

    if (setsEntityTarget)
    {
        if (entity->targetBox)
        {
            TargetBox_Destroy(&EntityWorld(entity)->targets, entity->targetBox);
            entity->targetBox = nullptr;
        }
        entity->targetBox = box;
    }
    static const Vec4 kNoVelocity = {0.0f, 0.0f, 0.0f, 0.0f}; // 0x82E2B730, made once from v77
    TargetBox_SetShape(box, shape, &kNoVelocity);
    return box;
}

namespace
{
// The point through the matrix's rows, its w taken as 1.
Vec4 TransformPoint(const Matrix44& m, const Vec4& p)
{
    return Vec4{p.x * m.r[0].x + p.y * m.r[1].x + p.z * m.r[2].x + m.r[3].x,
                p.x * m.r[0].y + p.y * m.r[1].y + p.z * m.r[2].y + m.r[3].y,
                p.x * m.r[0].z + p.y * m.r[1].z + p.z * m.r[2].z + m.r[3].z,
                p.x * m.r[0].w + p.y * m.r[1].w + p.z * m.r[2].w + m.r[3].w};
}
} // namespace

// 0x821E37E8. The entity's own grid shape (0x240 on the Xbox) placed in the world: the base point through transform,
// the height scaled by modelScale and scaleZ and turned by shapeRotation, and the radius scaled likewise.
void Entity_GetTargetShape(const Entity* entity, TargetShape* shape)
{
    const float scale = entity->modelScale * entity->scaleZ;
    std::memcpy(&shape->kind, entity->gridShapeBase, 0x10);
    const Vec4& height = entity->capsuleAxis;
    const Vec4 scaled{height.x * scale, height.y * scale, height.z * scale, 0.0f};
    shape->base = TransformPoint(entity->transform, entity->capsuleBase);
    shape->axis = Quat_Rotate(entity->shapeRotation, scaled);
    shape->radius = entity->capsuleRadius * scale;
}

// 0x82237268. A cylinder round the entity's world box, from its lowest corner to its highest and wide enough for
// every corner across x and z.
void Entity_GetBoundingCylinder(const Entity* entity, TargetShape* shape)
{
    constexpr int32_t kCylinder = 4;
    constexpr int32_t kShapeFlags = 0x40;
    Vec4 corners[8];
    avatar_GetWorldBoxCorners(entity, corners);
    const Vec4 middle{(entity->localBoxMin.x + entity->localBoxMax.x) * 0.5f, (entity->localBoxMin.y + entity->localBoxMax.y) * 0.5f,
                      (entity->localBoxMin.z + entity->localBoxMax.z) * 0.5f, (entity->localBoxMin.w + entity->localBoxMax.w) * 0.5f};
    Vec4 center = TransformPoint(entity->transform, middle);
    float low = corners[0].y;
    float high = low;
    float across = 0.0f;
    for (int i = 0; i < 8; ++i)
    {
        const float dx = center.x - corners[i].x;
        const float dz = center.z - corners[i].z;
        const float distance = dx * dx + dz * dz;
        if (i == 0)
        {
            across = distance;
            continue;
        }
        low = corners[i].y <= low ? corners[i].y : low;
        high = high >= corners[i].y ? high : corners[i].y;
        across = across >= distance ? across : distance;
    }
    center.y = low;
    shape->kind = kCylinder;
    shape->unk04 = kShapeFlags;
    shape->unk08 = 1;
    shape->base = center;
    shape->axis = Vec4{0.0f, high - low, 0.0f, 0.0f};
    shape->radius = std::sqrt(across);
}
