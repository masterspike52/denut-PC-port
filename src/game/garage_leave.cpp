#include <limits>
#include <vector>

#include "core/array.h"
#include "core/inline_array.h"
#include "core/io/io_command.h"
#include "core/memory.h"
#include "core/string_util.h"
#include "game/app.h"
#include "game/blueprint_save.h"
#include "game/camera.h"
#include "game/challenge_start.h"
#include "game/challenges.h"
#include "game/entity.h"
#include "game/entity_math.h"
#include "game/entity_states.h"
#include "game/game_callback3.h"
#include "game/game_hooks.h"
#include "game/garage_update.h"
#include "game/ingame_view.h"
#include "game/level_elements.h"
#include "game/level_load.h"
#include "game/loading_screen.h"
#include "game/localization.h"
#include "game/mp_objectives.h"
#include "game/mp_prompts.h"
#include "game/multiplayer.h"
#include "game/named_assets.h"
#include "game/profiles.h"
#include "game/session.h"
#include "game/system_ui.h"
#include "game/transitions.h"
#include "game/ui.h"
#include "game/vehicle_block_grid.h"
#include "game/vehicle_block_math.h"
#include "game/vehicle_editor.h"
#include "game/vehicle_placement.h"
#include "game/vehicle_spawn.h"
#include "game/worlds.h"
#include "libraries/xui.h"

namespace
{
constexpr AssetId kNone = 0;            // dword_82108278
constexpr int32_t kSharedPad = 255;     // a guest's sponsor who is the session's first player
constexpr uint32_t kDrivingFlag = 0x10; // of an avatar's 0x118 flags' byte 0x0C, set while it's in the garage

ChallengesSlot& Slot(Challenges* garage, Profile* player)
{
    return garage->slots[Player_SlotFromController(player)];
}

App_50* Owner()
{
    return g_app->layoutStack;
}

uint32_t BlockCount(Entity* vehicle)
{
    VehicleBlockGrid& grid = vehicle->blockGrid;
    if (grid.sizesAreStale)
        VehicleBlockGrid_UpdateBounds(&grid);
    return grid.blockCount;
}

bool ReturnOne(void*, Profile*) // 0x826B9BD0's part as a message box's callback
{
    return true;
}

// The sponsor's profile, or the session's first player.
Profile* ProfileAt(int32_t pad)
{
    return pad == kSharedPad ? g_session.players[0] : Profile_FindLocal(pad);
}

void CloseScene(uint32_t* id)
{
    if (*id == kNoScene)
        return;
    const uint32_t scene = *id;
    App_CloseScene(g_app, &scene, 1);
    *id = kNoScene;
}

void HideMenus(Profile* player)
{
    IngameView_CloseLoadVehicle(player);
    IngameView_HideButtonMenu(player, -1, 0);
}

void StopCues(Challenges* garage)
{
    WorldMusic* const block = garage->world->music;
    if (garage->openCue)
        Common_util_823A0040(block, block->musicStack, &block->musicDepth);
    if (garage->secondOpenCue && block->backgroundDepth > 0)
        Common_util_823A0040(block, block->backgroundStack, &block->backgroundDepth);
}

void ReleaseTransition(Challenges* garage)
{
    if (--g_transitionHolds == 0)
        Transitions_RestoreAfterHold();
    garage->holdsTransition = 0;
}

// Saves the bench vehicle as the slot's own blueprint, which the player's avatar is then known by.
void SaveBenchVehicle(Challenges* garage, Profile* player, ChallengesSlot& slot)
{
    if (slot.benchVehicle->missingBlocksFrames == -1)
        slot.benchVehicle->missingBlocksFrames = 2;
    char16_t text[2048];
    GameText_GetVehicle("custom", text, 2048);
    const uint32_t index = Player_SlotFromController(player);
    if (index < 2)
    {
        Vehicle_SaveToStorage(slot.benchVehicle, &garage->fallbackBlueprints[index], text, player, 1, nullptr, nullptr);
        slot.blueprintId = garage->fallbackBlueprints[index];
    }
    LevelElement4_util(slot.entity, &slot.blueprintId, &slot.blueprintId);
}

// Makes the bench vehicle anew where its seat faces ahead, else counts the editor out of it.
void FinishBenchVehicle(Challenges* garage, ChallengesSlot& slot)
{
    if (Entity* const made = entityMindPlayer_util_8254BED8(garage->world, slot.benchVehicle))
        slot.benchVehicle = made;
    else
        Vehicle_util_825E7E90(slot.benchVehicle, 0);
}

// Puts the player's avatar back where it was, in the bench vehicle if there is one.
void PlaceAvatar(ChallengesSlot& slot)
{
    if (slot.entity)
        Common_util_821D23E0(slot.entity, &slot.entityPosition, slot.entityAngles, 0, 0);
    if (slot.benchVehicle)
        banjoactorNetObjVDTStateDriveVehicle_util_825F6540(slot.benchVehicle, slot.entity, 2, nullptr, 1);
}

void ClearDrivingFlag(const ChallengesSlot& slot)
{
    if (slot.entity)
        slot.entity->body->flags->flags96 &= static_cast<uint8_t>(~kDrivingFlag);
}

// Shows what the garage hid, lights the world as it was and gives the other viewport its cameras back.
void RestoreWorld(Challenges* garage, Profile* player)
{
    constexpr uint32_t kAllGroups = 0xFFFF;
    constexpr int32_t kOtherMenus = 4094;
    GameWorld* const world = garage->world;
    const uint32_t index = Player_SlotFromController(player);
    Entity* const* const end = InlineArray_End<Entity*>(garage->hiddenEntities);
    for (Entity* const* it = InlineArray_Begin<Entity*>(garage->hiddenEntities); it < end; ++it)
        Group8221A350_8229D500(*it, world, index);
    garage->hiddenEntities.count = 0;
    garage->hiddenEntities.end = garage->hiddenEntities.data;
    EntityAvatarPitStop_util(garage->pitStop, index, 1);
    if (auto* const avatar = static_cast<Entity*>(world->background))
        avatar->isGarageOpen = 0;
    world->water->skipsDrawing[index] = 0;
    world->objectHolder->hidesAmbientEffects = 0;
    Group8221EEB8_824F00B0(garage, 0);
    world->drawsShadowTiles = 1;
    Common_util_82383B88(&world->holds, kAllGroups, 1);
    EntityAvatarPitStop_util_824ED9B0(garage, player);
    for (uint32_t i = 0; i < 2; ++i)
    {
        if (i == Player_SlotFromController(player))
            continue;
        Profile* const other = Session_GetLocalPlayerInSlot(i, true);
        InlineArray& cameras = garage->removedCameras[i];
        if (other == garage->removedCameraPlayers[i])
        {
            Camera* const* const first = InlineArray_Begin<Camera*>(cameras);
            for (Camera* const* it = InlineArray_End<Camera*>(cameras); it > first;)
                CameraSystem_AddCamera(i, *--it, 0);
        }
        cameras.end = cameras.data;
        cameras.count = 0;
        garage->removedCameraPlayers[i] = nullptr;
        if (!other || other->isAI)
            continue;
        const auto pad = static_cast<uint32_t>(other->padIndex);
        Entity* const avatar = pad < 4 ? world->players[pad].entity : nullptr;
        if (avatar)
        {
            IngameView_HideButtonMenu(other, kOtherMenus, 1);
            entityStateDriveVehicle_util_82552D70(avatar);
        }
    }
    ReleaseTransition(garage);
}
} // namespace

