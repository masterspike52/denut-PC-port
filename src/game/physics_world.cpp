#include "game/physics_world.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <initializer_list>
#include <new>

#include "core/io/file_requests.h"
#include "core/io/file_streamer.h"
#include "core/jobs.h"
#include "core/memory.h"
#include "core/thread_context.h"
#include "game/level_script.h"
#include "game/named_assets.h"
#include "game/worlds.h"

namespace
{
constexpr int32_t kListenerMemoryClass = 13;
constexpr int32_t kToiMemoryClass = 21;
constexpr int32_t kShapeMemoryClass = 39;
constexpr int32_t kWorldMemoryClass = 47;
constexpr int32_t kArrayMemoryClass = 23;

// The "havokParams" asset.
struct HavokParamsAsset
{
    int32_t solverType;              // 0x00, the type hkpWorldCinfo_SetupSolverType takes
    float gravityY;                  // 0x04, the gravity's y
    float collisionTolerance;        // 0x08
    float maxLinearVelocity;         // 0x0C
    float minStepTime;               // 0x10
    float toiCollisionResponseRotateNormal;                     // 0x14
    float castTolerance;             // 0x18
    int32_t castMaxIterations;       // 0x1C
    int32_t enableSimulationIslands; // 0x20
    int32_t enableDeactivation;      // 0x24
    int32_t processActionsInSingleThread;                   // 0x28
    int32_t shouldActivateOnTransformChange;                   // 0x2C
    uint8_t unk30[4];
    int32_t minDesiredIslandSize; // 0x34
};

// Adds the pointer to the hkArray-laid-out fields unless it is there already.
template <typename T> void AddOnce(T*& data, int32_t& size, int32_t& capacity, T item)
{
    if (std::find(data, data + size, item) != data + size)
        return;
    if (size == (capacity & kHavokArrayCapacityMask))
        hkArrayUtil__reserveMore(&data, static_cast<int32_t>(sizeof(T)));
    data[size++] = item;
}

// Each layer in a collides with each one in b, and the other way.
void EnableLayers(uint32_t* masks, uint32_t a, uint32_t b)
{
    for (int32_t i = 0; i < 32; ++i)
    {
        const uint32_t bit = 1u << i;
        if (bit & a)
            masks[i] |= b;
        if (bit & b)
            masks[i] |= a;
    }
}

// No layer in a collides with any in b, nor the other way.
void DisableLayers(uint32_t* masks, uint32_t a, uint32_t b)
{
    for (int32_t i = 0; i < 32; ++i)
    {
        const uint32_t bit = 1u << i;
        if (bit & a)
            masks[i] &= ~b;
        if (bit & b)
            masks[i] &= ~a;
    }
}

// What one layer's mask keeps and gains, the Xbox's inlined layer pairs folded together.
struct LayerMask
{
    int32_t layer;
    uint32_t keep;
    uint32_t add;
};
constexpr LayerMask kLayerMasks[] = {
    {0, 0xFFFFF7FF, 0},          {1, 0xFFFFF7FF, 0x003075E4}, {2, 0xFFFFB7FF, 0x1E38B5BE},
    {3, 0xFFFFB7FF, 0x0C38B1EC}, {4, 0xFFFFFFEF, 0x0238FDE4}, {5, 0xFFFFFFFF, 0x1730FCBE},
    {6, 0xFFFF9FFF, 0x0008901A}, {7, 0xFFFFB7FF, 0x1FB8B5BE}, {8, 0xFFFFB7FF, 0x0030A09E},
    {10, 0xFFFFBFFF, 0x001020B6}, {11, 0xFFFF1670, 0x00381030}, {12, 0xFFFFFFFF, 0x0038B8FE},
    {13, 0xFFFF97BF, 0x041095BE}, {14, 0xFFFF9233, 0x00100032}, {15, 0xFFFFF7FF, 0x007831FC},
    {18, 0xFFFFFFFF, 0x00040000}, {19, 0xFFFFFFFF, 0x001098DC}, {20, 0xFFFFFFFF, 0x0C38FDBE},
    {21, 0xFFFFFFFF, 0x001099BE}, {22, 0xFFFFFFFF, 0x00008000}, {23, 0xFFFFFFFF, 0x00000080},
    {24, 0xFFFFFFFF, 0x000000A0}, {25, 0xFFFFFFFF, 0x000000B4}, {26, 0xFFFFFFFF, 0x001020AC},
    {27, 0xFFFFFFFF, 0x0010008C}, {28, 0xFFFFFFFF, 0x000000A4},
};

const HavokCdBody* Root(const HavokCdBody* body)
{
    while (const HavokCdBody* const parent = HavokCdBody_Parent(body))
        body = parent;
    return body;
}

// The material of the body's triangle when its parent's shape is an MOPP tree over an extended mesh; else 0.
uint8_t MeshMaterial(const HavokCdBody* body, uint32_t* flags)
{
    const void* const tree = HavokCdBody_Shape(HavokCdBody_Parent(body));
    if (HavokObject_Class(tree) != &g_moppTreeShapeClass)
        return 0;
    const void* const mesh = HavokShape_MoppCollection(tree);
    if (HavokObject_Class(mesh) != &g_extendedMeshShapeClass)
        return 0;
    const HavokMeshMaterial* const material = hkpExtendedMeshShape_getMeshMaterial(mesh, HavokCdBody_ShapeKey(body));
    *flags = material->flags;
    return material->surface;
}

// Whether the body's root is an entity on layer 20 and the owner has property 0x2026.
bool IsRiddenBody(const HavokCdBody* body, void* owner)
{
    constexpr uint32_t kRiddenProperty = 0x2026;
    void* const entity = HavokCollidable_Entity(Root(body));
    return entity && (HavokEntity_FilterInfo(entity) & 0x3F) == 20 && HavokEntity_HasProperty(owner, kRiddenProperty);
}
} // namespace

