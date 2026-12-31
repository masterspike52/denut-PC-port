#include <bit>

#include "core/inline_array.h"
#include "core/io/file_requests.h"
#include "core/io/file_streamer.h"
#include "core/memory.h"
#include "core/string_util.h"
#include "game/app.h"
#include "game/challenges.h"
#include "game/entity.h"
#include "game/garage_block_sets.h"
#include "game/garage_ui.h"
#include "game/garage_update.h"
#include "game/ingame_view.h"
#include "game/input.h"
#include "game/loading_screen.h"
#include "game/localization.h"
#include "game/multiplayer.h"
#include "game/profiles.h"
#include "game/scene_control_common.h"
#include "game/select_effect.h"
#include "game/session.h"
#include "game/ui.h"
#include "game/vehicle_block_grid.h"
#include "game/vehicle_editor.h"
#include "game/vehicle_placement.h"
#include "game/worlds.h"
#include "libraries/xui.h"

namespace
{
// A step's kind, the first word of one; the second is its size in bytes and the rest its values.
constexpr int32_t kPlaceStep = 4;
constexpr int32_t kEndStep = 8;
constexpr int32_t kExitMode = 1; // the garage's, whose page is exitPage
constexpr int32_t kNoPage = 5;
constexpr uint32_t kButtonA = 0x1000;
constexpr uint32_t kButtonBack = 0x20;

GaragePlayerSlot& Slot(PitStopGarage* garage, Profile* player)
{
    return garage->slots[Player_SlotFromController(player)];
}

const PadSample& Pad(const GaragePlayerSlot& slot)
{
    const PadState& pad = slot.pad->state;
    return pad.samples[pad.latestIndex];
}

const AssetId* StepAsset(const int32_t* step, int32_t index)
{
    return reinterpret_cast<const AssetId*>(&step[index]);
}

GaragePartsDisplay* PartsDisplay(Profile* player)
{
    return static_cast<GaragePartsDisplay*>(IngameView_GetGarageScene(g_app->layoutStack, player));
}

void Queue(GameWorld* world, const AssetId* dialog, const GaragePlayerSlot& slot, Profile* player, int32_t popsWhenClosed,
           int32_t showsContinue)
{
    Dialog_QueueAsset(world->level->dialogQueue, dialog, reinterpret_cast<SceneListObject*>(slot.entity), player,
                         "", popsWhenClosed, nullptr, 0, nullptr, 0, 0, showsContinue, 0);
}

bool ReturnOne(void*, Profile*) // 0x826B9BD0's part as a message box's callback
{
    return true;
}

// Step 1: puts the garage in the mode the step names.
void EnterStepMode(PitStopGarage* garage, Profile* player)
{
    const GaragePlayerSlot& slot = Slot(garage, player);
    int32_t mode = 5;
    switch (slot.tutorialStep[2])
    {
    case 1: mode = 3; break;
    case 2: mode = 7; break;
    case 3: mode = kExitMode; break;
    }
    if (slot.mode != mode)
        Garage_SetMode(garage, player, mode, 0);
}

// Step 6: clears the bench and all that lies around it.
void ClearBench(PitStopGarage* garage, Profile* player)
{
    Garage_TakeBackVehicle(garage, player, 1);
    Garage_TakeBackVehicle(garage, player, 0);
    Garage_TakeBackOtherVehicles(garage, player);
    Garage_PutEmptyVehicleOnBench(garage, player);
}
} // namespace

// 0x824F0C00
bool Garage_IsTutorialPlace(PitStopGarage* garage, Profile* player, const uint32_t* cell, int32_t turn)
{
    const GaragePlayerSlot& slot = Slot(garage, player);
    if (!slot.tutorialStep || *slot.tutorialStep != kPlaceStep)
        return false;
    const bool turnFits = !slot.tutorialChecksTurn || turn == slot.tutorialTurn || (slot.tutorialAllowsOtherTurn && turn == slot.tutorialOtherTurn);
    return turnFits && *cell == slot.tutorialTargetCell;
}

// 0x824F0CF0
bool Garage_QueueTutorialPlaceDialog(PitStopGarage* garage, Profile* player)
{
    GaragePlayerSlot& slot = Slot(garage, player);
    if (!slot.tutorialPlaceDialog)
        return false;
    Queue(garage->world, &slot.tutorialPlaceDialog, slot, player, 1, 0);
    slot.tutorialPlaceDialog = 0;
    return true;
}

