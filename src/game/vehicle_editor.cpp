#include "game/vehicle_editor.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdlib>

#include "core/array.h"
#include "core/inline_array.h"
#include "core/memory.h"
#include "game/audio.h"
#include "game/camera.h"
#include "game/challenges.h"
#include "game/display.h"
#include "game/effect_manager.h"
#include "game/engine.h"
#include "game/entity.h"
#include "game/entity_math.h"
#include "game/garage_ui.h"
#include "game/ingame_view.h"
#include "game/level_script.h"
#include "game/level_shapes.h"
#include "game/loading_screen.h"
#include "game/model_instance.h"
#include "game/multiplayer.h"
#include "game/profiles.h"
#include "game/ui.h"
#include "game/vehicle_block_grid.h"
#include "game/vehicle_placement.h"
#include "game/world_effects.h"
#include "game/world_step.h"
#include "game/worlds.h"
#include "libraries/d3d.h"
#include "libraries/havok.h"
#include "libraries/xui.h"
#include "platform/platform.h"

namespace
{
constexpr AssetId kNone = 0;         // dword_82108278
constexpr uint32_t kZeroPacked = 0;  // dword_82105E4C
constexpr Vec4 kIdentity{0.0f, 0.0f, 0.0f, 1.0f}; // kDefaultRotation
constexpr float kHalfPi = 1.5707964f;              // flt_82109808
constexpr int32_t kMaxSpan = 19;

ViewportLayoutStack* Owner()
{
    return g_app->layoutStack;
}

uint32_t Slot(const VehicleEditor* editor)
{
    return Player_SlotFromController(editor->player);
}

GaragePlayerSlot& GarageSlot(VehicleEditor* editor)
{
    return editor->garage->slots[Slot(editor)];
}

uint32_t GridSize(Entity* vehicle)
{
    uint32_t size;
    VehicleBlockGrid_GetSizePacked(&vehicle->blockGrid, &size);
    return size;
}

// The vehicle's size less one cell each way, at least none.
uint32_t GridExtent(Entity* vehicle)
{
    uint32_t extent = PackedGridPos_Sub(GridSize(vehicle), PackedGridPos_Make(1, 1, 1));
    PackedGridPos_Max(&extent, &extent, &kZeroPacked);
    return extent;
}

uint32_t Rotate(uint32_t packed, int32_t turn)
{
    uint32_t out;
    PackedGridPos_Rotate(&out, &kBlockTurns[turn], &packed);
    return out;
}

uint32_t CentroidCell(Entity* vehicle)
{
    uint32_t cell;
    VehicleBlockGrid_GetCentroidGridPos(&vehicle->blockGrid, &cell);
    return cell;
}

int32_t PackedAxis(uint32_t packed, int32_t axis)
{
    switch (axis)
    {
    case 0:
        return PackedGridPos_X(packed);
    case 1:
        return PackedGridPos_Y(packed);
    default:
        return PackedGridPos_Z(packed);
    }
}

uint32_t SetPackedAxis(uint32_t packed, int32_t axis, int32_t value)
{
    int32_t x = PackedGridPos_X(packed);
    int32_t y = PackedGridPos_Y(packed);
    int32_t z = PackedGridPos_Z(packed);
    if (axis == 0)
        x = value;
    else if (axis == 1)
        y = value;
    else
        z = value;
    return PackedGridPos_Make(x, y, z);
}

void SetFlag(uint8_t& flags, uint8_t flag, bool set)
{
    flags = static_cast<uint8_t>(set ? flags | flag : flags & ~flag);
}

void SetMenuLabel(VehicleEditor* editor, const char* label, int element, int text, int hidden)
{
    UIScene* const scene = IngameView_GetFullButtonMenuScene(Owner(), editor->player);
    if (!scene)
        return;
    auto* const menu = static_cast<FullButtonMenu*>(scene);
    FullButtonMenu_SetLabel(menu, label, &menu->buttons[element], &menu->labels[text], &menu->labelHidden[hidden]);
}

void LabelLayerUp(VehicleEditor* editor)
{
    SetMenuLabel(editor, "layerup", 5, 3, 5);
}

void LabelLayerDown(VehicleEditor* editor)
{
    SetMenuLabel(editor, "layerdown", 4, 4, 4);
}

bool NearEqual(const Vec4& a, const Vec4& b, float epsilon)
{
    return std::fabs(a.x - b.x) <= epsilon && std::fabs(a.y - b.y) <= epsilon && std::fabs(a.z - b.z) <= epsilon &&
           std::fabs(a.w - b.w) <= epsilon;
}

Vec4 Conjugate(const Vec4& q)
{
    return Vec4{-q.x, -q.y, -q.z, q.w};
}

// What 8262CF40 hands its visitor; offsets in comments are the Xbox's.
struct EditorCursorRay
{
    VehicleEditor* editor; // 0x00
    uint8_t unk04[0xC];
    int32_t unk10; // 0x10, 4
    int32_t unk14; // 0x14, 64
    int32_t unk18; // 0x18, 1
    uint8_t unk1C[4];
    Vec4 origin;   // 0x20, the camera
    Vec4 toCursor; // 0x30, from it to the cursor
    float radius;  // 0x40, the ray's radius
};
} // namespace

