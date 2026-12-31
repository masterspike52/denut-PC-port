#pragma once

#include <cstdint>

#include "core/array.h"
#include "core/asset_id.h"
#include "game/entity.h"
#include "game/level_script.h"
#include "game/multiplayer.h"
#include "game/objects.h"
#include "game/replay_recorder.h"
#include "game/vehicle_block.h"
#include "game/worlds.h"

class VehicleBlockNetObject; // 0x82161438
class VehicleBlockWeaponNetObjControls;

// A vehicle block class's 960-byte params, also the block's asset; GarageBlockAsset is the same.
struct VehicleBlockParams : ObjCreateParams
{
    uint32_t kind;     // 0x98, the block's, 3 for the seats
    int32_t placeKind; // 0x9C, its first place's kind
    char textKey[0x40]; // 0xA0, its "vehicleblock_loctext" key
    char unkE0[0x40];   // 0xE0
    uint32_t hintDialog;    // 0x120
    AssetId modelAsset; // 0x124, its model
    uint8_t unk128[4];
    AssetId cellsAsset;         // 0x12C, the asset whose sections give its size, points and shapes
    char paintColourName[0x20]; // 0x130, a "paint_colours" entry's name, or empty
    char seenFlagName[0x40];
    float mass;   // 0x190, its mass
    float health; // 0x194, the block's baseHealth
    float fuel;  // 0x198, the fuel an engine holds
    int32_t propertyLevels[9]; // 0x19C, each "property_" level from 1 (very low) to 5 (very high), or 0 for none
    struct
    {
        AssetId animation; // 0x00, the animation
        AssetId heldAsset; // 0x04, an asset held while it plays
    } stateAnimations[10]; // 0x1C0, per state
    int32_t mirrorTurnX;  // 0x210 to 0x21C, the block's
    int32_t mirrorTurnY;  // 0x214
    int32_t mirrorTurnZ;  // 0x218
    int32_t ignoresTurn;  // 0x21C
    int32_t hasFixedUnderwaterWeight; // 0x220, set, its shapes' underwaterWeight and faces' unk04 are fixed
    int32_t leavesCellFree;       // 0x224, set, it takes flag 0x40
    char className[0x40];             // 0x228
    char sub1Name[0x40];             // 0x268
    char sub2Name[0x40];             // 0x2A8
    char collisionSoundName[0x40]; // 0x2E8, its collision sounds' name
    char damageTypeName[0x40];     // 0x328, its damage type's name in the world's collisionEffects
    char damageColumnName[0x40];   // 0x368, and its damage column's
    uint8_t unk3A8[4];
    uint32_t firstButton;    // 0x3AC, the button its first entry answers to, 1 to 4, or 0
    uint32_t secondButton;   // 0x3B0, and its second
    int32_t noButtonsOnline; // 0x3B4, set, neither does while g_isOnline is set
    AssetId icon;            // 0x3B8, its icon
    uint32_t blockBits;      // 0x3BC, the block's
};
static_assert(sizeof(VehicleBlockParams) == 0x3C0);

// A vehicle block class: what VehicleBlockClass calls, the steps an object class starts with among them.
struct VehicleBlockTable : ObjectClass
{
    int32_t (*attachToVehicle)(VehicleBlock* block, Entity* vehicle, uint32_t position, int32_t rotation, // 0x14
                     uint32_t* shift, uint32_t flags);
    void (*detachFromVehicle)(VehicleBlock* block, Entity* vehicle, GameWorld* world); // 0x18
    void (*update)(VehicleBlock* block, Entity* vehicle, float dt);                    // 0x1C
    void (*secondUpdate)(VehicleBlock* block, Entity* vehicle, float dt);              // 0x20
    void (*enterWorld)(VehicleBlock* block, Entity* vehicle, GameWorld* world);        // 0x24
    void (*leaveWorld)(VehicleBlock* block, Entity* vehicle, GameWorld* world);        // 0x28
    void (*addShapes)(VehicleBlock* block, Entity* vehicle);                           // 0x2C
    void (*removePhysics)(VehicleBlock* block, Entity* vehicle);                       // 0x30
    void (*onDriverEntered)(VehicleBlock* block, Entity* vehicle);                            // 0x34
    void (*onDriverLeft)(VehicleBlock* block, Entity* vehicle);                             // 0x38
    void (*addToPhysicsLists)(VehicleBlock* block, VehiclePhysicsLists* lists);        // 0x3C
    void (*readPhysicsLists)(VehicleBlock* block, VehiclePhysicsLists* lists);         // 0x40
    void (*refill)(VehicleBlock* block, Entity* vehicle);                              // 0x44
    void (*fire)(VehicleBlock* block, Entity* vehicle, int32_t index);                 // 0x48
    void (*stopFire)(VehicleBlock* block, Entity* vehicle, int32_t index);             // 0x4C
    void (*takeNetPair)(VehicleBlock* block, Entity* vehicle, int32_t* pair);          // 0x50
    void (*fillNetPair)(VehicleBlock* block, Entity* vehicle, int32_t* pair);          // 0x54
    int32_t (*sendsNetPair)(VehicleBlock* block);                                      // 0x58
    void (*fireRemotely)(VehicleBlock* block, Entity* vehicle);                        // 0x5C
    int32_t (*canFire)(VehicleBlock* block, Entity* vehicle);                          // 0x60
    void (*unk64[7])();
};
static_assert(sizeof(VehicleBlockTable) == 32 * sizeof(void*));

