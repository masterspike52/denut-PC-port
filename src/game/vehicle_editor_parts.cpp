#include <algorithm>
#include <cmath>

#include "core/array.h"
#include "core/inline_array.h"
#include "game/entity_math.h"
#include "game/garage_block_sets.h"
#include "game/garage_update.h"
#include "game/level_shapes.h"
#include "game/loading_screen.h"
#include "game/profiles.h"
#include "game/state_drive.h"
#include "game/ui.h"
#include "game/vehicle_block.h"
#include "game/vehicle_block_class.h"
#include "game/vehicle_block_math.h"
#include "game/vehicle_editor_modes.h"
#include "game/world_query.h"

using namespace vehicle_editor;
using BlockMath::Dot3;

namespace
{
constexpr Vec4 kIdentity{0.0f, 0.0f, 0.0f, 1.0f}; // kDefaultRotation
constexpr int32_t kMaxBlocks = 250;
constexpr int32_t kDriverPart = 2;

// What 82631048 hands its visitor.
struct BlockOverlapSearch
{
    Array** blocks;  // 0x00
    Entity* vehicle; // 0x04, the vehicle
};

// What 826325B0 hands its visitor; offsets in comments are the Xbox's.
struct HeldTurnCheck
{
    Entity* vehicle;  // 0x00, the vehicle
    Entity* held;     // 0x04, what is held
    GameWorld* world; // 0x08, the world
    uint32_t cell;    // 0x0C, where the block is now
};

const Vec4& HeldTurn(const VehicleEditor* editor)
{
    return kBlockTurns[editor->turn];
}

// The held vehicle's part of kind 2, or null.
const VehicleSeat* HeldPart(const Entity* held)
{
    for (const VehiclePart* it = held->parts; it < held->partsEnd; ++it)
    {
        if (it->kind == kDriverPart)
            return it->block;
    }
    return nullptr;
}

VehicleBlock** Begin(const Array* blocks)
{
    return reinterpret_cast<VehicleBlock**>(blocks->begin);
}

VehicleBlock** End(const Array* blocks)
{
    return reinterpret_cast<VehicleBlock**>(blocks->end);
}

// Whether the two quaternions turn the same way, to the epsilon in each component.
bool SameTurn(const Vec4& a, const Vec4& b, float epsilon)
{
    const auto same = [&a, &b, epsilon](float sign) {
        return std::fabs(a.x - sign * b.x) <= epsilon && std::fabs(a.y - sign * b.y) <= epsilon &&
               std::fabs(a.z - sign * b.z) <= epsilon && std::fabs(a.w - sign * b.w) <= epsilon;
    };
    return same(1.0f) || same(-1.0f);
}

int32_t PlayerBlocks(VehicleEditor* editor)
{
    return editor->isInGarage ? Garage_CountOtherVehicleBlocks(editor->garage, editor->player) : 0;
}

// Leaves what is held behind; the garage keeps it with its other vehicles.
void Drop(VehicleEditor* editor)
{
    if (editor->keepsDropped)
    {
        Entity* const held = editor->held;
        GaragePlayerSlot& slot = GarageSlot(editor);
        *static_cast<Entity**>(Array_Push(&slot.otherVehicles)) = held;
        if (slot.spawnedVehicle == held)
            slot.spawnedVehicle = nullptr;
        Hint(editor, 35);
    }
    Cue(editor, 37);
    VehicleEditor_SetMode(editor, 3);
}

// Whether the button that leaves ends the tutorial rather than the garage.
bool LeavesTutorial(VehicleEditor* editor)
{
    const GaragePlayerSlot& slot = GarageSlot(editor);
    return slot.tutorialAsset && !slot.tutorialRunsFromMode;
}
} // namespace