// 0x8262D3B8
void VehicleEditor_Free(VehicleEditor* editor)
{
    VehicleEditor_SetMode(editor, 0);
    editor->unk20C = 0;
    editor->unk1CC = 0;
    InlineArray_Free(&editor->nearbyVehicles);
    InlineArray_Free(&editor->mirrorPlaces);
    InlineArray_Free(&editor->outlineBlocks);
    if (editor->marker)
    {
        editor->marker->isStopped = 1;
        editor->marker = nullptr;
    }
    if (editor->cursorModel)
    {
        DelayedRelease_Free(editor->cursorModel);
        editor->cursorModel = nullptr;
    }
    if (editor->vertexDeclaration)
        Resource_UnbindVertexDeclAndRelease(&editor->vertexDeclaration);
    if (editor->vertexShader)
        Resource_UnbindVertexShaderAndRelease(&editor->vertexShader);
    if (editor->firstPixelShader)
        Resource_UnbindPixelShaderAndRelease(&editor->firstPixelShader);
    if (editor->secondPixelShader)
        Resource_UnbindPixelShaderAndRelease(&editor->secondPixelShader);
    if (editor->surface)
    {
        D3DResource_Release(editor->surface);
        editor->surface = nullptr;
    }
    Mem_Free(editor->blockingBlocks);
    editor->blockingBlocks = nullptr;
    Mem_Free(editor->touchedBlocks);
    editor->touchedBlocks = nullptr;
    Mem_Free(editor);
}

// 0x8262D4D8
void VehicleEditor_StartEditing(VehicleEditor* editor, Entity* vehicle, Entity* held, Profile* player, int32_t bench,
                          const uint32_t* offset, const Vec4* rotation, int32_t paint)
{
    editor->vehicle = vehicle;
    editor->held = held;
    editor->startHeld = held;
    IngameView_ShowButtonMenu(player, 2);
    vehicle->isOnBench = bench;
    if (!offset || !held)
        offset = &kZeroPacked;
    editor->canUndo = 0;
    editor->heldOffset = *offset;
    if (rotation)
        editor->heldRotation = held ? *rotation : kIdentity;
    else
        editor->heldRotation = held ? held->rotation : kIdentity;
    editor->resetsTurn = rotation == nullptr;
    vehicle->editorSlots[Player_SlotFromController(player)].editor = editor;
    const bool local = vehicle->netObject ? NetObj_IsLocal(vehicle->netObject) : vehicle->isLocal != 0;
    if (local)
    {
        Vehicle_AddOrRemoveEditor(vehicle, 1);
        VehicleEditor_SetUpForVehicle(editor, vehicle, paint);
    }
    editor->startTime = platform::TickCount();
}

// 0x8262D5F8
void VehicleEditor_StopEditing(VehicleEditor* editor, Profile* player)
{
    if (editor->mode == 5 || editor->mode == 0)
        return;
    IngameView_HideButtonMenu(player, 4094, 0);
    IngameView_HideComponentInfo(Owner(), player);
    VehicleEditor_SetMode(editor, 5);
    if (Entity* const vehicle = editor->vehicle)
    {
        vehicle->editorSlots[Player_SlotFromController(player)].editor = nullptr;
        VehicleEditor_LetGoOfVehicle(editor);
        if (vehicle->editorCount <= 0)
            Vehicle_RespawnIfSeatTurned(editor->world, vehicle);
    }
    editor->canUndo = 0;
    editor->vehicle = nullptr;
    editor->held = nullptr;
}

// 0x8262D6B0
void VehicleEditor_GetCursorPosition(VehicleEditor* editor, Vec4* out)
{
    Entity* const vehicle = editor->vehicle;
    if (!vehicle)
    {
        *out = Vec4{};
        return;
    }
    if (vehicle->noEditBlockCount)
    {
        VehicleBlockGrid* const grid = &vehicle->blockGrid;
        if (grid->sizesAreStale)
            VehicleBlockGrid_UpdateBounds(grid);
        if (grid->blockCount == 1)
        {
            // The Xbox leaves the cell unset when the block has no points.
            uint32_t cell = 0;
            if (const VehicleBlockPoint* point = vehicle->blocks->block->points)
                PackedGridPos_SetFromFloats(&cell, point->localFacing);
            Vehicle_GridPosToWorld(vehicle, &cell, out);
            return;
        }
    }
    if (editor->mode == 4 && editor->pickedVehicle)
    {
        *out = editor->pickedVehicle->position;
        return;
    }
    Vehicle_GridPosToWorld(vehicle, &editor->cursor, out);
}

// 0x8262D778
void VehicleEditor_SetMode(VehicleEditor* editor, int32_t mode)
{
    Profile* const player = editor->player;
    editor->previousMode = editor->mode;
    switch (editor->mode)
    {
    case 1:
        VehicleEditor_EndPlacing(editor, mode);
        break;
    case 3:
        if (Entity* const vehicle = editor->vehicle)
        {
            if (editor->cursorBlock)
                editor->cursorBlock->editorFlags[Player_SlotFromController(player)] &= ~0x40;
            editor->cursorBlock = nullptr;
            editor->resetsTurn = 1;
            for (VehicleBlockEntry* it = vehicle->blocks; it < vehicle->blocksEnd; ++it)
                it->block->editorFlags[Player_SlotFromController(player)] &= ~0x80;
        }
        break;
    case 4:
        if (editor->pickedVehicle)
            editor->pickedVehicle->editorSlots[Player_SlotFromController(player)].isPicked = 0;
        editor->previousPicked = nullptr;
        break;
    case 6:
        editor->cursorBlock = nullptr;
        break;
    }

    editor->mode = mode;
    editor->unk194 = 1.0f;
    editor->sticks[0].repeatDelay = 0.2f;
    editor->sticks[1].repeatDelay = 0.2f;
    bool open = false;
    switch (mode)
    {
    case 1:
        VehicleEditor_StartPlacing(editor);
        open = true;
        break;
    case 3:
        editor->unk194 = 0.4f;
        editor->held = nullptr;
        editor->cursorBlock = nullptr;
        editor->canUndo = 0;
        editor->selectHoldTime = 0.0f;
        editor->deselectHoldTime = 0.0f;
        VehicleEditor_UpdateSelectLabels(editor, VehicleEditor_CanExit(editor));
        if (editor->startEffect)
        {
            Vec4 position;
            VehicleEditor_GetCursorPosition(editor, &position);
            World_SpawnEffect(editor->world, &editor->startEffect, &position, 0.1f, nullptr, nullptr, nullptr, nullptr);
        }
        open = true;
        break;
    case 4:
        VehicleEditor_StartPicking(editor);
        break;
    case 5:
        VehicleEditor_ClearMarksAndDropHeld(editor);
        break;
    case 6:
        editor->paintsAll = 0;
        Garage_ShowHint(editor->garage, player, 53);
        VehicleEditor_UpdatePaintLabels(editor);
        break;
    case 7:
    {
        g_randomSeed = g_randomSeed * 1664525u + 1013904223u;
        const float random = std::bit_cast<float>((g_randomSeed & 0x7FFFFF) | 0x3F800000) - 1.0f;
        editor->damageDelay = (editor->maxDamageDelay - editor->minDamageDelay) * random + editor->minDamageDelay;
        break;
    }
    }

    VehicleEditor_ClampCursor(editor);
    if (open)
    {
        IngameView_OpenEditorDisplay(player);
        VehicleEditor_UpdateStatusDials(editor);
        if (editor->vehicle)
        {
            if (UIScene* const scene = IngameView_GetEditorDisplayScene(Owner(), player))
                EditorDisplay_c_SetVehicleName(static_cast<EditorDisplay*>(scene), &editor->vehicle->spawnBlueprintId);
        }
    }
    else
    {
        IngameView_CloseEditorDisplay(player);
    }
}

