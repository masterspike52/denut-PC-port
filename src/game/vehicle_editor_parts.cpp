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
constexpr int32_t kPartKind2 = 2;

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
const Entity_C40* HeldPart(const Entity* held)
{
    for (const Entity_1220* it = held->parts; it < held->partsEnd; ++it)
    {
        if (it->kind == kPartKind2)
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
    return editor->isInGarage ? entityMindPlayer_util_824EB010(editor->garage, editor->player) : 0;
}

// Leaves what is held behind; the garage keeps it with its other vehicles.
void Drop(VehicleEditor* editor)
{
    if (editor->keepsDropped)
    {
        Entity* const held = editor->held;
        ChallengesSlot& slot = GarageSlot(editor);
        *static_cast<Entity**>(Array_Push(&slot.otherVehicles)) = held;
        if (slot.spawnedVehicle == held)
            slot.spawnedVehicle = nullptr;
        Hint(editor, 35);
    }
    Cue(editor, 37);
    UsesStr_Container_EditorDisplay(editor, 3);
}

// Whether the button that leaves ends the tutorial rather than the garage.
bool LeavesTutorial(VehicleEditor* editor)
{
    const ChallengesSlot& slot = GarageSlot(editor);
    return slot.tutorialAsset && !slot.tutorialRunsFromMode;
}
} // namespace