// 0x82630628
void VehicleEditor_StepPlacing(VehicleEditor* editor, WorldPad* pad, Camera* camera)
{
    Entity* const vehicle = editor->vehicle;
    Profile* const player = editor->player;
    const bool local = IsLocal(vehicle);
    bool busy = GaragePartsDisplay_IsMoving(player);
    const PadSample& sample = Pad(pad);
    Entity* const held = editor->held;
    if (!held)
    {
        FullButtonMenu_ClearAllTexts(player);
        FullButtonMenu_SetBLabel(player, editor->isInGarage ? "enter_parts" : "exiteditor");
        if (editor->isInGarage)
            FullButtonMenu_SetBackLabel(player, LeavesTutorial(editor) ? "enter_parts" : "exiteditor");
        if (busy || !(sample.pressed & kButtonB))
            return;
        if (!editor->isInGarage)
            VehicleEditor_StopEditing(editor, player);
        else if (editor->placesBlocks || editor->keepsDropped)
            Garage_BackToWorkshopMode(editor->garage, player);
        return;
    }

    if (held->removalLink.prev)
        busy = true;
    if (held->vehicleFlags & 0x100)
    {
        Drop(editor);
        return;
    }
    VehicleEditor_MoveHeld(editor, camera, pad);
    if (!editor->isInGarage && sample.pressed & kButtonB)
    {
        VehicleEditor_StopEditing(editor, player);
        return;
    }
    if (local)
        Lift(editor);
    VehicleEditor_UpdateHeldPlacement(editor);
    const bool inReach = editor->nearbyVehicles.end != editor->nearbyVehicles.data;
    FullButtonMenu_SetLeftBumperLabel(player, inReach && editor->canPlace ? "pickup" : "");
    if (editor->isInGarage)
        VehicleEditor_CollectBlockingBlocks(editor);
    VehicleEditor_UpdatePlaceLabels(editor);
    if (!busy && sample.pressed & kButtonA)
    {
        if (editor->canPlace && editor->joinsVehicle)
        {
            VehicleEditor_PlaceHeld(editor);
            return;
        }
        Cue(editor, 10);
        if (editor->isInGarage)
        {
            const int32_t blocks =
                PlayerBlocks(editor) + static_cast<int32_t>(BlockCount(held) + BlockCount(vehicle));
            Hint(editor, blocks > kMaxBlocks ? 34 : 33);
        }
    }
    if (editor->placesBlocks && !busy && sample.pressed & kButtonRightShoulder)
    {
        if (VehicleBlock* const single = Vehicle_GetSingleBlock(held))
            IngameView_ShowComponentInfoForBlock(player, VehicleEditor_OnHeldInfoClosed, editor,
                                                 &single->asset, 0, 1, 0, nullptr, 0, nullptr, nullptr);
    }
    if (!editor->tutorialPlacesBlock && !busy)
    {
        if (editor->isInGarage && !editor->isInTutorial && sample.pressed & kButtonY)
        {
            if (VehicleEditor_DeleteBlockingBlocks(editor))
                Hint(editor, 43);
            return;
        }
        if (!editor->placesBlocks)
        {
            const bool drops = VehicleEditor_CanDropHeld(editor);
            FullButtonMenu_SetLeftBumperLabel(player, drops ? "drop" : "");
            if (sample.pressed & kButtonLeftShoulder)
            {
                if (drops)
                {
                    Drop(editor);
                    return;
                }
                if (editor->isInGarage)
                    Hint(editor, 36);
            }
        }
        if (sample.pressed & kButtonB)
        {
            if (editor->canUndo)
            {
                VehicleEditor_PutHeldBack(editor);
                return;
            }
            if (editor->placesBlocks || editor->keepsDropped)
            {
                Garage_BackToWorkshopMode(editor->garage, player);
                return;
            }
        }
    }

    VehicleEditorSlot& mark = held->editorSlots[Slot(editor)];
    if (editor->needsJoinCheck)
    {
        const Vec4 turn = HeldTurn(editor);
        editor->touchedBlocks->end = editor->touchedBlocks->begin;
        editor->joinsVehicle = Vehicle_MarkMeetingPoints(vehicle, held, &editor->heldOrigin, &turn, &editor->touchedBlocks);
        // The garage lets blocks go where they join nothing.
        const bool loose = !editor->joinsVehicle;
        if (loose && editor->isInGarage && !editor->isInTutorial)
            editor->joinsVehicle = 1;
        mark.wouldNotJoin = loose;
        editor->needsJoinCheck = 0;
    }
    mark.cannotPlace = !(editor->canPlace && editor->joinsVehicle);
}