// 0x82630340
void VehicleEditor_StartPlacing(VehicleEditor* editor)
{
    Profile* const player = editor->player;
    editor->needsJoinCheck = 1;
    editor->joinsVehicle = 1;
    editor->canPlace = 0;
    editor->cellsAreFree = 0;
    editor->unk194 = 0.4f;
    if (editor->resetsTurn)
    {
        editor->turn = 0;
        editor->placedTurn = 0;
        editor->resetsTurn = 0;
    }
    editor->blockingBlocks->end = editor->blockingBlocks->begin;
    editor->touchedBlocks->end = editor->touchedBlocks->begin;
    Entity* const held = editor->held;
    held->isPickedUp = 1;
    if (editor->keepsDropped)
    {
        GaragePlayerSlot& slot = GarageSlot(editor);
        if (!slot.spawnedVehicle)
            slot.spawnedVehicle = held;
        VehicleBlockGrid* const grid = &held->blockGrid;
        if (grid->sizesAreStale)
            VehicleBlockGrid_UpdateBounds(grid);
        if (grid->blockCount == 1)
        {
            IngameView_PreviewerSetBlockSize(player, &Vehicle_GetSingleBlock(held)->asset, 1);
            IngameView_PreviewerShowPartSize(player, 1);
            if (UIScene* const scene = IngameView_GetPreviewerScene(Owner(), player))
                GaragePreviewer_c_ShowCount(static_cast<GaragePreviewer*>(scene), 1);
        }
        else
        {
            IngameView_PreviewerSetBlockSize(player, &kNone, 1);
            if (UIScene* const scene = IngameView_GetPreviewerScene(Owner(), player))
                XuiElementSetShow(static_cast<GaragePreviewer*>(scene)->partSizeText, 0);
            if (UIScene* const scene = IngameView_GetPreviewerScene(Owner(), player))
                XuiElementSetShow(static_cast<GaragePreviewer*>(scene)->partSettingText, 0);
            if (UIScene* const scene = IngameView_GetPreviewerScene(Owner(), player))
            {
                XuiElementSetShow(static_cast<GaragePreviewer*>(scene)->noneRemainingIcon, 0);
                XuiElementSetShow(static_cast<GaragePreviewer*>(scene)->numLeftText, 0);
            }
        }
    }
    VehicleEditor_UpdateHeldOrigin(editor);
    const Vec4 turn = kBlockTurns[editor->turn];
    editor->cellsAreFree = VehicleBlockGrid_AreCellsFreeFor(&editor->vehicle->blockGrid, &held->blockGrid, &editor->heldOrigin, &turn,
                                           editor->world, player, nullptr);
    VehicleEditor_UpdateHeldPlacement(editor);
}

// 0x82630558
void VehicleEditor_EndPlacing(VehicleEditor* editor, int32_t mode)
{
    if (Entity* const held = editor->held)
    {
        Vehicle_ClearEditorMarks(held);
        held->isPickedUp = 0;
    }
    editor->blockingBlocks->end = editor->blockingBlocks->begin;
    editor->touchedBlocks->end = editor->touchedBlocks->begin;
    if (mode != 1 && mode != 5 && editor->placesBlocks)
    {
        GaragePlayerSlot& slot = GarageSlot(editor);
        slot.spawnedVehicle = nullptr;
        slot.isPlacingDone = 1;
    }
    editor->canUndo = 0;
    editor->heldCentre = 0;
    editor->heldOrigin = 0;
}

// 0x8262FBB8
void VehicleEditor_StartPicking(VehicleEditor* editor)
{
    auto* const begin = InlineArray_Begin<VehicleEditorNearbyVehicle>(editor->nearbyVehicles);
    auto* const end = InlineArray_End<VehicleEditorNearbyVehicle>(editor->nearbyVehicles);
    editor->pickedIndex = 0;
    // The Xbox reads the first entry even when there are none.
    editor->pickedVehicle = begin->vehicle;
    int32_t index = 0;
    for (auto* it = begin; it < end; ++it, ++index)
    {
        if (it->vehicle == editor->previousPicked)
        {
            editor->pickedVehicle = it->vehicle;
            editor->pickedIndex = index;
            break;
        }
    }
    editor->pickedVehicle->editorSlots[Slot(editor)].isPicked = 1;
    if (editor->isInGarage)
        Garage_ShowHint(editor->garage, editor->player, 42);
    VehicleEditor_UpdatePickLabels(editor);
}

