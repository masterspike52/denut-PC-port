#pragma once

#include <cstdint>

#include "core/math.h"
#include "game/entity.h"
#include "game/worlds.h"

struct BlockSoundHandle;
struct BlockSoundGroup;

// Where a handle's sounds are, called for each block holding it.
using VehicleBlockSoundCallback = void (*)(BlockSoundHandle* handle, int32_t index, VehicleBlock* block,
                                           Vec4* position);

// A sound a block class's params name, 64 bytes there and in the block.
struct BlockSoundRecord
{
    char name[16];        // 0x00, its name
    char groupName[16];   // 0x10, its group's
    uint32_t kindFlags;   // 0x20, a kind: 0 or 3 for one cue, 1 to swap to the second, 2 to add it; 0x10 lets it fade
    float secondCueCount; // 0x24, how many blocks bring the second cue in
    float maxMultiplier;  // 0x28, the most "multiplier" goes to
    int32_t maxSlots;     // 0x2C, how many slots it may take, 0 for its group's own
    float priority;       // 0x30, its priority
    float minPlayTime;    // 0x34, how long the last must have played for another to start
    uint32_t cue;         // 0x38, its cue
    uint32_t secondCue;   // 0x3C, its second
};
static_assert(sizeof(BlockSoundRecord) == 0x40);

struct BlockSoundLink
{
    BlockSoundLink* previous; // 0x00, the one before, the list's head for the first
    BlockSoundLink* next;     // 0x04, the next
};

// What a handle plays through, 144 bytes on the Xbox.
struct BlockSoundSlot
{
    uint32_t playState;             // 0x00, 1 while firstSound plays, 2 while secondSound does
    BlockSoundHandle* handle;     // 0x04, who has it
    AudioEmitterHandle firstSound;  // 0x08
    AudioEmitterHandle secondSound; // 0x14
    float playTime;                 // 0x20, how long it has played
    float priority;                 // 0x24, its handle's priority
    int32_t blockCount;             // 0x28, how many blocks hold it
    VehicleBlock* blocks[25]; // 0x2C
};

// A named sound, 72 bytes on the Xbox.
struct BlockSoundHandle : BlockSoundLink
{
    char name[16];        // 0x08, its name
    uint32_t kindFlags;   // 0x18 to 0x34, its record's
    float secondCueCount; // 0x1C
    float maxMultiplier;  // 0x20
    int32_t maxSlots;     // 0x24
    float priority;       // 0x28
    float minPlayTime;    // 0x2C
    uint32_t cue;         // 0x30
    uint32_t secondCue;   // 0x34
    BlockSoundGroup* group;              // 0x38
    VehicleBlockSoundCallback getPosition; // 0x3C
    BlockSoundSlot* slot;                // 0x40, the slot it last took
    int32_t blockCount;                    // 0x44, how many blocks use it
};

// Sounds that share slots, 1068 bytes on the Xbox.
struct BlockSoundGroup : BlockSoundLink
{
    char name[16];                // 0x08, its name
    int32_t handleCount;          // 0x18, the handle count
    BlockSoundLink handles;     // 0x1C, the handles
    int32_t slotCount;            // 0x24, the slots count
    int32_t playingCount;         // 0x28, how many of them play
    BlockSoundSlot* sharedSlot; // 0x2C, &sharedSlotStorage
    BlockSoundSlot* slots;      // 0x30, slotStorage
    void (*onSlotEmptied)(void* context); // 0x34, called when a slot loses its last block
    void* callbackContext;                // 0x38
    BlockSoundSlot sharedSlotStorage;   // 0x3C
    BlockSoundSlot slotStorage[6];      // 0xCC
};

// A call held back until the next step, 112 bytes on the Xbox.
struct QueuedBlockSoundCall
{
    uint32_t action;            // 0x00, 0 play, 1 set a slider, 2 set the volume, 3 stop
    BlockSoundHandle* handle; // 0x04
    VehicleBlock* block;        // 0x08
    char slider[32];            // 0x10, the slider's name
    float sliderOrVolume;       // 0x30
    Vec4 position;              // 0x60
};

// A stopped slot's sounds, fading out, 16 bytes on the Xbox.
struct BlockSoundTail
{
    void* firstSound;           // 0x00
    void* secondSound;          // 0x04
    BlockSoundHandle* handle; // 0x08
    VehicleBlock* block;        // 0x0C
};

// The sounds of a vehicle's blocks, shared by name so many blocks alike play one.
struct BlockSounds
{
    GameWorld* world;           // 0x00, the world, null while it's in none
    int32_t maxGroups;          // 0x04, the most groups
    int32_t groupCount;         // 0x08, how many there are
    BlockSoundLink groups;    // 0x0C, the groups
    int32_t maxQueued;          // 0x14, the most queued holds
    int32_t queuedCount;        // 0x18, how many it does
    QueuedBlockSoundCall* queued; // 0x1C
    int32_t maxTails;           // 0x20, the tails count
    int32_t tailCount;          // 0x24, how many are taken
    BlockSoundTail* tails;    // 0x28
};

void BlockSounds_Destroy(BlockSounds* sounds);                            // 0x823A1778, frees all it holds
BlockSoundGroup* BlockSounds_FindOrAddGroup(BlockSounds* sounds, const char* name); // 0x823A18B8, makes one if there's none
BlockSoundHandle* BlockSounds_AcquireHandle(BlockSounds* sounds, const BlockSoundRecord* record,
                                         VehicleBlockSoundCallback callback); // 0x823A1A58, null for an empty record