// 0x824ED348
bool EntityAvatarPitStop_PromptLeaveDiscardVehicleNoSeat(Challenges* garage, Profile* player)
{
    constexpr int32_t kSeatPart = 2;
    WorldLevel* const level = garage->world->level;
    const ChallengesSlot& slot = Slot(garage, player);
    level->previousHint.dialogId = 0;
    level->hint.dialogId = 0;
    Common_util_823F0CC0(level->dialogQueue, player);
    if (!g_isOnline || !slot.benchVehicle || !BlockCount(slot.benchVehicle))
        return EntityAvatarPitStop_PromptLeaveDiscoMultiplayer(garage, player);
    const Entity_1220* part = slot.benchVehicle->parts;
    while (part < slot.benchVehicle->partsEnd && part->kind != kSeatPart)
        ++part;
    if (part < slot.benchVehicle->partsEnd && part->block)
        return EntityAvatarPitStop_PromptLeaveDiscoMultiplayer(garage, player);
    char16_t text[256] = {};
    LocTextReader_Get(&garage->locText, "leave_discardvehicle_noseat_multiplayer", text, 256, 1);
    IngameView_ShowMsgBoxTwoButtons(player, text, "confirm",
                                    GarageCallback<EntityAvatarPitStop_OnLeaveDiscardVehicleConfirm>, garage, "cancel",
                                    nullptr, nullptr);
    return true;
}