// 0x8262E230
void VehicleEditor_ClearMarksAndDropHeld(VehicleEditor* editor)
{
    const auto clearMarks = [editor](Entity* vehicle) {
        for (VehicleBlockEntry* it = vehicle->blocks; it < vehicle->blocksEnd; ++it)
        {
            VehicleBlock* const block = it->block;
            const uint32_t slot = Slot(editor);
            block->editorFlags[slot] &= ~0x40;
            block->editorFlags[slot] &= ~0x80;
            block->editorFlags[slot] &= ~0x20;
            block->drawFlags &= ~0x20;
            block->drawFlags &= ~0x40;
        }
        vehicle->editorSlots[Slot(editor)].cannotPlace = 0;
    };
    if (editor->vehicle)
        clearMarks(editor->vehicle);
    if (editor->held)
        clearMarks(editor->held);

    Entity* const vehicle = editor->vehicle;
    Entity* const held = editor->held;
    if (vehicle && held && !editor->isInGarage)
    {
        Vec4 position;
        Vehicle_GridPosToWorld(vehicle, &editor->cursor, &position);
        const Vec4 turn = Quat_Multiply(vehicle->rotation, kBlockTurns[editor->turn]);
        if (Vehicle_IsPlacingMoveBlocked(vehicle, held, &position, &position, &turn, 1))
        {
            float angles[3];
            Entity_GetWorldAngles(held, angles);
            Vec4 outPosition;
            Vec4 outRotation;
            if (World_FindRoomForVehicle(editor->world, nullptr, vehicle, held, angles[1], 1, nullptr, &outPosition, position,
                                     &outRotation))
            {
                if (held->rigidBody)
                    hkpRigidBody_setPositionAndRotation(held->rigidBody, &outPosition, &outRotation);
                else
                    Entity_SetPositionAndRotation(held, outPosition, outRotation);
            }
        }
    }
    if (editor->world && !editor->isInGarage)
        Dialog_ClearAll(editor->world->level->dialogQueue);
    editor->previousCursor = editor->cursor;
}

// 0x8262F488
bool VehicleEditor_CanExit(VehicleEditor* editor)
{
    if (editor->isInGarage)
        return false;
    return !editor->cursorBlock || !editor->player || !(editor->cursorBlock->editorFlags[Slot(editor)] & 0x80);
}

// 0x82633D78
void VehicleEditor_PlayCue(VehicleEditor* editor, int32_t cue, const Vec4* position)
{
    GameWorld* const world = editor->world;
    const VehicleEditorCue& entry = editor->cues[cue];
    if (!world || !entry.cue)
        return;
    const Vec4* at = nullptr;
    if (entry.isPositional)
    {
        World_PlayCue(world, &entry.cue, position, nullptr, 1.0f);
        at = position;
    }
    else
    {
        Audio_PlayCueHash(&entry.cue, 0, 1.0f);
    }
    LevelScript_RecordCue(nullptr, &entry.cue, at, nullptr, 0xFFFFFFFF, false, nullptr, 1.0f);
}

// 0x8262EC50
void VehicleEditor_UpdateSelectLabels(VehicleEditor* editor, bool exit)
{
    Profile* const player = editor->player;
    FullButtonMenu_ClearAllTexts(player);
    if (editor->keepsDropped)
        FullButtonMenu_SetBLabel(player, "buildmode");
    VehicleBlock* const cursor = editor->cursorBlock;
    if (cursor && !(cursor->flags & 0x40))
    {
        FullButtonMenu_SetRightBumperToInfo(player);
        if (player && cursor->editorFlags[Player_SlotFromController(player)] & 0x80)
        {
            if (editor->isInGarage)
            {
                FullButtonMenu_SetALabel(player, "detach");
            }
            else
            {
                Entity* const vehicle = editor->vehicle;
                for (VehicleBlockEntry* it = vehicle->blocks; it < vehicle->blocksEnd; ++it)
                {
                    if (!player || !(it->block->editorFlags[Player_SlotFromController(player)] & 0x80))
                    {
                        FullButtonMenu_SetALabel(player, "detach");
                        break;
                    }
                }
            }
            FullButtonMenu_SetBLabel(player, "deselect");
        }
        else
        {
            FullButtonMenu_SetALabel(player, "select");
        }
    }
    if (!editor->locksLayer)
    {
        LabelLayerUp(editor);
        LabelLayerDown(editor);
    }
    if (exit)
        FullButtonMenu_SetBLabel(player, "exiteditor");
    if (editor->isInGarage)
    {
        FullButtonMenu_SetBackLabel(player, "exit_garage");
        if (editor->cursorBlock)
            FullButtonMenu_SetYLabel(player, "deleteblock");
    }
    FullButtonMenu_SetLeftBumperLabel(player, editor->nearbyVehicles.end == editor->nearbyVehicles.data ? "" : "pickup");
}

// 0x8262FA50
void VehicleEditor_UpdatePaintLabels(VehicleEditor* editor)
{
    Profile* const player = editor->player;
    FullButtonMenu_ClearAllTexts(player);
    const char* toggle;
    if (editor->paintsAll)
    {
        FullButtonMenu_SetALabel(player, "paintall");
        FullButtonMenu_SetXLabel(player, "clearpaintall");
        toggle = "togglepaintblock";
    }
    else
    {
        if (editor->cursorBlock)
        {
            FullButtonMenu_SetALabel(player, "paintsingle");
            if (editor->cursorBlock->drawFlags & 0x80)
                FullButtonMenu_SetXLabel(player, "clearpaintsingle");
        }
        toggle = "togglepaintall";
    }
    FullButtonMenu_SetYLabel(player, toggle);
    if (editor->isInGarage)
        FullButtonMenu_SetBackLabel(player, "exit_garage");
    FullButtonMenu_SetBLabel(player, "backpaint");
    if (!editor->locksLayer && !editor->paintsAll)
    {
        LabelLayerDown(editor);
        LabelLayerUp(editor);
    }
}

