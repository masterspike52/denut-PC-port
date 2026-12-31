#pragma once

#include <cstdint>

#include "core/math.h"
#include "game/app.h"
#include "game/challenges.h"
#include "game/entity.h"
#include "game/garage_ui.h"
#include "game/ingame_view.h"
#include "game/input.h"
#include "game/loading_screen.h"
#include "game/multiplayer.h"
#include "game/vehicle_block_grid.h"
#include "game/vehicle_editor.h"
#include "game/vehicle_join.h"
#include "game/vehicle_placement.h"
#include "game/worlds.h"

struct Camera;
struct ComponentInfoSetting;
struct ModelInstance;
struct ComponentInfoEntry;

// Makes an editor; a range of -1 takes the params' own.
VehicleEditor* VehicleEditor_Create(Entity* avatar, PitStopGarage* garage, const VehicleEditorParams* params,
                                               float range); // 0x8262D128
// Gives the editor its world and player, and with marker the marker it shows around its vehicle.
void VehicleEditor_SetWorldAndPlayer(VehicleEditor* editor, GameWorld* world, Profile* player,
                                    int32_t marker); // 0x8262DFC8
void VehicleEditor_Step(VehicleEditor* editor, WorldPad* pad, Camera* camera, float time); // 0x821B7120, its step
void VehicleEditor_ForgetEntity(VehicleEditor* editor, Entity* entity); // 0x8262DF50, the entity is going away
// The vehicle broke in two by the packed offsets: the editor keeps the half with more blocks, which it returns.
Entity* VehicleEditor_KeepLargerHalf(VehicleEditor* editor, Entity* vehicle, Entity* split, const uint32_t* origin,
                                       const uint32_t* offset); // 0x8262E0A0

// The cursor, in directions 0 to 3 with the stick and 4 and 5 with the triggers.
bool VehicleEditor_UpdateCursor(VehicleEditor* editor, Camera* camera, WorldPad* pad); // 0x8262CBE8
bool VehicleEditor_MoveCursorIfClear(VehicleEditor* editor, Camera* camera, int32_t direction); // 0x82632E48
bool VehicleEditor_MoveCursorByCell(VehicleEditor* editor, Camera* camera, int32_t direction); // 0x82633670
void Quat_GetAxisNearestUp(const Vec4* rotation, Vec4* out); // 0x82633A58, the axis it turns up
bool VehicleEditor_IsCursorPathClear(VehicleEditor* editor, const uint32_t* from); // 0x82633BA0, nothing is hit
// Whether something other than vehicles is between two cells of the grid.
bool VehicleBlockGrid_IsBlockedBetweenCells(VehicleBlockGrid* grid, GameWorld* world, const uint32_t* to,
                                    const uint32_t* from); // 0x825EB270

// Fills nearbyVehicles with the vehicles in reach.
void VehicleEditor_CollectNearbyVehicles(VehicleEditor* editor);             // 0x82633E58
int32_t VehicleEditor_VisitNearbyVehicle(void* entry, void* context);   // 0x82633F20
void VehicleEditor_StepMarker(VehicleEditor* editor, float time); // 0x82634108, the marker's step
// Hands the avatar's outline effect the blocks to draw.
void VehicleEditor_UpdateOutlines(VehicleEditor* editor); // 0x82634240
void VehicleEditor_AddVehicleOutlines(VehicleEditor* editor, Entity* vehicle, PitStopGarage* garage); // 0x82634370
bool VehicleEditor_GetBlockOutlineColour(VehicleEditor* editor, uint32_t* colour, const VehicleBlock* block,
                                           int32_t step, int32_t* flash); // 0x826344C0

// Mode 3: picking blocks on the vehicle.
void VehicleEditor_StepSelecting(VehicleEditor* editor, WorldPad* pad, Camera* camera, float time); // 0x8262E538
bool VehicleEditor_UpdateSelectCursor(VehicleEditor* editor, Camera* camera, WorldPad* pad);      // 0x8262EA38
void IngameView_PreviewerSetPartSetting(Profile* player, const char* key);                 // 0x825561F0
int32_t VehicleEditor_DeleteSelected(VehicleEditor* editor); // 0x8262EE50, deletes what is selected
int32_t VehicleEditor_PickUpSelected(VehicleEditor* editor); // 0x8262EFC0, takes it off to hold it
int32_t VehicleEditor_OnBlockSettingChosen(void* data, int32_t setting, ComponentInfoEntry* component,
                                int32_t closed);                                                       // 0x8262F308
