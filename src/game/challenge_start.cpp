#include "game/challenge_start.h"

#include <cstring>
#include <initializer_list>
#include <memory>
#include <string>

#include "core/array.h"
#include "core/asset_id.h"
#include "core/inline_array.h"
#include "core/io/file_requests.h"
#include "core/io/file_streamer.h"
#include "core/recursive_lock.h"
#include "core/string_util.h"
#include "game/achievements.h"
#include "game/anim_events.h"
#include "game/app.h"
#include "game/blueprint_preview.h"
#include "game/blueprint_save.h"
#include "game/camera.h"
#include "game/challenges.h"
#include "game/content_albums.h"
#include "game/entity.h"
#include "game/entity_states.h"
#include "game/frontend.h"
#include "game/garage_block_sets.h"
#include "game/ingame_view.h"
#include "game/level_load.h"
#include "game/live_challenges.h"
#include "game/loading_screen.h"
#include "game/localization.h"
#include "game/mp_level_game.h"
#include "game/multiplayer.h"
#include "game/named_assets.h"
#include "game/profiles.h"
#include "game/replay_controls.h"
#include "game/session.h"
#include "game/transitions.h"
#include "game/ui.h"
#include "game/vehicle_spawn.h"
#include "game/world_challenges.h"
#include "game/worlds.h"
#include "libraries/xui.h"

// 0x82CF1FA8, its static initializer
E3DemoChallenge g_e3Challenges[4] = { // 0x82E29220
    {AssetId_FromName("aid_challenge_banjox_banjoland_e3_refsanaardvark", 0), 1},
    {AssetId_FromName("aid_challenge_banjox_banjoland_act2_game1", 0), 1},
    {AssetId_FromName("aid_challenge_banjox_banjoland_e3_icetoseeyou", 0), 0},
    {AssetId_FromName("aid_challenge_banjox_banjoland_act1_game2", 0), 0},
};

// 0x82CF20E8, its static initializer
AssetId g_e3TestVehicles[9] = { // 0x82E29254
    AssetId_FromName("aid_vehicle_banjox_test_shelley_e3_cage", 0),
    AssetId_FromName("aid_vehicle_banjox_test_shelley_e3_boot", 0),
    AssetId_FromName("aid_vehicle_banjox_test_shelley_e3_sticky", 0),
    AssetId_FromName("aid_vehicle_banjox_userslot_1", 0),
    AssetId_FromName("aid_vehicle_banjox_userslot_2", 0),
    AssetId_FromName("aid_vehicle_banjox_userslot_3", 0),
    AssetId_FromName("aid_vehicle_banjox_userslot_4", 0),
    AssetId_FromName("aid_vehicle_banjox_userslot_5", 0),
    AssetId_FromName("aid_vehicle_banjox_userslot_6", 0),
};

// 0x82CF21D0, its static initializer
AssetId g_e3BanjolandVehicles[9] = { // 0x82E29278
    AssetId_FromName("aid_vehicle_banjox_banjoland_duolifter", 0),
    AssetId_FromName("aid_vehicle_banjox_banjoland_icebox", 0),
    AssetId_FromName("aid_vehicle_banjox_banjoland_hovercraft", 0),
    AssetId_FromName("aid_vehicle_banjox_userslot_1", 0),
    AssetId_FromName("aid_vehicle_banjox_userslot_2", 0),
    AssetId_FromName("aid_vehicle_banjox_userslot_3", 0),
    AssetId_FromName("aid_vehicle_banjox_userslot_4", 0),
    AssetId_FromName("aid_vehicle_banjox_userslot_5", 0),
    AssetId_FromName("aid_vehicle_banjox_userslot_6", 0),
};

uint32_t g_e3UsesTestVehicles;                  // 0x82E1A908
RecursiveLock g_challengeStartLock;             // 0x82E105D4
ChallengeStartDisplay* g_challengeStartDisplay; // 0x82E1A8FC