// 0x8262FF20
void VehicleEditor_UpdatePickLabels(VehicleEditor* editor)
{
    Profile* const player = editor->player;
    FullButtonMenu_ClearAllTexts(player);
    if (editor->pickedVehicle)
    {
        FullButtonMenu_SetALabel(player, "select");
        if (Vehicle_GetSingleBlock(editor->pickedVehicle))
            FullButtonMenu_SetRightBumperToInfo(player);
    }
    FullButtonMenu_SetLeftBumperLabel(player, "");
    FullButtonMenu_SetBLabel(player, "back");
    if (editor->isInGarage)
        FullButtonMenu_SetBackLabel(player, "exit_garage");
}

// 0x8262DE58
void VehicleEditor_UpdateStatusDials(VehicleEditor* editor)
{
    Entity* const vehicle = editor->vehicle;
    if (!vehicle || editor->mode == 5 || editor->mode == 0)
        return;
    VehicleBlockGrid* const grid = &vehicle->blockGrid;
    if (grid->centreIsStale)
        VehicleBlockGrid_UpdateWeightedCentroid(grid);
    const float weight = grid->mass;
    if (grid->sizesAreStale)
        VehicleBlockGrid_UpdateBounds(grid);
    const uint32_t blocks = grid->blockCount;
    if (UIScene* const scene = IngameView_GetEditorDisplayScene(Owner(), editor->player))
        EditorDisplay_c_SetStatusDials(static_cast<EditorDisplay*>(scene), std::max(vehicle->driveSummary.topSpeed, vehicle->driveSummary.thrusterTopSpeed),
                                       vehicle->fuelCapacity, vehicle->ammoCapacity, weight, static_cast<int32_t>(blocks),
                                       vehicle->averageBlockHealth);
}

// 0x8262DDA8
void VehicleEditor_LetGoOfVehicle(VehicleEditor* editor)
{
    if (editor->marker)
    {
        editor->markerFadesIn = 0;
        editor->markerFadesOut = 1;
    }
    Entity* const vehicle = editor->vehicle;
    const Vec4 position = vehicle->editorCuePosition;
    if (!vehicle->isOnBench)
        VehicleEditor_PlayCue(editor, 3, &position);
    if (vehicle->editorCount <= 0)
    {
        VehicleEditor_PlayCue(editor, 7, &position);
        vehicle->isOnBench = 0;
    }
    Vehicle_AddOrRemoveEditor(vehicle, 0);
}

// 0x8262DB28
void VehicleEditor_SetUpForVehicle(VehicleEditor* editor, Entity* vehicle, int32_t paint)
{
    const Vec4 position = vehicle->position;
    if (RegionWalls* const marker = editor->marker)
    {
        editor->markerFadesIn = 1;
        editor->markerFadesOut = 0;
        marker->center = position;
        (Slot(editor) ? marker->drawsInSecondSlot : marker->drawsInFirstSlot) = 1;
    }
    editor->turn = BlockTurn_FindNearest(editor->heldRotation);
    VehicleEditor_ReadGarageState(editor);
    if (editor->held)
        Vehicle_ClearEditorMarks(editor->held);

    int32_t mode;
    if (vehicle->isOnBench)
    {
        editor->turn = 0;
        editor->placedTurn = 0;
        if (VehicleEditor_FindPlaceForHeld(editor, 1))
            editor->resetsTurn = 0;
        else
            VehicleBlockGrid_GetCentroidGridPos(&editor->vehicle->blockGrid, &editor->cursor);
        VehicleEditor_ClampCursor(editor);
        if (editor->isInTutorial)
        {
            const GaragePlayerSlot& slot = GarageSlot(editor);
            if (slot.hasTutorialCursor)
                editor->cursor = slot.tutorialCursor;
            else if (editor->tutorialPlacesBlock && editor->locksLayer)
                editor->cursor = (editor->cursor & 0xFFE007FF) | (slot.tutorialTargetCell & 0x1FF800);
        }
        mode = paint ? 6 : (editor->startHeld ? 1 : 3);
    }
    else
    {
        if (editor->heldOffset != 0)
        {
            uint32_t centre = CentroidCell(editor->startHeld);
            PackedGridPos_Rotate(&centre, &editor->heldRotation, &centre);
            editor->cursor = PackedGridPos_Add(editor->heldOffset, centre);
        }
        else
        {
            if (VehicleEditor_FindPlaceForHeld(editor, 1))
                editor->resetsTurn = 0;
            else
                VehicleBlockGrid_GetCentroidGridPos(&editor->vehicle->blockGrid, &editor->cursor);
            VehicleEditor_ClampCursor(editor);
        }
        mode = editor->startHeld ? 1 : 3;
        VehicleEditor_PlayCue(editor, 2, &position);
    }
    VehicleEditor_UpdateBlockFading(editor, mode, 0);
    VehicleEditor_SetMode(editor, mode);
    editor->skipsStep = 1;
}