// 0x82630628
void UsesStr_enter_parts(VehicleEditor* editor, WorldPad* pad, Camera* camera)
{
    Entity* const vehicle = editor->vehicle;
    Profile* const player = editor->player;
    const bool local = IsLocal(vehicle);
    bool busy = Group8221A350_82555F50(player);
    const PadSample& sample = Pad(pad);
    Entity* const held = editor->held;
    if (!held)
    {
        FullButtonMenu_ClearAllTexts(player);
        Common_util_82552580(player, editor->isInGarage ? "enter_parts" : "exiteditor");
        if (editor->isInGarage)
            GaragePartsDisplay_util_82552788(player, LeavesTutorial(editor) ? "enter_parts" : "exiteditor");
        if (busy || !(sample.pressed & kButtonB))
            return;
        if (!editor->isInGarage)
            entityMindPlayer_util_8262D5F8(editor, player);
        else if (editor->placesBlocks || editor->keepsDropped)
            Group8221A350_824F0810(editor->garage, player);
        return;
    }

    if (held->removalLink.prev)
        busy = true;
    if (held->vehicleFlags & 0x100)
    {
        Drop(editor);
        return;
    }
    UsesStr_enter_parts_helper_82631FF0(editor, camera, pad);
    if (!editor->isInGarage && sample.pressed & kButtonB)
    {
        entityMindPlayer_util_8262D5F8(editor, player);
        return;
    }
    if (local)
        Lift(editor);
    Group8221A350_82632EF8(editor);
    const bool inReach = editor->nearbyVehicles.end != editor->nearbyVehicles.data;
    entityMindPlayer_util_82552728(player, inReach && editor->canPlace ? "pickup" : "");
    if (editor->isInGarage)
        UsesStr_enter_parts_helper_82631048(editor);
    UsesStr_closeinfo_82631940(editor);
    if (!busy && sample.pressed & kButtonA)
    {
        if (editor->canPlace && editor->joinsVehicle)
        {
            UsesStr_enter_parts_helper(editor);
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
    if (editor->placesBlocks && !busy && sample.pressed & kButton200)
    {
        if (VehicleBlock* const single = Vehicle_GetSingleBlock(held))
            IngameView_ShowComponentInfoForBlock(player, UsesStr_enter_parts_callback_82631450, editor,
                                                 &single->asset, 0, 1, 0, nullptr, 0, nullptr, nullptr);
    }
    if (!editor->tutorialPlacesBlock && !busy)
    {
        if (editor->isInGarage && !editor->isInTutorial && sample.pressed & kButtonY)
        {
            if (UsesStr_enter_parts_helper_82631210(editor))
                Hint(editor, 43);
            return;
        }
        if (!editor->placesBlocks)
        {
            const bool drops = UsesStr_enter_parts_helper_826317B8(editor);
            entityMindPlayer_util_82552728(player, drops ? "drop" : "");
            if (sample.pressed & kButton100)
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
                UsesStr_enter_parts_helper_82630F88(editor);
                return;
            }
            if (editor->placesBlocks || editor->keepsDropped)
            {
                Group8221A350_824F0810(editor->garage, player);
                return;
            }
        }
    }

    Entity_11E4& mark = held->editorSlots[Slot(editor)];
    if (editor->needsJoinCheck)
    {
        const Vec4 turn = HeldTurn(editor);
        editor->touchedBlocks->end = editor->touchedBlocks->begin;
        editor->joinsVehicle = Vehicle_util_825EEA98(vehicle, held, &editor->heldOrigin, &turn, &editor->touchedBlocks);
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
void UsesStr_enter_parts_helper(VehicleEditor* editor)
{
    Profile* const player = editor->player;
    Challenges* const garage = editor->garage;
    editor->hasAnotherBlock = 0;
    if (editor->placesBlocks && !GarageSlot(editor).unk22C)
        editor->hasAnotherBlock = UsesStr_enter_parts_helper_824FB468(editor->held, player);
    if (!IsLocal(editor->vehicle))
        return;

    // Joining takes the held vehicle apart.
    const Entity* const held = editor->held;
    const int32_t loose = held->editorSlots[Slot(editor)].wouldNotJoin;
    const bool needsFuel = held->selfPoweredJetCount + held->engineCount > 0;
    const bool needsEngine = held->engineJetCount != 0;
    const bool needsAmmo = held->armedWeaponCount - held->weaponCounts[2] - held->weaponCounts[1] - held->weaponCounts[0] > 0;
    const Entity* const vehicle = editor->vehicle;
    const bool unk5 = std::any_of(vehicle->blocks, vehicle->blocksEnd,
                                  [](const Entity_1498& entry) { return (entry.flags & 4) != 0; });
    if (!Group823B9DC0_82631C38(editor, &editor->heldOrigin))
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
        UsesStr_Container_EditorDisplay(editor, 3);
    }
    else
    {
        if (GaragePreviewer* const previewer = Previewer(editor))
            entityMindPlayer_util_825BDD78(previewer, 1);
        if (editor->hasAnotherBlock)
        {
            // There is another of the block to go on with.
            GarageSlot(editor).spawnedVehicle = nullptr;
            editor->held = Group8221A350_824EB610(garage, player);
            if (editor->held->weightCounts[1] == 1)
            {
                entityMindPlayer_util_82631D68(editor, 0);
                entityMindPlayer_util_82633230(editor);
                entityMindPlayer_util_826321C0(editor);
            }
            UsesStr_Container_EditorDisplay(editor, 1);
        }
        else if (!editor->isInTutorial)
        {
            const bool first = !GarageSlot(editor).unk22C;
            Group8221A350_824F0810(garage, player);
            if (first)
                Hint(editor, 32);
        }
    }
    if (editor->isInGarage && editor->vehicle)
        UsesStr_enter_parts_helper_82631498(editor, loose, needsFuel, needsEngine, needsAmmo, unk5);
}

// 0x82630F88
void UsesStr_enter_parts_helper_82630F88(VehicleEditor* editor)
{
    if (IsLocal(editor->vehicle))
    {
        editor->turn = 0;
        editor->cursor = editor->undoCursor;
        entityMindPlayer_util_826321C0(editor);
        Group823B9DC0_82631C38(editor, &editor->heldOrigin);
        MarkChanged(editor);
        editor->resetsTurn = 1;
        UsesStr_Container_EditorDisplay(editor, 3);
    }
    editor->canUndo = 0;
}

// 0x82631048
void UsesStr_enter_parts_helper_82631048(VehicleEditor* editor)
{
    const Entity* const held = editor->held;
    editor->blockingBlocks->end = editor->blockingBlocks->begin;
    BlockOverlapSearch context{&editor->blockingBlocks, editor->vehicle};
    const Vec4 turn = HeldTurn(editor);
    for (const Entity_1498* it = held->blocks; it < held->blocksEnd; ++it)
    {
        const VehicleBlock* const block = it->block;
        const uint32_t cell = PackedGridPos_Add(Rotate(block->cell, turn), editor->heldOrigin);
        vehicleBlock_util_8260E780(block, cell, UsesStr_enter_parts_callback, &context,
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
int32_t UsesStr_enter_parts_callback(const uint32_t* cell, void* context)
{
    const auto* const search = static_cast<const BlockOverlapSearch*>(context);
    if (VehicleBlock* const block = VehicleBlockGrid_GetCell(&search->vehicle->blockGrid, cell))
        *static_cast<VehicleBlock**>(Array_Push(search->blocks)) = block;
    return 1;
}

// 0x82631210
bool UsesStr_enter_parts_helper_82631210(VehicleEditor* editor)
{
    const bool any = editor->blockingBlocks->begin != editor->blockingBlocks->end;
    if (any)
    {
        uint32_t origin;
        editor->removedBlocks = Vehicle_util_825ED570(editor->vehicle, editor->blockingBlocks, &origin, nullptr, 1, true, true, false,
                                               nullptr);
        editor->cellsAreFree = 1;
        editor->cursor = PackedGridPos_Add(editor->cursor, origin);
        editor->heldOrigin = PackedGridPos_Add(editor->heldOrigin, origin);
        if (editor->canUndo)
            editor->undoCursor = PackedGridPos_Add(editor->undoCursor, origin);
        CueAtCursor(editor, 9);
        Group823B9DC0_8262DE58(editor);
    }
    else
    {
        CueAtCursor(editor, 11);
    }
    GarageSlot(editor).hasUnsavedChanges = 1;
    return any;
}

// 0x82631450
int32_t UsesStr_enter_parts_callback_82631450(void* data, int32_t, ComponentInfoEntry*, int32_t closed)
{
    auto* const editor = static_cast<VehicleEditor*>(data);
    if (closed)
    {
        IngameView_ShowButtonMenu(editor->player, 2);
        UsesStr_closeinfo_82631940(editor);
    }
    return 1;
}

// 0x82631498
bool UsesStr_enter_parts_helper_82631498(VehicleEditor* editor, int32_t isLoose, int32_t needsFuel, int32_t needsEngine, int32_t needsAmmo,
                                         int32_t unk5)
{
    constexpr float kHeavy = 2000.0f;
    constexpr uint32_t kTall = 12;
    constexpr float kFast = 1000.0f;
    Challenges* const garage = editor->garage;
    Profile* const player = editor->player;
    Entity* const vehicle = editor->vehicle;
    const auto hint = [garage, player](int32_t id) { return Class8215BD30_util_824F0208(garage, player, id); };

    if (isLoose && hint(39))
        return true;
    if (needsFuel && vehicle->fuelCapacity == 0.0f && hint(49))
        return true;
    if (needsEngine && !vehicle->engineCount && hint(51))
        return true;
    if (needsAmmo && vehicle->ammoCapacity == 0.0f && hint(50))
        return true;
    if (UsesStr_enter_parts_helper_826316A8(vehicle) && hint(45))
        return true;
    VehicleBlockGrid* const grid = &vehicle->blockGrid;
    if (grid->centreIsStale)
        VehicleBlockGrid_UpdateWeightedCentroid(grid);
    if (grid->mass > kHeavy && hint(46))
        return true;
    if (static_cast<uint32_t>(VehicleBlockGrid_GetSize(grid, 1)) > kTall && hint(47))
        return true;
    if (std::max(vehicle->driveSummary.topSpeed, vehicle->driveSummary.wingTopSpeed) > kFast && hint(48))
        return true;
    if (unk5 && hint(37))
        return true;

    WorldLevel* const level = garage->world->level;
    level->previousHint.dialogId = 0;
    level->hint.dialogId = 0;
    Common_util_823F0CC0(level->dialogQueue, player);
    return false;
}

// 0x826316A8
bool UsesStr_enter_parts_helper_826316A8(Entity* vehicle)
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
bool UsesStr_enter_parts_helper_826317B8(VehicleEditor* editor)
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
    return !entityMindPlayer_util_825EC8C8(vehicle, held, &to, &from, &turn, 1);
}

// 0x82631940
void UsesStr_closeinfo_82631940(VehicleEditor* editor)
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

    Class82159A48_util_825527F8(editor->player, attach ? "attach" : "", back, modify ? "modifymode" : "",
                                deletes ? "deleteblock" : "", editor->locksLayer ? "" : "layerup",
                                editor->locksLayer ? "" : "layerdown", editor->placesBlocks ? "info" : "", "",
                                rotates ? "rotate" : "", exit);
}

// 0x82631C38
bool Group823B9DC0_82631C38(VehicleEditor* editor, const uint32_t* cell)
{
    uint32_t shift;
    const bool joined = entityStateDriveVehicle_util_8254B9E0(editor->vehicle, editor->held, cell, editor->turn,
                                                              &shift, 1, PlayerBlocks(editor)) != 0;
    if (joined)
    {
        editor->needsJoinCheck = 1;
        editor->cursor = PackedGridPos_Add(editor->cursor, shift);
        entityMindPlayer_util_82633230(editor);
        CueAtCursor(editor, 8);
        Group823B9DC0_8262DE58(editor);
        editor->held = nullptr;
    }
    else if (editor->isInGarage)
    {
        Hint(editor, 34);
    }
    return joined;
}

// 0x82631FF0. Turns and moves what is held, then works out whether it fits where it now is.
void UsesStr_enter_parts_helper_82631FF0(VehicleEditor* editor, Camera* camera, WorldPad* pad)
{
    Entity* const vehicle = editor->vehicle;
    Entity* const held = editor->held;
    Profile* const player = editor->player;
    bool changed = false;
    if (UsesStr_enter_parts_helper_826323B0(editor, pad, camera))
    {
        entityMindPlayer_util_82633230(editor);
        changed = true;
        if (editor->isInGarage)
            Hint(editor, 38);
    }
    if (vehicle->blocks != vehicle->blocksEnd || editor->isInTutorial)
        changed |= entityMindPlayer_util_8262CBE8(editor, camera, pad);
    if (changed)
    {
        editor->canPlace = 0;
        editor->needsJoinCheck = 1;
        held->editorSlots[Slot(editor)].cannotPlace = 0;
        entityMindPlayer_util_826321C0(editor);
        const Vec4 turn = HeldTurn(editor);
        editor->cellsAreFree = Vehicle_util_825EB4A8(&vehicle->blockGrid, &held->blockGrid, &editor->heldOrigin, &turn, editor->world,
                                               player, nullptr);
    }
    if (!editor->cellsAreFree)
        return;
    const Vec4 turn = HeldTurn(editor);
    editor->canPlace = Vehicle_util_825ECBF8(vehicle, held, &editor->heldOrigin, &turn, player, 0, 0, nullptr,
                                           PlayerBlocks(editor));
    if (!editor->isInTutorial)
        return;
    if (!UsesStr_enter_parts_helper_824F0C00(editor->garage, player, &editor->cursor, editor->turn))
        editor->canPlace = 0;
    if (editor->canPlace)
        UsesStr_enter_parts_helper_824F0CF0(editor->garage, player);
}

// 0x826323B0. Turns what is held by the dpad, back to no turn once it has been held long enough; whether it turned.
int32_t UsesStr_enter_parts_helper_826323B0(VehicleEditor* editor, WorldPad* pad, Camera* camera)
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
        if (!UsesStr_enter_parts_helper_825472C0(&rotation, &turn, pad, camera, &wanted, editor->locksUpDownTurn == 0,
                                                 editor->locksLeftRightTurn == 0))
            return 0;
    }
    if (!UsesStr_enter_parts_helper_826325B0(editor, &wanted, &turn))
        return 0;
    editor->turn = entityStateDriveVehicle_util_82367D30(wanted);
    const VehicleBlock* const first = held->blocks->block;
    if (BlockCount(held) > 1 || !first->ignoresTurn)
        editor->placedTurn = editor->turn;
    Cue(editor, 15);
    return 1;
}

// 0x826325B0
int32_t UsesStr_enter_parts_helper_826325B0(VehicleEditor* editor, const Vec4* to, const Vec4* from)
{
    Entity* const held = editor->held;
    HeldTurnCheck context{editor->vehicle, held, editor->world, 0};
    for (Entity_1498* it = held->blocks; it < held->blocksEnd; ++it)
    {
        const VehicleBlock* const block = it->block;
        context.cell = PackedGridPos_Add(Rotate(block->cell, *from), editor->heldOrigin);
        const uint32_t origin = PackedGridPos_Sub(editor->cursor, Rotate(CentroidCell(held), *to));
        const uint32_t cell = PackedGridPos_Add(Rotate(block->cell, *to), origin);
        if (!vehicleBlock_util_8260E780(block, cell, UsesStr_enter_parts_callback_826327E0, &context,
                                        Quat_Multiply(*to, kBlockTurns[block->turn])))
            return 0;
    }
    return 1;
}

// 0x826327E0
int32_t UsesStr_enter_parts_callback_826327E0(const uint32_t* cell, void* context)
{
    const auto* const turning = static_cast<const HeldTurnCheck*>(context);
    VehicleBlockGrid* const grid = &turning->vehicle->blockGrid;
    switch (UsesStr_enter_parts_callback_helper(grid, cell, 1, turning->world, turning->held))
    {
    case 1:
        return 1;
    case 2:
        return 0;
    default:
        return !entityMindPlayer_util_825EB270(grid, turning->world, cell, &turning->cell);
    }
}

// 0x824FB468
int32_t UsesStr_enter_parts_helper_824FB468(Entity* vehicle, Profile* player)
{
    if (!vehicle)
        return 1;
    const uint32_t slot = Player_SlotFromController(player);
    auto* const end = InlineArray_End<GarageBlock>(g_garageBlocks);
    for (auto* entry = InlineArray_Begin<GarageBlock>(g_garageBlocks); entry < end; ++entry)
        entry->counts[slot].checkRemaining = entry->counts[slot].remaining;
    for (const Entity_1498* it = vehicle->blocks; it < vehicle->blocksEnd; ++it)
    {
        if (!entityMindPlayer_util_824FAF08(&it->block->asset, player, 0, 1))
            return 0;
    }
    return 1;
}

// 0x825472C0
int32_t UsesStr_enter_parts_helper_825472C0(const Vec4* rotation, const Vec4* turn, WorldPad* pad, Camera* camera,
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
    Common_util_82261F10(camera, &view);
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
int32_t UsesStr_enter_parts_callback_helper(VehicleBlockGrid* grid, const uint32_t* cell, int32_t checkWorld,
                                            GameWorld* world, Entity* other)
{
    const VehicleBlock* const block = VehicleBlockGrid_GetCell(grid, cell);
    if (block && !(block->flags & 0x40))
        return 1;
    if (!checkWorld)
        return 0;
    return UsesStr_enter_parts_callback_helper_825EB348(grid, world, cell, other) ? 2 : 0;
}

// 0x825EB348
bool UsesStr_enter_parts_callback_helper_825EB348(VehicleBlockGrid* grid, GameWorld* world,
                                                  const uint32_t* cell, Entity* other)
{
    WorldQuery* const query = Common_util_8223A330(world->queries);
    *static_cast<void**>(InlineArray_Push(&query->ignored)) = grid->vehicle;
    if (other)
        *static_cast<void**>(InlineArray_Push(&query->ignored)) = other;
    Vec4 point;
    Vehicle_GridPosToWorld(grid->vehicle, cell, &point);
    const bool hit = WorldHook7_util_82241D38(query, &point, 0.3f, 4, 0, 1) != 0;
    ReleaseQuery(query);
    return hit;
}