namespace
{
constexpr AssetId kNone = 0; // dword_82108278
constexpr int32_t kAllButtonMenus = 4094;
constexpr int32_t kStepObjectives = 0;
constexpr int32_t kStepIntro = 1;
constexpr int32_t kStepChooseVehicle = 2;
constexpr int32_t kStepCreateVehicle = 3;
constexpr int32_t kStepStart = 4;
constexpr float kTimerExpired = 0.4f;
constexpr uint32_t kDefaultTimerSeconds = 5;
constexpr AssetId kLastSlotBlueprint = 1000; // ids up to it are the player's own blueprint slots

// The player's game flag; the Xbox doesn't check the player.
bool HasFlag(const Profile* player, int32_t flag)
{
    const auto bit = static_cast<uint32_t>(flag);
    return (player->flags->data[bit >> 3] & (1u << (bit & 7))) != 0;
}

Profile* ScenePlayer(const UIScene* scene)
{
    return scene->userIndex == kSharedSceneSlot ? g_session.players[0] : Profile_FindLocal(scene->userIndex);
}

// The player's avatar, or null when the player isn't a local one.
Entity* PlayerAvatar(const Profile* player)
{
    if (!player || player->isAI || static_cast<uint32_t>(player->padIndex) >= 4)
        return nullptr;
    return g_uiWorld->players[player->padIndex].entity;
}

// The first type 1 record, or null at a type 0 record that ends the list.
const ChallengeGameRecord* FindChallengeRecord(const ChallengeGameRecord* record)
{
    for (; record; record = reinterpret_cast<const ChallengeGameRecord*>(
                       reinterpret_cast<const uint8_t*>(record) + record->size))
    {
        if (!record->type)
            break;
        if (record->type == 1)
            return record;
    }
    return nullptr;
}

// A new preview of the display's vehicle, drawn into its dynamic texture.
BlueprintPreview* MakePreview(ChallengeStartDisplay* display)
{
    BlueprintPreview* const preview = new BlueprintPreview(g_uiWorld, &display->vehicle, ScenePlayer(display));
    if (preview)
        preview->challengeStartDisplay = display;
    return preview;
}

void RetirePreview(BlueprintPreview* preview)
{
    preview->isRetired = 1;
    preview->challengeStartDisplay = nullptr;
    preview->loadVehicleDisplay = nullptr;
}

constexpr int32_t kNoDialog = -1;
constexpr int32_t kDialogOver = -3; // a dialog's lineIndex once its last line has played
constexpr uint32_t kKeySize = 64;
constexpr uint32_t kTextSize = 2048;
constexpr const char* kSection = "challengestart"; // off_82D8BFD0[0]

// The Xbox prints "<section>_<text>" into 64 bytes with "%s_%ls"; the texts are ASCII, narrowed one by one here.
void LookUpText(const char16_t* text, char16_t* out)
{
    std::string key = std::string(kSection) + "_";
    for (const char16_t* c = text; *c; ++c)
        key += static_cast<char>(*c);
    if (key.size() > kKeySize - 1)
        key.resize(kKeySize - 1);
    out[0] = 0;
    GameText_GetIngame(key.c_str(), out, kTextSize, 1);
}

void LocalizeText(void* element, char16_t* text)
{
    LookUpText(XuiTextElement_GetText(element), text);
    XuiTextElement_SetText(element, text);
}

void LocalizeControl(void* control, char16_t* text)
{
    LookUpText(XuiSend_XM_CONTROL_GET_TEXT(control), text);
    XuiControlSetText_Inline(control, text);
}

// Whether the first player may look at replays: offline in a session, neither a guest nor isSignedOut's.
bool CanUseReplays()
{
    const Profile* const first = g_session.players[0];
    return g_session.hasFirstPlayer && !g_isOnline && !first->isGuest && !first->isSignedOut;
}

int32_t AlbumCount()
{
    return static_cast<int32_t>(Array_Count(ReplayAlbum_Get()->SaveSlotAlbum::usedSlots));
}

// The dialog is gone from the queue or has played its last line.
bool DialogOver(int32_t id)
{
    const Dialog* const dialog = Dialog_FindById(g_uiWorld->level->dialogQueue, id);
    return !dialog || dialog->lineIndex == kDialogOver;
}
} // namespace

// 0x825AC0D0
int32_t ChallengeStartDisplay_c_CreateInstance(void* object, void** instance)
{
    constexpr int32_t kEOutOfMemory = static_cast<int32_t>(0x8007000Eu);
    *instance = nullptr;
    auto* const display = new ChallengeStartDisplay();
    if (!display)
        return kEOutOfMemory;
    display->object = object;
    *instance = display;
    return 0;
}

// 0x825AC150. Online, as a guest or without a session it never asks the album; the Xbox doesn't check the type 1
// record was found.
ChallengeStartDisplay::ChallengeStartDisplay() : UIScene(57)
{
    {
        ScopedRecursiveLock lock(&g_challengeStartLock);
        g_challengeStartDisplay = this;
    }
    const WorldLevel* const level = g_uiWorld->level;
    gameAsset = level->gameId;
    higherIsBetter = level->gameRecords ? FindChallengeRecord(level->gameRecords)->rankMode : 0;
    if (!CanUseReplays())
        return;
    ReplayAlbum_FindSaved(ReplayAlbum_Get());
    if (albumEntry < AlbumCount())
        ReplayAlbum_Get()->LoadEntryAsync(static_cast<uint32_t>(albumEntry), ChallengeStartDisplay_c_OnReplayInfoLoaded, this);
}

// 0x825AC328 is ChallengeStartDisplay's deleting dtor: the body below, then Mem_Free.
// 0x825AC378
ChallengeStartDisplay::~ChallengeStartDisplay()
{
    {
        ScopedRecursiveLock lock(&g_challengeStartLock);
        g_challengeStartDisplay = nullptr;
    }
    if (g_uiWorld)
    {
        DialogManager* const queue = g_uiWorld->level->dialogQueue;
        for (int32_t* dialog : {&objectivesDialog, &vehicleDialog, &startDialog, &instructionDialog})
        {
            if (*dialog != kNoDialog)
            {
                Dialog_StopCurrent(queue, *dialog);
                *dialog = kNoDialog;
            }
        }
    }
    if (awaitsTransition && !sawLoading)
    {
        if (g_transitionHolds-- == 1)
            Transitions_RestoreAfterHold();
        awaitsTransition = 0;
    }
    if (records)
        Asset_Release(const_cast<ChallengeGameRecord*>(records));
}

