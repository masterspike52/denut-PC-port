#pragma once

#include <cstdint>

#include "game/vehicle_block_class.h"
#include "game/vehicle_block_sounds.h"

// The accessory block class, vehicleBlockAccessory, type 309, and the aerial, VehicleBlockAerial, type 289.

struct VehicleBlockAccessoryParams : VehicleBlockParams
{
    int32_t spins;                  // 0x3C0 to 0x3CC, the block's
    int32_t swings;                 // 0x3C4
    int32_t bothSwing;              // 0x3C8
    int32_t animatesBySpeed;        // 0x3CC
    Entity_1390_Record sound;       // 0x3D0, its sound
    int32_t drivenModelValue;       // 0x410, the model values it sets while someone drives, -1 for none
    int32_t secondDrivenModelValue; // 0x414
};
static_assert(sizeof(VehicleBlockAccessoryParams) == 0x418);

// A weight on a spring the block drags along, 64 bytes on the Xbox.
struct VehicleBlockAccessorySwing
{
    float mass;         // 0x00, its mass
    float restLength;   // 0x04, how long the spring rests
    float maxLength;    // 0x08, and the most it gets
    float stiffness;    // 0x0C, how strong it is
    float keptVelocity; // 0x10, what's left of the velocity after a step
    alignas(16) Vec4 position; // 0x20, where it is
    Vec4 velocity;             // 0x30, its velocity
};

// An accessory, 1440 bytes on the Xbox.
struct VehicleBlockAccessory : VehicleBlock
{
    int32_t spins;           // 0x480, set, it spins as someone drives
    int32_t swings;          // 0x484, set, it swings and makes its sound
    int32_t bothSwing;       // 0x488, set, both of its bones swing
    int32_t animatesBySpeed; // 0x48C, set, it swings and its animation goes by the vehicle's speed
    int32_t bones[2];                      // 0x490, its bones, 255 for none
    float boneAngles[2][3];                // 0x498, their angles
    VehicleBlockAccessorySwing springs[2]; // 0x4B0
    Entity_1390_Handle* soundHandle;       // 0x530
    Entity_1390_Record sound;              // 0x534
    alignas(16) Vec4 lastVehicleVelocity;  // 0x580, the vehicle's velocity a step ago
    int32_t drivenModelValue;              // 0x590, both its params'
    int32_t secondDrivenModelValue;        // 0x594
    float spinSpeed;      // 0x598, how fast it spins
    float animationSpeed; // 0x59C, how fast its animation runs
};

struct VehicleBlockAerialParams : VehicleBlockParams
{
    int32_t unk3C0;
    Entity_1390_Record sound; // 0x3C4
};
static_assert(sizeof(VehicleBlockAerialParams) == 0x404);

// An aerial, 1312 bytes on the Xbox.
struct VehicleBlockAerial : VehicleBlock
{
    float timeSinceMessage;               // 0x480, how long since it last picked a message up
    int32_t bone;                         // 0x484, its bone, 255 for none
    float boneAngles[3];                  // 0x488, that one's angles
    alignas(16) Vec4 weightPosition;      // 0x4A0, where its weight is
    Vec4 weightVelocity;                  // 0x4B0, and its velocity
    Entity_1390_Handle* soundHandle;      // 0x4C0
    Entity_1390_Record sound;             // 0x4C4
    alignas(16) Vec4 lastVehicleVelocity; // 0x510, the vehicle's velocity a step ago
};

const ObjectClass* VehicleBlockAccessory_GetClass();                              // 0x825FBB10
void vehicleBlockAccessory_InitClass(VehicleBlockTable* table);                    // 0x825FBB58
void vehicleBlockAccessory_GetSize(ObjectSizes* sizes);                            // 0x825FBAF8
int32_t vehicleBlockAccessory_Init(Object* object, const ObjCreateParams* params); // 0x825FBC00
int32_t vehicleBlockAccessory_Slot5(VehicleBlock* block, Entity* vehicle, uint32_t position, int32_t rotation,
                                    uint32_t* shift, uint32_t flags); // 0x825FBF30
void vehicleBlockAccessory_Slot6(VehicleBlock* block, Entity* vehicle, GameWorld* world); // 0x825FC068
void vehicleBlockAccessory_Slot7(VehicleBlock* block, Entity* vehicle, float dt); // 0x821BFC20
void vehicleBlockAccessory_Slot13(VehicleBlock* block, Entity* vehicle);          // 0x825FC150
void vehicleBlockAccessory_Slot14(VehicleBlock* block, Entity* vehicle);          // 0x825FC1E8
void vehicleBlockAccessory_PlayTwangSound(VehicleBlockAccessory* block, Entity* vehicle, float speed); // 0x825FC290
void vehicleBlockAccessory_Slot7_helper(VehicleBlockAccessory* block, Entity* vehicle, float dt);      // 0x825FC368
void vehicleBlockAccessory_Slot7_helper_825FC9E0(VehicleBlockAccessory* block, Entity* vehicle, float dt); // 0x825FC9E0
void vehicleBlockAccessory_Slot7_helper_825FCF50(VehicleBlockAccessory* block, Entity* vehicle, float dt); // 0x825FCF50
void vehicleBlockAccessory_Slot7_helper_825FD4A8(VehicleBlockAccessory* block, Entity* vehicle, float dt); // 0x825FD4A8
// Has the weight follow the block and gives the angles that point at it.
void vehicleBlockAccessory_shared(const VehicleBlock* block, VehicleBlockAccessorySwing* swing,
                                  const Entity* vehicle, float* angles, float dt); // 0x825FDA28

const ObjectClass* VehicleBlockAerial_GetClass();                                  // 0x825FDF20
void VehicleBlockAerial_GetSize(ObjectSizes* sizes);                               // 0x825FDF08
int32_t VehicleBlockAerial_Init(Object* object, const ObjCreateParams* params);    // 0x825FDFC8
int32_t VehicleBlockAerial_AttachToVehicle(VehicleBlock* block, Entity* vehicle, uint32_t position,
                                           int32_t rotation, uint32_t* shift, uint32_t flags); // 0x825FE078
void VehicleBlockAerial_DetachFromVehicle(VehicleBlock* block, Entity* vehicle,
                                          GameWorld* world);                    // 0x825FE108
void VehicleBlockAerial_Update(VehicleBlock* block, Entity* vehicle, float dt); // 0x825FE188
void vehicleBlock_Slot14_wrapper(VehicleBlock* block, Entity* vehicle);         // 0x825FEC68
void VehicleBlockAerial_PlayTwangSound(VehicleBlockAerial* block, Entity* vehicle, float speed); // 0x825FEC78
// The list's first event of the type that reaches the position, or of any position for null.
ScriptEventNode* VehicleBlockAerial_GetClass_callback_helper(const ScriptEventList* list, int32_t type,
                                                             const Vec4* position); // 0x82394110