// 0x82633230
bool VehicleEditor_ClampCursor(VehicleEditor* editor)
{
    Entity* const vehicle = editor->vehicle;
    if (!vehicle)
        return false;
    const uint32_t one = PackedGridPos_Make(1, 1, 1);
    uint32_t lo = 0;
    uint32_t hi = GridExtent(vehicle);
    uint32_t result;
    bool clamped = false;
    if (Entity* const held = editor->held)
    {
        VehicleEditor_UpdateHeldOrigin(editor);
        const uint32_t far = PackedGridPos_Add(editor->heldOrigin, Rotate(GridExtent(held), editor->turn));
        uint32_t heldMin;
        uint32_t heldMax;
        PackedGridPos_Min(&heldMin, &editor->heldOrigin, &far);
        PackedGridPos_Max(&heldMax, &editor->heldOrigin, &far);
        PackedGridPos_Min(&lo, &lo, &heldMin);
        PackedGridPos_Max(&hi, &hi, &heldMax);
        if (PackedGridPos_X(hi) - PackedGridPos_X(lo) >= kMaxSpan ||
            PackedGridPos_Y(hi) - PackedGridPos_Y(lo) >= kMaxSpan ||
            PackedGridPos_Z(hi) - PackedGridPos_Z(lo) >= kMaxSpan)
        {
            const uint32_t limit = PackedGridPos_Make(kMaxSpan, kMaxSpan, kMaxSpan);
            const uint32_t below = PackedGridPos_Sub(editor->cursor, heldMin);
            const uint32_t above = PackedGridPos_Sub(heldMax, editor->cursor);
            const uint32_t room = PackedGridPos_Sub(limit, GridSize(vehicle));
            const uint32_t newLo = PackedGridPos_Sub(below, room);
            const uint32_t newHi = PackedGridPos_Sub(PackedGridPos_Sub(limit, above), one);
            PackedGridPos_Min(&result, &editor->cursor, &newHi);
            PackedGridPos_Max(&result, &result, &newLo);
            if (editor->isInGarage)
                Garage_ShowHint(editor->garage, editor->player, 29);
            clamped = true;
        }
    }
    if (!clamped)
    {
        PackedGridPos_Max(&result, &editor->cursor, &lo);
        PackedGridPos_Min(&result, &result, &hi);
    }
    const bool changed = result != editor->cursor;
    editor->cursor = result;
    return changed;
}

// 0x826321C0
void VehicleEditor_UpdateHeldOrigin(VehicleEditor* editor)
{
    VehicleBlockGrid_GetCentroidGridPos(&editor->held->blockGrid, &editor->heldCentre);
    editor->heldOrigin = PackedGridPos_Sub(editor->cursor, Rotate(editor->heldCentre, editor->turn));
    LevelScript* const script = Level_CurrentScript();
    if (!script || !script->isRecording || script->isReplay)
        return;
    if (ScriptHandle* const entry = ScriptHandles_Find(&script->handles, editor->held, 0))
        ScriptHandleKind_SendCurrentTransform(entry->kindId, script, entry, false);
}

// 0x826322F8
void VehicleEditor_SetCursorForHeld(VehicleEditor* editor, Entity* held, const uint32_t* position, int32_t turn)
{
    if (!held)
    {
        editor->cursor = *position;
        return;
    }
    VehicleBlockGrid_GetCentroidGridPos(&held->blockGrid, &editor->heldCentre);
    editor->cursor = PackedGridPos_Add(*position, Rotate(editor->heldCentre, turn));
    editor->turn = turn;
    editor->placedTurn = turn;
}

// 0x82631D68
int32_t VehicleEditor_FindPlaceForHeld(VehicleEditor* editor, int32_t fromPrevious)
{
    int32_t found = 0;
    uint32_t start = editor->held ? CentroidCell(editor->vehicle) : editor->previousCursor;
    const int32_t firstTurn = editor->turn;
    int32_t turn = firstTurn;
    uint32_t base = fromPrevious ? editor->previousCursor : editor->cursor;

    if (Entity* const held = editor->held)
    {
        InlineArray& places = editor->mirrorPlaces;
        editor->mirrorCell = start;
        places.end = places.data;
        places.count = 0;
        editor->cursor = editor->mirrorCell;
        VehicleEditor_CollectMirrorPlaces(editor);
        InlineArray_Sort(&places, VehicleEditorMirrorPlace_CompareScores);
        Vec4 rotation = kBlockTurns[turn];
        const int32_t extra = editor->isInGarage ? Garage_CountOtherVehicleBlocks(editor->garage, editor->player) : 0;
        for (;;)
        {
            if (Vehicle_CanFitVehicle(editor->vehicle, held, &start, &rotation, editor->player, 1, 1, nullptr, extra))
            {
                found = 1;
                held->editorSlots[Slot(editor)].cannotPlace = 0;
                VehicleEditor_SetCursorForHeld(editor, held, &start, turn);
                return found;
            }
            if (!places.count)
                break;
            auto* const first = InlineArray_Begin<VehicleEditorMirrorPlace>(places);
            start = first->cell;
            turn = first->turn;
            InlineArray_Remove(&places, first);
            rotation = kBlockTurns[turn];
        }
        if (!fromPrevious)
            base = PackedGridPos_Make(PackedGridPos_X(base),
                                      std::max(PackedGridPos_Y(base), PackedGridPos_Y(editor->mirrorCell)),
                                      PackedGridPos_Z(base));
        VehicleEditor_SetCursorForHeld(editor, held, &base, firstTurn);
        return 0;
    }

    Entity* const vehicle = editor->vehicle;
    if (vehicle->noEditBlockCount)
    {
        VehicleBlockGrid* const grid = &vehicle->blockGrid;
        if (grid->sizesAreStale)
            VehicleBlockGrid_UpdateBounds(grid);
        if (grid->blockCount == 1)
        {
            uint32_t cell = base;
            if (const VehicleBlockPoint* point = vehicle->blocks->block->points)
                PackedGridPos_SetFromFloats(&cell, point->localFacing);
            start = cell;
        }
    }
    VehicleEditor_SetCursorForHeld(editor, editor->held, &start, turn);
    return found;
}

