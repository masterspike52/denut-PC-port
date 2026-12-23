#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

#include "game/entity.h"
#include "game/vehicle_physics.h"
#include "libraries/havok.h"

struct GameWorld;
struct WorldPhysics;

// The world's broadphase border (vtable 0x8211E7F0, 72 bytes on the Xbox): bodies that leave the world's box are
// queued here, and both lists are emptied once a physics step is done.
struct WorldBorder final : HavokBroadPhaseBorder
{
    explicit WorldBorder(void* world); // inlined in Physics_CreateHavokWorld
    ~WorldBorder() override;            // 0x8238DEA0, Class8211E7F0_DeletingDtor
    static void operator delete(void* p, std::size_t size);
    void MaxPositionExceeded(void* entity) override; // 0x8238DCA0, Class8211E7F0_vf3

    Entity** leftOwners;       // 0x30, the owners of the bodies that left, an hkArray
    int32_t leftOwnerCount;    // 0x34, how many
    int32_t leftOwnerCapacity; // 0x38, its capacity and flags
    void** leftBodies;         // 0x3C, rigid bodies without an owner that left, whose particles go
    int32_t leftBodyCount;     // 0x40, how many
    int32_t leftBodyCapacity;  // 0x44, its capacity and flags
};

// 0x6E0 in a world's 0x6D0 block (vtable 0x82115A88, 40 bytes on the Xbox): the breakable bodies' parts, and the
// references to broken-off parts World_Update hands out once and clears.
struct BreakOffPartsRegistry final : HavokBreakOffPartsListener
{
    BreakOffPartsRegistry();            // inlined in Physics_CreateHavokWorld
    ~BreakOffPartsRegistry() override; // 0x8233C5A8, Class82115A88_Dtor
    static void operator delete(void* p);
    int32_t BreakOffSubPart(const HavokBreakOffEvent* event, std::vector<uint32_t>* keys,
                            HavokPhysicsSystem* system) override; // 0x8233CBF8

    BreakOffBody* breakables;   // 0x04, indexed through breakableOfBody
    int32_t breakableCount;     // 0x08, how many
    int32_t breakableCapacity;  // 0x0C, its capacity and flags
    HavokMap breakableOfBody;   // 0x10, rigid body to breakables index
    BrokenOffPart* brokenParts; // 0x1C, an hkArray
    int32_t brokenPartCount;    // 0x20, how many
    int32_t brokenPartCapacity; // 0x24, its capacity and flags
};

// The world's TOI resource manager (vtable 0x82115FA4, 12 bytes on the Xbox): it hands the solver scratch memory
// from the thread's Havok stack.
class StackToiResourceMgr final : public HavokToiResourceMgr
{
public:
    static void operator delete(void* p, std::size_t size);
    void CalcStatistics(HavokStatisticsCollector* collector) override; // 0x823532C0
    int32_t BeginToiAndSetupResources(const void* event, const void* otherEvents,
                                      HavokToiResources* out) override; // 0x823531E0
    int32_t Vf4() override { return 2; } // 0x82353320
    int32_t Vf5() override { return 1; } // 0x826B9BD0
    void EndToi(const void* event, const void* otherEvents, const HavokToiResources* resources) override; // 0x82353288

    int32_t scratchSize = 0x20000; // 0x08, the scratch memory's size
};

// The world's collision listener (vtable 0x82115C8C, 212 bytes on the Xbox): contact points get the friction and
// restitution of their mesh materials (materials) or their bodies.
class SurfaceContactListener final : public HavokObject, public HavokCollisionListener
{
public:
    explicit SurfaceContactListener(const MeshMaterialPhysics* materials); // inlined in Physics_CreateHavokWorld
    static void operator delete(void* p, std::size_t size);
    void vf0(HavokContactPointAddedEvent* event) override; // 0x823456A0, Class82115C98_vf0
    void vf1(void*) override {}                            // DoNothing on the Xbox
    void vf2(void*) override {}                            // DoNothing on the Xbox
    void vf3(void*) override {}                            // DoNothing on the Xbox

    MeshMaterialPhysics materials[25]; // 0x0C, the world's physics.surfaceMaterials copied
};

// What WorldSurfaceListener::vf0 gets: its first word reads as an hkpConstraintInstance.
struct WorldSurfaceListenerEvent
{
    void* constraint; // 0x00
};

// A world's physics.surfaceListener (vtable 0x8211E818, 4 bytes on the Xbox; its base's vf0 is pure). No caller of
// vf0 is known.
class WorldSurfaceListener
{
public:
    static void* operator new(std::size_t size);
    static void operator delete(void* p);
    virtual void vf0(WorldSurfaceListenerEvent* event); // 0x8238EC80, WorldSurfaceListener_Unknown0
    virtual ~WorldSurfaceListener() = default;           // 0x8238EC38, WorldSurfaceListener_Unknown1
};

// Readies the world's physics block: its queues, its surface assets and its listener.
void WorldSurfaces_Init(WorldPhysics* block); // 0x8238DF58
// Frees what WorldSurfaces_Init and Physics_CreateHavokWorld made.
void Level_Destroy_helper_8238E130(WorldPhysics* block); // 0x8238E130
// Takes the hkpWorld off the physics threads and drops it with its listener, util, parts, border and filter.
void Physics_DestroyHavokWorld(WorldPhysics* block); // 0x8238E5D0
// Makes the world's hkpWorld from the "havokParams" asset, with its border, break-off util, group filter and
// collision listener, and hands it to the physics threads.
void Physics_CreateHavokWorld(WorldPhysics* block, GameWorld* world); // 0x8238E258
// Fills the world info from the "havokParams" asset; gravity gets its gravity too.
void World_ApplyHavokParams(HavokWorldCinfo* info, Vec4* gravity); // 0x8234A928
// Makes the hkpWorld this thread's, and posts it to the thread slots 5, 4 and 1.
void World_shared_82352F58(void* const* world); // 0x82352F58
// Sets which collision layers of the group filter collide.
void World_SetupCollisionLayers(void* filter); // 0x823445D8