// 0x824F0DA0. Runs the player's steps until one isn't done yet; Back asks whether to quit.
void Garage_UpdateTutorial(PitStopGarage* garage, Profile* player, GameWorld* world)
{
    constexpr uint32_t kTutorialDoneFlag = 1401;
    constexpr uint32_t kFirstTutorial = 3;
    GaragePlayerSlot& slot = Slot(garage, player);
    if (garage->visitDialogId == -1 && !scene_control::HasFlag(player, kTutorialDoneFlag) && !slot.tutorialAsset && !g_isOnline)
        Garage_StartTutorial(garage, player, kFirstTutorial, 0);
    if (!slot.tutorialAsset)
        return;
    if (slot.pad && (Pad(slot).pressed & kButtonBack))
    {
        char16_t text[2048] = {};
        LocTextReader_Get(&garage->locText, slot.tutorialRunsFromMode ? "tutorial_quit" : "tutorial_quitintro", text, 2048, 1);
        IngameView_ShowMsgBoxTwoButtons(player, text, "confirm",
                                        GarageCallback<Garage_OnTutorialQuitConfirm>, garage, "cancel",
                                        ReturnOne, garage);
        return;
    }

    bool done = true;
    while (slot.tutorialStep)
    {
        switch (*slot.tutorialStep)
        {
        case 0: done = Garage_StepTutorialPickBlock(garage, player); break;
        case 1:
            EnterStepMode(garage, player);
            done = true;
            break;
        case 2: done = Garage_StepTutorialMenuPage(garage, player); break;
        case 3: done = Garage_StepTutorialDialog(garage, player, world); break;
        case kPlaceStep: done = Garage_StepTutorialPlaceBlock(garage, player); break;
        case 5:
            slot.tutorialEditorBits = slot.tutorialStep[2];
            done = true;
            break;
        case 6:
            ClearBench(garage, player);
            done = true;
            break;
        case 7: done = Garage_StepTutorialMovie(garage, player, world); break;
        default: break;
        }
        slot.tutorialStepStarts = 0;
        if (!done)
            break;
        slot.tutorialStepStarts = 1;
        slot.tutorialStep += slot.tutorialStep[1] / static_cast<int32_t>(sizeof(int32_t));
        if (*slot.tutorialStep == kEndStep)
            break;
    }
    if (!slot.tutorialStep || *slot.tutorialStep == kEndStep)
        Garage_EndTutorial(garage, player, 0);
}

// 0x824F10C8. Opens the parts at the block the step names and waits until the player picks it.
bool Garage_StepTutorialPickBlock(PitStopGarage* garage, Profile* player)
{
    constexpr int32_t kEntriesPage = 2;
    constexpr int32_t kShown = 2;
    GaragePlayerSlot& slot = Slot(garage, player);
    const int32_t* const step = slot.tutorialStep;
    const AssetId* const block = StepAsset(step, 2);
    if (slot.tutorialStepStarts)
    {
        auto* const asset = *block ? static_cast<GarageBlockAsset*>(Asset_Get(block, 0)) : nullptr;
        if (asset)
        {
            String_CopyTruncated(slot.tutorialClass, sizeof(slot.tutorialClass), asset->className);
            String_CopyTruncated(slot.tutorialGrouping, sizeof(slot.tutorialGrouping), asset->sub1Name);
            String_CopyTruncated(slot.tutorialSubGrouping, sizeof(slot.tutorialSubGrouping), asset->sub2Name);
            if (GaragePartsDisplay* const scene = PartsDisplay(player))
            {
                if (scene->pageHideState == kShown)
                {
                    XuiElement_FocusForUser(GaragePartsDisplay_ListClasses_c_FromHandle(scene->classList)->object,
                                             static_cast<uint8_t>(scene->userIndex));
                    scene->page = 0;
                    scene->sub1State = 0;
                    scene->sub2State = 0;
                    GaragePartsDisplay_c_SelectSavedClass(scene);
                }
                GaragePartsDisplay_c_UpdateEnabledItems(scene, kEntriesPage);
            }
            Asset_Release(asset);
        }
        slot.tutorialCursor = PackedGridPos_Make(step[3], step[4], step[5]);
        slot.hasTutorialCursor = 1;
    }
    if (!Movie_SameAsset(&slot.spawnBlock, block))
        return false;
    slot.tutorialClass[0] = '\0';
    slot.tutorialGrouping[0] = '\0';
    slot.tutorialSubGrouping[0] = '\0';
    if (GaragePartsDisplay* const scene = PartsDisplay(player))
        GaragePartsDisplay_c_UpdateEnabledItems(scene, kEntriesPage);
    return true;
}