// 0x825AC490. The back button is disabled and the icon background hidden online.
int32_t ChallengeStartDisplay::OnInit(const void*)
{
    XuiElementGetChildById(object, u"WorldTitleText", &worldTitleText);
    XuiElementGetChildById(object, u"GameTitleText", &gameTitleText);
    XuiElementGetChildById(object, u"StyleTitleText", &styleTitleText);
    XuiElementGetChildById(object, u"SelectedVehicleTitleText", &selectedVehicleTitleText);
    XuiElementGetChildById(object, u"VehicleNameText", &vehicleNameText);
    XuiElementGetChildById(object, u"vehiclePreview", &previewTexture);
    XuiElementGetChildById(object, u"btnGameObjectives", &objectivesButton);
    XuiElementGetChildById(object, u"btnChooseVehicle", &chooseVehicleButton);
    XuiElementGetChildById(object, u"btnCreateVehicle", &createVehicleButton);
    XuiElementGetChildById(object, u"btnStartChallenge", &startChallengeButton);
    XuiElementGetChildById(object, u"backButton", &backButton);
    XuiElementGetChildById(object, u"replayButton", &replayButton);
    XuiElementGetChildById(object, u"BestTimeTitleText", &bestTimeTitleText);
    XuiElementGetChildById(object, u"BestTimeText", &bestTimeText);
    XuiElementGetChildById(object, u"NotesIcon", &notesIcon);
    XuiElementGetChildById(object, u"JiggyIcon", &jiggyIcon);
    XuiElementGetChildById(object, u"TTIcon", &trophyIcon);
    XuiElementGetChildById(object, u"RatingNotesIcon", &ratingNotesIcon);
    XuiElementGetChildById(object, u"RatingJiggyIcon", &ratingJiggyIcon);
    XuiElementGetChildById(object, u"RatingTTIcon", &ratingTrophyIcon);
    XuiElementGetChildById(object, u"ObjectivesSummaryText", &objectivesSummaryText);
    XuiElementGetChildById(object, u"iconBG", &iconBackground);
    XuiSend_XM_CONTROL_SET_ENABLE(backButton, !g_isOnline);
    XuiElementSetShow(iconBackground, !g_isOnline);
    ChallengeStartDisplay_c_LocalizeTexts(this);
    vehicle = 0;
    challenge = 0;
    preview = nullptr;
    inputDelay = 0.0f;
    records = nullptr;
    objectivesDialog = kNoDialog;
    vehicleDialog = kNoDialog;
    startDialog = kNoDialog;
    instructionDialog = kNoDialog;
    previewCoverCount = 0;
    awaitsTransition = 0;
    sawLoading = 0;
    goesToGarage = 0;
    timerShown = 0;
    usesSceneStacks = 1;
    skipsDisabledControls = 1;
    skipsHiddenControls = 1;
    ChallengeStartDisplay_c_SetStep(this, kStepObjectives);
    return 1;
}

// 0x825AC718. Retires the preview and clears the dynamic texture's drawing.
void ChallengeStartDisplay::OnDestroy()
{
    BlueprintPreview* const preview = this->preview;
    if (!preview)
        return;
    RetirePreview(preview);
    this->preview = nullptr;
    if (XuiClassDynamicTexture* const texture = XuiClass_DynamicTexture_c_FromHandle(previewTexture))
    {
        texture->draw = nullptr;
        texture->drawData = nullptr;
        XuiClassDynamicTexture_Clear(texture);
    }
}

// 0x825AC780. Runs the objectives' transition wait and the ends of its dialogs, then takes the album's answer and
// asks about the next entry; past the last, the best replay of the game is offered.
void ChallengeStartDisplay::Update(float frameTime)
{
    if (!records)
        return;
    inputDelay -= frameTime;
    GameWorld* const world = g_uiWorld;
    if (awaitsTransition)
    {
        if (Game_IsLoading() && !sawLoading)
        {
            if (!g_isOnline)
                World_RemoveLocalVehicles(world, nullptr, nullptr);
            LevelGame_InitialiseObjects(world->level);
            if (--g_transitionHolds == 0)
                Transitions_RestoreAfterHold();
            sawLoading = 1;
        }
        else if (Transitions_IsIdle())
        {
            // The Xbox doesn't check the type 1 record was found.
            const ChallengeGameRecord* const record = FindChallengeRecord(records);
            if (record->objectivesDialogId)
            {
                objectivesDialog = Dialog_QueueAsset(world->level->dialogQueue, &record->objectivesDialogId, nullptr, ScenePlayer(this), "",
                                              1, nullptr, 0, nullptr, 0, 0, 0, 0);
            }
            else
            {
                ChallengeStartDisplay_c_StartIntroUnlessSeen(this);
                if (previewCoverCount)
                    ChallengeStartDisplay_c_SetPreviewCovered(this, 0);
            }
            awaitsTransition = 0;
            sawLoading = 0;
        }
    }

    Profile* const first = g_session.players[0];
    if (objectivesDialog != kNoDialog && DialogOver(objectivesDialog))
    {
        if (previewCoverCount)
            ChallengeStartDisplay_c_SetPreviewCovered(this, 0);
        inputDelay = kTimerExpired;
        objectivesDialog = kNoDialog;
        if (const int32_t flag = WorldChallenges_FindSkipIntroFlag(records))
            Player_SetFlag(first, 0, static_cast<uint32_t>(flag), true);
        ChallengeStartDisplay_c_StartIntroUnlessSeen(this);
    }
    if (vehicleDialog != kNoDialog && DialogOver(vehicleDialog))
    {
        if (previewCoverCount)
            ChallengeStartDisplay_c_SetPreviewCovered(this, 0);
        inputDelay = kTimerExpired;
        vehicleDialog = kNoDialog;
        const int32_t flag = WorldChallenges_FindVehicleDialogFlag(records);
        if (!flag || !HasFlag(first, flag))
        {
            if (flag)
                Player_SetFlag(first, 0, static_cast<uint32_t>(flag), true);
            ChallengeStartDisplay_c_SetStep(this, kStepChooseVehicle);
        }
    }
    if (startDialog != kNoDialog && DialogOver(startDialog))
    {
        inputDelay = kTimerExpired;
        startDialog = kNoDialog;
        ChallengeStartDisplay_c_ShowObjectives(this, g_demoFlag[0]);
        if (previewCoverCount)
            ChallengeStartDisplay_c_SetPreviewCovered(this, 0);
    }

    if (!replayInfoLoaded.load(std::memory_order_acquire))
        return;
    replayInfoLoaded = 0;
    // An entry counts when it's the game's and its asset's top byte is under 0x58; ties go to the later entry.
    constexpr uint32_t kTopByte = 0xFF000000u;
    constexpr uint32_t kTopByteLimit = 0x58000000u;
    if (replayInfo.succeeded && albumEntry < AlbumCount() && (replayInfo.gameAsset & kTopByte) < kTopByteLimit &&
        Movie_SameAsset(&gameAsset, &replayInfo.gameAsset))
    {
        const int32_t value = replayInfo.gameResult;
        if (bestReplay == -1 || (higherIsBetter ? value >= bestReplayValue : value <= bestReplayValue))
        {
            bestReplay = albumEntry;
            bestReplayValue = value;
        }
    }
    ++albumEntry;
    if (!CanUseReplays())
        return;
    if (albumEntry < AlbumCount())
    {
        ReplayAlbum_Get()->LoadEntryAsync(static_cast<uint32_t>(albumEntry), ChallengeStartDisplay_c_OnReplayInfoLoaded, this);
        return;
    }
    albumSearched = 1;
    if (bestReplay >= 0 && bestReplay < AlbumCount() && !previewCoverCount && !isHidden)
    {
        IngameView_HideButtonMenu(first, kAllButtonMenus, 1);
        IngameView_ShowButtonMenu(first, 4);
        FullButtonMenu_SetAllLabels(ScenePlayer(this), "select", "quitchallenge", "", "replay", "", "", "", "", "",
                                    "");
    }
}