WorldBorder::WorldBorder(void* world)
    : HavokBroadPhaseBorder(world, 0), leftOwners(nullptr), leftOwnerCount(0), leftOwnerCapacity(kHavokArrayDontDeallocate), leftBodies(nullptr),
      leftBodyCount(0), leftBodyCapacity(kHavokArrayDontDeallocate)
{
}

// 0x8238DEA0
WorldBorder::~WorldBorder()
{
    if (leftBodyCapacity >= 0)
        hkThreadMemory_deallocateChunk(t_havokThreadMemory, leftBodies, static_cast<int32_t>(sizeof(void*)) * leftBodyCapacity,
                                       kArrayMemoryClass);
    if (leftOwnerCapacity >= 0)
        hkThreadMemory_deallocateChunk(t_havokThreadMemory, leftOwners, static_cast<int32_t>(sizeof(void*)) * leftOwnerCapacity,
                                       kArrayMemoryClass);
}

// 0x8238EC30: the deleting destructor through the listener interface at 0x08.
// 0x8238EC28: and through the one at 0x0C.
void WorldBorder::operator delete(void* p, std::size_t size)
{
    hkThreadMemory_deallocateChunk(t_havokThreadMemory, p, static_cast<int32_t>(size), kListenerMemoryClass);
}

// 0x8238DCA0. An entity that left the world's box is queued by its owner, or by itself when it has none.
void WorldBorder::MaxPositionExceeded(void* entity)
{
    void* const body = HavokCollidable_Entity(HavokWorldObject_Collidable(entity));
    if (!body)
        return;
    if (auto* const owner = static_cast<Entity*>(HavokEntity_UserData(body)))
        AddOnce(leftOwners, leftOwnerCount, leftOwnerCapacity, owner);
    else
        AddOnce(leftBodies, leftBodyCount, leftBodyCapacity, body);
}

void StackToiResourceMgr::operator delete(void* p, std::size_t size)
{
    hkThreadMemory_deallocateChunk(t_havokThreadMemory, p, static_cast<int32_t>(size), kToiMemoryClass);
}

// 0x823532C0
void StackToiResourceMgr::CalcStatistics(HavokStatisticsCollector* collector)
{
    collector->BeginObject("havokToiResourceMgr", 2, this);
    collector->EndObject();
}