// 0x82630CC0
void VehicleEditor_PlaceHeld(VehicleEditor* editor)
{
    Profile* const player = editor->player;
    PitStopGarage* const garage = editor->garage;
    editor->hasAnotherBlock = 0;
    if (editor->placesBlocks && !GarageSlot(editor).isPlacingDone)
        editor->hasAnotherBlock = GarageBlocks_HasEnoughForVehicle(editor->held, player);
    if (!IsLocal(editor->vehicle))
        return;

    // Joining takes the held vehicle apart.
    const Entity* const held = editor->held;
    const int32_t loose = held->editorSlots[Slot(editor)].wouldNotJoin;
    const bool needsFuel = held->selfPoweredJetCount + held->engineCount > 0;
    const bool needsEngine = held->engineJetCount != 0;
    const bool needsAmmo = held->armedWeaponCount - held->weaponCounts[2] - held->weaponCounts[1] - held->weaponCounts[0] > 0;
    const Entity* const vehicle = editor->vehicle;
    const bool hasButtonBlock = std::any_of(vehicle->blocks, vehicle->blocksEnd,
                                  [](const VehicleBlockEntry& entry) { return (entry.flags & 4) != 0; });
    if (!VehicleEditor_JoinHeldAtCell(editor, &editor->heldOrigin))
    {
        Cue(editor, 10);
        return;
    }
    MarkChanged(editor);
    if (editor->isInGarage && editor->tutorialPlacesBlock)
        GarageSlot(editor).tutorialBlockWasPlaced = 1;

    if (!editor->placesBlocks)
    {
        editor->resetsTurn = 1;
        VehicleEditor_SetMode(editor, 3);
    }
    else
    {
        if (GaragePreviewer* const previewer = Previewer(editor))
            GaragePreviewer_c_ShowCount(previewer, 1);
        if (editor->hasAnotherBlock)
        {
            // There is another of the block to go on with.
            GarageSlot(editor).spawnedVehicle = nullptr;
            editor->held = Garage_SpawnPickedBlock(garage, player);
            if (editor->held->weightCounts[1] == 1)
            {
                VehicleEditor_FindPlaceForHeld(editor, 0);
                VehicleEditor_ClampCursor(editor);
                VehicleEditor_UpdateHeldOrigin(editor);
            }
            VehicleEditor_SetMode(editor, 1);
        }
        else if (!editor->isInTutorial)
        {
            const bool first = !GarageSlot(editor).isPlacingDone;
            Garage_BackToWorkshopMode(garage, player);
            if (first)
                Hint(editor, 32);
        }
    }
    if (editor->isInGarage && editor->vehicle)
        VehicleEditor_ShowHintAfterPlacing(editor, loose, needsFuel, needsEngine, needsAmmo, hasButtonBlock);
}

// 0x82630F88
void VehicleEditor_PutHeldBack(VehicleEditor* editor)
{
    if (IsLocal(editor->vehicle))
    {
        editor->turn = 0;
        editor->cursor = editor->undoCursor;
        VehicleEditor_UpdateHeldOrigin(editor);
        VehicleEditor_JoinHeldAtCell(editor, &editor->heldOrigin);
        MarkChanged(editor);
        editor->resetsTurn = 1;
        VehicleEditor_SetMode(editor, 3);
    }
    editor->canUndo = 0;
}

// 0x82631048
void VehicleEditor_CollectBlockingBlocks(VehicleEditor* editor)
{
    const Entity* const held = editor->held;
    editor->blockingBlocks->end = editor->blockingBlocks->begin;
    BlockOverlapSearch context{&editor->blockingBlocks, editor->vehicle};
    const Vec4 turn = HeldTurn(editor);
    for (const VehicleBlockEntry* it = held->blocks; it < held->blocksEnd; ++it)
    {
        const VehicleBlock* const block = it->block;
        const uint32_t cell = PackedGridPos_Add(Rotate(block->cell, turn), editor->heldOrigin);
        vehicleBlock_VisitCells(block, cell, VehicleEditor_VisitBlockingCell, &context,
                                   Quat_Multiply(turn, kBlockTurns[block->turn]));
    }
    Array* const blocks = editor->blockingBlocks;
    for (VehicleBlock** it = Begin(blocks); it < End(blocks);)
    {
        if (std::find(Begin(blocks), it, *it) != it)
            Array_RemoveElement(blocks, it);
        else
            ++it;
    }
}