// Port-only: the class table a getter gives, filled once by Init.
template <void (*Init)(VehicleBlockTable*)>
const ObjectClass* VehicleBlockTable_Get()
{
    static const VehicleBlockTable table = [] {
        VehicleBlockTable made{};
        Init(&made);
        return made;
    }();
    return &table;
}

// What a block's shapes chunk's blockShapes holds for each shape, 132 bytes.
struct BlockShapeRecord
{
    int32_t modelValueCount;
    uint32_t modelValueIndex; // 0x04, the model value it goes by
    uint8_t unk08[0x3C];
    uint32_t modelValue; // 0x44, the value it's there with
    uint8_t unk48[0x3C];
};
static_assert(sizeof(BlockShapeRecord) == 132);

// A block's sound slot, 16 bytes on the Xbox.
struct VehicleBlockSoundSlot
{
    AudioEmitterHandle emitter; // 0x00
    int32_t isTaken;            // 0x0C, set while it's taken
};

// The inlined test of an object's net object, or its isLocal without one.
inline bool Block_IsLocal(const Object* object)
{
    return object->netObject ? NetObj_IsLocal(object->netObject) : object->isLocal != 0;
}

// Records the block's event with the current level script while it records the block.
template <typename Event>
void Block_RecordEvent(VehicleBlock* block, int32_t type, Event event)
{
    LevelScript* const script = Level_CurrentScript();
    if (!script || !script->isRecording || script->isReplay)
        return;
    if (const ScriptHandle* const entry = ScriptHandles_Find(&script->handles, block, 0))
    {
        event.id = entry->id;
        script->recorder->RecordEvent(script, type, &event);
    }
}

// The inlined change of state: plays its animation, or without one drops the last and waits animStateTimeLeft out
// instead. held is what holdsAnimState gets.
void Block_StartState(VehicleBlock* block, int32_t state, int32_t held = 0);
// The inlined guard of most of those: nothing may change the state while animMode is 1 or 3, or holdsAnimState is set.
inline bool Block_StateLocked(const VehicleBlock* block)
{
    return block->animMode == 3 || block->animMode == 1 || block->holdsAnimState;
}

// The two together, as most classes do them: the change where it may, then animMode set to lock.
inline void Block_ChangeState(VehicleBlock* block, int32_t state, int32_t lock)
{
    if (!Block_StateLocked(block))
        Block_StartState(block, state);
    vehicleBlock_SetAnimMode(block, lock);
}

const ObjectClass* VehicleBlock_GetClass();                               // 0x826077A8
void vehicleBlock_InitClass(VehicleBlockTable* table);                    // 0x826077F0
void vehicleBlock_GetSize(ObjectSizes* sizes);                            // 0x82618A00
int32_t vehicleBlock_Init(Object* object, const ObjCreateParams* params); // 0x82607A38
void vehicleBlock_Destroy(Object* object);                                // 0x82609ED0
void vehicleBlock_HandleMessage(Object* object, void* message);           // 0x821E3290
MultiplayerObject* vehicleBlock_CreateNetObject(MultiplayerSession* party);         // 0x826078D8
int32_t vehicleBlock_AttachToVehicle(VehicleBlock* block, Entity* vehicle, uint32_t position, int32_t rotation,
                           uint32_t* shift, uint32_t flags);                            // 0x82618850
void vehicleBlock_DetachFromVehicle(VehicleBlock* block, Entity* vehicle, GameWorld* world);  // 0x82623018
void vehicleBlock_Update(VehicleBlock* block, Entity* vehicle, float dt);        // 0x82212A48
void vehicleBlock_EnterWorld(VehicleBlock* block, Entity* vehicle, GameWorld* world);  // 0x8260F230
void vehicleBlock_LeaveWorld(VehicleBlock* block, Entity* vehicle, GameWorld* world); // 0x82614B68
void vehicleBlock_AddShapes(VehicleBlock* block, Entity* vehicle); // 0x82600A20
void vehicleBlock_RemovePhysics(VehicleBlock* block, Entity* vehicle); // 0x8261B7A0
void vehicleBlock_OnDriverEntered(VehicleBlock* block, Entity* vehicle); // 0x82617418
void vehicleBlock_OnDriverLeft(VehicleBlock* block, Entity* vehicle); // 0x82622FB0

int32_t vehicleBlockAircushion_AttachToVehicle(VehicleBlock* block, Entity* vehicle, uint32_t position, int32_t rotation,
                                   uint32_t* shift, uint32_t flags); // 0x825FEFD8, flags 0x41003
int32_t VehicleBlockArmour_AttachToVehicle(VehicleBlock* block, Entity* vehicle, uint32_t position,
                                            int32_t rotation, uint32_t* shift, uint32_t flags); // 0x826009E8, 0x200001
