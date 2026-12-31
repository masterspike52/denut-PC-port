#pragma once

#include <cstdint>

#include "core/inline_array.h"
#include "core/math.h"
#include "core/thread_registry.h"
#include "game/fixed_pool.h"

struct GameWorld;

// Something the grid holds, 0xA0 bytes on the Xbox; ObjectGridEntry_Init sets it up empty.
struct ObjectGridEntry
{
    Vec4 min;
    Vec4 max;
    int32_t minCode;          // 0x20, the cell code of min, -1 while it's not in the grid
    int32_t maxCode;          // 0x24, of max
    void* owner;              // 0x28, its owner
    uint32_t typeBits;        // 0x2C, the type bits a query must share with it
    uint32_t skipsAutoUpdate; // 0x30
    int32_t queryStamps[kThreadSlotCount]; // 0x34, per query slot, the stamp of the last query that saw it
};

constexpr int kObjectGridBucketSlots = 30;

// A grid cell's entries, 128 bytes on the Xbox; full buckets chain on through next.
struct ObjectGridBucket
{
    int32_t freeCount;                                // 0x00, the free slots
    ObjectGridEntry* entries[kObjectGridBucketSlots]; // 0x04
    ObjectGridBucket* next;                           // 0x7C
};

// The cells the grid covers, per axis x, y, z.
struct ObjectGridRange
{
    int32_t firstCell[3]; // 0x00, the first cell
    int32_t lastCell[3];  // 0x0C, the last cell
    int32_t yStride;      // 0x18, the cells in a row of y
    int32_t zStride;      // 0x1C, in a slice of z
    int32_t cellCount;    // 0x20
    int32_t origin[3];    // 0x24, the origin
};

// The world's object grid, at 0x928 in a world; offsets in comments are the Xbox's.
struct ObjectGrid
{
    GameWorld* world;         // 0x00, the world
    uint32_t isInitialized;   // 0x04
    ObjectGridRange range;    // 0x08
    ObjectGridBucket** cells; // 0x38, the cells, x fastest
    int32_t queryStamp;       // 0x3C, raised by each query
    FixedPool bucketPool;     // 0x40, the buckets
    uint8_t slotsInUse[kThreadSlotCount]; // 0x7C, one per thread slot; ObjectGrid_ClaimQuerySlot claims a free one per query
};

// Called for each entry a query finds; returning 0 ends the query.
using ObjectGridCallback = int32_t (*)(void* entry, void* context);

extern int32_t g_objectGridCellSize[3]; // the cell size per axis; Game_InitState sets it

// A cell code packs x in the top 11 bits, y in the next 10 and z in the low 11.
inline int32_t ObjectGrid_CellX(int32_t code)
{
    return code >> 21;
}

inline int32_t ObjectGrid_CellY(int32_t code)
{
    return static_cast<int32_t>(static_cast<uint32_t>(code) << 11) >> 22;
}

inline int32_t ObjectGrid_CellZ(int32_t code)
{
    return static_cast<int32_t>(static_cast<uint32_t>(code) << 21) >> 21;
}

bool Aabb_Overlaps(const Vec4* min, const Vec4* max, const Vec4* otherMin, const Vec4* otherMax); // 0x82201570
void ObjectGrid_ComputeCellExtents(GameWorld* world, int32_t* minCell, int32_t* maxCell, int32_t* counts,
                                   int32_t* origin);      // 0x82395BA0
void ObjectGrid_Init(ObjectGrid* grid, GameWorld* world); // 0x823956F8
void ObjectGrid_AabbToCellRange(const ObjectGridRange* range, const Vec4* min, const Vec4* max, int32_t* minCode,
                                int32_t* maxCode); // 0x82395768
// The Xbox passes the world and the range, and reaches the cells and the stamp past the range.
bool ObjectGrid_QueryAabb(ObjectGrid* grid, const Vec4* min, const Vec4* max, const int32_t* minCode,
                          const int32_t* maxCode, uint32_t types, ObjectGridCallback callback, int32_t slot,
                          void* context); // 0x823959D0
void ObjectGridEntry_Init(ObjectGridEntry* entry, void* owner);                                // 0x82395EC8
void ObjectGrid_RemoveEntry(ObjectGrid* grid, ObjectGridEntry* entry, int32_t* minCode, int32_t* maxCode); // 0x8222B7D0
void ObjectGrid_UpdateEntry(ObjectGrid* grid, ObjectGridEntry* entry);                            // 0x8222B950
void ObjectGrid_QueryCube(ObjectGrid* grid, const Vec4* point, float radius, int32_t type, ObjectGridCallback callback,
                          int32_t slot, void* context); // 0x8222BB58

// What LevelShape_PolygonQueryFilter gets: the polygon, then the callback it passes entries on to and its context.
struct LevelShape;
struct LevelShapeQuery
{
    const LevelShape* shape;     // 0x00
    ObjectGridCallback callback; // 0x04
    void* context;               // 0x08
};
int32_t LevelShape_PolygonQueryFilter(void* entry, void* context); // 0x82399258
void ObjectGrid_QueryLevelShape(GameWorld* world, const LevelShape* shape, uint8_t type,
                                ObjectGridCallback callback, void* context); // 0x82398F20

// The shape an entity's grid box copies, 0x40 bytes on the Xbox.
struct TargetShape
{
    int32_t kind; // 0x00
    int32_t unk04;
    int32_t unk08;
    uint8_t unk0C[4];
    Vec4 base;    // 0x10, the base point
    Vec4 axis;    // 0x20, its y is the height above the base
    float radius; // 0x30, the radius across x and z
};

// A box in the world's object grid tied to an entity, 288 bytes on the Xbox; type bit 0x10.
struct Entity;
struct TargetBox
{
    Entity* entity;            // 0x00, the entity
    int32_t kind;              // 0x04, the kind
    int32_t untargetableCount; // 0x08, script command 22 raises and lowers it
    int32_t flags;             // 0x0C
    int32_t unk10;             // 0x10
    int32_t allegiance;        // 0x14
    int32_t removedCount;      // 0x18, a count TargetBox_RaiseRemovedCount raises, telling the world at the first
    uint8_t unk1C[4];
    ObjectGridEntry gridEntry; // 0x20
    TargetShape shape;         // 0xC0
    Vec4 velocity;             // 0x100
    int32_t targetedByCount;   // 0x110
    uint8_t unk114[0xC];
};

// An item of a world's 0xAF4 list, 8 bytes on the Xbox.
struct WorldTargetEntry
{
    TargetBox* target; // 0x00
    int32_t kind;      // 0x04, the box's kind
};

void TargetBox_SetShape(TargetBox* box, const TargetShape* shape, const Vec4* velocity); // 0x8222BC70
void TargetBox_Destroy(InlineArray* boxes, TargetBox* box); // 0x823A0A78
void TargetBox_RaiseRemovedCount(TargetBox* box);                     // 0x823A0B18
TargetBox* TargetBox_Create(InlineArray* boxes, Entity* entity, int32_t kind, int32_t unk, int32_t flags,
                                     const TargetShape* shape, int32_t setsEntityTarget, int32_t allegiance); // 0x823A0968
void Entity_GetTargetShape(const Entity* entity, TargetShape* shape); // 0x821E37E8
void Entity_GetBoundingCylinder(const Entity* entity, TargetShape* shape); // 0x82237268