int32_t ChallengeStartDisplay::OnPressing(void* source, int32_t unk, uint8_t user)
{
    return ChallengeStartDisplay_c_OnPressing(this, source, unk, user);
}

void* ChallengeStartDisplay::OnNavigate(void* target, void* from)
{
    return ChallengeStartDisplay_c_FilterNavigation(this, target, from);
}

// 0x825AE540
void ChallengeStartDisplay_c_LocalizeTexts(ChallengeStartDisplay* display)
{
    auto text = std::make_unique<char16_t[]>(kTextSize);
    LocalizeText(display->selectedVehicleTitleText, text.get());
    LocalizeControl(display->objectivesButton, text.get());
    LocalizeControl(display->chooseVehicleButton, text.get());
    LocalizeControl(display->createVehicleButton, text.get());
    LocalizeControl(display->startChallengeButton, text.get());
    LocalizeText(display->bestTimeTitleText, text.get());
    LocalizeText(display->bestTimeText, text.get());
}

// 0x825AE760. The album may answer from another thread.
void ChallengeStartDisplay_c_OnReplayInfoLoaded(void* display, ReplayAlbumEntryInfo* info)
{
    ScopedRecursiveLock lock(&g_challengeStartLock);
    ChallengeStartDisplay* const current = g_challengeStartDisplay;
    if (display != current)
        return;
    std::memcpy(&current->replayInfo, info, sizeof(ReplayAlbumEntryInfo));
    current->replayInfoLoaded.store(1, std::memory_order_release);
}

// 0x825AD278. In the demo the vehicle comes from the E3 tables by the challenge, unless updatesAvatar asks for the
// avatar's. The Xbox doesn't check the dynamic texture before writing to it.
void ChallengeStartDisplay_c_SetSelectedVehicle(ChallengeStartDisplay* display, const AssetId* id, int32_t updatesAvatar,
                                                int32_t endsCover)
{
    char16_t name[2048] = {};
    if (g_demoFlag[0] && !updatesAvatar)
    {
        for (const E3DemoChallenge& entry : g_e3Challenges)
        {
            if (Movie_SameAsset(&entry.challenge, &display->challenge))
                display->vehicle = entry.usesTestVehicles ? g_e3TestVehicles[0] : g_e3BanjolandVehicles[0];
        }
        if (!display->vehicle)
        {
            if (Movie_SameAsset(id, &kNone))
                return;
            display->vehicle = *id;
        }
    }
    else
    {
        if (Movie_SameAsset(id, &kNone))
            return;
        display->vehicle = *id;
        if (updatesAvatar)
        {
            if (Entity* const avatar = PlayerAvatar(ScenePlayer(display)))
                Entity_SetVehicleBlueprints(avatar, nullptr, &display->vehicle);
            goto covered;
        }
    }
    if (endsCover && display->previewCoverCount)
        ChallengeStartDisplay_c_SetPreviewCovered(display, 0);
covered:
    if (!display->previewCoverCount)
    {
        if (BlueprintPreview* const old = display->preview)
        {
            old->challengeStartDisplay = nullptr;
            old->loadVehicleDisplay = nullptr;
            old->isRetired = 1;
            display->preview = nullptr;
        }
        display->preview = MakePreview(display);
        XuiClassDynamicTexture* const texture = XuiClass_DynamicTexture_c_FromHandle(display->previewTexture);
        texture->cullMode = 2;
        texture->draw = BlueprintPreview_DrawTexture;
        texture->drawData = display->preview;
    }
    VehicleBlueprint_GetNameOrCreateNew(&display->vehicle, name, 2048, ScenePlayer(display));
    XuiTextElement_SetText(display->vehicleNameText, name);
    if (display->step == kStepChooseVehicle || display->step == kStepCreateVehicle)
        ChallengeStartDisplay_c_SetStep(display, kStepStart);
}