// 0x824EE388. The vehicle built goes with g_unknownWorldState to the level the player came from.
void UsesStr_custom(Challenges* garage, Profile* player)
{
    ChallengesSlot& slot = Slot(garage, player);
    HideMenus(player);
    if (!slot.benchVehicle || slot.benchVehicle->blocks == slot.benchVehicle->blocksEnd)
    {
        g_unknownWorldState.builtBlueprint = 0;
        g_unknownWorldState.hasBuiltVehicle = 0;
    }
    else
    {
        char16_t text[2048];
        GameText_GetVehicle("custom", text, 2048);
        const uint32_t index = Player_SlotFromController(player);
        if (index < 2)
        {
            g_unknownWorldState.builtBlueprint = static_cast<int32_t>(garage->fallbackBlueprints[index]);
            g_unknownWorldState.hasBuiltVehicle = 1;
            Vehicle_SaveToStorage(slot.benchVehicle, &garage->fallbackBlueprints[index], text, player, 1, nullptr, nullptr);
        }
    }
    StopCues(garage);
    slot.isLeaving = 0;
    EntityAvatarPitStop_util_824ED9B0(garage, player);
    GameWorld* const world = garage->world;
    if (g_unknownWorldState.levelKind == 1)
        Class82158240_util_82548080(world);
    else if (!g_demoFlag[0] && Movie_SameAsset(&g_mainMenuSceneId, &g_unknownWorldState))
        Common_util_82547E40();
    else if (!Movie_SameAsset(&g_dlcTestTrackLevelId, world))
        Level_Unload(reinterpret_cast<uintptr_t>(world), 0);
    else if (--g_transitionHolds == 0)
        Transitions_RestoreAfterHold();
}

// 0x824EE710
void UsesStr_mpfrontend_showmenu(Challenges* garage, Profile* player)
{
    ChallengesSlot& slot = Slot(garage, player);
    float raise = 0.0f;
    HideMenus(player);
    if (g_isOnline)
    {
        for (uint32_t i = 0; i < 2; ++i)
        {
            if (Profile* const local = Session_GetLocalPlayerInSlot(i, false))
                Class82150178_util_8255B868(local, "mpfrontend_showmenu");
        }
    }
    else
    {
        Class82150178_util_8255B868(player, "return_to_garage");
    }
    if (slot.benchVehicle)
    {
        SaveBenchVehicle(garage, player, slot);
        if ((g_isOnline && slot.blockGroupCount > 1) || garage->leavesVehicleBehind)
            Class8215BD30_util_824EAE58(garage, player, 1);
    }
    if (slot.benchVehicle)
    {
        FinishBenchVehicle(garage, slot);
        Vec4 position{};
        float angles[3] = {};
        if (g_isOnline)
        {
            UIManager_Get();
            UsesStr_mpfrontend_showmenu_helper(&position, slot.entityPosition);
        }
        else
        {
            UsesStr_mpfrontend_showmenu_helper_824EFEC8(slot.benchVehicle, garage->world, &position, angles);
        }
        position.y += Vehicle_util_8254B478(slot.benchVehicle, nullptr);
        raise = static_cast<float>(VehicleBlockGrid_GetSize(&slot.benchVehicle->blockGrid, 1)) * 0.5f;
        Common_util_821D23E0(slot.benchVehicle, &position, angles, 0, 0);
    }
    StopCues(garage);
    if (slot.otherVehicles)
        Class8215BD30_util_824EAF38(garage, player);
    slot.entityPosition.y += raise;
    PlaceAvatar(slot);
    slot.benchVehicle = nullptr;
    ClearDrivingFlag(slot);
    slot.isLeavingToMultiplayer = 0;
    RestoreWorld(garage, player);
}

// 0x824EEC60
void UsesStr_custom_824EEC60(Challenges* garage, Profile* player)
{
    ChallengesSlot& slot = Slot(garage, player);
    HideMenus(player);
    GameWorld* const world = garage->world;
    Common_util_825424C8(world, world->level->gameId ? nullptr : slot.benchVehicle, player);
    if (slot.benchVehicle)
        SaveBenchVehicle(garage, player, slot);
    if (slot.benchVehicle)
    {
        FinishBenchVehicle(garage, slot);
        slot.entityPosition.y += Vehicle_util_8254B478(slot.benchVehicle, nullptr);
    }
    StopCues(garage);
    if (slot.otherVehicles)
        Class8215BD30_util_824EAF38(garage, player);
    PlaceAvatar(slot);
    ClearDrivingFlag(slot);
    slot.isLeavingToTestTrack = 0;
    slot.placesBenchVehicle = 1;
    RestoreWorld(garage, player);
}

