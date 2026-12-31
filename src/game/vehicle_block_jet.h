#pragma once

#include <cstdint>

#include "game/vehicle_block_class.h"
#include "game/vehicle_block_engines.h"
#include "game/vehicle_block_sounds.h"
#include "game/worlds.h"

// The jet engine and propeller block class: vehicleBlockJetEngine, type 273, whose blocks' kind is 8.

struct VehicleBlockJetEngineParams : VehicleBlockParams
{
    float consumption;           // 0x3C0 to 0x3DC, the block's
    float fullThrust;            // 0x3C4
    float waterThrustScale;      // 0x3C8
    int32_t runsWhere;           // 0x3CC
    int32_t pushesWithoutFlying; // 0x3D0
    int32_t hasAdvancedSettings; // 0x3D4
    float unk3D8;                // 0x3D8, its unk540
    int32_t hasSwitch;           // 0x3DC
    uint8_t unk3E0[0x40];
    float slowestTurnTime;    // 0x420, the seconds a turn takes at its slowest
    float fastestTurnTime;    // 0x424, and at its fastest
    float throttleDownTime;   // 0x428, the seconds its throttle takes down
    float throttleUpTime;     // 0x42C, up
    float pitchUpSlowTime;    // 0x430, back while the vehicle points up
    float pitchDownSpeedTime; // 0x434, and on while it points down
    float bladeStopTime;      // 0x438, the block's
    float unk43C;             // 0x43C, its unk730
    int32_t unk440;           // 0x440, its unk714 in degrees
    float propellerBlur;      // 0x444, the block's
    uint8_t thrusterEntry[0x4C];  // 0x448, a VehicleThrusterEntry as the Xbox lays it out
    BlockSoundRecord startSound;     // 0x494, its sounds: starting
    BlockSoundRecord stopSound;      // 0x4D4, stopping
    BlockSoundRecord runningSound;   // 0x514, running
    BlockSoundRecord switchOnSound;  // 0x554, switched on
    BlockSoundRecord switchOffSound; // 0x594, switched off
    int32_t showsPushDirection; // 0x5D4 to 0x5E0, the block's
    float unfoldedModelValue;   // 0x5D8
    AssetId groundEffects;      // 0x5DC
    AssetId lowGroundEffects;   // 0x5E0
    float unk5E4;               // 0x5E4, its unk888
    float unk5E8;               // 0x5E8, its unk88C
};
static_assert(sizeof(VehicleBlockJetEngineParams) == 0x5EC);

