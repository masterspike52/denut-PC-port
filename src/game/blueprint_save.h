#pragma once

#include <cstdint>

struct Entity;
struct Profile;
using AssetId = uint32_t;

// The blueprint save in progress, at 0x82E2B7D8; entityStateSaveBlueprint_GetState makes it on first use.
struct BlueprintSaveState
{
    BlueprintSaveState** callbackState; // 0x00, the running save's pointer back here, cleared through at exit
    int32_t saveFinished;     // 0x04, set once a save has finished
    int32_t saveSucceeded;    // 0x08, set when it succeeded
    uint32_t progressSceneId; // 0x0C, a scene id, -1 for none
    Profile* savingPlayer;    // 0x10, the player who saved
    void* blueprints[2];      // 0x14, per player slot, a Mem_Alloc'd block
    int32_t blueprintIds[2];  // 0x1C, per player slot
    uint8_t names[0x100];     // 0x24
    Entity* heldEntities[2];  // 0x124, per player slot, the entity whose body's noInputCount the block holds up
    float freedTimes[2];      // 0x12C, per player slot, the time the block was freed
    uint8_t isIdle;           // 0x134
    uint8_t unk135[3];
    int32_t overwriteSceneIds[2];  // 0x138, -1 at start
};

BlueprintSaveState* entityStateSaveBlueprint_GetState();               // 0x825EFC00
void entityStateSaveBlueprint_util_callback();                         // 0x82D01378, registered with atexit
void Common_util_825EF778(BlueprintSaveState* state, Profile* player); // 0x825EF778, frees the player's block
void entityStateSaveBlueprint_UpdateSaveResult(BlueprintSaveState* state); // 0x825EFE80

// What UsesStr_garage_loctext_callback_helper_825F94B8 hands its save's fetch: the blueprint and its name.
struct BlueprintSaveSource
{
    const void* blueprint; // 0x00, the blueprint data
    uint32_t size;         // 0x04, its size
    const char16_t* name;  // 0x08, the name, 0x20 characters, or null
};

bool UsesStr_garage_loctext_callback_callback(uintptr_t source, void** data, uint32_t* size); // 0x825F8FE0
bool UsesStr_garage_loctext_callback_helper_825F94B8(const void* data, uint32_t size, const AssetId* id,
                                                     const char16_t* name, Profile* player); // 0x825F94B8
struct IoResult;
struct VehicleBlueprint;
bool UsesStr_player_callback(uintptr_t blueprint, void** data, uint32_t* size); // 0x825F9060, a copy of it
// Names the blueprint (the gamertag in dashes without a name) and saves it under the id: sync goes to database 0x83
// and waits, else to the player's save database with the callback.
bool UsesStr_player_825F9330(VehicleBlueprint* blueprint, const AssetId* id, const char16_t* name, Profile* player,
                             int32_t sync, void (*callback)(IoResult*, void*), void* userData); // 0x825F9330
bool Group8221A350_825F8F80(uintptr_t vehicle, void** data, uint32_t* size); // 0x825F8F80, its blueprint
// Names the vehicle (the player's name for a blank one) and saves its blueprint under the id: sync goes to database
// 0x83 and waits, else to the player's save database with the callback, counting towards achievement 42.
bool Vehicle_SaveToStorage(Entity* vehicle, const AssetId* id, const char16_t* name, Profile* player, int32_t sync,
                           void (*callback)(IoResult*, void*), void* userData); // 0x825F9150
bool UsesStr_garage_loctext_82559FF8(int32_t kind, char16_t* text, const char** confirm, const char** cancel,
                                     char16_t* guestText, int32_t capacity, Profile* player); // 0x82559FF8