// 0x823531E0. The scratch memory comes off the thread's Havok stack, 16-byte aligned.
int32_t StackToiResourceMgr::BeginToiAndSetupResources(const void*, const void*, HavokToiResources* out)
{
    out->scratchSize = scratchSize;
    out->scratch = HavokThreadMemory_PushStack(t_havokThreadMemory, (scratchSize + 16) & ~15);
    out->unk08 = 1000;
    out->unk10 = 3;
    out->unk14 = 4;
    out->unk0C = 1000;
    out->unk04 = 1000;
    out->unk00 = 2;
    return 0;
}

// 0x82353288
void StackToiResourceMgr::EndToi(const void*, const void*, const HavokToiResources* resources)
{
    HavokThreadMemory_PopStack(t_havokThreadMemory, resources->scratch);
}

SurfaceContactListener::SurfaceContactListener(const MeshMaterialPhysics* materials)
{
    std::memcpy(this->materials, materials, sizeof(this->materials));
}

void SurfaceContactListener::operator delete(void* p, std::size_t size)
{
    hkThreadMemory_deallocateChunk(t_havokThreadMemory, p, static_cast<int32_t>(size), kListenerMemoryClass);
}

// 0x823456A0. A body whose friction or restitution is 0, or whose material flags say so, gives the point its own
// value; otherwise the point gets the two bodies' geometric mean. Material flag 0x1000000 drops the point unless
// the other owner has property 0x2009.
void SurfaceContactListener::contactPointAddedCallback(HavokContactPointAddedEvent* event)
{
    constexpr int32_t kShapeTriangle = 4;
    constexpr uint32_t kPropertyShapeTable = 0x2009;
    const HavokCdBody* const bodyA = event->bodyA;
    const HavokCdBody* const bodyB = event->bodyB;
    void* const ownerA = HavokCollidable_Owner(Root(bodyA));
    void* const ownerB = HavokCollidable_Owner(Root(bodyB));
    float frictionA = HavokEntity_Friction(ownerA);
    float restitutionA = HavokEntity_Restitution(ownerA);
    float frictionB = HavokEntity_Friction(ownerB);
    float restitutionB = HavokEntity_Restitution(ownerB);
    bool frictionFromA = frictionA == 0.0f;
    bool frictionFromB = frictionB == 0.0f;
    bool restitutionFromA = restitutionA == 0.0f;
    bool restitutionFromB = restitutionB == 0.0f;
    uint32_t flagsA = 0;
    uint32_t flagsB = 0;
    if (HavokShape_Type(HavokCdBody_Shape(bodyA)) == kShapeTriangle)
    {
        const MeshMaterialPhysics& material = materials[MeshMaterial(bodyA, &flagsA)];
        frictionA = material.friction;
        restitutionA = material.restitution;
    }
    else if (HavokShape_Type(HavokCdBody_Shape(bodyB)) == kShapeTriangle)
    {
        const MeshMaterialPhysics& material = materials[MeshMaterial(bodyB, &flagsB)];
        frictionB = material.friction;
        restitutionB = material.restitution;
    }
    if (((flagsA & 0x1000000) && !HavokEntity_HasProperty(ownerB, kPropertyShapeTable)) ||
        ((flagsB & 0x1000000) && !HavokEntity_HasProperty(ownerA, kPropertyShapeTable)))
    {
        event->isRejected = 1;
        return;
    }
    if (flagsA & 0x2000000)
        frictionFromA = true;
    if ((flagsA & 0x8000800) && !IsRiddenBody(bodyB, ownerB))
    {
        frictionFromA = true;
        frictionA = 0.001f;
    }
    if (flagsB & 0x2000000)
        frictionFromB = true;
    if ((flagsB & 0x8000800) && !IsRiddenBody(bodyA, ownerA))
    {
        frictionFromB = true;
        frictionB = 0.001f;
    }
    if (flagsA & 0x800000)
        restitutionFromA = true;
    if (flagsB & 0x800000)
        restitutionFromB = true;

    float friction;
    if (frictionFromA && !frictionFromB)
        friction = frictionA + 1e-5f;
    else if (frictionFromB && !frictionFromA)
        friction = frictionB + 1e-5f;
    else
        friction = std::sqrt(frictionB * frictionA);
    hkUFloat8_assignFloat(&event->properties->friction, &friction);
    int32_t restitution;
    if (restitutionFromA && !restitutionFromB)
        restitution = static_cast<int32_t>(restitutionA * 128.0f + 0.00128f);
    else if (restitutionFromB && !restitutionFromA)
        restitution = static_cast<int32_t>(restitutionB * 128.0f + 0.00128f);
    else
        restitution = static_cast<int32_t>(std::sqrt(restitutionB * restitutionA) * 128.0f);
    event->properties->restitution = static_cast<uint8_t>(restitution);
}

