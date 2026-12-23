#pragma once

#include <cstdint>

#include "core/math.h"
#include "game/vehicle_block_class.h"
#include "game/worlds.h"

struct Effect;
struct QuadList;
class VehicleCar820037CC;

// A wheel: it follows its wheel in the vehicle's Havok car, and leaves tracks, skid marks and effects on the ground.

struct VehicleBlockWheelParams : VehicleBlockParams
{
    uint8_t wheelEntry[0x8C];    // 0x3C0, a VehicleWheelEntry's flags to unkD8
    uint32_t landingCue;         // 0x44C, the cue as it lands
    uint32_t suspensionCue;      // 0x450, and the one its suspension plays
    float suspensionVolumeScale; // 0x454, how loud that is for its speed
    float skidStartSlip;         // 0x458, the slip its skid starts at
    float fullSkidSlip;          // 0x45C, and is full at
    float trackQuadCount;        // 0x460, how many of its tracks' quads go round it
    uint32_t modelValues[4];     // 0x464, its model's values: free, driven, steering and both
    AssetId surfaceEffects[5];   // 0x474, the effects it makes, a list of ids by surface each
    AssetId landingRumble;       // 0x488, the pad's rumble as it lands
};
static_assert(sizeof(VehicleBlockWheelParams) == 0x48C);

// A wheel, 1808 bytes on the Xbox.
struct VehicleBlockWheel : VehicleBlock
{
    uint32_t steeringBone;        // 0x480, the bone that steers, 255 for none, as the others
    uint32_t suspensionBone;      // 0x484, the one its suspension moves
    uint32_t spinningBone;        // 0x488, the one that spins
    uint32_t secondSpinningBone;  // 0x48C, and another
    float suspensionClosingSpeed; // 0x490, how fast its suspension last closed
    float suspensionLength;       // 0x494, its suspension's length
    float spinAngle;              // 0x498, its spin angle
    float steeringAngle;          // 0x49C, its steering angle
    float shownSpinAngle;         // 0x4A0, spinAngle as its bones have it
    float shownSteeringAngle;     // 0x4A4, steeringAngle
    float shownSuspensionLength;  // 0x4A8, and suspensionLength
    uint8_t startsTrack;          // 0x4AC, set until a track that starts has its first quad
    uint32_t lastTrackQuad;       // 0x4B0, its last track quad's slot in trackQuads
    Vec4 lastMarkPosition;        // 0x4C0, where its last mark ends
    Vec4 contactPoint;            // 0x4D0, where it touches the ground
    Vec4 lastMarkNormal;          // 0x4E0, the ground's normal at lastMarkPosition
    Vec4 contactNormal;           // 0x4F0, and at contactPoint
    Vec4 groundVelocity;          // 0x500, the vehicle's velocity there
    Vec4 lastMarkSide;            // 0x510, the last mark's side
    Vec4 spinAxis;                // 0x520, its spin axis in the world
    Vec4 lastSkidDirection;       // 0x530, the last skid's direction
    float sideForce;              // 0x540
    float contactFriction;        // 0x544, its friction and the ground's together
    float trackQuadLength;        // 0x548, how long one of its tracks' quads is
    uint8_t surface;              // 0x54C, the surface it's on
    uint8_t lastMarkSurface;      // 0x54D, and its last mark
    uint32_t surfaceFlags;        // 0x550, the surface's flags
    int32_t wheelIndex;           // 0x554, its index in its car, -1 for none
    float lastMarkSkid;           // 0x558, skid at its last mark
    float skid;                   // 0x55C, how much it skids, 0 to 1
    float skidStartSlip;          // 0x560, the slip its skid starts at
    float fullSkidSlip;           // 0x564, and is full at
    float skidTextureOffset;      // 0x568, how far along their texture its skid marks are
    uint32_t landingCue;          // 0x56C to 0x578, its params'
    AssetId landingRumble;        // 0x570
    uint32_t suspensionCue;       // 0x574
    float suspensionVolumeScale;  // 0x578
    // 0x57C, its params': a hit, a hard hit, rolling, rolling fast and skidding.
    const AssetId* surfaceEffects[5]; // 0x57C
    int32_t makesEffects;             // 0x590, set for it to make them
    Effect* hitEffect;                // 0x594, its hit's
    float hitSpeed;                   // 0x598, how hard that was
    float rollingTime;                // 0x59C, how long it has rolled
    Effect* rollingEffect;            // 0x5A0, its rolling effect
    int32_t rollingEffectIsFast;      // 0x5A4, set when that's the fast one
    uint8_t rollingEffectSurface;     // 0x5A8, and its surface
    Effect* skidEffect;               // 0x5AC, its skid's
    uint8_t skidEffectSurface;        // 0x5B0, and its surface
    VehicleWheelEntry wheelEntry; // 0x5C0, what it adds to the vehicle's physics
    VehicleCar820037CC* car; // 0x6D0, the car it's in
    int32_t carSteps;        // 0x6D4, set while that steps
    int32_t touchesGround;   // 0x6D8, set while it touches something
    int32_t touchedGround;   // 0x6DC, touchesGround a step ago
    int32_t groundIsFixed;   // 0x6E0, set when that's fixed or keyframed
    uint32_t gripFlags;      // 0x6E4, flags: 2 while its grip is reduced
    uint32_t lastWheelFlags; // 0x6E8, wheelEntry's flags as its vehicle's physics were last made
    float reducedGripTime;   // 0x6EC, how long its grip is still reduced
    uint32_t modelValues[4]; // 0x6F0, its params'
    QuadList* trackQuads; // 0x700, its tracks' quads
};