// 0x826313F8
int32_t VehicleEditor_VisitBlockingCell(const uint32_t* cell, void* context)
{
    const auto* const search = static_cast<const BlockOverlapSearch*>(context);
    if (VehicleBlock* const block = VehicleBlockGrid_GetCell(&search->vehicle->blockGrid, cell))
        *static_cast<VehicleBlock**>(Array_Push(search->blocks)) = block;
    return 1;
}

// 0x82631210
bool VehicleEditor_DeleteBlockingBlocks(VehicleEditor* editor)
{
    const bool any = editor->blockingBlocks->begin != editor->blockingBlocks->end;
    if (any)
    {
        uint32_t origin;
        editor->removedBlocks = Vehicle_SplitOffBlocks(editor->vehicle, editor->blockingBlocks, &origin, nullptr, 1, true, true, false,
                                               nullptr);
        editor->cellsAreFree = 1;
        editor->cursor = PackedGridPos_Add(editor->cursor, origin);
        editor->heldOrigin = PackedGridPos_Add(editor->heldOrigin, origin);
        if (editor->canUndo)
            editor->undoCursor = PackedGridPos_Add(editor->undoCursor, origin);
        CueAtCursor(editor, 9);
        VehicleEditor_UpdateStatusDials(editor);
    }
    else
    {
        CueAtCursor(editor, 11);
    }
    GarageSlot(editor).hasUnsavedChanges = 1;
    return any;
}

// 0x82631450
int32_t VehicleEditor_OnHeldInfoClosed(void* data, int32_t, ComponentInfoEntry*, int32_t closed)
{
    auto* const editor = static_cast<VehicleEditor*>(data);
    if (closed)
    {
        IngameView_ShowButtonMenu(editor->player, 2);
        VehicleEditor_UpdatePlaceLabels(editor);
    }
    return 1;
}

// 0x82631498
bool VehicleEditor_ShowHintAfterPlacing(VehicleEditor* editor, int32_t isLoose, int32_t needsFuel, int32_t needsEngine, int32_t needsAmmo,
                                         int32_t hasButtonBlock)
{
    constexpr float kHeavy = 2000.0f;
    constexpr uint32_t kTall = 12;
    constexpr float kFast = 1000.0f;
    PitStopGarage* const garage = editor->garage;
    Profile* const player = editor->player;
    Entity* const vehicle = editor->vehicle;
    const auto hint = [garage, player](int32_t id) { return Garage_ShowHint(garage, player, id); };

    if (isLoose && hint(39))
        return true;
    if (needsFuel && vehicle->fuelCapacity == 0.0f && hint(49))
        return true;
    if (needsEngine && !vehicle->engineCount && hint(51))
        return true;
    if (needsAmmo && vehicle->ammoCapacity == 0.0f && hint(50))
        return true;
    if (Vehicle_IsWeightFarFromWheels(vehicle) && hint(45))
        return true;
    VehicleBlockGrid* const grid = &vehicle->blockGrid;
    if (grid->centreIsStale)
        VehicleBlockGrid_UpdateWeightedCentroid(grid);
    if (grid->mass > kHeavy && hint(46))
        return true;
    if (static_cast<uint32_t>(VehicleBlockGrid_GetSize(grid, 1)) > kTall && hint(47))
        return true;
    if (std::max(vehicle->driveSummary.topSpeed, vehicle->driveSummary.thrusterTopSpeed) > kFast && hint(48))
        return true;
    if (hasButtonBlock && hint(37))
        return true;

    WorldLevel* const level = garage->world->level;
    level->previousHint.dialogId = 0;
    level->hint.dialogId = 0;
    Dialog_EndHeldForPlayer(level->dialogQueue, player);
    return false;
}

// 0x826316A8
bool Vehicle_IsWeightFarFromWheels(Entity* vehicle)
{
    VehicleBlockGrid* const grid = &vehicle->blockGrid;
    if (grid->centreIsStale)
        VehicleBlockGrid_UpdateWeightedCentroid(grid);
    const float half = static_cast<float>(VehicleBlockGrid_GetMaxSize(grid)) * 0.5f;
    const float scale = half != 0.0f ? 1.0f / half : 0.0f;
    // The Xbox adds the grid's centre to the wheels' and takes it off again.
    const Vec4& wheels = vehicle->driveSummary.wheelCenter;
    return -wheels.x * scale > 0.4f || -wheels.z * scale > 0.4f;
}

