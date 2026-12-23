#pragma once

#include <cstdint>

#include "core/math.h"
#include "game/vehicle_block_class.h"
#include "game/vehicle_block_sounds.h"
#include "game/wing_hinges.h"
#include "game/worlds.h"

struct Effect;
struct Entity_18E8_08;

// A wing: a flight surface that shows how the vehicle steers with its flaps. A folding one switches in and out.

struct VehicleBlockWingParams : VehicleBlockParams
{
    uint8_t surfaceEntry[0x44];     // 0x3C0, a VehicleSurfaceEntry
    int32_t folds;                  // 0x404, set, it folds
    Entity_1390_Record unfoldSound; // 0x408, as it unfolds
    Entity_1390_Record foldSound;   // 0x448, and folds
    WingHingeParams hingeParams;    // 0x488
    float hingeRoot[3];             // 0x4B0, where its hinges' root is on it
    int32_t hingeTurn;              // 0x4BC, and the kBlockTurns entry it's turned by
    float unk4C0;                   // 0x4C0
};
static_assert(sizeof(VehicleBlockWingParams) == 0x4C4);

// A wing, 1904 bytes on the Xbox.
struct VehicleBlockWing : VehicleBlock
{
    float firstFlapTarget;  // 0x4F8, how far its flight surface turns the first flap
    float secondFlapTarget; // 0x4FC, and the second
    struct
    {
        int32_t bone;       // 0x00, the bone, 255 for none
        float angle;        // 0x04, its angle, in eighths of a turn
    } flaps[3];             // 0x500, its flaps, the third their mean
    int32_t tipBones[3];    // 0x518, its tip's bones, 255 for none
    float tipBend;          // 0x524, how far the tip bends, in 3 degrees
    float wobbleTime;       // 0x528, how long it wobbles from a hit
    int32_t folds;          // 0x52C, set, it folds
    float foldTimeLeft;     // 0x530, how long it still unfolds or folds
    int32_t unfoldRequests; // 0x534, how many want it out
    int32_t isUnfolded;     // 0x538, set while it's out
    int32_t countedSwitch;  // 0x53C, its switch, as last counted in unfoldRequests
    int32_t isUpsideDown;   // 0x540, set when it's on upside down
    int32_t switchedOn;     // 0x544, its switch
    int32_t hasStepped;     // 0x548, set after its first step
    VehicleSurfaceEntry surfaceEntry;      // 0x54C, what it adds to the vehicle's physics
    Entity_1390_Handle* unfoldSoundHandle; // 0x590, the sound as it unfolds
    Entity_1390_Handle* foldSoundHandle;   // 0x594, and folds
    Entity_1390_Record unfoldSound;        // 0x598
    Entity_1390_Record foldSound;          // 0x5D8
    WingHinges hinges;                     // 0x620, what pushes things out of its way as it unfolds
    Vec4 hingeRoot;                        // 0x720, its params'
    int32_t hingeTurn;                     // 0x730, likewise
    float unk734;                          // 0x734, their unk4C0
    Effect* vapourTrail;                   // 0x738, its model's "vapourTrailLocator"
    Effect* barrelRollVapourTrail;         // 0x73C, and "barrelRollVapourTrailLocator"
    Vec4 roomHalfSize;                     // 0x740, half the size of roomPhantom's box
    Vec4 roomCentre;                       // 0x750, and its middle
    HavokReferencedObject* roomPhantom; // 0x760, the phantom that says whether there is room to unfold
};

const ObjectClass* VehicleBlockWing_GetClass();                                // 0x8262AED0
void vehicleBlockWing_InitClass(VehicleBlockTable* table);                     // 0x8262AF18
void vehicleBlockWing_GetSize(ObjectSizes* sizes);                             // 0x8262AEB8
int32_t vehicleBlockWing_Init(Object* object, const ObjCreateParams* params);  // 0x8262B030
void vehicleBlockWing_Destroy(Object* object);                                 // 0x8262B420
void vehicleBlockWing_HandleMessage(Object* object, void* message);            // 0x8262B4B8
int32_t vehicleBlockWing_Slot5(VehicleBlock* block, Entity* vehicle, uint32_t position, int32_t rotation,
                               uint32_t* shift, uint32_t flags);               // 0x8262B598
void vehicleBlockWing_Slot6(VehicleBlock* block, Entity* vehicle, GameWorld* world);      // 0x8262B678
void vehicleBlockWing_Slot7(VehicleBlock* block, Entity* vehicle, float dt);              // 0x82254928
void vehicleBlockWing_InitClass_callback(VehicleBlock* block, Entity* vehicle, float dt); // 0x821D9B68
void vehicleBlockWing_Slot9(VehicleBlock* block, Entity* vehicle, GameWorld* world);      // 0x8262B720
void vehicleBlockWing_Slot10(VehicleBlock* block, Entity* vehicle, GameWorld* world);     // 0x8262B780
void vehicleBlockWing_Slot11(VehicleBlock* block, Entity* vehicle);                       // 0x8262B800
void vehicleBlockWing_Slot15(VehicleBlock* block, VehiclePhysicsLists* lists);            // 0x8262BA48
void vehicleBlockWing_Slot16(VehicleBlock* block, VehiclePhysicsLists* lists);            // 0x8262BA88
void vehicleBlockWing_Slot18(VehicleBlock* block, Entity* vehicle, int32_t index);        // 0x8262BAF8
void vehicleBlockWing_Slot20(VehicleBlock* block, Entity* vehicle, int32_t* pair);        // 0x8262BB30
void vehicleBlockWing_InitClass_callback_821E2F30(VehicleBlock* block, Entity* vehicle,
                                                  int32_t* pair); // 0x821E2F30

// Works out and shows its flaps and tip; driver is who steers, or null.
void vehicleBlockWing_InitClass_callback_helper_8262BB40(Entity* vehicle, VehicleBlockWing* wing, float dt,
                                                         const Entity_18E8_08* driver); // 0x8262BB40
void vehicleBlockWing_InitClass_callback_helper_8262BC70(Entity* vehicle, VehicleBlockWing* wing, float dt,
                                                         float side, const Entity_18E8_08* driver); // 0x8262BC70, tip
void vehicleBlockWing_InitClass_callback_helper_8262BFC8(VehicleBlockWing* wing, float dt,
                                                         const Entity_18E8_08* driver); // 0x8262BFC8, flaps
void vehicleBlockWing_InitClass_callback_helper_8262C248(Entity* vehicle, VehicleBlockWing* wing); // 0x8262C248, in/out
void vehicleBlockWing_UpdateVapourTrails(Entity* vehicle, VehicleBlockWing* wing); // 0x8262C8B8, by how fast it goes
void vehicleBlockWing_InitClass_callback_helper_8262C9B8(Entity* vehicle); // 0x8262C9B8, folds all the vehicles' wings
// Folds them when there's something between the points nearer than it should have got to; 0 then.
int32_t vehicleBlockWing_InitClass_callback_helper_8262CA88(VehicleBlockWing* wing, const Vec4& from,
                                                            const Vec4& to); // 0x8262CA88