void VehicleEditor_SetUpSettingModel(void* data, int32_t setting, ModelInstance* model, uint32_t* colour); // 0x8262F3A8
void VehicleEditor_TickSettingModel(void* data, int32_t setting, ModelInstance* model, float time);       // 0x8262F420
void VehicleEditor_SetGroupSelected(VehicleEditor* editor, int32_t select); // 0x8262F4E8, the cursor's block's group
// Mode 6: painting.
void VehicleEditor_StepPainting(VehicleEditor* editor, WorldPad* pad, Camera* camera); // 0x8262F598
void VehicleEditor_UpdatePaintCursor(VehicleEditor* editor, Camera* camera, WorldPad* pad); // 0x8262F978
// Mode 4: choosing one of the vehicles in reach.
void VehicleEditor_StepPicking(VehicleEditor* editor, WorldPad* pad, Camera* camera);    // 0x8262FC70
int32_t VehicleEditor_PickVehicleByStick(VehicleEditor* editor, WorldPad* pad, Camera* camera); // 0x8262FFC0
int32_t VehicleEditor_OnPickedInfoClosed(void* data, int32_t setting, ComponentInfoEntry* component,
                                       int32_t closed); // 0x826302F8

// Mode 1: placing what is held (vehicle_editor_parts.cpp).
void VehicleEditor_StepPlacing(VehicleEditor* editor, WorldPad* pad, Camera* camera); // 0x82630628
void VehicleEditor_PlaceHeld(VehicleEditor* editor);                         // 0x82630CC0, puts it down
void VehicleEditor_PutHeldBack(VehicleEditor* editor);                // 0x82630F88, puts it back
void VehicleEditor_CollectBlockingBlocks(VehicleEditor* editor);                // 0x82631048, fills blockingBlocks
int32_t VehicleEditor_VisitBlockingCell(const uint32_t* cell, void* context);      // 0x826313F8
bool VehicleEditor_DeleteBlockingBlocks(VehicleEditor* editor);                // 0x82631210, deletes blockingBlocks
int32_t VehicleEditor_OnHeldInfoClosed(void* data, int32_t setting, ComponentInfoEntry* component,
                                              int32_t closed); // 0x82631450
// Shows the first hint that applies once the held vehicle is on, or drops the hints; the flags come from the held one.
bool VehicleEditor_ShowHintAfterPlacing(VehicleEditor* editor, int32_t isLoose, int32_t needsFuel, int32_t needsEngine, int32_t needsAmmo,
                                         int32_t unk5); // 0x82631498
bool Vehicle_IsWeightFarFromWheels(Entity* vehicle);       // 0x826316A8, its weight is far off its middle
bool VehicleEditor_CanDropHeld(VehicleEditor* editor); // 0x826317B8, whether it can be dropped
void VehicleEditor_UpdatePlaceLabels(VehicleEditor* editor);          // 0x82631940, mode 1's labels
bool VehicleEditor_JoinHeldAtCell(VehicleEditor* editor, const uint32_t* cell); // 0x82631C38, joins it at the cell
void VehicleEditor_MoveHeld(VehicleEditor* editor, Camera* camera, WorldPad* pad);    // 0x82631FF0
int32_t VehicleEditor_TurnHeld(VehicleEditor* editor, WorldPad* pad, Camera* camera); // 0x826323B0
// Whether the held blocks can turn about the cursor without running into anything.
int32_t VehicleEditor_CanTurnHeld(VehicleEditor* editor, const Vec4* to, const Vec4* from); // 0x826325B0
int32_t VehicleEditor_VisitTurnedCell(const uint32_t* cell, void* context); // 0x826327E0
// Counts the blocks listed anew for the player; whether they have each block of the vehicle.
int32_t GarageBlocks_HasEnoughForVehicle(Entity* vehicle, Profile* player); // 0x824FB468
// The dpad's eighth turn on the turn, about the axis nearest the camera's right or up; 0 when there is none.
int32_t BlockTurn_TurnByDpad(const Vec4* rotation, const Vec4* turn, WorldPad* pad, Camera* camera,
                                            Vec4* out, int32_t upDown, int32_t leftRight); // 0x825472C0
// What is in the cell: 1 a block, 2 something in the world, 0 nothing.
int32_t VehicleBlockGrid_GetCellContents(VehicleBlockGrid* grid, const uint32_t* cell, int32_t checkWorld,
                                            GameWorld* world, Entity* other); // 0x825EB1F8