// A jet engine or a propeller, 2240 bytes on the Xbox.
struct VehicleBlockJetEngine : VehicleBlock
{
    float consumption;       // 0x480, what it uses of resource 0 a second
    int32_t hasSwitch;       // 0x484, set for one its driver switches on and off
    float switchDelay;       // 0x488, the time until that can be used again
    int32_t onRequests;      // 0x48C, how many want it on: its switch and the editors holding it
    int32_t isSwitchedOn;    // 0x490, set while it's switched on
    int32_t wasSwitchedOn;   // 0x494, isSwitchedOn a step ago
    int32_t switchState;     // 0x498, its switch
    int32_t nextSwitchState; // 0x49C, what switchState is about to be
    HavokReferencedObject* bladePhantom; // 0x4A0, a shape phantom over its blades
    BlockSoundHandle* switchOnSoundHandle;  // 0x4A4, switched on
    BlockSoundHandle* switchOffSoundHandle; // 0x4A8, switched off
    BlockSoundRecord switchOnSound;         // 0x4AC
    BlockSoundRecord switchOffSound;        // 0x4EC
    float fullThrust;                         // 0x52C, its thrust
    float waterThrustScale;                   // 0x530, which scales that while isInWater is set
    int32_t pushesWithoutFlying;              // 0x534, set, it pushes whether or not the vehicle flies
    int32_t hasAdvancedSettings;              // 0x538, set for one with advanced settings
    int32_t facesForward;                     // 0x53C, what vehicleBlockJetEngine_GetThrustDirection gave
    float unk540;                             // 0x540
    int32_t runsWhere;                        // 0x544, where it runs: 0 out of water, 1 in it, else both
    int32_t canRunHere;                       // 0x548, set while it's where it runs
    int32_t couldRunHere;                     // 0x54C, canRunHere a step ago
    float currentThrust;                      // 0x550, the thrust it gives
    float thrustShare;                        // 0x554, how much of all it has that is, below 0 backwards
    float driverThrustShare;                  // 0x558, a flying vehicle's driver sets how hard it lifts
    Vec4 forceOffset;                              // 0x560, zero
    Vec4 localDirection;                      // 0x570, the way it pushes in its own space, z
    Vec4 worldPosition;                       // 0x580, where it is
    Vec4 worldDirection;                      // 0x590, the way it pushes in the world
    float pointForceLength;                   // 0x5A0, pointForce's length
    float bodyForceLength;                    // 0x5A4, bodyForce's
    float torqueLength;                       // 0x5A8, and torque's
    Vec4 forcePoint;                          // 0x5B0, the point its force works at
    Vec4 pointForce;                          // 0x5C0, that force
    Vec4 bodyForce;                           // 0x5D0, the force on the whole vehicle
    Vec4 torque;                              // 0x5E0, the torque, in the vehicle's space
    BlockSoundHandle* startSoundHandle;     // 0x5F0, starting
    BlockSoundHandle* stopSoundHandle;      // 0x5F4, stopping
    BlockSoundHandle* runningSoundHandle;   // 0x5F8, running
    BlockSoundRecord startSound;            // 0x5FC
    BlockSoundRecord stopSound;             // 0x63C
    BlockSoundRecord runningSound;          // 0x67C
    float heardThrottle;                      // 0x6BC, the throttle heard while a driver aims by hand, smoothed
    float lastThrottleSlider;                 // 0x6C0, "engine_throttle_prop" as last set
    float lastBankSlider;                     // 0x6C4, "engine_prop_bankangle"
    float lastPitchSlider;                    // 0x6C8, "engine_prop_pitchangle"
    float lastChameleonSlider;                // 0x6CC, "chameleon_engine"
    int32_t nozzleParameter;                  // 0x6D4, the render graph's "NOZZLE", or -1
    int32_t secondNozzleParameter;            // 0x6D8, and "NOZZLE1"
    float nozzleOpening;                      // 0x6DC, how far those are open
    float nozzleWobble;                       // 0x6E0, their wobble's turn
    int16_t bladeBone;                        // 0x6E4, the bone of role 77, or 255
    int16_t secondBladeBone;                  // 0x6E6, that of role 78, which turns the other way
    float bladeSpeedShare;                    // 0x6E8, how fast they turn, -1 to 1
    float bladeAngle;                         // 0x6EC, the first's angle, its bone hook's context
    float bladeRamp;                          // 0x6F0, the ramp of its speed, 0 to 1
    float secondBladeAngle;                   // 0x6F4, the second's angle
    float secondBladeRamp;                    // 0x6F8, its ramp
    float secondBladeDelay;                   // 0x6FC, the time before the second follows
    float unfedCoastSpeed;                    // 0x700, the speed as it ran out of fuel or was switched off
    float unfedCoastTime;                     // 0x704, the time it still coasts from that
    int32_t isFed;                            // 0x708, set while it gets what it uses
    float undrivenCoastSpeed;                 // 0x70C, the speed as its driver left
    float undrivenCoastTime;                  // 0x710, the time it coasts from that
    float unk714;                             // 0x714, an angle
    int32_t unk718;                           // 0x718, set while it runs and unk714 isn't 0
    float throttleDownRate;                   // 0x71C, how fast its throttle goes down
    float throttleUpRate;                     // 0x720, up
    float pitchUpSlowRate;                    // 0x724, back while the vehicle points up
    float pitchDownSpeedRate;                 // 0x728, and on while it points down
    float bladeStopTime;                      // 0x72C, the seconds its blades take to stop
    float unk730;                             // 0x730
    float smoothedThrottle;                   // 0x734, its throttle, smoothed; below 0 it stalls
    int32_t isReversing;                      // 0x738, set while that goes down to turn the other way
    int32_t pushedForward;                    // 0x73C, set while it's asked to push forwards
    float slowestTurnSpeed;                   // 0x740, its slowest turning speed
    float fastestTurnSpeed;                   // 0x744, its fastest
    int32_t isInWater;                        // 0x748, set while it's in water
    float waterChangeDelay;                   // 0x74C, runs down before isInWater changes
    float propellerBlur;                      // 0x754, what its "propellerBlur" effects take as parameter 10
    float fuel;                               // 0x758, the fuel it holds
    uint32_t stepsSinceForward;               // 0x75C, the steps since it last pushed forwards
    uint32_t stepsWithoutThrust;              // 0x760, and those it gave nothing for
    int32_t wasDriven;                        // 0x764, isDriven a step ago
    int32_t isDriven;                         // 0x768, set while it's driven
    int32_t restartsSounds;                   // 0x76C, set for its sounds to start again
    int32_t stallEffectsRun;                  // 0x770, set while its "stall" effects run
    int32_t showsPushDirection;               // 0x774, set, a model value shows the way it pushes
    int32_t isEdited;                         // 0x778, set while it's edited
    VehicleThrusterEntry thrusterEntry;               // 0x77C, its thrustShare its part of driveSummary.thrustShareSum, or 0
    Effect* heatHazes[5];                     // 0x7C8, "heatHazeLocator"; all six end at a null
    Effect* flares[5];                        // 0x7DC, "Flare"
    Effect* rearSmokes[5];                    // 0x7F0, "rearSmoke"
    Effect* frontSmokes[5];                   // 0x804, "frontSmoke"
    Effect* firingEffects[5];                 // 0x818, "firingParticlesEffect"
    Effect* bubbles[5];                       // 0x82C, "bubbles"
    EffectInstance* firingInstances[5];       // 0x840, firingEffects's
    EffectInstance* flareInstances[5];        // 0x854, flares's
    float unfoldedModelValue;                 // 0x868, the model value of its unfolded shapes, or -1
    int32_t isUnfolded;                       // 0x86C, whether that's set
    int32_t wantsUnfolded;                    // 0x870, and whether it should be
    AssetId* groundEffects;                   // 0x874, an asset: the effect it blows up from each surface material
    AssetId* lowGroundEffects;                // 0x878, another for the way a little below
    Effect* groundEffect;                     // 0x87C, the effect groundEffects gave
    Effect* lowGroundEffect;                  // 0x880, and lowGroundEffects
    uint8_t groundMaterial;                   // 0x884, the material that was for
    uint8_t lowGroundMaterial;                // 0x885, and that
    float unk888;                             // 0x888
    float unk88C;                             // 0x88C
    HavokAabbPhantom* groundPhantom;          // 0x890, over the ground both rays reach
    Vec4 groundBoxMin;                        // 0x8A0, its box's min
    Vec4 groundBoxMax;                        // 0x8B0, and max
};