// 0x8238E258
void Physics_CreateHavokWorld(WorldPhysics* block, GameWorld* world)
{
    constexpr int32_t kWorldSize = 0x310;
    constexpr int32_t kUtilSize = 0x2C;
    constexpr int32_t kFilterSize = 0x100;
    constexpr int32_t kHavokSdkVersion = 0xC544;
    HavokWorldCinfo info;
    hkpWorldCinfo_ctor(&info);
    if (world->bounds.hasGridBounds)
    {
        info.boxMin = world->lowCorner;
        info.boxMax = world->highCorner;
    }
    Vec4 gravity;
    World_ApplyHavokParams(&info, &gravity);
    const float scale = world->gravityScale;
    world->baseGravity = gravity;
    world->gravity = Vec4{gravity.x * scale, gravity.y * scale, gravity.z * scale, gravity.w * scale};

    void* const worldMemory = hkThreadMemory_allocateChunk(t_havokThreadMemory, kWorldSize, kWorldMemoryClass);
    static_cast<HavokReferencedObject*>(worldMemory)->memSizeAndFlags = kWorldSize;
    block->havokWorld = hkpWorld_ctorWithCinfo(worldMemory, &info, kHavokSdkVersion);

    void* const toiMemory = hkThreadMemory_allocateChunk(t_havokThreadMemory, sizeof(StackToiResourceMgr), kToiMemoryClass);
    auto* const toi = new (toiMemory) StackToiResourceMgr();
    toi->memSizeAndFlags = sizeof(StackToiResourceMgr);
    toi->referenceCount = 1;
    HavokToiResourceMgr** const toiSlot = HavokWorld_ToiResourceMgr(block->havokWorld);
    HavokToiResourceMgr* const oldToi = *toiSlot;
    *toiSlot = toi;
    HavokReferencedObject_RemoveReference(oldToi);
    hkpAgentRegisterUtil_registerAllAgents(HavokWorld_CollisionDispatcher(block->havokWorld));

    void* const borderMemory =
        hkThreadMemory_allocateChunk(t_havokThreadMemory, sizeof(WorldBorder), kListenerMemoryClass);
    auto* const border = new (borderMemory) WorldBorder(block->havokWorld);
    border->memSizeAndFlags = sizeof(WorldBorder);
    block->border = border;
    hkpWorld_SetBroadPhaseBorder(block->havokWorld, border);

    void* const partsMemory = Mem_Alloc(sizeof(BreakOffPartsRegistry));
    block->breakOffParts = partsMemory ? new (partsMemory) BreakOffPartsRegistry() : nullptr;
    void* const utilMemory = hkThreadMemory_allocateChunk(t_havokThreadMemory, kUtilSize, kWorldMemoryClass);
    static_cast<HavokReferencedObject*>(utilMemory)->memSizeAndFlags = kUtilSize;
    block->breakOffUtil = hkpBreakOffPartsUtil_ctor(utilMemory, block->havokWorld, block->breakOffParts);
    Physics_SetHavokWorldOnThreads(&block->havokWorld);

    void* const filterMemory = hkThreadMemory_allocateChunk(t_havokThreadMemory, kFilterSize, kShapeMemoryClass);
    static_cast<HavokReferencedObject*>(filterMemory)->memSizeAndFlags = kFilterSize;
    block->groupFilter = HavokGroupFilter_ctor(filterMemory);
    World_SetupCollisionLayers(block->groupFilter);
    hkpWorld_SetCollisionFilter(block->havokWorld, block->groupFilter, true, 0, 1);

    if (block->surfaceMaterials)
    {
        void* const memory = hkThreadMemory_allocateChunk(t_havokThreadMemory, sizeof(SurfaceContactListener), kListenerMemoryClass);
        auto* const listener = new (memory) SurfaceContactListener(block->surfaceMaterials);
        listener->memSizeAndFlags = sizeof(SurfaceContactListener);
        listener->referenceCount = 1;
        block->contactListener = listener;
        hkpWorld_AddCollisionListener(block->havokWorld, listener);
    }
    block->stepFinished = 1;
    block->isActive = 1;
}