int32_t vehicleBlock_AttachWithUpdates(VehicleBlock* block, Entity* vehicle, uint32_t position,
                                            int32_t rotation, uint32_t* shift, uint32_t flags); // 0x82600F50, 1

// Plays the state's animation; false when it has none or its state is locked.
bool vehicleBlock_PlayAnimState(VehicleBlock* block, int32_t state, int32_t unk); // 0x826002F8
// Gives the block its asset's colour again; 1 with an effect spawned where it was painted another.
int32_t vehicleBlock_Unpaint(VehicleBlock* block, int32_t effect); // 0x8260AD18
void vehicleBlock_SetPaintColour(VehicleBlock* block, const uint32_t* colour, int32_t effect); // 0x8260AE08
void vehicleBlock_SpawnEMPSmoke(VehicleBlock* block, GameWorld* world); // 0x8260DEE0
// A sound slot plays the cue at the position; the slot's index is -1 while it has none.
void vehicleBlock_PlaySoundInSlot(VehicleBlock* block, const uint32_t* cue, const Vec4* position,
                                  int32_t unk, int32_t* slot);             // 0x8261C7C8
int32_t vehicleBlock_ReleaseSoundSlot(VehicleBlock* block, int32_t* slot); // 0x8261C888
int32_t vehicleBlock_AllocSoundSlot(VehicleBlock* block);                  // 0x8261C8E8
inline VehicleBlockSoundSlot* Block_SoundSlot(const VehicleBlock* block, int32_t slot)
{
    return reinterpret_cast<VehicleBlockSoundSlot*>(block->soundSlots->begin) + slot;
}
// The inlined test of a slot's index before either: -1 is none.
inline bool Block_HasSoundSlot(const VehicleBlock* block, int32_t slot)
{
    return slot != -1 && static_cast<uint32_t>(slot) < Array_Count(block->soundSlots);
}

uint32_t vehicleBlock_GetReceivedNetState(const VehicleBlock* block); // 0x82617190, its pair as its net object has it
// The step several classes' Update inlines: a block that isn't local takes the pair its net object has.
void Block_TakeNetPair(VehicleBlock* block, Entity* vehicle);

// The base class's steps.
int32_t CollisionDamageTable_FindColumn(const void* const* table, const char* name); // 0x82384F08, a damage column, or -1
void vehicleBlock_InitModelAndPaint(VehicleBlock* block, const VehicleBlockParams* params); // 0x8260ABA0
void vehicleBlock_InitDensityShapes(VehicleBlock* block, const VehicleBlockParams* params,
                                           const uint32_t* asset);                  // 0x82619620
void vehicleBlock_InitCells(VehicleBlock* block, const uint32_t* asset); // 0x8260DFF0
void vehicleBlock_InitConnectionPoints(VehicleBlock* block, const uint32_t* asset); // 0x826163F8
void vehicleBlock_InitMassAndShape(VehicleBlock* block, const VehicleBlockParams* params); // 0x8260EFC8
void vehicleBlock_InitAnimation(VehicleBlock* block, const VehicleBlockParams* params);          // 0x825FFAB0
void vehicleBlock_InitSeatPoints(VehicleBlock* block, const VehicleBlockParams* params); // 0x82617258
int32_t VehicleBlockGrid_PlaceBlock(VehicleBlockGrid* grid, VehicleBlock* block, uint32_t* position,
                                  uint32_t* shift);                                      // 0x825EBFE8
int32_t VehicleBlockGrid_VisitIsCellFree(const uint32_t* cell, void* context);                // 0x825EC360
int32_t VehicleBlockGrid_VisitClearCell(const uint32_t* cell, void* context);            // 0x825EC3A8
void vehicleBlock_GetTurnedBox(const VehicleBlock* block, uint32_t position, uint32_t* min,
                                        uint32_t* max, const Vec4* rotation);   // 0x8260E5B8
int32_t VehicleBlockGrid_GetMaxSize(VehicleBlockGrid* grid);                    // 0x825EB760
void Vehicle_RemovePendingBlock(Entity* vehicle, VehicleBlock* block);          // 0x825EE338
void vehicleBlock_UpdateHealth(VehicleBlock* block, Entity* vehicle, float dt); // 0x82212090
void vehicleBlock_UpdateAnimation(VehicleBlock* block, float dt);         // 0x82212428
void vehicleBlock_UpdateModel(VehicleBlock* block, Entity* vehicle, float dt);         // 0x82212B40
void VehicleBlockNetObject_SyncFields(VehicleBlockNetObject* net);            // 0x82616890
void VehicleBlockWeaponNetObjControls_SyncAim(VehicleBlockWeaponNetObjControls* aim); // 0x82628580
void vehicleBlock_AddProbeShapes(VehicleBlock* block, Entity* vehicle);           // 0x8260F3A8
void vehicleBlock_AddCollisionShapes(VehicleBlock* block, Entity* vehicle);     // 0x82600B50
void vehicleBlock_StartOffState(VehicleBlock* block);                           // 0x825FFC18