// 0x825AD538. The Xbox doesn't check the type 1 record was found; online, past state 1 it passes a null key where
// the port passes an empty one.
void ChallengeStartDisplay_c_SetChallenge(ChallengeStartDisplay* display, const AssetId* id, bool opensWithDialog)
{
    constexpr int32_t kTextSize = 2048;
    constexpr int32_t kStartMenu = 64;
    display->challenge = *id;
    if (g_demoFlag[0])
    {
        for (const E3DemoChallenge& entry : g_e3Challenges)
        {
            if (Movie_SameAsset(&entry.challenge, id))
                g_e3UsesTestVehicles = entry.usesTestVehicles;
        }
    }
    display->records = static_cast<const ChallengeGameRecord*>(Asset_Get(id, 1));
    if (!display->records)
        return;
    char16_t text[kTextSize] = {};
    char key[256] = {};
    Profile* const player = ScenePlayer(display);
    Profile* const first = g_session.players[0];
    const ChallengeGameRecord* const record = FindChallengeRecord(display->records);
    String_Printf(key, sizeof(key), "%ssummary", record->nameKey);
    GameText_GetChallenge(key, text, kTextSize, 1);
    XuiTextElement_SetText(display->objectivesSummaryText, text);

    auto showBest = [display](int32_t show) {
        XuiElementSetShow(display->bestTimeText, show);
        XuiElementSetShow(display->bestTimeTitleText, show);
        XuiElementSetShow(display->notesIcon, show);
        XuiElementSetShow(display->jiggyIcon, show);
        XuiElementSetShow(display->trophyIcon, show);
    };
    auto has = [first](int32_t flag) { return flag && HasFlag(first, flag); };

    if (g_isOnline)
    {
        if (const CurrentLiveChallenge* const game = Multiplayer_Get())
        {
            XuiTextElement_SetText(display->worldTitleText, game->worldName.c_str());
            XuiTextElement_SetText(display->gameTitleText, game->gameName.c_str());
        }
        const uint32_t state = Multiplayer_GetVehicleType();
        const char* const type = state == 0 ? g_liveGameTypes.vehicleTypeZeroKey : state == 1 ? g_liveGameTypes.vehicleTypeOneKey : "";
        GameText_GetChallenge(type, text, kTextSize, 1);
        XuiTextElement_SetText(display->styleTitleText, text);
        showBest(0);
        if (g_session.hasFirstPlayer && player)
        {
            IngameView_ShowButtonMenu(player, CameraSystem_IsSplitScreen() ? 2 : 128);
            FullButtonMenu_SetAllLabels(player, "select", "", "", "", "", "", "", "", "", "");
            ChallengeStartDisplay_c_SetStep(display, kStepChooseVehicle);
            IngameView_ShowButtonMenu(player, CameraSystem_IsSplitScreen() ? 2 : 128);
            FullButtonMenu_ClearAllTexts(player);
            FullButtonMenu_SetALabel(player, "select");
        }
        return;
    }

    GameText_GetChallenge(record->worldNameKey, text, kTextSize, 1);
    XuiTextElement_SetText(display->worldTitleText, text);
    GameText_GetChallenge(record->nameKey, text, kTextSize, 1);
    XuiTextElement_SetText(display->gameTitleText, text);
    GameText_GetChallenge(record->styleKey, text, kTextSize, 1);
    XuiTextElement_SetText(display->styleTitleText, text);
    if (record->awardsBingoCard || record->hidesBestScore)
    {
        showBest(0);
    }
    else
    {
        showBest(1);
        bool lit = false;
        if (has(WorldChallenges_FindNotesFlag(display->records)))
        {
            lit = true;
            XuiElementSetOpacity(display->notesIcon, 1.0f);
        }
        if (has(WorldChallenges_FindJiggyFlag(display->records)))
        {
            lit = true;
            XuiElementSetOpacity(display->jiggyIcon, 1.0f);
        }
        if (has(WorldChallenges_FindTrophyFlag(display->records)))
        {
            lit = true;
            XuiElementSetOpacity(display->trophyIcon, 1.0f);
        }
        const int32_t counter = lit ? WorldChallenges_FindGameCounter(record->bestResultCounterName) : 0;
        if (counter)
        {
            // A time counter is scaled by 0.0001; with timeLimit set it counts down from it.
            const auto value = static_cast<uint32_t>(first->counters[counter]);
            char16_t score[32] = {};
            if (record->rankMode == 0)
            {
                float seconds = static_cast<float>(value) * 0.0001f;
                if (record->timeLimit != 0.0f)
                    seconds = record->timeLimit - seconds;
                char time[32] = "";
                String_AppendTimeMinSec(time, sizeof(time), seconds, 0);
                WString_Printf(score, 32, u"%hs", time);
            }
            else if (record->rankMode == 1)
            {
                WString_Printf(score, 32, u"%u", value);
            }
            XuiTextElement_SetText(display->bestTimeText, score);
        }
    }

    const AssetId* dialog = nullptr;
    if (opensWithDialog)
    {
        dialog = has(WorldChallenges_FindJiggyFlag(display->records)) ? &record->wonStartDialogId : &record->startDialogId;
    }
    else
    {
        IngameView_ShowButtonMenu(player, kStartMenu);
        FullButtonMenu_SetAllLabels(player, "select", "quitchallenge", "", "", "", "", "", "", "", "");
    }
    if (dialog && *dialog)
    {
        display->startDialog = Dialog_QueueAsset(g_uiWorld->level->dialogQueue, dialog, nullptr, player, "", 1,
                                               nullptr, 0, nullptr, 0, 0, 0, 0);
        ChallengeStartDisplay_c_SetPreviewCovered(display, 1);
        return;
    }
    ChallengeStartDisplay_c_ShowObjectives(display, static_cast<int32_t>(g_demoFlag[0]));
}

// 0x825ADD90. Any preview is retired; once the last cover is gone the button bar returns and a new preview starts.
// The Xbox doesn't check the dynamic texture.
void ChallengeStartDisplay_c_SetPreviewCovered(ChallengeStartDisplay* display, int32_t up)
{
    display->previewCoverCount += up ? 1 : -1;
    XuiClassDynamicTexture* const texture = XuiClass_DynamicTexture_c_FromHandle(display->previewTexture);
    if (BlueprintPreview* const preview = display->preview)
    {
        RetirePreview(preview);
        display->preview = nullptr;
        texture->draw = nullptr;
        texture->drawData = nullptr;
        XuiClassDynamicTexture_Clear(texture);
    }
    Profile* const player = ScenePlayer(display);
    if (up)
    {
        if (display->previewCoverCount == 1)
        {
            IngameView_HideButtonMenu(player, kAllButtonMenus, 1);
            ++display->hideCount;
        }
        return;
    }
    if (display->previewCoverCount)
        return;
    const bool replay = display->albumSearched && display->bestReplay >= 0 &&
                        static_cast<uint32_t>(display->bestReplay) < Array_Count(ReplayAlbum_Get()->SaveSlotAlbum::usedSlots);
    IngameView_ShowButtonMenu(player, g_isOnline ? 128 : (replay ? 4 : 64));
    FullButtonMenu_SetAllLabels(player, "select", "quitchallenge", "", replay && !g_isOnline ? "replay" : "", "",
                                "", "", "", "", "");
    --display->hideCount;
    display->preview = MakePreview(display);
    texture->drawData = display->preview;
    texture->cullMode = 2;
    texture->draw = BlueprintPreview_DrawTexture;
}

