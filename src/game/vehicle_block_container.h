#pragma once

#include <cstdint>

#include "game/vehicle_block_class.h"

// The container block class: vehicleBlockContainer, type 271, which keeps track of what is inside it.

struct VehicleBlockContainerParams : VehicleBlockParams
{
    float innerWidth;  // 0x3C0, its size inside
    float innerHeight; // 0x3C4
    float innerDepth;  // 0x3C8
    uint8_t unk3CC[0xC];
    int32_t keepsOneObject;   // 0x3D8, the block's, as are the others below
    float leastKeptMass;      // 0x3DC
    AssetId emptyEffectAsset; // 0x3E0
    float centrePush;         // 0x3E4
    float floorPush;          // 0x3E8
    float unk3EC;
    float unk3F0;
    float unk3F4;
};
static_assert(sizeof(VehicleBlockContainerParams) == 0x3F8);

// A container's phantom (vtable 0x82115E2C, 224 bytes on the Xbox), which skips two entities.
class VehicleContainerPhantom final : public HavokAabbPhantom
{
public:
    explicit VehicleContainerPhantom(const Vec4* aabb) : HavokAabbPhantom(aabb, 1) {}
    ~VehicleContainerPhantom() override = default; // 0x8234AA60, its deleting form
    static void operator delete(void* p, std::size_t size);
    void vf7(const HavokCdBody* collidable) override; // 0x8234AAD0

    const Entity* vehicle = nullptr; // 0xD0, the vehicle
    const Entity* driver = nullptr;  // 0xD4, its driver
};

// Something inside a container, 16 bytes on the Xbox.
struct VehicleBlockContainerEntry
{
    int32_t lastSeenFrame; // 0x00, the world's frame it was last seen inside
    void* body;            // 0x04, its body
    Entity* entity;        // 0x08
    int32_t isCounted;     // 0x0C, set when the body has property 8227
};

// A container, 1296 bytes on the Xbox.
struct VehicleBlockContainer : VehicleBlock
{
    alignas(16) Vec4 innerHalfSize;   // 0x480, half its size inside
    Vec4 floorCentre;                 // 0x490, the middle of its floor in the world
    float sizeSquared;                // 0x4C0, 1.5 times the square of its size
    VehicleContainerPhantom* phantom; // 0x4C4
    int32_t keepsOneObject;           // 0x4C8, set, it takes one object as it touches the floor and keeps it
    float leastKeptMass;              // 0x4CC, what it asks that object with
    Entity* keptObject;               // 0x4D0, that object
    AssetId emptyEffectAsset;         // 0x4D4, an effect it has while it's empty
    Effect* emptyEffect;              // 0x4D8
    InlineArray entries;              // 0x4DC, VehicleBlockContainerEntry entries
    int32_t countedCount;             // 0x4F0, how many of those have isCounted set
    float centrePush;                 // 0x4F4, how hard it pushes them to its middle
    float floorPush;                  // 0x4F8, and to its floor
    float unk4FC;                     // 0x4FC
    float unk500;                     // 0x500
    float unk504;                     // 0x504
};

const ObjectClass* VehicleBlockContainer_GetClass();                               // 0x82607DE8
void VehicleBlockContainer_GetSize(ObjectSizes* sizes);                            // 0x82607DD0
int32_t VehicleBlockContainer_Init(Object* object, const ObjCreateParams* params); // 0x82607E98
void VehicleBlockContainer_Destroy(Object* object);                                // 0x82608018
void VehicleBlockContainer_HandleMessage(Object* object, void* message);           // 0x82265E38
int32_t VehicleBlockContainer_AttachToVehicle(VehicleBlock* block, Entity* vehicle, uint32_t position,
                                              int32_t rotation, uint32_t* shift, uint32_t flags); // 0x82608058
void vehicleBlock_Slot6_wrapper(VehicleBlock* block, Entity* vehicle, GameWorld* world); // 0x826080C8
void VehicleBlockContainer_Update(VehicleBlock* block, Entity* vehicle, float dt);         // 0x826080D8
void VehicleBlockContainer_GetClass_callback(VehicleBlock* block, Entity* vehicle, float dt); // 0x82243B78
void VehicleBlockContainer_GetClass_callback_82608148(VehicleBlock* block, Entity* vehicle,
                                                      GameWorld* world); // 0x82608148, slot 9
void VehicleBlockContainer_GetClass_callback_82259C48(VehicleBlock* block, Entity* vehicle,
                                                      GameWorld* world); // 0x82259C48, slot 10

// The middle of its inside and its rotation in the world.
void VehicleBlockContainer_shared(const VehicleBlockContainer* block, Vec4* position, Vec4* rotation); // 0x82609A90
bool VehicleBlockContainer_GetClass_callback_helper(const VehicleBlockContainer* block); // 0x82608AD0, whether it's upright
void VehicleBlockContainer_GetClass_callback_helper_82608DC0(Entity* vehicle, VehicleBlockContainer* block,
                                                             float dt); // 0x82608DC0
void VehicleBlockContainer_GetClass_callback_helper_826091E8(Entity* vehicle, VehicleBlockContainer* block); // 0x826091E8
// Has an entity's body move with the vehicle's: along its velocity there, and pushed by side toward the position and
// by along to the floor.
void VehicleBlockContainer_GetClass_callback_helper_826088B0(Entity* entity, void* body, const void* vehicleBody,
                                                             const Vec4& position, const Vec4& up, float side,
                                                             float along, float follow, float size); // 0x826088B0