// 0x826340D8
int VehicleEditorMirrorPlace_CompareScores(const void* a, const void* b)
{
    const float left = static_cast<const VehicleEditorMirrorPlace*>(a)->score;
    const float right = static_cast<const VehicleEditorMirrorPlace*>(b)->score;
    if (left < right)
        return -1;
    return left > right;
}

// 0x82632870
void VehicleEditor_CollectMirrorPlaces(VehicleEditor* editor)
{
    Entity* const held = editor->held;
    VehicleBlockGrid* const grid = &held->blockGrid;
    if (grid->sizesAreStale)
        VehicleBlockGrid_UpdateBounds(grid);
    if (grid->blockCount != 1)
        return;
    const VehicleBlock* const single = held->blocks->block;
    if (!single->mirrorTurnX && !single->mirrorTurnY && !single->mirrorTurnZ)
        return;

    const int32_t kinds[3] = {single->mirrorTurnX, single->mirrorTurnY, single->mirrorTurnZ};
    const Vec4* const axes[3] = {kBlockTurnNegativeXAxes, kBlockTurnYAxes, kBlockTurnZAxes};
    // The Xbox's mirrored cell starts unset; a turn on no axis keeps the last one.
    uint32_t mirrored = 0;
    Entity* const vehicle = editor->vehicle;
    for (VehicleBlockEntry* it = vehicle->blocks; it < vehicle->blocksEnd; ++it)
    {
        const VehicleBlock* const block = it->block;
        if (!Movie_SameAsset(&single->asset, &block->asset))
            continue;
        for (int32_t i = 0; i < 3; ++i)
        {
            if (!kinds[i])
                continue;
            const int32_t axis = Vec3_GetAxisIndex(axes[i][block->turn]);
            int32_t turn;
            vehicleBlock_GetMirroredTurn(single, block, kinds[i], &turn);
            uint32_t min;
            uint32_t max;
            vehicleBlock_GetBox(block, &min, &max, false);
            if (axis >= 0 && axis < 3)
                mirrored = SetPackedAxis(min, axis, 2 * PackedAxis(editor->mirrorCell, axis) - PackedAxis(min, axis));
            for (int32_t k = -2; k <= 2; ++k)
            {
                const uint32_t cell =
                    axis >= 0 && axis < 3 ? SetPackedAxis(mirrored, axis, PackedAxis(mirrored, axis) + k) : mirrored;
                const VehicleBlock* const there = VehicleBlockGrid_GetCell(&vehicle->blockGrid, &cell);
                if (there && !(there->flags & 0x40))
                    continue;
                auto* const place = static_cast<VehicleEditorMirrorPlace*>(InlineArray_Push(&editor->mirrorPlaces));
                place->cell = cell;
                const uint32_t offset = PackedGridPos_Sub(cell, mirrored);
                const int32_t dx = PackedGridPos_X(offset);
                const int32_t dy = PackedGridPos_Y(offset);
                const int32_t dz = PackedGridPos_Z(offset);
                const int32_t below = std::max(PackedGridPos_Y(editor->mirrorCell) - PackedGridPos_Y(cell), 0);
                place->score = static_cast<float>(dx * dx + dy * dy + dz * dz) +
                               static_cast<float>(std::abs(PackedGridPos_Z(min) - PackedGridPos_Z(cell))) +
                               static_cast<float>(5 * below);
                place->turn = turn;
            }
        }
    }
}

// 0x82632C30
void vehicleBlock_GetMirroredTurn(const VehicleBlock* single, const VehicleBlock* block,
                                           int32_t kind, int32_t* out)
{
    const Vec4& own = kBlockTurns[block->turn];
    Vec4 flip = kIdentity;
    const Vec4* table = nullptr;
    if (kind == 2)
        table = kBlockTurnNegativeXAxes;
    else if (kind == 3)
        table = kBlockTurnYAxes;
    else if (kind == 4)
        table = kBlockTurnZAxes;
    if (table)
    {
        const Vec4 axis = Vec3_Normalize(table[block->turn]);
        float s;
        float c;
        Math_SinCos(kHalfPi, &s, &c);
        flip = Vec4{axis.x * s, axis.y * s, axis.z * s, c};
    }
    const Vec4& turn = kBlockTurns[single->turn];
    Vec4 result = Quat_Multiply(Conjugate(turn), Quat_Multiply(flip, own));
    // The Xbox's test against the negated identity takes its sign mask from an unset register.
    constexpr float kEpsilon = 0.001f; // unk_820FEFDC + 16
    if (!NearEqual(turn, kIdentity, kEpsilon) && !NearEqual(turn, Vec4{0.0f, 0.0f, 0.0f, -1.0f}, kEpsilon))
        result = Conjugate(result);
    *out = BlockTurn_FindNearest(result);
}

// 0x82632EF8
void VehicleEditor_UpdateHeldPlacement(VehicleEditor* editor)
{
    Entity* const held = editor->held;
    const Vec4 turn = kBlockTurns[editor->turn];
    Vec4 position;
    Vec4 rotation;
    Vehicle_GetPlacementOnGrid(editor->vehicle, held, &editor->heldOrigin, &turn, &position, &rotation);
    if (editor->garage)
    {
        const GaragePlayerSlot& slot = GarageSlot(editor);
        if (slot.spawnBlend > 0.0f)
        {
            const float t = slot.spawnBlend;
            position = Vec4{(slot.spawnDrawPosition.x - position.x) * t + position.x, (slot.spawnDrawPosition.y - position.y) * t + position.y,
                            (slot.spawnDrawPosition.z - position.z) * t + position.z, (slot.spawnDrawPosition.w - position.w) * t + position.w};
        }
    }
    held->isHeldPlaceNew = 1;
    held->heldRotation = rotation;
    held->heldPosition = position;
}