// 0x826317B8
bool VehicleEditor_CanDropHeld(VehicleEditor* editor)
{
    if (!editor->canPlace)
        return false;
    Entity* const vehicle = editor->vehicle;
    Entity* const held = editor->held;
    const auto height =
        static_cast<float>(PackedGridPos_Y(editor->cursor) + VehicleBlockGrid_GetSize(&held->blockGrid, 1) +
                           VehicleBlockGrid_GetSize(&vehicle->blockGrid, 1));
    Vec4 from;
    Vehicle_GridPosToWorld(vehicle, &editor->cursor, &from);
    const Vec4 to{from.x, from.y - height, from.z, from.w};
    const Vec4 turn = Quat_Multiply(vehicle->rotation, HeldTurn(editor));
    return !Vehicle_IsPlacingMoveBlocked(vehicle, held, &to, &from, &turn, 1);
}

// 0x82631940
void VehicleEditor_UpdatePlaceLabels(VehicleEditor* editor)
{
    const Entity* const vehicle = editor->vehicle;
    const Entity* const held = editor->held;
    const bool attach = editor->canPlace && editor->joinsVehicle;
    const bool modify = vehicle && vehicle->blocks != vehicle->blocksEnd && editor->placesBlocks && !editor->isInTutorial;
    const bool deletes = editor->isInGarage && !editor->isInTutorial && editor->blockingBlocks->end != editor->blockingBlocks->begin;
    const bool rotates = !editor->isInTutorial && held && !HeldPart(held);

    const char* back = "";
    if (IngameView_GetComponentInfoScene(g_app->layoutStack, editor->player))
        back = "closeinfo";
    else if (editor->tutorialPlacesBlock)
        back = "";
    else if (!editor->isInGarage)
        back = "exiteditor";
    else
        back = editor->canUndo ? "undo" : "enter_parts";
    const char* exit = "";
    if (editor->isInGarage)
        exit = LeavesTutorial(editor) ? "quit_tutorial" : "exit_garage";

    FullButtonMenu_SetAllLabels(editor->player, attach ? "attach" : "", back, modify ? "modifymode" : "",
                                deletes ? "deleteblock" : "", editor->locksLayer ? "" : "layerup",
                                editor->locksLayer ? "" : "layerdown", editor->placesBlocks ? "info" : "", "",
                                rotates ? "rotate" : "", exit);
}

// 0x82631C38
bool VehicleEditor_JoinHeldAtCell(VehicleEditor* editor, const uint32_t* cell)
{
    uint32_t shift;
    const bool joined = Vehicle_JoinInPlace(editor->vehicle, editor->held, cell, editor->turn,
                                                              &shift, 1, PlayerBlocks(editor)) != 0;
    if (joined)
    {
        editor->needsJoinCheck = 1;
        editor->cursor = PackedGridPos_Add(editor->cursor, shift);
        VehicleEditor_ClampCursor(editor);
        CueAtCursor(editor, 8);
        VehicleEditor_UpdateStatusDials(editor);
        editor->held = nullptr;
    }
    else if (editor->isInGarage)
    {
        Hint(editor, 34);
    }
    return joined;
}