const ObjectClass* VehicleBlockJetEngine_GetClass();                                // 0x8260FF90
void vehicleBlockJetEngine_InitClass(VehicleBlockTable* table);                     // 0x8260FFD8
void vehicleBlockJetEngine_GetSize(ObjectSizes* sizes);                             // 0x8260FF78
int32_t vehicleBlockJetEngine_Init(Object* object, const ObjCreateParams* params);  // 0x826100F0
void vehicleBlockJetEngine_Destroy(Object* object);                                 // 0x82610A70
void vehicleBlockJetEngine_HandleMessage(Object* object, void* message);            // 0x82610AF0
int32_t vehicleBlockJetEngine_AttachToVehicle(VehicleBlock* block, Entity* vehicle, uint32_t position, int32_t rotation,
                                    uint32_t* shift, uint32_t flags);               // 0x82610E00
void vehicleBlockJetEngine_DetachFromVehicle(VehicleBlock* block, Entity* vehicle, GameWorld* world);  // 0x82611160
void vehicleBlockJetEngine_Update(VehicleBlock* block, Entity* vehicle, float dt);         // 0x8222E850
void vehicleBlockJetEngine_SecondUpdate(VehicleBlock* block, Entity* vehicle,
                                              float dt);                            // 0x8223FF30
void vehicleBlockJetEngine_EnterWorld(VehicleBlock* block, Entity* vehicle, GameWorld* world);  // 0x826112E0
void vehicleBlockJetEngine_LeaveWorld(VehicleBlock* block, Entity* vehicle, GameWorld* world); // 0x82611458
void vehicleBlockJetEngine_AddShapes(VehicleBlock* block, Entity* vehicle); // 0x82611600
void vehicleBlockJetEngine_OnDriverEntered(VehicleBlock* block, Entity* vehicle); // 0x826116B8
void vehicleBlockJetEngine_OnDriverLeft(VehicleBlock* block, Entity* vehicle); // 0x826118A0
void vehicleBlockJetEngine_AddToPhysicsLists(VehicleBlock* block, VehiclePhysicsLists* lists);     // 0x826119A8
void vehicleBlockJetEngine_ReadPhysicsLists(VehicleBlock* block, VehiclePhysicsLists* lists);     // 0x82611AE0
void vehicleBlockJetEngine_Fire(VehicleBlock* block, Entity* vehicle, int32_t index); // 0x82611B50
void vehicleBlockJetEngine_TakeNetPair(VehicleBlock* block, Entity* vehicle, int32_t* pair); // 0x82611B88