// 0x825AE1E8. Enables the buttons the step allows and focuses its one; step 1 queues the challenge's intro instead.
// The Xbox reads the type 1 record's usesPlayersVehicle without checking it was found.
void ChallengeStartDisplay_c_SetStep(ChallengeStartDisplay* display, int32_t step)
{
    display->step = step;
    if (!display->records)
    {
        XuiSend_XM_CONTROL_SET_ENABLE(display->objectivesButton, 0);
        XuiSend_XM_CONTROL_SET_ENABLE(display->chooseVehicleButton, 0);
        XuiSend_XM_CONTROL_SET_ENABLE(display->createVehicleButton, 0);
        XuiSend_XM_CONTROL_SET_ENABLE(display->startChallengeButton, 0);
        return;
    }
    const bool online = g_isOnline != 0;
    const int32_t ready =
        online ? Multiplayer_GetVehicleType() == 1 : FindChallengeRecord(display->records)->usesPlayersVehicle;
    if (display->step == kStepChooseVehicle && display->vehicle)
        display->step = kStepStart;
    const int32_t current = display->step;
    const bool demo = g_demoFlag[0] != 0;
    XuiSend_XM_CONTROL_SET_ENABLE(display->objectivesButton, !(current < 0 || online || demo));
    XuiSend_XM_CONTROL_SET_ENABLE(display->chooseVehicleButton, current >= 2 && ready);
    XuiSend_XM_CONTROL_SET_ENABLE(display->createVehicleButton, current >= 2 && ready && !g_isOnline && !demo);
    XuiSend_XM_CONTROL_SET_ENABLE(display->startChallengeButton, current >= 4);

    void* focused = nullptr;
    int32_t notify = 0;
    switch (static_cast<uint32_t>(current))
    {
    case kStepObjectives:
        XuiElement_FocusForUser(display->objectivesButton, display->userIndex);
        break;
    case kStepIntro:
        ChallengeStartDisplay_c_QueueIntroDialog(display);
        return;
    case kStepChooseVehicle:
        XuiElement_FocusForUser(display->chooseVehicleButton, display->userIndex);
        focused = display->chooseVehicleButton;
        if (g_isOnline)
        {
            ChallengeStartDisplay_c_StartTimer(display, ready != 0);
            notify = ready;
        }
        break;
    case kStepCreateVehicle:
        XuiElement_FocusForUser(display->createVehicleButton, display->userIndex);
        focused = display->createVehicleButton;
        break;
    case kStepStart:
        XuiElement_FocusForUser(display->startChallengeButton, display->userIndex);
        focused = display->startChallengeButton;
        if (g_isOnline)
            ChallengeStartDisplay_c_StartTimer(display, ready != 0);
        break;
    default:
        return;
    }
    if (focused)
        ChallengeStartDisplay_c_FilterNavigation(display, focused, nullptr);
    if (notify)
        ChallengeStartDisplay_c_OnPressing(display, display->chooseVehicleButton, 0, display->userIndex);
}

// 0x825AD0B0. Offline, with no dialog up, focusing a button plays frontend cue 2 and queues its instruction; the demo
// only does it for the objectives.
void* ChallengeStartDisplay_c_FilterNavigation(ChallengeStartDisplay* display, void* element, void* from)
{
    constexpr int32_t kNoDialog = -1;
    constexpr int32_t kFocusSound = 2;
    const bool busy = display->objectivesDialog != kNoDialog || display->startDialog != kNoDialog || display->vehicleDialog != kNoDialog;
    const bool demo = g_demoFlag[0] != 0;
    const char* name;
    bool show;
    if (element == display->objectivesButton)
    {
        name = "instruction_objectives";
        show = !busy;
    }
    else if (element == display->chooseVehicleButton)
    {
        name = "instruction_choosevehicle";
        show = !busy && !demo;
    }
    else if (element == display->createVehicleButton)
    {
        name = "instruction_createvehicle";
        show = !busy && !demo;
    }
    else if (element == display->startChallengeButton)
    {
        name = "instruction_startchallenge";
        show = !busy && !demo;
    }
    else
    {
        return element ? element : from;
    }
    AssetId id = 0;
    NamedAssets_Find(name, &id);
    if (show && !g_isOnline)
    {
        Audio_PlayCueFromTable(g_frontendSounds, kFocusSound);
        if (id && !g_isOnline)
            display->instructionDialog = Dialog_QueueAsset(g_uiWorld->level->dialogQueue, &id, nullptr,
                                                   ScenePlayer(display), "", 1, nullptr, 0, nullptr, 0, 0, 0, 0);
    }
    return element ? element : from;
}

// 0x825AE470. Starts the multiplayer timer once, for picking a vehicle or for starting the challenge.
void ChallengeStartDisplay_c_StartTimer(ChallengeStartDisplay* display, bool pick)
{
    if (display->timerShown)
        return;
    const uint32_t seconds = Multiplayer_GetInfo()->leavesAutomatically ? kDefaultTimerSeconds : g_liveGameTypes.timerSeconds;
    IngameView_ShowMPTimer(ScenePlayer(display), static_cast<float>(seconds),
                           pick ? "mptimer_pickvehicle" : "mptimer_startchallenge", display);
    display->timerShown = 1;
}