bool VehicleBlockGrid_IsWorldInCell(VehicleBlockGrid* grid, GameWorld* world,
                                                  const uint32_t* cell, Entity* other); // 0x825EB348

// What the modes inline.
namespace vehicle_editor
{
constexpr uint8_t kHiddenFlag = 0x20;   // a block's editorFlags: it's in the cursor's way
constexpr uint8_t kCursorFlag = 0x40;   // the cursor is on it
constexpr uint8_t kSelectedFlag = 0x80; // it's selected

constexpr uint32_t kButtonA = 0x1000;
constexpr uint32_t kButtonB = 0x2000;
constexpr uint32_t kButtonX = 0x4000;
constexpr uint32_t kButtonY = 0x8000;
constexpr uint32_t kButtonLeftShoulder = 0x100;
constexpr uint32_t kButtonRightShoulder = 0x200;
constexpr uint32_t kTriggerLeft = 0x10000;
constexpr uint32_t kTriggerRight = 0x20000;
constexpr uint32_t kDpad = 0xF;

inline const AssetId kNoBlock = 0; // dword_82108278

inline const PadSample& Pad(const WorldPad* pad)
{
    return pad->state.samples[pad->state.latestIndex];
}

inline uint32_t Slot(const VehicleEditor* editor)
{
    return Player_SlotFromController(editor->player);
}

inline GaragePlayerSlot& GarageSlot(VehicleEditor* editor)
{
    return editor->garage->slots[Slot(editor)];
}

inline bool IsLocal(const Entity* entity)
{
    return entity->netObject ? NetObj_IsLocal(entity->netObject) : entity->isLocal != 0;
}

inline uint8_t& BlockFlags(const VehicleEditor* editor, VehicleBlock* block)
{
    return block->editorFlags[Slot(editor)];
}

inline bool Selected(const VehicleEditor* editor, const VehicleBlock* block)
{
    return editor->player && block->editorFlags[Slot(editor)] & kSelectedFlag;
}

inline void Cue(VehicleEditor* editor, int32_t cue)
{
    VehicleEditor_PlayCue(editor, cue, nullptr);
}

inline void CueAtCursor(VehicleEditor* editor, int32_t cue)
{
    Vec4 position;
    Vehicle_GridPosToWorld(editor->vehicle, &editor->cursor, &position);
    VehicleEditor_PlayCue(editor, cue, &position);
}

// The garage has something to save.
inline void MarkChanged(VehicleEditor* editor)
{
    if (editor->isInGarage)
        GarageSlot(editor).hasUnsavedChanges = 1;
}

// Gives the query back to the world.
inline void ReleaseQuery(WorldQuery* query)
{
    query->ignored.count = 0;
    query->ignored.end = query->ignored.data;
    query->world->objectGrid.slotsInUse[query->slot] = 0;
}

inline void Hint(VehicleEditor* editor, int32_t hint)
{
    Garage_ShowHint(editor->garage, editor->player, hint);
}

inline GaragePreviewer* Previewer(const VehicleEditor* editor)
{
    return static_cast<GaragePreviewer*>(IngameView_GetPreviewerScene(g_app->layoutStack, editor->player));
}

inline uint32_t BlockCount(Entity* vehicle)
{
    if (vehicle->blockGrid.sizesAreStale)
        VehicleBlockGrid_UpdateBounds(&vehicle->blockGrid);
    return vehicle->blockGrid.blockCount;
}

inline uint32_t Rotate(uint32_t packed, const Vec4& rotation)
{
    uint32_t out;
    PackedGridPos_Rotate(&out, &rotation, &packed);
    return out;
}

inline uint32_t CentroidCell(Entity* vehicle)
{
    uint32_t cell;
    VehicleBlockGrid_GetCentroidGridPos(&vehicle->blockGrid, &cell);
    return cell;
}

// Raises the vehicle for the held one to fit under it.
inline void Lift(VehicleEditor* editor)
{
    Entity* const vehicle = editor->vehicle;
    const float lift = Vehicle_GetLiftToFitUnder(vehicle, editor->held, &editor->heldOrigin, editor->turn);
    if (vehicle->noEditBlockCount)
        vehicle->liftHeight = 0.0f;
    else if (lift > vehicle->liftHeight)
        vehicle->liftHeight = lift;
}
} // namespace vehicle_editor
