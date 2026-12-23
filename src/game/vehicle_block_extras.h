#pragma once

#include <cstdint>

#include "game/state_attack.h"
#include "game/vehicle_block_class.h"
#include "game/vehicle_block_sounds.h"
#include "game/worlds.h"

struct Effect;

// More block classes a button works, or none: VehicleBlockLogOlympicTorch, vehicleBlockRobofix, type 287,
// vehicleBlockSelfDestruct and vehicleBlockWeight.

struct VehicleBlockLogOlympicTorchParams : VehicleBlockParams
{
    int32_t startsLit;     // 0x3C0, set, it starts lit
    float underWaterTime;  // 0x3C4 to 0x3DC, its HeatState's
    float liquidHitTime;   // 0x3C8
    float hotContactTime;  // 0x3CC
    float flameHitTime;    // 0x3D0
    float selfChangeTime;  // 0x3D4
    float selfRestoreTime; // 0x3D8
    float probeRadius;     // 0x3DC
    uint32_t flameCue; // 0x3E0, its flame's cue
    uint32_t steamCue; // 0x3E4, and its steam's
};
static_assert(sizeof(VehicleBlockLogOlympicTorchParams) == 0x3E8);

// A torch fire lights and water puts out, 1408 bytes on the Xbox.
struct VehicleBlockLogOlympicTorch : VehicleBlock
{
    CalloutEffects calloutEffects; // 0x480, what callouts started for it
    HeatState heat;                // 0x4E8, how hot it is
    uint32_t flameCue;             // 0x548, its cue as kind 1 plays
    uint32_t steamCue;             // 0x54C, and as 0 does
    AudioEmitterHandle emitter; // 0x550
    alignas(16) Vec4 flamePosition; // 0x560, where its flame is on it
    int32_t flamePositionFound;     // 0x570, set once that's found
    int32_t lastSoundKind;          // 0x574, the kind of sound it last played
};

struct VehicleBlockRobofixParams : VehicleBlockParams
{
    float mendInterval;       // 0x3C0, the time between mends
    float mendShare;          // 0x3C4, the part of a block's health each gives
    float mendsBelow;         // 0x3C8, the health it mends below
    AssetId effect;           // 0x3CC, its effect
    Entity_1390_Record sound; // 0x3D0, its sound
};
static_assert(sizeof(VehicleBlockRobofixParams) == 0x410);

// A robofix, 1248 bytes on the Xbox.
struct VehicleBlockRobofix : VehicleBlock
{
    float mendInterval;              // 0x480 to 0x488, its params'
    float mendShare;                 // 0x484
    float mendsBelow;                // 0x488
    int32_t isMending;               // 0x48C, set while it mends
    AssetId effect;                  // 0x490, its effect
    Entity_1390_Handle* soundHandle; // 0x494
    Entity_1390_Record sound;        // 0x498
};

struct VehicleBlockSelfDestructParams : VehicleBlockParams
{
    float countdownTime;                // 0x3C0, the countdown's length
    int32_t pieceCount;                 // 0x3C4, how many pieces it breaks the vehicle into
    float endRadius;                    // 0x3C8, the explosion's end radius
    float startRadius;                  // 0x3CC, and its first
    float explosionTime;                // 0x3D0, how long it lasts
    float startStrength;                // 0x3D4, its strength at first
    float endStrength;                  // 0x3D8, and at the end
    char explosionDamageTypeName[0x40]; // 0x3DC, its damage type's name
    float startLightRate;               // 0x41C, how often its light turns over at first
    float endLightRate;                 // 0x420, and at the end
    Entity_1390_Record sounds[5];       // 0x424, its sounds
};
static_assert(sizeof(VehicleBlockSelfDestructParams) == 0x564);

// A self-destruct, 1712 bytes on the Xbox.
struct VehicleBlockSelfDestruct : VehicleBlock
{
    float countdownTime;                 // 0x480, its params'
    float timeLeft;                      // 0x484, the time left
    int32_t pieceCount;                  // 0x488, the pieces
    int32_t state;                       // 0x48C, 0 at rest, 1 as it counts down, 2 as it goes off, 3 once it has
    float startLightRate;                // 0x490, its light's rate at first
    float lightRateGain;                 // 0x494, what that gains a second
    int32_t lightIsOn;                   // 0x498, set while its light is on
    float lightPhase;                    // 0x49C, the part of a turn it's through
    float lightRate;                     // 0x4A0, its light's rate
    Explosion explosion;                 // 0x4B0, the explosion
    float lightSoundDelay;               // 0x550, the time until the light's sound comes again
    float heldSoundTimeLeft;             // 0x554, how long the third sound goes on
    Entity_1390_Handle* soundHandles[5]; // 0x558, the button's, light's, held one's, that one's end, the blast's
    Entity_1390_Record sounds[5];        // 0x56C, theirs
};