void* WorldSurfaceListener::operator new(std::size_t size)
{
    return Mem_Alloc(static_cast<uint32_t>(size));
}

void WorldSurfaceListener::operator delete(void* p)
{
    Mem_Free(p);
}

// 0x8238EC80. Each side that's neither fixed (7) nor keyframed (6) goes to collision layer 2.
void WorldSurfaceListener::SetBodyLayers(WorldSurfaceListenerEvent* event)
{
    constexpr uint8_t kMotionKeyframed = 6;
    constexpr uint8_t kMotionFixed = 7;
    constexpr uint32_t kFilterInfo = 2;
    for (int32_t side = 0; side < 2; ++side)
    {
        void* const entity = HavokConstraint_Entity(event->constraint, side);
        const uint8_t type = HavokEntity_MotionType(entity);
        if (type == kMotionFixed || type == kMotionKeyframed)
            continue;
        HavokEntity_SetFilterInfo(entity, kFilterInfo);
        hkpWorld_UpdateCollisionFilterOnEntity(HavokEntity_World(entity), entity, 0, 1);
    }
}

// 0x8238DF58
void WorldSurfaces_Init(WorldPhysics* block)
{
    for (InlineArray* queue : {&block->bodiesToAdd, &block->bodiesToRemove, &block->actionsToAdd, &block->actionsToRemove, &block->constraintsToAdd,
                               &block->constraintsToRemove, &block->phantomsToAdd, &block->phantomsToRemove})
        InlineArray_Init(queue, sizeof(void*), 0, 0);
    AssetId id = 0;
    if (NamedAssets_Find("friction_table", &id))
        block->surfaceMaterials = static_cast<const MeshMaterialPhysics*>(Asset_Get(&id, 0));
    if (NamedAssets_Find("wheelmarks_table", &id))
        block->wheelmarksTable = Asset_Get(&id, 0);
    if (NamedAssets_Find("surface_sfx", &id))
        block->surfaceSfx = Asset_Get(&id, 0);
    if (NamedAssets_Find("surface_fx", &id))
        block->surfaceFx = Asset_Get(&id, 0);
    if (NamedAssets_Find("physicsfx_settings", &id))
        block->impactSettings = static_cast<ImpactEffectSettings*>(Asset_Get(&id, 0));
    block->isActive = 0;
    block->resetsBreakables = 0;
    block->surfaceListener = new WorldSurfaceListener;
}

// 0x8238E130
void WorldPhysics_Destroy(WorldPhysics* block)
{
    delete block->surfaceListener;
    for (InlineArray* queue : {&block->constraintsToRemove, &block->constraintsToAdd, &block->actionsToRemove, &block->actionsToAdd, &block->bodiesToRemove,
                               &block->bodiesToAdd, &block->phantomsToAdd, &block->phantomsToRemove})
        InlineArray_Free(queue);
    if (t_threadContext.world)
        Physics_DestroyHavokWorld(block);
    for (void** asset : {&block->unk2C, reinterpret_cast<void**>(&block->impactSettings), &block->surfaceFx, &block->surfaceSfx,
                         &block->wheelmarksTable})
    {
        if (*asset)
        {
            Asset_Release(*asset);
            *asset = nullptr;
        }
    }
    if (block->surfaceMaterials)
    {
        Asset_Release(const_cast<MeshMaterialPhysics*>(block->surfaceMaterials));
        block->surfaceMaterials = nullptr;
    }
}