// 0x824F12D8
bool Garage_StepTutorialDialog(PitStopGarage* garage, Profile* player, GameWorld* world)
{
    GaragePlayerSlot& slot = Slot(garage, player);
    if (slot.tutorialStepStarts)
    {
        const int32_t* const step = slot.tutorialStep;
        const float time = std::bit_cast<float>(step[3]);
        slot.tutorialBlocksInput = time > 0.0f;
        slot.tutorialStepTime = time;
        if (*StepAsset(step, 2))
            Queue(world, StepAsset(step, 2), slot, player, 1, 0);
        if (step[4])
            Garage_SetMode(garage, player, kExitMode, 0);
    }
    slot.tutorialStepTime -= scene_control::WorldStep(world);
    if (slot.tutorialStepTime >= 0.0f)
        return false;
    slot.tutorialBlocksInput = 0;
    return true;
}

// 0x824F1410
bool Garage_StepTutorialMovie(PitStopGarage* garage, Profile* player, GameWorld* world)
{
    GaragePlayerSlot& slot = Slot(garage, player);
    if (slot.tutorialStepStarts)
    {
        const int32_t* const step = slot.tutorialStep;
        if (*StepAsset(step, 3))
            Queue(world, StepAsset(step, 3), slot, player, 1, 1);
        slot.tutorialBlocksInput = 1;
        if (*StepAsset(step, 2))
        {
            World_PlayMovie(world, StepAsset(step, 2), 1, false);
            World_StartMoviePlayback(world, 0, 0);
        }
        return false;
    }
    if (!(Pad(slot).pressed & kButtonA))
        return false;
    slot.tutorialBlocksInput = 0;
    World_StopMovie(world);
    return true;
}

// 0x824F1520. Shows the held vehicle where the step wants it, until tutorialBlockWasPlaced says it was placed.
bool Garage_StepTutorialPlaceBlock(PitStopGarage* garage, Profile* player)
{
    GaragePlayerSlot& slot = Slot(garage, player);
    if (slot.tutorialStepStarts)
    {
        const int32_t* const step = slot.tutorialStep;
        slot.tutorialTurn = step[6];
        slot.tutorialOtherTurn = step[8];
        slot.tutorialTargetCell = PackedGridPos_Make(step[2], step[3], step[4]);
        slot.tutorialChecksTurn = step[5];
        slot.tutorialAllowsOtherTurn = step[7];
        slot.tutorialBlockWasPlaced = 0;
        slot.tutorialPlaceDialog = *StepAsset(step, 9);
        if (garage->showsBlockGoal)
            slot.tutorialEffect = new SelectEffect(garage->world);
    }
    else if (slot.tutorialEffect)
    {
        const Vec4& turn = kBlockTurns[slot.tutorialTurn];
        Entity* const vehicle = slot.editor->vehicle;
        Entity* const held = slot.editor->held;
        if (vehicle && held)
        {
            uint32_t cell = 0;
            VehicleBlockGrid_GetCentroidGridPos(&held->blockGrid, &cell);
            PackedGridPos_Rotate(&cell, &turn, &cell);
            cell = PackedGridPos_Sub(slot.tutorialTargetCell, cell);
            Vec4 position;
            Vec4 rotation;
            Vehicle_GetPlacementOnGrid(vehicle, held, &cell, &turn, &position, &rotation);
            SelectEffect* const effect = slot.tutorialEffect;
            effect->shownVehicle = held;
            effect->shownPosition = position;
            effect->shownRotation = rotation;
            effect->shownFits = 1;
            (Player_SlotFromController(player) ? effect->isShownSecond : effect->isShown) = 1;
        }
    }
    if (!slot.tutorialBlockWasPlaced)
        return false;
    if (slot.tutorialEffect)
    {
        slot.tutorialEffect->isFinished = 1;
        slot.tutorialEffect = nullptr;
    }
    return true;
}

// 0x824F1740. Waits in the exit mode until the player leaves it from the step's page.
bool Garage_StepTutorialMenuPage(PitStopGarage* garage, Profile* player)
{
    constexpr int32_t kPages[] = {3, 1, 4, 0, 2};
    GaragePlayerSlot& slot = Slot(garage, player);
    if (slot.tutorialStepStarts)
    {
        const auto page = static_cast<uint32_t>(slot.tutorialStep[2]);
        if (page < 5)
            slot.tutorialPage = kPages[page];
        Garage_SetMode(garage, player, kExitMode, 0);
    }
    if (slot.lastExitPage != static_cast<uint32_t>(slot.tutorialPage))
        return false;
    slot.tutorialPage = kNoPage;
    return true;
}

// 0x824F1810
bool Garage_OnTutorialQuitConfirm(PitStopGarage* garage, Profile* player)
{
    Garage_EndTutorial(garage, player, 1);
    return true;
}