void BlockSounds_SetWorld(BlockSounds* sounds, GameWorld* world);  // 0x823A1C40
void BlockSounds_FreeHandle(BlockSounds* sounds, BlockSoundHandle* handle); // 0x823A1CD8, frees it
// Plays the handle for the block; gives the slot it took, or null.
BlockSoundSlot* BlockSounds_Play(BlockSounds* sounds, BlockSoundHandle* handle, VehicleBlock* block,
                                       const Vec4* position); // 0x823A1E68
int32_t BlockSoundHandle_SetVolume(BlockSoundHandle* handle, VehicleBlock* block, float volume); // 0x823A2100
int32_t BlockSounds_Stop(BlockSounds* sounds, BlockSoundHandle* handle,
                             VehicleBlock* block); // 0x823A21F8, stops it for the block
void BlockSounds_AddBlockToSlot(BlockSounds* sounds, BlockSoundSlot* slot, BlockSoundHandle* handle,
                                    VehicleBlock* block, bool own, const Vec4* position); // 0x823A2338
void BlockSounds_OnBlockLeftSlot(BlockSounds* sounds, BlockSoundSlot* slot, bool own); // 0x823A25B8
void BlockSounds_StopSlot(BlockSounds* sounds, BlockSoundSlot* slot, bool fade);  // 0x823A2798, stops it
int32_t BlockSoundHandle_SetSlider(BlockSoundHandle* handle, VehicleBlock* block, const char* slider,
                             float value); // 0x82204868
int32_t BlockSoundSlot_SetSlider(BlockSoundSlot* slot, const char* slider, float value);             // 0x82204910
void BlockSounds_Update(BlockSounds* sounds, float dt);                        // 0x82234E38, steps them
int32_t BlockSounds_UpdateSlot(BlockSounds* sounds, BlockSoundSlot* slot, float dt); // 0x8222DA70
void BlockSounds_UpdateTails(BlockSounds* sounds);                                    // 0x821E6A30

void Vehicle_ReleaseBlockSound(Entity* vehicle, VehicleBlock* block,
                          BlockSoundHandle* handle); // 0x825F96A0, stops it and drops one use
// Plays the handle for the block, at once or in the next step.
bool Vehicle_PlayBlockSound(Entity* vehicle, VehicleBlock* block, BlockSoundHandle* handle, bool now,
                          const Vec4* position); // 0x825F9708
// Sets one of its sliders for the block, at once or in the next step.
int32_t Vehicle_SetBlockSoundSlider(Entity* vehicle, VehicleBlock* block, BlockSoundHandle* handle,
                                            const char* slider, float value, bool now); // 0x825F97C8
bool Vehicle_IsBlockSoundPlaying(const Entity* vehicle, const VehicleBlock* block,
                          const BlockSoundHandle* handle); // 0x821D15A0, whether the block holds it

void vehicleBlock_PlaceSoundAtVehicle(BlockSoundHandle* handle, int32_t index, VehicleBlock* block,
                                Vec4* position); // 0x825F9878
void vehicleBlock_PlaceAndDuckSound(BlockSoundHandle* handle, int32_t index, VehicleBlock* block,
                                Vec4* position); // 0x825F9890

// The steps the classes inline: a handle for the record while the vehicle has sounds, or null.
inline BlockSoundHandle* Block_MakeSound(Entity* vehicle, const BlockSoundRecord& record,
                                           VehicleBlockSoundCallback callback)
{
    return vehicle->blockSounds ? BlockSounds_AcquireHandle(vehicle->blockSounds, &record, callback) : nullptr;
}

inline void Block_StopSound(Entity* vehicle, VehicleBlock* block, BlockSoundHandle* handle)
{
    if (handle && vehicle->blockSounds)
        BlockSounds_Stop(vehicle->blockSounds, handle, block);
}

inline void Block_DropSound(Entity* vehicle, VehicleBlock* block, BlockSoundHandle*& handle)
{
    if (handle)
        Vehicle_ReleaseBlockSound(vehicle, block, handle);
    handle = nullptr;
}

inline void Block_SetSlider(const Entity* vehicle, VehicleBlock* block, BlockSoundHandle* handle,
                            const char* slider, float value)
{
    if (handle && vehicle->blockSounds)
        BlockSoundHandle_SetSlider(handle, block, slider, value);
}

// Plays it where the vehicle is.
inline void Block_PlayAtVehicle(Entity* vehicle, VehicleBlock* block, BlockSoundHandle* handle)
{
    if (!handle)
        return;
    const Vec4 position = vehicle->position;
    Vehicle_PlayBlockSound(vehicle, block, handle, true, &position);
}

// Has it play there from the next step.
inline void Block_QueueAtVehicle(Entity* vehicle, VehicleBlock* block, BlockSoundHandle* handle)
{
    if (!handle)
        return;
    const Vec4 position = vehicle->position;
    Vehicle_PlayBlockSound(vehicle, block, handle, false, &position);
}

// Plays it where the block is.
inline void Block_PlayAtBlock(Entity* vehicle, VehicleBlock* block, BlockSoundHandle* handle)
{
    if (!handle)
        return;
    const Vec4 position = block->transform.r[3];
    Vehicle_PlayBlockSound(vehicle, block, handle, true, &position);
}

// Sets the "gadget_recharge" slider: how much of its recharge a gadget has had, in percent.
inline void Block_SetRechargeSlider(const Entity* vehicle, VehicleBlock* block, BlockSoundHandle* handle,
                                    float left, float whole)
{
    const float percent = (1.0f - left / whole) * 100.0f;
    Block_SetSlider(vehicle, block, handle, "gadget_recharge", percent < 0.0f ? 0.0f : percent < 100.0f ? percent : 100.0f);
}