// 0x825AE918. Takes the avatar's vehicle, closes the challenge start and its menus, and starts the game with it.
void ChallengeStartDisplay_c_OnTimeUp(Profile* player, void* data)
{
    auto* const display = static_cast<ChallengeStartDisplay*>(data);
    Entity* const avatar = PlayerAvatar(player);
    ChallengeStartDisplay_c_SetSelectedVehicle(display, avatar ? &avatar->fallbackBlueprintId : &kNone, 0, 0);
    display->inputDelay = kTimerExpired;
    IngameView_HideButtonMenu(player, kAllButtonMenus, 0);
    IngameView_HideChallengeStart(player, 0, 0, 0);
    IngameView_HideComponentInfo(g_app->layoutStack, player);
    IngameView_CloseLoadVehicle(player);
    LevelGame_ConfirmPlayerVehicle(g_uiWorld->level, &display->vehicle, player);
}

// 0x822661D8. Queues the challenge's intro dialog, with suffix "1" when the level has its 0xA0 text; without a
// dialog it goes on to choosing a vehicle. The Xbox doesn't check the type 1 record was found.
void ChallengeStartDisplay_c_QueueIntroDialog(ChallengeStartDisplay* display)
{
    const ChallengeGameRecord* const record = FindChallengeRecord(display->records);
    if (!record->introDialogId)
    {
        ChallengeStartDisplay_c_SetStep(display, kStepChooseVehicle);
        return;
    }
    WorldLevel* const level = g_uiWorld->level;
    const char* suffix = "";
    if (level->blockLimits)
    {
        char16_t text[256] = {};
        GameText_GetIngame(static_cast<const char*>(level->blockLimits) + 8, text, 256, 1);
        if (!text[0])
            return;
        suffix = "1";
    }
    display->vehicleDialog = Dialog_QueueAsset(level->dialogQueue, &record->introDialogId, nullptr, ScenePlayer(display), suffix, 1,
                                           nullptr, 0, nullptr, 0, 0, 0, 0);
}

// 0x823D0BD0
void Entity_SetVehicleBlueprints(Entity* entity, const AssetId* savedVehicle, const AssetId* selectedVehicle)
{
    if (selectedVehicle)
    {
        entity->fallbackBlueprintId = *selectedVehicle;
        if (entity->player)
        {
            if (UIScene* const scene = IngameView_GetChallengeStartScene(g_app->layoutStack, entity->player))
                ChallengeStartDisplay_c_SetSelectedVehicle(static_cast<ChallengeStartDisplay*>(scene),
                                                           &entity->fallbackBlueprintId, 0, 1);
        }
    }
    if (savedVehicle)
        entity->blueprintId = *savedVehicle;
}

// 0x825AE158
void ChallengeStartDisplay_c_StartIntroUnlessSeen(ChallengeStartDisplay* display)
{
    int32_t flag = 0;
    const bool seen = g_demoFlag[0] ||
                      ((flag = WorldChallenges_FindVehicleDialogFlag(display->records)) != 0 && HasFlag(g_session.players[0], flag));
    ChallengeStartDisplay_c_SetStep(display, seen ? kStepChooseVehicle : kStepIntro);
}

// 0x825ADFC8. Without the level's needsGroupReset it begins a transition and waits; the Xbox doesn't check the type
// 1 record was found.
void ChallengeStartDisplay_c_ShowObjectives(ChallengeStartDisplay* display, int32_t alwaysShows)
{
    Profile* const first = g_session.players[0];
    if (!alwaysShows)
    {
        const int32_t flag = WorldChallenges_FindSkipIntroFlag(display->records);
        if (flag && HasFlag(first, flag))
        {
            ChallengeStartDisplay_c_StartIntroUnlessSeen(display);
            return;
        }
    }
    WorldLevel* const level = g_uiWorld->level;
    if (!level->needsGroupReset)
    {
        Transitions_Begin(0, 0);
        display->awaitsTransition = 1;
        display->sawLoading = 0;
        ChallengeStartDisplay_c_SetPreviewCovered(display, 1);
        return;
    }
    const ChallengeGameRecord* const record = FindChallengeRecord(display->records);
    if (!record->objectivesDialogId)
        return;
    display->objectivesDialog = Dialog_QueueAsset(level->dialogQueue, &record->objectivesDialogId, nullptr, ScenePlayer(display), "", 1,
                                           nullptr, 0, nullptr, 0, 0, 0, 0);
    ChallengeStartDisplay_c_SetPreviewCovered(display, 1);
}

// 0x82547F10. Online with no parts classes it only warns. Offline the avatar's blueprintId is the vehicle (the best
// golf cart when unset), during a game its fallbackBlueprintId.
bool World_SendPlayerToGarage(GameWorld* world, Entity* entity, Profile* player)
{
    WorldLevel* const level = world->level;
    PitStopGarage* const garage = level->garage;
    if (g_isOnline && !g_garageClassGroups.count)
    {
        Dialog_QueueAsset(level->dialogQueue, &g_noPartsWarningId, nullptr, player, "", 1, nullptr, 0, nullptr, 0, 0, 0,
                             0);
        return false;
    }
    const AssetId* vehicle;
    if (level->gameId)
    {
        vehicle = &entity->fallbackBlueprintId;
    }
    else
    {
        if (Movie_SameAsset(&entity->blueprintId, &kNone))
            Unlockables_GetBestGolfCart(&entity->blueprintId);
        vehicle = &entity->blueprintId;
    }
    g_leftLevel.garageBlueprint = static_cast<int32_t>(*vehicle);
    if (garage)
    {
        Garage_BeginEntering(garage, entity, player, 1);
        return false;
    }
    g_leftLevel.builtBlueprint = 0;
    g_leftLevel.hasBuiltVehicle = 0;
    g_leftLevel.getsGolfCart = 0;
    g_leftLevel.levelKind = world->levelNumber;
    g_leftLevel.level = world->assetId;
    if (Level_IsShowdownTown(&world->assetId))
        Level_LoadScene(&g_garageLevelId, 1);
    else
        Level_Request(reinterpret_cast<intptr_t>(world), &g_garageLevelId, 0, 1, 0, 0);
    return true;
}