// 0x82631FF0. Turns and moves what is held, then works out whether it fits where it now is.
void VehicleEditor_MoveHeld(VehicleEditor* editor, Camera* camera, WorldPad* pad)
{
    Entity* const vehicle = editor->vehicle;
    Entity* const held = editor->held;
    Profile* const player = editor->player;
    bool changed = false;
    if (VehicleEditor_TurnHeld(editor, pad, camera))
    {
        VehicleEditor_ClampCursor(editor);
        changed = true;
        if (editor->isInGarage)
            Hint(editor, 38);
    }
    if (vehicle->blocks != vehicle->blocksEnd || editor->isInTutorial)
        changed |= VehicleEditor_UpdateCursor(editor, camera, pad);
    if (changed)
    {
        editor->canPlace = 0;
        editor->needsJoinCheck = 1;
        held->editorSlots[Slot(editor)].cannotPlace = 0;
        VehicleEditor_UpdateHeldOrigin(editor);
        const Vec4 turn = HeldTurn(editor);
        editor->cellsAreFree = VehicleBlockGrid_AreCellsFreeFor(&vehicle->blockGrid, &held->blockGrid, &editor->heldOrigin, &turn, editor->world,
                                               player, nullptr);
    }
    if (!editor->cellsAreFree)
        return;
    const Vec4 turn = HeldTurn(editor);
    editor->canPlace = Vehicle_CanFitVehicle(vehicle, held, &editor->heldOrigin, &turn, player, 0, 0, nullptr,
                                           PlayerBlocks(editor));
    if (!editor->isInTutorial)
        return;
    if (!Garage_IsTutorialPlace(editor->garage, player, &editor->cursor, editor->turn))
        editor->canPlace = 0;
    if (editor->canPlace)
        Garage_QueueTutorialPlaceDialog(editor->garage, player);
}

// 0x826323B0. Turns what is held by the dpad, back to no turn once it has been held long enough; whether it turned.
int32_t VehicleEditor_TurnHeld(VehicleEditor* editor, WorldPad* pad, Camera* camera)
{
    constexpr float kArrived = 0.02f; // unk_820FE8A0 + 52
    Entity* const held = editor->held;
    if (HeldPart(held))
        return 0;
    const Vec4 turn = HeldTurn(editor);
    const Vec4 rotation = editor->vehicle->rotation;
    Vec4 wanted = kBlockTurns[0];
    if (editor->dpadHeldTime <= editor->turnRepeatDelay)
    {
        if (!SameTurn(held->rotation, Quat_Multiply(rotation, turn), kArrived))
            return 0;
        if (!BlockTurn_TurnByDpad(&rotation, &turn, pad, camera, &wanted, editor->locksUpDownTurn == 0,
                                                 editor->locksLeftRightTurn == 0))
            return 0;
    }
    if (!VehicleEditor_CanTurnHeld(editor, &wanted, &turn))
        return 0;
    editor->turn = BlockTurn_FindNearest(wanted);
    const VehicleBlock* const first = held->blocks->block;
    if (BlockCount(held) > 1 || !first->ignoresTurn)
        editor->placedTurn = editor->turn;
    Cue(editor, 15);
    return 1;
}

// 0x826325B0
int32_t VehicleEditor_CanTurnHeld(VehicleEditor* editor, const Vec4* to, const Vec4* from)
{
    Entity* const held = editor->held;
    HeldTurnCheck context{editor->vehicle, held, editor->world, 0};
    for (VehicleBlockEntry* it = held->blocks; it < held->blocksEnd; ++it)
    {
        const VehicleBlock* const block = it->block;
        context.cell = PackedGridPos_Add(Rotate(block->cell, *from), editor->heldOrigin);
        const uint32_t origin = PackedGridPos_Sub(editor->cursor, Rotate(CentroidCell(held), *to));
        const uint32_t cell = PackedGridPos_Add(Rotate(block->cell, *to), origin);
        if (!vehicleBlock_VisitCells(block, cell, VehicleEditor_VisitTurnedCell, &context,
                                        Quat_Multiply(*to, kBlockTurns[block->turn])))
            return 0;
    }
    return 1;
}

// 0x826327E0
int32_t VehicleEditor_VisitTurnedCell(const uint32_t* cell, void* context)
{
    const auto* const turning = static_cast<const HeldTurnCheck*>(context);
    VehicleBlockGrid* const grid = &turning->vehicle->blockGrid;
    switch (VehicleBlockGrid_GetCellContents(grid, cell, 1, turning->world, turning->held))
    {
    case 1:
        return 1;
    case 2:
        return 0;
    default:
        return !VehicleBlockGrid_IsBlockedBetweenCells(grid, turning->world, cell, &turning->cell);
    }
}