void vehicleBlockJetEngine_UpdateEngineAnimProps(BlockSoundHandle* handle, int32_t index,
                                                 VehicleBlock* block, Vec4* position); // 0x82611BB0
// The way the engine pushes in its own space for the setting; 0 when that's backwards.
int32_t vehicleBlockJetEngine_GetThrustDirection(const VehicleBlockJetEngine* self, Vec4* out, int32_t kind); // 0x82611EE0
// Steps its throttle and turns its blades, for the vehicle's pitch, the throttle asked for and how deep it is.
void vehicleBlockJetEngine_UpdateBlades(VehicleBlockJetEngine* self, Entity* vehicle, float dt, float pitch, float throttle,
                          float depth, bool inWater);                                  // 0x82612020
void vehicleBlockJetEngine_SetPropellerBlurParams(const VehicleBlockJetEngine* self, const Entity* vehicle,
                                                  float blur);                         // 0x82612908
void vehicleBlockJetEngine_StopEngineSounds(Entity* vehicle, VehicleBlockJetEngine* self);      // 0x826129D8, plays it stopping
float vehicleBlockJetEngine_UpdateWaterThrust(VehicleBlockJetEngine* self, float dt, bool inWater); // 0x82612AB8, its thrust
void vehicleBlockJetEngine_ToggleSwitch(Entity* vehicle, VehicleBlockJetEngine* self);     // 0x82612C88, switches it
void vehicleBlockJetEngine_UpdateThrustEffects(VehicleBlockJetEngine* self, const GameWorld* world); // 0x82613268
void vehicleBlockJetEngine_UpdateGroundEffects(VehicleBlockJetEngine* self,
                                                              GameWorld* world); // 0x82613490
bool vehicleBlockJetEngine_IsRayEndUnderWater(const VehicleBlockJetEngine* self, const Vec4& direction,
                                                              const Vec4& start, const Vec4& end); // 0x82613DC0
void vehicleBlockJetEngine_PlaceBladePhantom(const VehicleBlockJetEngine* self);                  // 0x82613E90, moves its phantom
void Vehicle_SwitchOffJetEngines(Entity* vehicle); // 0x826140F0, switches off its engines and its attached vehicles'
// How much of its force it may still give for how fast the body turns that way already.
float Vehicle_GetSpinLimitShare(const Entity* vehicle, const void* body, const Vec4* direction,
                                                      const Vec4* point); // 0x8225D698
// The float the index-th of the graph's properties is bound to in the instance's data.
bool RenderGraph_GetPropertyFloat(const RenderGraph* graph, const RenderGraphInstanceData* data, int32_t index,
                                   float** out); // 0x82270280