// 0x82632FE8
bool VehicleEditor_IsCellOnCursorLayer(VehicleEditor* editor, const uint32_t* cell)
{
    const int32_t own = BlockTurn_FindNearest(editor->vehicle->rotation);
    const int32_t first = Vec3_GetAxisIndex(kInverseTurnZAxes[own]);
    const int32_t second = Vec3_GetAxisIndex(kInverseTurnNegativeXAxes[own]);
    const int32_t axis = 3 - first - second;
    if (axis < 0 || axis >= 3)
        return false;
    if (Entity* const held = editor->held)
    {
        uint32_t extent = PackedGridPos_Sub(GridSize(held), PackedGridPos_Make(1, 1, 1));
        extent = Rotate(extent, editor->turn);
        const uint32_t far = PackedGridPos_Add(editor->heldOrigin, extent);
        uint32_t heldMin;
        uint32_t heldMax;
        PackedGridPos_Min(&heldMin, &editor->heldOrigin, &far);
        PackedGridPos_Max(&heldMax, &editor->heldOrigin, &far);
        const int32_t value = PackedAxis(*cell, axis);
        return value >= PackedAxis(heldMin, axis) && value <= PackedAxis(heldMax, axis);
    }
    return PackedAxis(*cell, axis) == PackedAxis(editor->cursor, axis);
}

// 0x8262D008
int32_t VehicleEditor_VisitCellOffLayer(const uint32_t* cell, void* context)
{
    return !VehicleEditor_IsCellOnCursorLayer(*static_cast<VehicleEditor**>(context), cell);
}

// 0x8262D040
int32_t VehicleEditor_VisitCellOffCursorRay(const uint32_t* cell, void* context)
{
    const auto* const ray = static_cast<const EditorCursorRay*>(context);
    VehicleEditor* const editor = ray->editor;
    Vec4 point;
    Vehicle_GridPosToWorld(editor->vehicle, cell, &point);
    if (*cell == editor->cursor)
        return 1;
    const Vec4& direction = ray->toCursor;
    const float lengthSq = direction.x * direction.x + direction.y * direction.y + direction.z * direction.z;
    const float length = lengthSq == 0.0f ? 0.0f : std::sqrt(lengthSq);
    return !Cylinder_ContainsPoint(point, 0.5f, ray->radius, length, ray->origin, direction);
}

// 0x8262CF40
bool VehicleEditor_IsBlockInFrontOfCursor(VehicleEditor* editor, const VehicleBlock* block)
{
    EditorCursorRay ray{};
    ray.editor = editor;
    ray.unk10 = 4;
    ray.unk14 = 64;
    ray.unk18 = 1;
    // Without a camera the Xbox's origin is an unset register, taken as zero.
    ray.origin = g_currentCamera ? g_currentCamera->position : Vec4{};
    Vec4 cursor;
    Vehicle_GridPosToWorld(editor->vehicle, &editor->cursor, &cursor);
    ray.toCursor = Vec4{cursor.x - ray.origin.x, cursor.y - ray.origin.y, cursor.z - ray.origin.z, cursor.w - ray.origin.w};
    ray.radius = 0.4f;
    return vehicleBlock_VisitOwnCells(block, VehicleEditor_VisitCellOffCursorRay, &ray) == 0;
}

// 0x8262CDA0
void VehicleEditor_UpdateBlockFading(VehicleEditor* editor, int32_t mode, int32_t hint)
{
    Profile* const player = editor->player;
    Entity* const vehicle = editor->vehicle;
    for (VehicleBlockEntry* it = vehicle->blocks; it < vehicle->blocksEnd; ++it)
    {
        VehicleBlock* const block = it->block;
        bool show = false;
        if (editor->mode != 6 && !editor->isInTutorial)
        {
            if (!player || !(block->editorFlags[Player_SlotFromController(player)] & 0xC0))
            {
                VehicleEditor* context = editor;
                show = vehicleBlock_VisitOwnCells(block, VehicleEditor_VisitCellOffLayer, &context) != 0;
            }
        }
        SetFlag(block->drawFlags, 0x20, show);
        uint8_t& flags = block->editorFlags[Player_SlotFromController(player)];
        if (editor->cursor != block->cell)
        {
            const bool hidden = VehicleEditor_IsBlockInFrontOfCursor(editor, block);
            SetFlag(flags, 0x20, hidden);
            if (hidden && editor->isInGarage && hint)
                Garage_ShowHint(editor->garage, player, 31);
        }
        else
        {
            SetFlag(flags, 0x20, mode != 3);
        }
    }
}

// 0x821B6F40
void VehicleEditor_ReadGarageState(VehicleEditor* editor)
{
    PitStopGarage* const garage = editor->garage;
    editor->isInGarage = garage != nullptr;
    if (!garage)
    {
        editor->keepsDropped = editor->placesBlocks = editor->paintIsPicked = editor->isInTutorial = editor->tutorialPlacesBlock = 0;
        editor->locksLeftRightTurn = editor->locksUpDownTurn = editor->locksLayer = 0;
        return;
    }
    const GaragePlayerSlot& slot = GarageSlot(editor);
    editor->tutorialPlacesBlock = slot.tutorialStep && *slot.tutorialStep == 4;
    editor->keepsDropped = slot.mode == 9;
    editor->placesBlocks = slot.mode == 6;
    editor->paintIsPicked = slot.mode == 4;
    editor->isInTutorial = slot.tutorialAsset != nullptr;
    editor->locksLeftRightTurn = editor->isInTutorial && (slot.tutorialEditorBits & 1);
    editor->locksUpDownTurn = editor->isInTutorial && (slot.tutorialEditorBits & 2);
    editor->locksLayer = editor->isInTutorial && (slot.tutorialEditorBits & 4);
}