// 0x824EF098
bool EntityAvatarPitStop_OnLeaveDiscardVehicleConfirm(Challenges* garage, Profile* player)
{
    garage->leavesVehicleBehind = 1;
    EntityAvatarPitStop_PromptLeaveDiscoMultiplayer(garage, player);
    return true;
}

// 0x824EF0C8
bool EntityAvatarPitStop_PromptLeaveDiscoMultiplayer(Challenges* garage, Profile* player)
{
    const ChallengesSlot& slot = Slot(garage, player);
    if (g_isOnline && slot.benchVehicle && slot.blockGroupCount > 1 && !garage->leavesVehicleBehind)
    {
        char16_t text[256];
        LocTextReader_Get(&garage->locText, "leavediscomultiplayer", text, 256, 1);
        IngameView_ShowMsgBoxTwoButtons(player, text, "confirm",
                                        GarageCallback<EntityAvatarPitStop_PromptLeaveNoVehicle>, garage, "cancel",
                                        nullptr, nullptr);
    }
    else
    {
        EntityAvatarPitStop_PromptLeaveNoVehicle(garage, player);
    }
    return true;
}

// 0x824EF1A0
bool EntityAvatarPitStop_PromptLeaveNoVehicle(Challenges* garage, Profile* player)
{
    const ChallengesSlot& slot = Slot(garage, player);
    if (slot.benchVehicle && !garage->leavesVehicleBehind)
    {
        if (!BlockCount(slot.benchVehicle))
        {
            char16_t text[256];
            LocTextReader_Get(&garage->locText, "leavenovehicle", text, 256, 1);
            IngameView_ShowMsgBoxTwoButtons(player, text, "confirm", GarageCallback<EntityAvatarPitStop_ExitGarage>,
                                            garage, "cancel", ReturnOne, garage);
            return false;
        }
        if (slot.hasUnsavedChanges)
        {
            EntityAvatarPitStop_PromptLeaveNoSave(garage, player);
            return false;
        }
    }
    EntityAvatarPitStop_ExitGarage(garage, player);
    return true;
}

// 0x824EF290
bool UsesStr_blueprintsdisplay_newconfirm_callback(Challenges* garage, Profile* player)
{
    garage->blocksClosing = 0;
    Slot(garage, player).isSaving = 0;
    return EntityAvatarPitStop_ExitGarage(garage, player);
}

// 0x824EF470. Lets the player pick the blueprint to save the bench vehicle over.
bool UsesStr_leavenosave_callback(Challenges* garage, Profile* player)
{
    ChallengesSlot& slot = Slot(garage, player);
    slot.leaveSaveBlueprintId = 0;
    // The size the vehicle's blueprint takes: 36 bytes a block after its header.
    IngameView_ShowLoadVehicle(player, UsesStr_leavenosave_callback_824EF4E8, garage, 1, &slot.blueprintId,
                               36 * slot.benchVehicle->blockCount + 124);
    return true;
}

// 0x824EF4E8
int32_t UsesStr_leavenosave_callback_824EF4E8(void* data, const uint32_t* blueprint, uint32_t, int32_t)
{
    auto* const garage = static_cast<Challenges*>(data);
    Profile* const player = Session_GetLocalPlayerInSlot(garage->enteringPlayerSlot, false);
    ChallengesSlot& slot = Slot(garage, player);
    if (Movie_SameAsset(blueprint, &kNone))
    {
        EntityAvatarPitStop_PromptLeaveNoSave(garage, player);
        return 1;
    }
    slot.leaveSaveBlueprintId = *blueprint;
    char16_t name[2048];
    if (!VehicleBlueprint_GetNameOrCreateNew(blueprint, name, 2048, player) && slot.benchVehicle &&
        WString_Length(slot.benchVehicle->displayName) > 0)
        WString_CopyN(name, 2048, slot.benchVehicle->displayName, 2047);
    GaragePartsDisplay_util_82633D78(slot.editor, 26, nullptr);
    char16_t title[256];
    char16_t description[256];
    LocTextReader_Get(&garage->locText, "blueprintsdisplay_savetitle", title, 256, 0);
    LocTextReader_Get(&garage->locText, "blueprintsdisplay_savename", description, 256, 0);
    SystemUI_ShowKeyboard(player, name, title, description, slot.typedName, 64,
                          UsesStr_leavenosave_callback_824EF648, garage);
    return 1;
}