struct VehicleBlockWeightParams : VehicleBlockParams
{
    int32_t weightKind;           // 0x3C0, its kind: 0 a weight, 1 one that floats
    float heldUpWeight;           // 0x3C4, what it holds up
    Entity_1390_Record sounds[2]; // 0x3C8, its sounds as it comes on and goes off
    int32_t usesButton;           // 0x448, set, a button works it
};
static_assert(sizeof(VehicleBlockWeightParams) == 0x44C);

// A weight, 1328 bytes on the Xbox.
struct VehicleBlockWeight : VehicleBlock
{
    int32_t weightKind;                  // 0x480, its kind
    float heldUpWeight;                  // 0x484, what it adds to its vehicle's extraWeight or buoyancy, by its kind
    int32_t usesButton;                  // 0x488, set when a button works it
    int32_t isOn;                        // 0x48C, set while it's on
    int32_t wantsOn;                     // 0x490, what it's to be
    int32_t needsProbeChange;            // 0x494, set until slot 8 gives the vehicle's probe its change
    float switchDelay;                   // 0x498, the time until it takes wantsOn
    float pressDelay;                    // 0x49C, the time until it may change again
    int32_t heldOnByEditing;             // 0x4A0, set while editing holds it on
    Entity_1390_Handle* soundHandles[2]; // 0x4A4, its sounds as it comes on and goes off
    Entity_1390_Record sounds[2];        // 0x4AC, theirs
};

const ObjectClass* VehicleBlockLogOlympicTorch_GetClass();    // 0x826152B8
void VehicleBlockLogOlympicTorch_GetSize(ObjectSizes* sizes); // 0x826152A0
int32_t VehicleBlockLogOlympicTorch_Init(Object* object, const ObjCreateParams* params); // 0x82615360
void VehicleBlockLogOlympicTorch_HandleMessage(Object* object, void* message);           // 0x82615430
int32_t VehicleBlockLogOlympicTorch_Slot5(VehicleBlock* block, Entity* vehicle, uint32_t position,
                                          int32_t rotation, uint32_t* shift, uint32_t flags); // 0x826154B8
void VehicleBlockLogOlympicTorch_Slot7(VehicleBlock* block, Entity* vehicle, float dt); // 0x826154E8
// Shows or hides its flame, or its steam, and plays that's sound.
void VehicleBlockLogOlympicTorch_SetFlameOrSteamEffects(VehicleBlockLogOlympicTorch* block, Entity* vehicle,
                                                        int32_t flame, int32_t on); // 0x82615620
void VehicleBlockLogOlympicTorch_PlayFlameOrSteamSound(VehicleBlockLogOlympicTorch* block, Entity* vehicle,
                                                       int32_t kind); // 0x82615708
void VehicleBlockLogOlympicTorch_GetClass_callback_helper(const VehicleBlockLogOlympicTorch* block,
                                                          Vec4* out); // 0x826157B0, where its flame is

const ObjectClass* VehicleBlockRobofix_GetClass();                                // 0x826199D0
void vehicleBlockRobofix_InitClass(VehicleBlockTable* table);                     // 0x82619A18
void vehicleBlockRobofix_GetSize(ObjectSizes* sizes);                             // 0x826199B8
int32_t vehicleBlockRobofix_Init(Object* object, const ObjCreateParams* params);  // 0x82619AC0
void vehicleBlockRobofix_HandleMessage(Object* object, void* message);            // 0x82619C38
int32_t vehicleBlockRobofix_Slot5(VehicleBlock* block, Entity* vehicle, uint32_t position, int32_t rotation,
                                  uint32_t* shift, uint32_t flags);               // 0x82619CA0
void vehicleBlockRobofix_Slot6(VehicleBlock* block, Entity* vehicle,
                               GameWorld* world);                         // 0x82619D50
void vehicleBlockRobofix_Slot7(VehicleBlock* block, Entity* vehicle, float dt);       // 0x82619E00
void vehicleBlockRobofix_Slot20(VehicleBlock* block, Entity* vehicle, int32_t* pair); // 0x82619F18
void vehicleBlockRobofix_Slot21(VehicleBlock* block, Entity* vehicle, int32_t* pair); // 0x82619F20
void vehicleBlockRobofix_SetActive(VehicleBlock* block, Entity* vehicle, int32_t on); // 0x82619F38
// Picks the vehicle's most hurt block below the health when it mends none; true while it mends one.
bool vehicleBlockRobofix_Slot7_helper(Entity* vehicle, float below); // 0x82201030
void vehicleBlockRobofix_Slot7_helper_825EA940(Entity* vehicle, VehicleBlock* block); // 0x825EA940, mends it

