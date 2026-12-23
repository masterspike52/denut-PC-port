#pragma once

#include <cstdint>

#include "game/vehicle_block_class.h"
#include "game/vehicle_block_sounds.h"
#include "game/worlds.h"

// The engine block class: vehicleBlockEngine, type 272. game/vehicle_block_jet.h has the jet engines.

struct VehicleBlockEngineParams : VehicleBlockParams
{
    float consumption;              // 0x3C0, the block's
    VehicleEngineEntry engineEntry; // 0x3C4, what it adds to the vehicle's physics
    Entity_1390_Record sounds[2];   // 0x404, its sounds
    int32_t drivenModelValue;       // 0x484, a 4-bit model value it sets while someone drives, or -1
};
static_assert(sizeof(VehicleBlockEngineParams) == 0x488);

// An engine, 1424 bytes on the Xbox.
struct VehicleBlockEngine : VehicleBlock
{
    Entity_1390_Handle* runningSoundHandle; // 0x480, running
    Entity_1390_Handle* stopSoundHandle;    // 0x484, as its driver leaves
    Entity_1390_Record sounds[2];           // 0x488
    float lastThrottleSlider;               // 0x508, "engine_throttle" as last set
    float lastChameleonSlider;              // 0x50C, "chameleon_engine" likewise
    float smoothedRpmShare;                 // 0x510, its rpm over the most, smoothed
    float consumption;                      // 0x514, what it uses of resource 0 a second
    float fuel;                             // 0x518, the fuel it holds
    float lastThrottle;                     // 0x51C, the throttle a step ago
    float framesUntilFlare;                 // 0x520, the Xbox's frames until it can flare again, an int there
    int32_t flameIsOn;                      // 0x524, set while its flame runs
    int32_t isFed;                          // 0x52C, set while it gets what it uses
    float wobbleTime;                       // 0x530, the wobble's time
    float wobblePeriod;                     // 0x534, how long one takes
    float wobbleStrength;                   // 0x538, how strong it is
    float wobbleChangeDelay;                // 0x53C, how long until either changes
    VehicleEngineEntry engineEntry;         // 0x540
    int32_t drivenModelValue;               // 0x580, its params'
    int32_t restartsSounds;                 // 0x584, set for its sounds to start again
    Effect* bubbles;                        // 0x588, its "bubbles", run while it's deep enough
};

const ObjectClass* VehicleBlockEngine_GetClass();                                // 0x8260D060
void VehicleBlockEngine_GetSize(ObjectSizes* sizes);                             // 0x8260D048
int32_t VehicleBlockEngine_Init(Object* object, const ObjCreateParams* params);  // 0x8260D110
void VehicleBlockEngine_HandleMessage(Object* object, void* message);            // 0x8260D1D0
int32_t VehicleBlockEngine_AttachToVehicle(VehicleBlock* block, Entity* vehicle, uint32_t position,
                                           int32_t rotation, uint32_t* shift, uint32_t flags); // 0x8260D278, slot 5
void VehicleBlockEngine_DetachFromVehicle(VehicleBlock* block, Entity* vehicle,
                                          GameWorld* world); // 0x8260D390, slot 6
void vehicleBlockJetEngine_Slot7(VehicleBlock* block, Entity* vehicle, float dt); // 0x822356A8, the engine's
void VehicleBlockEngine_GetClass_callback_8260D968(VehicleBlock* block, Entity* vehicle); // 0x8260D968, slot 13
void VehicleBlockEngine_GetClass_callback_8260DAD8(VehicleBlock* block, Entity* vehicle); // 0x8260DAD8, slot 14
void VehicleBlockEngine_GetClass_callback(VehicleBlock* block, VehiclePhysicsLists* lists); // 0x8223A118

void VehicleBlockEngine_SetThrottleSliders(Entity_1390_Handle* handle, int32_t index, VehicleBlock* block,
                                           Vec4* position); // 0x8260D448
void VehicleBlockEngine_callback(void* context);            // 0x825F98F8, tells the vehicle its engine sounds stopped
void VehicleBlockEngine_util(GameWorld* world, VehicleBlockEngine* block); // 0x8260D708, starts it
void UsesStr_flame_8260D7B0(GameWorld* world, VehicleBlockEngine* block);  // 0x8260D7B0, stops it
void UsesStr_flame_helper_8260D8D0(VehicleBlock* block, float rate); // 0x8260D8D0, speeds its animation up
float UsesStr_flame_helper(const Entity* vehicle); // 0x821DE380, its cars' mean rpm over the most, 0 to 1
// Whether the block's in water, and how deep.
bool Group82240418(const VehicleBlock* block, const Entity* vehicle, float* depth); // 0x82240418
// Starts or stops the model's effects of the name; restart begins one that runs again.
void vehicleBlockJetEngine_util_82612BC8(const VehicleBlock* block, const GameWorld* world,
                                         const char* name, bool start, bool restart); // 0x82612BC8