namespace
{
// Who the sponsor's answer is for: 8 bytes on the Xbox.
struct SponsorAnswer
{
    Challenges* garage; // 0x00, the garage
    int32_t guestPad;   // 0x04, the guest's pad
};
} // namespace

// 0x824EF648. Asks before it saves over a blueprint; a guest's sponsor is the one to answer.
void UsesStr_leavenosave_callback_824EF648(bool accepted, void* data)
{
    constexpr int32_t kTextLength = 2048;
    auto* const garage = static_cast<Challenges*>(data);
    Profile* const player = Session_GetLocalPlayerInSlot(garage->enteringPlayerSlot, false);
    if (!accepted)
    {
        EntityAvatarPitStop_PromptLeaveNoSave(garage, player);
        return;
    }
    if (!Storage_ContainsAsset(&Slot(garage, player).leaveSaveBlueprintId, player, false, false))
    {
        Group8221A350_824EF8D8(garage, player);
        return;
    }
    const char* confirm = nullptr;
    const char* cancel = nullptr;
    char16_t text[kTextLength];
    char16_t guestText[kTextLength];
    UsesStr_garage_loctext_82559FF8(1, text, &confirm, &cancel, guestText, kTextLength, player);
    if (!player->isGuest)
    {
        IngameView_ShowMsgBoxTwoButtons(player, text, confirm, GarageCallback<Group8221A350_824EF8D8>, garage, cancel,
                                        GarageCallback<UsesStr_leavenosave_callback_824EFA70>, garage);
        return;
    }
    char16_t wait[kTextLength] = {};
    GameText_GetFrontEnd("storage_waitforsponsor", wait, kTextLength, 1);
    void* const world = g_currentWorldSlot ? g_currentWorldSlot->world : nullptr;
    garage->sponsorScene = Common_util_8255AE48(player, world, wait);
    ++UIScene_FromObject(App_FindScene(g_app, garage->sponsorScene))->hideCount;
    auto* const answer = static_cast<SponsorAnswer*>(Mem_Alloc(sizeof(SponsorAnswer)));
    answer->garage = garage;
    answer->guestPad = player->padIndex;
    MessageBox_ShowYesNo(ProfileAt(player->sponsorPad), world, guestText, confirm, UsesStr_leavenosave_callback_824EF858,
                         answer, cancel, UsesStr_leavenosave_callback_824EF9E0, answer,
                         UsesStr_leavenosave_callback_824EF9E0, answer, 0);
}

// 0x824EF858
bool UsesStr_leavenosave_callback_824EF858(void* data, Profile*)
{
    auto* const answer = static_cast<SponsorAnswer*>(data);
    Challenges* const garage = answer->garage;
    Profile* const player = ProfileAt(answer->guestPad);
    Mem_Free(answer);
    return player ? Group8221A350_824EF8D8(garage, player) : true;
}

// 0x824EF8D8
bool Group8221A350_824EF8D8(Challenges* garage, Profile* player)
{
    ChallengesSlot& slot = Slot(garage, player);
    CloseScene(&garage->sponsorScene);
    garage->saveBackPointer = static_cast<Challenges**>(Mem_Alloc(sizeof(Challenges*)));
    if (Group8221A350_824EB430(garage, player, &slot.leaveSaveBlueprintId, slot.typedName, UsesStr_leavenosave_callback_824F0068,
                               garage->saveBackPointer))
    {
        char16_t text[2048] = {};
        GameText_GetIngame("savegameinprogress", text, 2048, 1);
        *garage->saveBackPointer = garage;
        garage->savingPlayer = player;
        garage->openScene = Common_util_8255AE48(player, nullptr, text);
    }
    else
    {
        Mem_Free(garage->saveBackPointer);
        garage->saveBackPointer = nullptr;
    }
    return true;
}

// 0x824EF9E0
bool UsesStr_leavenosave_callback_824EF9E0(void* data, Profile*)
{
    auto* const answer = static_cast<SponsorAnswer*>(data);
    if (Profile* const player = ProfileAt(answer->guestPad))
    {
        CloseScene(&answer->garage->sponsorScene);
        EntityAvatarPitStop_PromptLeaveNoSave(answer->garage, player);
    }
    Mem_Free(answer);
    return true;
}

// 0x824EFA70
bool UsesStr_leavenosave_callback_824EFA70(Challenges* garage, Profile* player)
{
    CloseScene(&garage->sponsorScene);
    EntityAvatarPitStop_PromptLeaveNoSave(garage, player);
    return false;
}