// 0x824FB468
int32_t GarageBlocks_HasEnoughForVehicle(Entity* vehicle, Profile* player)
{
    if (!vehicle)
        return 1;
    const uint32_t slot = Player_SlotFromController(player);
    auto* const end = InlineArray_End<GarageBlock>(g_garageBlocks);
    for (auto* entry = InlineArray_Begin<GarageBlock>(g_garageBlocks); entry < end; ++entry)
        entry->counts[slot].checkRemaining = entry->counts[slot].remaining;
    for (const VehicleBlockEntry* it = vehicle->blocks; it < vehicle->blocksEnd; ++it)
    {
        if (!GarageBlocks_TakeOrGiveBack(&it->block->asset, player, 0, 1))
            return 0;
    }
    return 1;
}

// 0x825472C0
int32_t BlockTurn_TurnByDpad(const Vec4* rotation, const Vec4* turn, WorldPad* pad, Camera* camera,
                                            Vec4* out, int32_t upDown, int32_t leftRight)
{
    constexpr float kEpsilon = 0.001f;       // unk_820FEFDC + 16
    constexpr float kEighthTurn = 0.78539819f; // flt_82DA32F4
    constexpr uint32_t kUp = 1;
    constexpr uint32_t kUpDown = 3;
    constexpr uint32_t kRight = 8;
    constexpr uint32_t kLeftRight = 0xC;
    const uint32_t pressed = Pad(pad).pressed;
    Vec4 view;
    Camera_GetRotation(camera, &view);
    const Vec4 world = Quat_Multiply(*rotation, *turn);
    const Vec4 axes[3] = {BlockMath::kAxisX, BlockMath::kAxisY, BlockMath::kAxisZ};

    // The turn by the angle about the axis nearest the way, the other way round when it points against it.
    const auto turnAbout = [&](const Vec4& way, float angle) {
        float dots[3];
        for (int32_t i = 0; i < 3; ++i)
            dots[i] = Dot3(Quat_Rotate(world, axes[i]), way);
        const float x = std::fabs(dots[0]);
        const float y = std::fabs(dots[1]);
        const float z = std::fabs(dots[2]);
        const int32_t nearest = x > y && x > z ? 0 : y > x && y > z ? 1 : 2;
        float s;
        float c;
        Math_SinCos(dots[nearest] < 0.0f ? -angle : angle, &s, &c);
        const Vec4 axis = Vec3_Normalize(Quat_Rotate(*turn, axes[nearest]));
        return Vec4{axis.x * s, axis.y * s, axis.z * s, c};
    };

    Vec4 change = kIdentity;
    if (upDown && pressed & kUpDown)
        change = turnAbout(Quat_Rotate(view, BlockMath::kAxisX), pressed & kUp ? -kEighthTurn : kEighthTurn);
    if (leftRight && SameTurn(change, kIdentity, kEpsilon) && pressed & kLeftRight)
        change = turnAbout(Quat_Rotate(view, BlockMath::kAxisY), pressed & kRight ? kEighthTurn : -kEighthTurn);
    if (SameTurn(change, kIdentity, kEpsilon))
        return 0;
    *out = Quat_Normalize(Quat_Multiply(change, *turn));
    return 1;
}

// 0x825EB1F8
int32_t VehicleBlockGrid_GetCellContents(VehicleBlockGrid* grid, const uint32_t* cell, int32_t checkWorld,
                                            GameWorld* world, Entity* other)
{
    const VehicleBlock* const block = VehicleBlockGrid_GetCell(grid, cell);
    if (block && !(block->flags & 0x40))
        return 1;
    if (!checkWorld)
        return 0;
    return VehicleBlockGrid_IsWorldInCell(grid, world, cell, other) ? 2 : 0;
}

// 0x825EB348
bool VehicleBlockGrid_IsWorldInCell(VehicleBlockGrid* grid, GameWorld* world,
                                                  const uint32_t* cell, Entity* other)
{
    WorldQuery* const query = WorldQueries_ClaimQuery(world->queries);
    *static_cast<void**>(InlineArray_Push(&query->ignored)) = grid->vehicle;
    if (other)
        *static_cast<void**>(InlineArray_Push(&query->ignored)) = other;
    Vec4 point;
    Vehicle_GridPosToWorld(grid->vehicle, cell, &point);
    const bool hit = WorldQuery_SphereOverlap(query, &point, 0.3f, 4, 0, 1) != 0;
    ReleaseQuery(query);
    return hit;
}
