#pragma once

#include <cstdint>

#include "game/objects.h"

struct BlueprintSaveState;
struct IoResult;
struct Profile;

const ObjectClass* EntityStateReorient_GetClass();      // 0x8246C568
const ObjectClass* EntityStateSaveBlueprint_GetClass(); // 0x8246DF58
const ObjectClass* EntityStateSummonVehicle_GetClass(); // 0x824734D8

// The save's way through the interface: the slot, the name, whether to overwrite, then the save itself.
void entityStateSaveBlueprint_StartSave(BlueprintSaveState* state, Profile* player);              // 0x825EF808
void entityStateSaveBlueprint_ShowNameKeyboard(BlueprintSaveState* state, Profile* player);       // 0x825EF900
void entityStateSaveBlueprint_ConfirmOverwriteOrSave(BlueprintSaveState* state, Profile* player); // 0x825EF9D8
int32_t entityStateSaveBlueprint_Slot5_callback(void* data, const uint32_t* blueprint, uint32_t price,
                                                int32_t closed);            // 0x825EFCB0
void entityStateSaveBlueprint_OnKeyboardDone(bool success, void* data);     // 0x825EFD30
bool entityStateSaveBlueprint_OnOverwriteYes(void* sceneId, Profile* player); // 0x825EFD88
bool entityStateSaveBlueprint_OnOverwriteNo(void* sceneId, Profile* player);  // 0x825EFE08
void entityStateSaveBlueprint_OnSaveComplete(IoResult* result, void* block);  // 0x825EFF88