const ObjectClass* VehicleBlockWheel_GetClass();                               // 0x826296B0
void vehicleBlockWheel_InitClass(VehicleBlockTable* table);                    // 0x826296F8
void vehicleBlockWheel_GetSize(ObjectSizes* sizes);                            // 0x82629698
int32_t vehicleBlockWheel_Init(Object* object, const ObjCreateParams* params); // 0x8262A458
void vehicleBlockWheel_Destroy(Object* object);                                // 0x8262A6D0
void UsesStr_setting_automatic(Object* object, void* message);                 // 0x821E3598, its messages
int32_t vehicleBlockWheel_Slot5(VehicleBlock* block, Entity* vehicle, uint32_t position, int32_t rotation,
                                uint32_t* shift, uint32_t flags);              // 0x8262A748
void vehicleBlockWheel_Slot6(VehicleBlock* block, Entity* vehicle, GameWorld* world); // 0x8262A7C8
void vehicleBlockWheel_InitClass_callback_8222CF70(VehicleBlock* block, Entity* vehicle,
                                                   float dt);                              // 0x8222CF70
void vehicleBlockWheel_InitClass_callback(VehicleBlock* block, Entity* vehicle, float dt); // 0x82200B18
void vehicleBlockWheel_Slot9(VehicleBlock* block, Entity* vehicle, GameWorld* world);      // 0x8262A000
void vehicleBlockWheel_Slot10(VehicleBlock* block, Entity* vehicle, GameWorld* world); // 0x8262A0E8
void vehicleBlockWheel_Slot11(VehicleBlock* block, Entity* vehicle);            // 0x8262A120
void vehicleBlockWheel_Slot15(VehicleBlock* block, VehiclePhysicsLists* lists); // 0x8262A250
void vehicleBlockWheel_Slot16(VehicleBlock* block, VehiclePhysicsLists* lists); // 0x8262A310

// Has the model show the setting, 0 for what the wheel does by itself.
void UsesStr_setting_automatic_helper(const VehicleBlockWheel* wheel, ModelInstance* model,
                                      int32_t setting); // 0x82629A50
// Turns the model's bones as a wheel of the setting would be.
void UsesStr_setting_automatic_helper_82629B08(const VehicleBlockWheel* wheel, ModelInstance* model,
                                               int32_t setting); // 0x82629B08
// Its sounds.
void vehicleBlockWheel_InitClass_callback_helper_8262A8C0(Entity* vehicle, VehicleBlockWheel* wheel); // 0x8262A8C0
// Its effects.
void vehicleBlockWheel_InitClass_callback_helper_8262A9D0(Entity* vehicle, VehicleBlockWheel* wheel); // 0x8262A9D0
// Its bones.
void vehicleBlockWheel_InitClass_callback_helper_8222C410(Entity* vehicle, VehicleBlockWheel* wheel); // 0x8222C410
void vehicleBlockWheel_InitClass_callback_helper(Entity* vehicle, VehicleBlockWheel* wheel); // 0x821E8CD0, its marks
// Lays a skid mark's quad and records it; 0 when it isn't laid.
int32_t vehicleBlockWheel_InitClass_callback_helper_826297D0(Entity* vehicle, const Vec4* corners, const Vec4* values,
                                                             const float* uvs); // 0x826297D0
void vehicleBlockWheel_InitClass_callback_helper_8252EAC0(Entity* vehicle, const Vec4* corners, const Vec4* values,
                                                          const float* uvs); // 0x8252EAC0, records it