const ObjectClass* VehicleBlockSelfDestruct_GetClass();                                // 0x8261BD80
void vehicleBlockSelfDestruct_InitClass(VehicleBlockTable* table);                     // 0x8261BDC8
void vehicleBlockSelfDestruct_GetSize(ObjectSizes* sizes);                             // 0x8261BD68
int32_t vehicleBlockSelfDestruct_Init(Object* object, const ObjCreateParams* params);  // 0x8261BE70
void vehicleBlockSelfDestruct_Destroy(Object* object);                                 // 0x8261BF70
void vehicleBlockSelfDestruct_HandleMessage(Object* object, void* message);            // 0x8261BFB0
int32_t vehicleBlockSelfDestruct_Slot5(VehicleBlock* block, Entity* vehicle, uint32_t position,
                                       int32_t rotation, uint32_t* shift, uint32_t flags); // 0x8261C000
void vehicleBlockSelfDestruct_Slot6(VehicleBlock* block, Entity* vehicle,
                                    GameWorld* world);                              // 0x8261C130
void vehicleBlockSelfDestruct_Slot7(VehicleBlock* block, Entity* vehicle, float dt); // 0x8261C1F0
void vehicleBlockSelfDestruct_Slot17(VehicleBlock* block, Entity* vehicle);          // 0x8261C350
void vehicleBlockSelfDestruct_Slot8(VehicleBlock* block, Entity* vehicle, float dt); // 0x8261C370
void vehicleBlockSelfDestruct_Slot18(VehicleBlock* block, Entity* vehicle, int32_t index); // 0x8261C488
int32_t vehicleBlockSelfDestruct_Slot24(VehicleBlock* block, Entity* vehicle);       // 0x8261C528
void vehicleBlockSelfDestruct_shared(VehicleBlockSelfDestruct* block);          // 0x8261C558, starts it over
void vehicleBlockSelfDestruct_shared_8261C6F0(VehicleBlockSelfDestruct* block); // 0x8261C6F0, stops its sounds
void vehicleBlockSelfDestruct_InitClass_callback_helper_8261C5B8(VehicleBlockSelfDestruct* block, Entity* vehicle,
                                                                 float dt); // 0x8261C5B8, its countdown's sounds
// Sets the explosion off at the position, with the vehicle's blocks ones it leaves alone.
void vehicleBlockSelfDestruct_InitClass_callback_helper(Explosion* explosion, const Vec4* position,
                                                        const Entity* vehicle); // 0x825426C0
// Breaks the vehicle's joins so it's left in as many pieces, or every one of them without the blocks for it.
void vehicleBlockSelfDestruct_InitClass_callback_helper_825DA750(Entity* vehicle, int32_t pieces); // 0x825DA750
// Adds the block's neighbours not yet taken, and theirs, to the piece; true once it has most.
bool vehicleBlockSelfDestruct_InitClass_callback_helper_825DA5F8(const VehicleBlock* block, uint32_t most,
                                                                 InlineArray* piece, int32_t* taken,
                                                                 const Entity* vehicle); // 0x825DA5F8

const ObjectClass* VehicleBlockWeight_GetClass();                                // 0x82628E38
void vehicleBlockWeight_InitClass(VehicleBlockTable* table);                     // 0x82628E80
void vehicleBlockWeight_GetSize(ObjectSizes* sizes);                             // 0x82628E20
int32_t vehicleBlockWeight_Init(Object* object, const ObjCreateParams* params);  // 0x82628F58
void vehicleBlockWeight_InitClass_callback_8225B3A8(Object* object, void* message); // 0x8225B3A8, HandleMessage
int32_t vehicleBlockWeight_Slot5(VehicleBlock* block, Entity* vehicle, uint32_t position, int32_t rotation,
                                 uint32_t* shift, uint32_t flags);               // 0x82629128
void vehicleBlockWeight_Slot6(VehicleBlock* block, Entity* vehicle, GameWorld* world); // 0x82629228
void vehicleBlockWeight_Slot7(VehicleBlock* block, Entity* vehicle, float dt);         // 0x8224AE60
void vehicleBlockWeight_InitClass_callback(VehicleBlock* block, Entity* vehicle, float dt); // 0x821CD130, slot 8
void vehicleBlockWeight_Slot15(VehicleBlock* block, VehiclePhysicsLists* lists);     // 0x82629320
void vehicleBlockWeight_Slot18(VehicleBlock* block, Entity* vehicle, int32_t index); // 0x826292D0
void vehicleBlockWeight_Slot20(VehicleBlock* block, Entity* vehicle, int32_t* pair); // 0x82629368
void vehicleBlockWeight_InitClass_callback_82274210(VehicleBlock* block, Entity* vehicle,
                                                    int32_t* pair); // 0x82274210, slot 21
void vehicleBlockWeight_InitClass_callback_helper(VehicleBlockWeight* block, Entity* vehicle,
                                                  int32_t on); // 0x826293A0, starts its change