// 0x824EFEC8. The first such element, or the second to fourth by the vehicle's block counts.
void UsesStr_mpfrontend_showmenu_helper_824EFEC8(const Entity* vehicle, const GameWorld* world, Vec4* position,
                                                 float* angles)
{
    constexpr uint16_t kType = 1;
    int32_t skip = 0;
    if (vehicle->activeCounts[2])
        skip = 3;
    else if (!vehicle->wheelCount && vehicle->weightCounts[0])
        skip = 1;
    else if (vehicle->weightCounts[1])
        skip = 2;
    const LevelElementLists* const lists = world->elementLists;
    uint16_t id = LevelElements_FindIdByType(lists, kType, true, 0, false);
    for (; skip > 0; --skip)
        id = LevelElements_FindNextIdByType(lists, id, kType, true, 0);
    const LevelElement* const element = LevelElements_FindById(lists, id);
    angles[0] = element->anglesAndScale[0];
    angles[1] = element->anglesAndScale[1];
    angles[2] = element->anglesAndScale[2];
    *position = Vec4{element->position[0], element->position[1], element->position[2], 0.0f};
}

// 0x824EFFC0. A player whose storage is skipped can't save, so they are only asked whether to leave.
void EntityAvatarPitStop_PromptLeaveNoSave(Challenges* garage, Profile* player)
{
    char16_t text[256];
    LocTextReader_Get(&garage->locText, "leavenosave", text, 256, 1);
    if (player->isSignedOut)
        IngameView_ShowMsgBoxTwoButtons(player, text, "confirm", GarageCallback<EntityAvatarPitStop_ExitGarage>, garage,
                                        "cancel", ReturnOne, garage);
    else
        EntityAvatarPitStop_ShowLeaveNoSavePrompt(player, text, garage, garage, garage);
}

// 0x824F0068. The block holds the garage, or null once that's gone.
void UsesStr_leavenosave_callback_824F0068(IoResult* result, void* block)
{
    if (Challenges* const garage = *static_cast<Challenges**>(block))
    {
        garage->leaveSaveWorked = result->status == 0;
        garage->saveBackPointer = nullptr;
        garage->leaveSaveIsDone = 1;
    }
    Mem_Free(block);
}

// 0x824CFD88
bool UsesStr_mpfrontend_showmenu_helper(Vec4* out, const Vec4& position)
{
    std::vector<Vec4> points;
    MultiplayerPrompts_util_824CFBC8(&points);
    float nearest = std::numeric_limits<float>::max();
    bool found = false;
    for (const Vec4& point : points)
    {
        const Vec4 away = BlockMath::Sub(position, point);
        const float distance = BlockMath::Dot3(away, away);
        if (found && distance >= nearest)
            continue;
        *out = point;
        nearest = distance;
        found = true;
    }
    return found;
}

// 0x8255ABD8
void EntityAvatarPitStop_ShowLeaveNoSavePrompt(Profile* player, const char16_t* text, void* exitData, void* cancelData,
                                               void* saveData)
{
    constexpr int32_t kMenus = 8;
    if (!IngameView_GetMsgBoxScene(Owner(), player))
        IngameView_ShowMsgBox(Owner(), player);
    IngameView_HideFullButtonMenu2(player, 1);
    IngameView_ShowFullButtonMenu2(player, kMenus);
    FullButtonMenu2_ClearAllTexts(player);
    Class8215BD30_util_82553288(player, "confirm");
    Class8215BD30_util_825532F8(player, "cancel");
    if (auto* const menu = static_cast<FullButtonMenu*>(IngameView_GetFullButtonMenu2Scene(Owner(), player)))
    {
        FullButtonMenu_SetLabel(menu, "save", &menu->buttons[2], &menu->labels[6], &menu->labelHidden[2]);
        FullButtonMenu_SetLabel(menu, "save", &menu->buttons[2], &menu->labels[10], &menu->labelHidden[2]);
    }
    if (auto* const box = static_cast<MessageBoxScene*>(IngameView_GetMsgBoxScene(Owner(), player)))
    {
        Common_util_82A25780(box->titleText, text);
        MessageBox_util_825CA040(box, GarageCallback<EntityAvatarPitStop_ExitGarage>, exitData, ReturnOne, cancelData,
                                 GarageCallback<UsesStr_leavenosave_callback>, saveData, nullptr, nullptr);
        box->textSourceData = nullptr;
        box->textSource = nullptr;
    }
}