// 0x8238E5D0. The Xbox drops two references to the util, and reads the listener without checking it.
void Physics_DestroyHavokWorld(WorldPhysics* block)
{
    t_threadContext.pendingReplies = 9; // the reply senders' slots: 5 + 4
    Job_Post(kJobClearPhysicsWorld, 5);
    Job_Post(kJobClearPhysicsWorld, 4);
    Jobs_WaitForAcks();
    hkpWorld_RemoveCollisionListener(t_threadContext.world, static_cast<HavokCollisionListener*>(block->contactListener));
    if (block->contactListener)
        HavokReferencedObject_RemoveReference(block->contactListener);
    block->contactListener = nullptr;
    auto* const util = static_cast<HavokReferencedObject*>(block->breakOffUtil);
    HavokReferencedObject_RemoveReference(util);
    HavokReferencedObject_RemoveReference(util);
    block->breakOffUtil = nullptr;
    delete block->breakOffParts;
    block->breakOffParts = nullptr;
    HavokReferencedObject_RemoveReference(static_cast<HavokReferencedObject*>(t_threadContext.world));
    block->havokWorld = nullptr;
    HavokReferencedObject_RemoveReference(block->border);
    block->border = nullptr;
    HavokReferencedObject_RemoveReference(static_cast<HavokReferencedObject*>(block->groupFilter));
    block->groupFilter = nullptr;
    t_threadContext.world = nullptr;
    block->stepFinished = 0;
}

// 0x8234A928. With the level script's isReplay set, the gravity is all but none.
void World_ApplyHavokParams(HavokWorldCinfo* info, Vec4* gravity)
{
    AssetId id = 0;
    NamedAssets_Find("havokParams", &id);
    auto* const params = static_cast<HavokParamsAsset*>(Asset_Get(&id, 0));
    hkpWorldCinfo_SetupSolverType(info, params->solverType);
    const LevelScript* const script = Level_CurrentScript();
    const bool weightless = script && script->isReplay;
    const Vec4 down{0.0f, weightless ? 1e-7f : params->gravityY, 0.0f, 0.0f};
    info->simulationType = 3;
    info->broadPhaseBorderBehaviour = 1;
    info->gravity = down;
    info->collisionTolerance = params->collisionTolerance;
    info->maxLinearVelocity = params->maxLinearVelocity;
    info->minStepTime = params->minStepTime;
    info->toiResponseRotateNormal = params->toiCollisionResponseRotateNormal;
    info->castTolerance = params->castTolerance;
    *gravity = down;
    info->castMaxIterations = params->castMaxIterations;
    info->enableSimulationIslands = params->enableSimulationIslands != 0;
    info->enableDeactivation = params->enableDeactivation != 0;
    info->processActionsInSingleThread = params->processActionsInSingleThread != 0;
    info->activateOnTransformChange = params->shouldActivateOnTransformChange != 0;
    info->minDesiredIslandSize = params->minDesiredIslandSize;
    Asset_Release(params);
}

// 0x82352F58. The Xbox zeroes this thread's world for a null pointer, then reads through it anyway.
void Physics_SetHavokWorldOnThreads(void* const* world)
{
    t_threadContext.world = *world;
    for (const uint32_t slot : {5u, 4u, 1u})
        Job_Post(kJobSetPhysicsWorld, slot, reinterpret_cast<uintptr_t>(*world));
}

// 0x823445D8
void World_SetupCollisionLayers(void* filter)
{
    uint32_t* const masks = HavokGroupFilter_Masks(filter);
    DisableLayers(masks, 0x7FFFFFFE, 0x7FFFFFFE);
    EnableLayers(masks, 1, 0xFFFDFFFF);
    EnableLayers(masks, 0xFFFDFFFF, 1);
    DisableLayers(masks, 0x20000, 0x7FFFFFFE);
    for (const LayerMask& entry : kLayerMasks)
        masks[entry.layer] = (masks[entry.layer] & entry.keep) | entry.add;
    DisableLayers(masks, 0x40000000, 0x7FFFFFFE);
    DisableLayers(masks, 1u << 0, 1u << 30);
    EnableLayers(masks, 1u << 1, 1u << 9);
}