// 0x825AE7C0. The Xbox leaves the reserved slot's id unset for a player past slot 1.
int32_t ChallengeStartDisplay_c_OnVehicleChosen(void* data, const uint32_t* blueprint, uint32_t, int32_t)
{
    auto* const display = static_cast<ChallengeStartDisplay*>(data);
    const AssetId* chosen = blueprint;
    AssetId reserved = 0;
    if (*blueprint)
    {
        Profile* const player = ScenePlayer(display);
        void* const asset = *blueprint <= kLastSlotBlueprint ? Storage_LoadAssetSync(blueprint, player, 0, 0, 0)
                                                             : Asset_Get(blueprint, 0);
        if (asset)
        {
            auto* const vehicle = static_cast<VehicleBlueprint*>(asset);
            char16_t name[256];
            VehicleBlueprint_GetDisplayName(vehicle, name, 256);
            const uint32_t slot = Player_SlotFromController(player);
            if (slot == 0)
                reserved = AssetId_FromName("aid_vehicle_banjox_custom_challengereservedslot", 0);
            else if (slot == 1)
                reserved = AssetId_FromName("aid_vehicle_banjox_custom_challengereservedslot2", 0);
            VehicleBlueprint_SaveToStorage(vehicle, &reserved, name, player, 1, nullptr, nullptr);
            Asset_Release(asset);
            chosen = &reserved;
        }
        else
        {
            chosen = &kNone;
        }
    }
    ChallengeStartDisplay_c_SetSelectedVehicle(display, chosen, 1, 0);
    if (display->previewCoverCount)
        ChallengeStartDisplay_c_SetPreviewCovered(display, 0);
    display->inputDelay = kTimerExpired;
    return 1;
}

// 0x825ACCE0
int32_t ChallengeStartDisplay_c_OnPressing(ChallengeStartDisplay* display, void* element, int32_t, uint8_t user)
{
    constexpr int32_t kNoDialog = -1;
    constexpr int32_t kSelectSound = 0; // frontend sound 0
    constexpr int32_t kBackSound = 1;   // frontend sound 1, for the quit button
    GameWorld* const world = g_uiWorld;
    Profile* const player = user == kSharedSceneSlot ? g_session.players[0] : Profile_FindLocal(user);
    Profile* const first = g_session.players[0];
    if (Storage_IsMessageBoxOpen() || display->previewCoverCount)
        return 0;
    if (display->inputDelay > 0.0f || display->objectivesDialog != kNoDialog || display->vehicleDialog != kNoDialog ||
        display->startDialog != kNoDialog || display->awaitsTransition)
        return 1;

    if (element == display->backButton)
    {
        if (!g_isOnline)
        {
            Audio_PlayCueFromTable(g_frontendSounds, kBackSound);
            IngameView_HideButtonMenu(player, kAllButtonMenus, 0);
            IngameView_HideChallengeStart(player, 1, display->goesToGarage, 1);
        }
    }
    else if (element == display->objectivesButton)
    {
        Audio_PlayCueFromTable(g_frontendSounds, kSelectSound);
        ChallengeStartDisplay_c_ShowObjectives(display, 1);
    }
    else if (element == display->replayButton)
    {
        // The replay button: plays the album's replay, then the challenge autobegins when it ends.
        if (first && !first->isGuest && !first->isSignedOut)
        {
            WorldLevel* const level = world->level;
            ReplayAlbum* const album = ReplayAlbum_Get();
            if (display->albumSearched && display->bestReplay >= 0 &&
                static_cast<uint32_t>(display->bestReplay) < Array_Count(album->SaveSlotAlbum::usedSlots))
            {
                AssetId replay;
                if (SaveSlotAlbum_GetEntryAssetId(album, static_cast<uint32_t>(display->bestReplay), &replay, nullptr, 0))
                {
                    Profile* const owner = g_session.players[0];
                    if (SaveSlotAlbum_GetEntryAssetId(album, static_cast<uint32_t>(display->bestReplay), &replay, nullptr,
                                                      0) &&
                        owner && Replay_StartPlaybackFromFile(world, owner, &replay))
                        g_finishedGameAsset = level->gameId;
                }
            }
        }
    }
    else if (element == display->createVehicleButton)
    {
        if (Entity* const avatar = PlayerAvatar(player))
        {
            if (!World_SendPlayerToGarage(world, avatar, player))
                ChallengeStartDisplay_c_SetPreviewCovered(display, 1);
            display->goesToGarage = 1;
        }
        Audio_PlayCueFromTable(g_frontendSounds, kSelectSound);
    }
    else if (element == display->chooseVehicleButton)
    {
        ChallengeStartDisplay_c_SetPreviewCovered(display, 1);
        IngameView_ShowLoadVehicle(player, ChallengeStartDisplay_c_OnVehicleChosen, display, 0, &display->vehicle, 0);
        Audio_PlayCueFromTable(g_frontendSounds, kSelectSound);
    }
    else if (element == display->startChallengeButton)
    {
        WorldLevel* const level = world->level;
        IngameView_HideButtonMenu(player, kAllButtonMenus, 0);
        IngameView_HideChallengeStart(player, 0, 0, 0);
        Dialog_ClearAll(level->dialogQueue);
        LevelGame_ConfirmPlayerVehicle(level, &display->vehicle, player);
        Audio_PlayCueFromTable(g_frontendSounds, kSelectSound);
        if (g_isOnline)
            IngameView_CloseMPTimer(player);
    }
    return 0;
}
