#include "game/replay_controls.h"

#include <cmath>
#include <cstring>

#include "core/array.h"
#include "core/asset_id.h"
#include "core/asset_id_list.h"
#include "core/asset_key.h"
#include "core/io/file_manager.h"
#include "core/io/file_requests.h"
#include "core/io/file_streamer.h"
#include "core/memory.h"
#include "game/achievements.h"
#include "game/app.h"
#include "game/blueprint_save.h"
#include "game/camera.h"
#include "game/display.h"
#include "game/draw_context.h"
#include "game/effect_manager.h"
#include "game/entity.h"
#include "game/entity_math.h"
#include "game/fixed_pool.h"
#include "game/frontend.h"
#include "game/game_callback3.h"
#include "game/game_hooks.h"
#include "game/ingame_view.h"
#include "game/input.h"
#include "game/level_load.h"
#include "game/level_script.h"
#include "game/loading_screen.h"
#include "game/localization.h"
#include "game/named_assets.h"
#include "game/mp_player_text.h"
#include "game/mp_results.h"
#include "game/player_camera.h"
#include "game/profiles.h"
#include "game/replay_loader.h"
#include "game/replay_playback.h"
#include "game/replay_recorder.h"
#include "game/transitions.h"
#include "game/vehicle_block.h"
#include "game/vehicle_spawn.h"
#include "game/session.h"
#include "game/system_ui.h"
#include "game/ui.h"
#include "game/worlds.h"

uint8_t g_replayControlsSkipFrame; // 0x82E19E2D

namespace
{
// The XInput button bits a pad sample's pressed holds.
constexpr uint32_t kButtonBack = 0x20;
constexpr uint32_t kButtonLeftShoulder = 0x100;
constexpr uint32_t kButtonRightShoulder = 0x200;
constexpr uint32_t kButtonA = 0x1000;
constexpr uint32_t kButtonB = 0x2000;
constexpr uint32_t kButtonX = 0x4000;
constexpr uint32_t kButtonY = 0x8000;

constexpr int32_t kScoreRows = 8;
constexpr uint32_t kHideControlsFlag = 0x5AF; // set 0's flag once the hide-controls instruction was shown
constexpr AssetId kNoBlueprint = 0;           // dword_82108278, the load-vehicle display's create-new entry

// A section of LevelScript::replayChallengeAsset's asset: a kind (0 ends the list), then the bytes to the next.
struct ReplayEndSection
{
    int32_t kind; // 0x00
    uint8_t unk04[8];
    uint32_t size; // 0x0C, the bytes to the next section
    uint8_t unk10[0x20];
    uint8_t countdownParams[0x278]; // 0x30, what the countdown params' nameKey points to
    int32_t ranksByScore;           // 0x2A8
    uint32_t lowerIsBetter;         // 0x2AC, with ranksByScore, unk2B0 and unk2B4 what the results block is made with
    uint32_t unk2B0;                // 0x2B0
    uint32_t unk2B4;                // 0x2B4
    int32_t unk2B8;                 // 0x2B8, sets the results block's showsDnf
    uint8_t unk2BC[0x24];
    int32_t unk2E0; // 0x2E0
};

// The first kind 1 section, or null when the list ends first.
const ReplayEndSection* FindSection(const void* data)
{
    const auto* section = static_cast<const ReplayEndSection*>(data);
    while (section && section->kind != 0)
    {
        if (section->kind == 1)
            return section;
        section =
            reinterpret_cast<const ReplayEndSection*>(reinterpret_cast<const uint8_t*>(section) + section->size);
    }
    return nullptr;
}

GameWorld* CurrentWorld()
{
    return g_currentWorldSlot ? g_currentWorldSlot->world : nullptr;
}

void SamplePads(LevelScript* script)
{
    for (WorldPad* pad = script->replayPads; pad; pad = pad->next)
        pad->sample(pad);
}

const PadSample& FirstPadSample(const LevelScript* script)
{
    const PadState& state = script->replayPads->state;
    return state.samples[state.latestIndex];
}

// The stick past its 0.1 dead zone, scaled back to -1..1; 0 inside it.
float StickValue(float stick)
{
    constexpr float kDeadZone = 0.1f;    // flt_820FF3BC
    constexpr float kScale = 1.1111112f; // flt_82109AD4
    if (std::fabs(stick) < kDeadZone)
        return 0.0f;
    return (std::fabs(stick) - kDeadZone) * kScale * (stick >= 0.0f ? 1.0f : -1.0f);
}

// The width of the quad's texture as drawn.
float QuadWidth(const ScreenTextureQuad* quad)
{
    return quad->scaleX * static_cast<float>(GetU16_24(quad->texture));
}

// Puts the quads where the picture's shape wants them by now: the speeds in the middle, the sticks by the right edge.
void PlaceAcross(LevelScript* script)
{
    if (!script->stickPlayQuad || !script->stickPauseQuad)
        return;
    const float width = Layout_Width();
    for (ScreenTextureQuad* const quad : script->speedQuads)
        quad->x = width * 0.5f;
    const float stickX = width - QuadWidth(script->stickPauseQuad) * 0.5f - 50.0f;
    script->stickPlayQuad->x = stickX;
    script->stickPauseQuad->x = stickX;
}

// Menu states 4 to 6, the replay's end: B leaves, Y restarts, A or the stick pulled back plays on.
void UpdateEnded(LevelScript* script)
{
    PlaceAcross(script);
    SamplePads(script);
    UsesStr_replay_really_quit_title_helper_82522CD8(script);
    Group823AEA80(script->stickPlayQuad);
    const PadSample& sample = FirstPadSample(script);
    const float value = StickValue(sample.leftX);
    const uint32_t pressed = sample.pressed;
    if ((pressed & kButtonB) && Live_HasPendingInvite_wrapper())
    {
        Replay_EndPlayback(nullptr);
        return;
    }
    if ((pressed & kButtonY) && Live_HasPendingInvite_wrapper())
    {
        Replay_Restart(script);
        return;
    }
    if ((pressed & kButtonX) && Live_HasPendingInvite_wrapper())
        return;
    if ((pressed & kButtonA) && Live_HasPendingInvite_wrapper())
    {
        Replay_SetMenuState(script, 1);
        GameCallback40_util(script);
        return;
    }
    if (value < -0.1f) // flt_820FEB08
    {
        Replay_SetMenuState(script, 1);
        GameCallback41_util_825184E0(script, -1.0f);
    }
}

// The shoulder buttons step pickedRow to the next row that isn't ownRow's and has isUsed, entity and entityIsShown set.
void StepScoreRow(LevelScript* script, uint32_t pressed)
{
    const int32_t step = (pressed & kButtonRightShoulder) ? 1 : -1;
    const int32_t start = script->pickedRow;
    bool wrapped = false;
    for (;;)
    {
        const int32_t next = script->pickedRow + step;
        script->pickedRow = next;
        if (next >= kScoreRows)
        {
            script->pickedRow = start;
            wrapped = true;
        }
        else if (next <= -1)
        {
            script->pickedRow = -1;
            wrapped = true;
        }
        const int32_t row = script->pickedRow;
        bool found = false;
        if (row != script->ownRow && row >= 0 && row < kScoreRows)
        {
            const LevelScriptScoreRow& entry = script->scoreRows[row];
            found = entry.isUsed && entry.entity && entry.entityIsShown;
        }
        if (found || row == -1)
            return;
        if (wrapped)
        {
            script->pickedRow = -1;
            return;
        }
    }
}

// The stick: forward speeds the replay up, back slows or reverses it, and letting go restores the speed.
void UpdateSpeed(LevelScript* script, float stick)
{
    GameWorld* const world = script->world;
    const float value = StickValue(stick);
    if (value > 0.0f)
    {
        if (script->isAtEnd)
            return;
        if (script->stickState != 1)
        {
            script->stickState = 1;
            World_PushState(world, 1);
            GameCallback41_util_825184E0(script, script->playsAtRest ? 3.0f : 0.3f);
            return;
        }
        GameCallback41_util_825184E0(script, script->playsAtRest ? value * 2.0f + 1.0f : value * 0.25f + 0.05f);
        return;
    }
    if (value < 0.0f)
    {
        if (script->isAtStart)
            return;
        if (script->stickState != 2)
        {
            script->stickState = 2;
            World_PushState(world, 1);
            GameCallback41_util_825184E0(script, script->playsAtRest ? -2.0f : -0.3f);
            return;
        }
        GameCallback41_util_825184E0(script, -0.05f - std::fabs(value) * (script->playsAtRest ? 1.95f : 0.25f));
        return;
    }
    if (!script->stickState)
        return;
    script->stickState = 0;
    if (!script->playsAtRest)
    {
        GameCallback41_util_825184E0(script, 0.001f);
        if (script->transitionHoldCount > 0)
            return;
        World_PushState(world, 3);
        return;
    }
    World_PushState(world, 1);
    GameCallback41_util_825184E0(script, 1.0f);
}

// Menu state 1, while the replay plays.
void UpdatePlaying(LevelScript* script)
{
    UsesStr_replay_really_quit_title_helper_82523930(script);
    SamplePads(script);
    UsesStr_replay_really_quit_title_helper_82522CD8(script);
    if (g_replayControlsSkipFrame)
    {
        g_replayControlsSkipFrame = 0;
        return;
    }
    if (!script->controlsAreOn)
        return;

    const PadSample& sample = FirstPadSample(script);
    const uint32_t pressed = sample.pressed;
    if ((pressed & kButtonB) && Live_HasPendingInvite_wrapper())
    {
        if (!script->isPlayingBack || script->transitionHoldCount > 0 || !g_session.hasFirstPlayer)
            return;
        char16_t text[0x80] = {};
        script->playedBeforeQuitBox = script->playsAtRest;
        Replay_SetMenuState(script, 0);
        GameText_GetIngame("replay_really_quit_title", text, 0x80, 1);
        MessageBox_ShowYesNo(g_session.players[0], script->world, text, "replay_repeat_confirm",
                             Replay_OnQuitConfirmed, script, "replay_repeat_cancel", Replay_OnQuitCancelled, script,
                             nullptr, nullptr, 0);
        GameCallback40_util(script);
        return;
    }
    if ((pressed & kButtonX) && Live_HasPendingInvite_wrapper())
    {
        if (script->transitionHoldCount > 0 || script->isInCutscene)
            return;
        Replay_SetMenuState(script, 2);
        return;
    }
    if ((pressed & kButtonA) && Live_HasPendingInvite_wrapper())
    {
        if (script->world->state == 1 && script->playsAtRest)
        {
            if (script->transitionHoldCount > 0)
                return;
            GameCallback40_util(script);
            return;
        }
        if ((script->isAtStart && script->speed < 0.0f) || (script->isAtEnd && script->speed > 0.0f))
        {
            if (!script->isAtStart)
                return;
            GameCallback41_util(script);
            GameCallback41_util_825184E0(script, 1.0f);
            return;
        }
        GameCallback41_util(script);
        return;
    }
    if ((pressed & kButtonY) && Live_HasPendingInvite_wrapper())
    {
        if (script->transitionHoldCount > 0 || script->isInCutscene || !g_replayBlueprintSize)
            return;
        Replay_SetMenuState(script, 3);
        return;
    }
    if ((pressed & kButtonBack) && Live_HasPendingInvite_wrapper())
    {
        if (!g_session.hasFirstPlayer)
            return;
        script->showsButtonBar = !script->showsButtonBar;
        if (script->showsButtonBar)
        {
            IngameView_ShowButtonMenu(g_session.players[0], 2);
            Replay_ShowControlsButtonBar(script);
            return;
        }
        IngameView_HideButtonMenu(g_session.players[0], 2, 0);
        Profile* const player = g_session.players[0];
        if (player->flags->data[kHideControlsFlag >> 3] & (1 << (kHideControlsFlag & 7)))
            return;
        AssetId dialog;
        if (!NamedAssets_Find("replay_instruction_hidereplaycontrols", &dialog))
            return;
        RingQueueHolder* const dialogs = script->world->level->dialogQueue;
        if (!dialogs)
            return;
        Common_util_823F0890(dialogs, &dialog, 0, player, "", 1, nullptr, 0, 0, 0, 0, 0, 0);
        Player_SetFlag(g_session.players[0], 0, kHideControlsFlag, true);
        return;
    }
    if ((pressed & (kButtonLeftShoulder | kButtonRightShoulder)) && Live_HasPendingInvite_wrapper())
    {
        if (script->showsTwoRows)
            StepScoreRow(script, pressed);
        return;
    }
    UpdateSpeed(script, sample.leftX);
}
} // namespace

// 0x825235F8. Builds the results of the replayed game from its score rows and end entries, shows them with the
// replay end's buttons, and tells whether any row was recorded. The Xbox reads the kind 1 section unchecked.
bool UsesStr_ReplayEndRepeat(LevelScript* script)
{
    MultiplayerResultsState* const prompts = Common_util_824DCC38();
    if (!g_session.players[0] || !script->replayChallengeAsset)
        return false;
    void* const data = Asset_Get(&script->replayChallengeAsset, 0);
    if (!data)
        return false;
    Class82150178_util_824DCD68(prompts);
    prompts->isSeries = 0;
    const ReplayEndSection* const section = FindSection(data);
    if (!section)
    {
        Asset_Release(data);
        return false;
    }
    prompts->gameResults = new MatchResults(script->showsSides, static_cast<uint32_t>(section->ranksByScore), section->lowerIsBetter,
                                        section->unk2B0, section->unk2B4, section->unk2B8 != 0);
    if (script->showsSides)
    {
        for (int32_t j = 0; j < 2; ++j)
        {
            prompts->gameResults->sides[j].side = j;
            prompts->gameResults->sides[j].place = script->sidePlacesAndScores[j * 2];
            prompts->gameResults->sides[j].score = script->sidePlacesAndScores[j * 2 + 1];
        }
    }
    bool recorded = false;
    for (int32_t i = 0; i < kScoreRows; ++i)
    {
        const LevelScriptScoreRow& row = script->scoreRows[i];
        const LevelScriptEndEntry& end = script->results[i];
        if (!row.isUsed || !row.profile || !end.hasResult)
            continue;
        const uint32_t scores[2] = {static_cast<uint32_t>(end.firstSideScore), static_cast<uint32_t>(end.secondSideScore)};
        WorldHook4_util_824DCE18(Common_util_824DCC38(), row.profile, static_cast<int32_t>(row.curveIndex),
                                 static_cast<int32_t>(row.fillColour), end.place, end.score, scores, end.time, end.unk18,
                                 end.unk19);
        recorded = true;
    }
    WorldHook4_util_824DD340(Common_util_824DCC38());
    UsesStr_dialog_results_teammatchwin(prompts, nullptr);
    Asset_Release(data);
    if (script->showsButtonBar)
    {
        IngameView_HideButtonMenu(g_session.players[0], 2, 0);
        script->showsButtonBar = 0;
    }
    IngameView_ShowButtonMenu(g_session.players[0], 2);
    Class82159A48_util_825527F8(g_session.players[0], "ReplayEndBack", "ReplayEndQuit", "", "ReplayEndRepeat", "", "",
                                "", "", "", "");
    return recorded;
}

// 0x8251CDC0. Closes what the old state showed, then opens the new one's: 1 plays, 2 is photo mode, 3 the
// load-vehicle display, 4 the end countdown and 6 the end message box.
void Replay_SetMenuState(LevelScript* script, int32_t state)
{
    const int32_t previous = script->menuState;
    if (state == previous)
        return;
    switch (previous)
    {
    case 1:
        if (script->showsButtonBar)
            IngameView_HideButtonMenu(g_session.players[0], 2, 0);
        break;
    case 3:
        GameCallback40_util(script);
        break;
    case 4:
        if (g_session.hasFirstPlayer)
            IngameView_HideCountdown(g_app->layoutStack, g_session.players[0], 1);
        break;
    case 5:
    {
        MultiplayerResultsState* const prompts = Common_util_824DCC38();
        Class82150178_util_824DCD68(prompts);
        prompts->isSeries = 0;
        if (g_session.hasFirstPlayer)
            IngameView_HideButtonMenu(g_session.players[0], 2, 1);
        break;
    }
    case 6:
        Class8215E940_util(g_session.players[0], 1);
        IngameView_HideButtonMenu(g_session.players[0], 2, 1);
        break;
    default:
        break;
    }

    script->menuState = state;
    switch (state)
    {
    case 1:
        if (script->followedEntity)
            CameraList_SelectByName(0, "Replay_Play_View_Replay_Camera");
        script->stickState = 0;
        script->playsAtRest = 1;
        if (script->showsButtonBar)
        {
            IngameView_ShowButtonMenu(g_session.players[0], 2);
            Replay_ShowControlsButtonBar(script);
        }
        break;
    case 2:
    {
        GameCallback40_util(script);
        if (!g_session.hasFirstPlayer)
            break;
        GameWorld* const world = script->world ? script->world : CurrentWorld();
        PhotoMode* const photoMode = world && world->level ? &world->level->photoMode : nullptr;
        PhotoMode_Enter(photoMode, g_session.players[0], Replay_OnPhotoModeExit, 0);
        break;
    }
    case 3:
        GameCallback41_util(script);
        IngameView_ShowLoadVehicle(g_session.players[0], Replay_OnBlueprintVehicleSelected, script, 1, nullptr, 0);
        break;
    case 4:
    {
        // The Xbox reads the section's ranksByScore without checking that there is one.
        void* const data = Asset_Get(&script->replayChallengeAsset, 0);
        const ReplayEndSection* const section = FindSection(data);
        const float value =
            section->ranksByScore == 1 ? static_cast<float>(script->results[0].score) : script->results[0].time;
        UsesStr_replay_end_title_helper(g_session.players[0], script->results[0].place == 0, script->replayRating,
                                        &script->replayChallengeAsset, value);
        Asset_Release(data);
        break;
    }
    case 6:
    {
        GameCallback40_util(script);
        char16_t text[0x80] = {};
        GameText_GetIngame("replay_end_title", text, 0x80, 1);
        IngameView_ShowMsgBoxText(g_session.players[0], text, nullptr);
        IngameView_ShowButtonMenu(g_session.players[0], 2);
        Class82159A48_util_825527F8(g_session.players[0], "ReplayEndBack", "ReplayEndQuit", "", "ReplayEndRepeat", "",
                                    "", "", "", "", "");
        break;
    }
    default:
        break;
    }
    g_replayControlsSkipFrame = 1;
}

// 0x82522748. Back from photo mode to playing.
void Replay_OnPhotoModeExit()
{
    LevelScript* const script = Level_CurrentScript();
    if (!script)
        return;
    Replay_SetMenuState(script, 1);
    script->playsAtRest = 0;
    GameCallback40_util(script);
    g_replayControlsSkipFrame = 1;
}

// 0x82523A80. Create-new goes back to playing; any other blueprint is kept and its name asked for.
int32_t Replay_OnBlueprintVehicleSelected(void* data, const uint32_t* blueprint, uint32_t, int32_t)
{
    auto* const script = static_cast<LevelScript*>(data);
    if (Movie_SameAsset(blueprint, &kNoBlueprint))
    {
        Replay_SetMenuState(script, 1);
    }
    else
    {
        script->pickedBlueprint = *blueprint;
        AssetId id;
        NamedAssets_Find("garage_loctext", &id);
        LocTextReader reader;
        LocTextReader_Open(&reader, &id, "garage");
        char16_t title[0x84];
        char16_t description[0x80];
        LocTextReader_Get(&reader, "blueprintsdisplay_savetitle", title, 0x80, 0);
        LocTextReader_Get(&reader, "blueprintsdisplay_savename", description, 0x80, 0);
        if (reader.data)
        {
            Asset_Release(reader.data);
            reader.data = nullptr;
        }
        char16_t name[0x40];
        VehicleBlueprint_GetNameOrCreateNew(&kNoBlueprint, name, 0x40, g_session.players[0]);
        SystemUI_ShowKeyboard(g_session.players[0], name, title, description, script->blueprintName, 0x40,
                              Replay_OnBlueprintNameEntered, script);
    }
    GameCallback40_util(script);
    return 1;
}

// 0x82523BB0. The keyboard is done: with a name and storage, saves the blueprint, asking first when one is
// already stored under its id.
void Replay_OnBlueprintNameEntered(bool success, void* data)
{
    auto* const script = static_cast<LevelScript*>(data);
    Profile* const player = g_session.players[0];
    if (!success || !g_session.hasFirstPlayer || player->isGuest || player->isSignedOut)
    {
        Replay_SetMenuState(script, 1);
        return;
    }
    if (!Storage_ContainsAsset(&script->pickedBlueprint, player, false, false))
    {
        Replay_SaveBlueprint(script, player);
        return;
    }
    char16_t text[128] = {};
    const char* confirm = nullptr;
    const char* cancel = nullptr;
    UsesStr_garage_loctext_82559FF8(1, text, &confirm, &cancel, nullptr, 128, nullptr);
    IngameView_ShowMsgBoxTwoButtons(player, text, confirm, Replay_SaveBlueprint, script, cancel,
                                    Replay_OnDialogDismissed, script);
}

// 0x82523CC8. Saves the replay's blueprint under the script's id and name, then says whether it was stored.
bool Replay_SaveBlueprint(void* data, Profile* player)
{
    auto* const script = static_cast<LevelScript*>(data);
    char16_t text[2048] = {};
    UsesStr_garage_loctext_callback_helper_825F94B8(g_replayBlueprint, g_replayBlueprintSize, &script->pickedBlueprint,
                                                    script->blueprintName, g_session.players[0]);
    GameText_GetIngame(Storage_ContainsAsset(&script->pickedBlueprint, player, false, false) ? "blueprints_saved"
                                                                                       : "saving_failed_title",
                       text, 2048, 1);
    Common_util_8255A9D8(g_session.players[0], text, "ok", Replay_OnDialogDismissed, script, 0, nullptr, nullptr);
    return false;
}

// 0x82523DA0. Back to the replay menu.
bool Replay_OnDialogDismissed(void* data, Profile*)
{
    Replay_SetMenuState(static_cast<LevelScript*>(data), 1);
    return true;
}

// 0x82553880. Opens the end countdown from the asset's first kind 1 section, closing one already open.
// The Xbox reads the section without checking that there is one.
void UsesStr_replay_end_title_helper(Profile* player, bool isFirstPlace, int32_t rating, const AssetId* asset, float value)
{
    if (!asset || !*asset)
        return;
    void* const data = Asset_Get(asset, 0);
    if (!data)
        return;
    App_50* const owner = g_app->layoutStack;
    if (IngameView_GetCountdownScene(owner, player))
        IngameView_HideCountdown(g_app->layoutStack, player, 1);
    const ReplayEndSection* const section = FindSection(data);
    ChallengeCountdownParams params{};
    params.player = player;
    params.isScore = section->ranksByScore == 1;
    params.state = isFirstPlace ? 8 : 7;
    params.result = value;
    params.rating = rating;
    params.nameKey = section->countdownParams;
    params.unk20 = section->unk2E0 == 0;
    params.replayGame = *asset;
    IngameView_ShowCountdown(g_app->layoutStack, player, &params);
    Asset_Release(data);
}

// 0x82523DC8
bool Live_HasPendingInvite_wrapper()
{
    if (g_quitMessageBoxId != -1)
        return false;
    return !Live_HasPendingInvite();
}

// 0x8251E1F0
bool Replay_OnQuitConfirmed(void*, Profile*)
{
    Replay_EndPlayback(nullptr);
    return true;
}

// 0x8251E218. Back to playing, at the speed playedBeforeQuitBox kept.
bool Replay_OnQuitCancelled(void* data, Profile*)
{
    auto* const script = static_cast<LevelScript*>(data);
    Replay_SetMenuState(script, 1);
    if (script->playedBeforeQuitBox)
        GameCallback41_util(script);
    else
        GameCallback40_util(script);
    script->stickState = 0;
    return true;
}

// 0x82524090
void Replay_ShowControlsButtonBar(LevelScript* script)
{
    if (!g_session.hasFirstPlayer)
        return;
    Class82159A48_util_825527F8(g_session.players[0], "ReplayPlayPause", "ReplayLeaveReplay", "ReplayPhotoMode",
                                g_replayBlueprintSize ? "ReplaySaveBlueprint" : nullptr, "", "",
                                script->showsTwoRows ? "ReplayNextPlayer" : "", script->showsTwoRows ? "ReplayPrevPlayer" : "", "",
                                "ReplayPhotoHideShow");
}

// 0x82518410. Drops the kept replay copies, then calls g_onReplayEnd or loads the main menu unless
// staysAfterPlayback is set.
void Replay_EndPlayback(LevelScript* script)
{
    if (!script)
    {
        script = Level_CurrentScript();
        if (!script)
            return;
    }
    script->isPlayingBack = 0;
    Replay_SetMenuState(script, 0);
    if (g_playedReplay)
    {
        Mem_Free(g_playedReplay);
        g_playedReplay = nullptr;
        g_playedReplaySize = 0;
    }
    if (g_replayBlueprint)
    {
        Mem_Free(g_replayBlueprint);
        g_replayBlueprint = nullptr;
        g_replayBlueprintSize = 0;
    }
    if (script->staysAfterPlayback)
        return;
    if (g_onReplayEnd)
        g_onReplayEnd(g_replayEndData);
    else
        Common_util_82547E40();
}

// 0x82518320. Starts the kept replay over from copies of it; back to menu state 1 if that fails.
void Replay_Restart(LevelScript* script)
{
    LevelScript* const current = script ? script : Level_CurrentScript();
    if (!current || !current->isReplay)
        return;
    Replay_SetMenuState(script, 0);
    void* const replay = Mem_Alloc(g_playedReplaySize);
    std::memcpy(replay, g_playedReplay, g_playedReplaySize);
    const uint32_t blueprintSize = g_replayBlueprintSize;
    void* blueprint = nullptr;
    if (blueprintSize)
    {
        blueprint = Mem_Alloc(blueprintSize);
        std::memcpy(blueprint, g_replayBlueprint, blueprintSize);
    }
    if (!Replay_StartPlayback(nullptr, replay, g_playedReplaySize, blueprint, blueprintSize, g_onReplayEnd, g_replayEndData, nullptr))
        Replay_SetMenuState(script, 1);
    Mem_Free(replay);
    if (blueprint)
        Mem_Free(blueprint);
}

// 0x825180A8
bool Replay_StartPlayback(const GameWorld* world, const void* replay, uint32_t size, const void* blueprint,
                          uint32_t blueprintSize, void (*onEnd)(void* data), void* onEndData, int32_t* error)
{
    if (const int32_t invalid = Replay_ValidateHeader(replay, size))
    {
        if (error)
            *error = invalid;
        return false;
    }
    AssetId scene;
    if (!NamedAssets_Find("replay_scene", &scene))
    {
        if (error)
            *error = 3;
        return false;
    }
    if (world)
        Common_util_82548110(&scene, world, 0, nullptr);
    else
        Level_LoadScene(&scene, 0);
    g_onReplayEnd = onEnd;
    g_replayEndData = onEndData;
    g_isReplayPlaying = 1;
    if (g_playedReplay)
    {
        Mem_Free(g_playedReplay);
        g_playedReplay = nullptr;
        g_playedReplaySize = 0;
    }
    if (g_replayBlueprint)
    {
        Mem_Free(g_replayBlueprint);
        g_replayBlueprint = nullptr;
        g_replayBlueprintSize = 0;
    }
    g_playedReplay = Mem_Alloc(size);
    if (blueprintSize)
    {
        g_replayBlueprint = Mem_Alloc(blueprintSize);
        g_replayBlueprintSize = blueprintSize;
        std::memcpy(g_replayBlueprint, blueprint, blueprintSize);
    }
    else
    {
        g_replayBlueprint = nullptr;
        g_replayBlueprintSize = 0;
    }
    std::memcpy(g_playedReplay, replay, size);
    g_playedReplaySize = size;
    if (error)
        *error = 0;
    return true;
}

// 0x823D5258
void UsesStr_replay_scene_callback(void*)
{
    GameWorld* const world = g_currentWorldSlot ? g_currentWorldSlot->world : nullptr;
    UsesStr_challenge_autobegin_list(&g_finishedGameAsset, world);
}

// 0x82518228
bool Replay_StartPlaybackFromFile(const GameWorld* world, Profile* player, const AssetId* id)
{
    constexpr uint8_t kAnyDatabase = 0xFF;
    if (!*id)
        return false;
    {
        const AssetKey key(*id);
        if (!FileManager_Contains(&key, kAnyDatabase))
            return false;
    }
    void* const replay = Storage_LoadAssetSync(id, player, 0, 0, 0);
    if (!replay)
        return false;
    AssetId scene;
    if (!NamedAssets_Find("replay_scene", &scene))
    {
        Asset_Release(replay);
        return false;
    }
    const bool started = Replay_StartPlayback(world, replay, Asset_GetSize(replay), nullptr, 0,
                                              UsesStr_replay_scene_callback, nullptr, nullptr);
    Asset_Release(replay);
    return started;
}

// 0x823AEA80. Queues the quad on the current world's screenQuads list; the list's 64 entries aren't checked.
void Group823AEA80(const ScreenTextureQuad* quad)
{
    if (!quad->texture)
        return;
    GameWorld* const world = CurrentWorld();
    if (!world || (quad->scaleX == 0.0f && quad->scaleY == 0.0f) || !(quad->colour & 0xFF))
        return;
    QueuedQuads* const list = world->screenQuads;
    ScreenQuad& entry = list->quads[list->quadCount];
    entry.texture = quad->texture;
    entry.angle = 0.0f;
    entry.color = quad->colour;
    entry.frame = 0;
    entry.position[0] = quad->x;
    entry.position[1] = quad->y;
    entry.scale[0] = quad->scaleX;
    entry.scale[1] = quad->scaleY;
    ++list->quadCount;
}

// 0x82522CD8. Checks followedEntity's position and replayCamera's point against the world's water.
void UsesStr_replay_really_quit_title_helper_82522CD8(LevelScript* script)
{
    PlayerCamera* const target = script->replayCamera;
    if (!target || !script->followedEntity)
        return;
    GameWorld* const world = script->world;
    const Vec4 position = script->followedEntity->position;
    const Vec4 point = target->camera.position;
    float positionHeight;
    float pointHeight;
    if (world->water)
        Common_util_8221D328(world->water, &position.x, &positionHeight, nullptr, 0);
    if (world->water)
        Common_util_8221D328(world->water, &point.x, &pointHeight, nullptr, 0);
    Vec4 unk;
    Vec4 waterPush;
    LevelWaterHit hit;
    const int32_t positionOver = Common_util_821F4EF8(world, &position, &positionHeight, &unk, &waterPush, &hit);
    const int32_t pointOver = Common_util_821F4EF8(world, &point, &pointHeight, &unk, &waterPush, &hit);
    target->cameraWaterHeight = pointHeight;
    target->targetWaterHeight = positionHeight;
    target->cameraOverWater = pointOver;
    target->targetOverWater = positionOver;
    target->cameraWaterHitKind = hit.waterKind == 1;
    target->targetIsDeep = positionOver && (positionHeight > position.y + 3.0f ||
                                      (target->targetIsDeep && positionHeight > position.y + 1.0f));
}

// 0x82523930. Queues speedQuads's quad for the replay's speed, 3 while the world isn't in state 1, and with
// showsButtonBar set stickPauseQuad's or stickPlayQuad's.
void UsesStr_replay_really_quit_title_helper_82523930(LevelScript* script)
{
    if (!script)
    {
        script = Level_CurrentScript();
        if (!script)
            return;
    }
    if (!script->isReplay)
        return;
    PlaceAcross(script);
    int32_t index;
    if (script->world->state != 1)
    {
        index = 3;
    }
    else
    {
        const float speed = script->hasNextSpeed == 1 ? script->nextSpeed : script->speed;
        if (speed > 1.05f)
            index = 6;
        else if (speed > 0.95f)
            index = 5;
        else if (speed > 0.05f)
            index = 4;
        else if (speed > -0.95f)
            index = 2;
        else
            index = speed > -1.05f ? 1 : 0;
    }
    if (const ScreenTextureQuad* const quad = script->speedQuads[index]; quad && script->menuState != 2)
        Group823AEA80(quad);
    if (script->showsButtonBar)
        Group823AEA80(index == 3 ? script->stickPauseQuad : script->stickPlayQuad);
}

// 0x82269388. The replay's pad controls for menu states 0, 1 and 4 to 6.
void UsesStr_replay_really_quit_title(LevelScript* script)
{
    if (!script)
    {
        script = Level_CurrentScript();
        if (!script)
            return;
    }
    if (!script->isReplay)
        return;
    switch (script->menuState)
    {
    case 0:
        SamplePads(script);
        UsesStr_replay_really_quit_title_helper_82522CD8(script);
        break;
    case 1:
        UpdatePlaying(script);
        break;
    case 4:
    case 5:
    case 6:
        UpdateEnded(script);
        break;
    default:
        break;
    }
}

// 0x823AE9F8
void Group823AE9F8(ScreenTextureQuad** out, const AssetId* id, uint32_t colour)
{
    auto* const quad = static_cast<ScreenTextureQuad*>(Mem_Alloc(sizeof(ScreenTextureQuad)));
    *out = quad;
    quad->texture = nullptr;
    quad->colour = colour;
    quad->x = g_safeAreas.centerX90Copy;
    quad->y = g_safeAreas.centerY90Copy;
    quad->scaleX = 1.0f;
    quad->scaleY = 1.0f;
    if (id)
        quad->texture = static_cast<const TextureRecord*>(Asset_Get(id, 0));
}

namespace
{
// A pad following the first player's controller once a session player exists, else every controller merged.
WorldPad* CreateFirstPlayerPad()
{
    WorldPad* pad;
    if (g_session.hasFirstPlayer)
    {
        WorldPad_CreateForUser(&pad);
        pad->bindProfile(pad, g_session.players[0]);
    }
    else
    {
        WorldPad_CreateMerged(&pad);
    }
    return pad;
}

float QuadHeight(const ScreenTextureQuad* quad)
{
    return quad->scaleX * static_cast<float>(GetU16_26(quad->texture));
}
} // namespace

// 0x825173D8. The Xbox constructs the objectsById, objectsByKey and objectsByKind maps here; natively they are built
// with the level. The speed quads aren't checked for a texture.
void UsesStr_camera_globalsettings(LevelScript* script)
{
    script->isPlayingBack = 0;
    script->recordsWereParsed = 0;
    script->menuState = 0;
    script->isReplay = g_isReplayPlaying != 0;
    if (!script->isReplay)
    {
        if (g_playedReplay)
        {
            Mem_Free(g_playedReplay);
            g_playedReplay = nullptr;
            g_playedReplaySize = 0;
        }
        if (g_replayBlueprint)
        {
            Mem_Free(g_replayBlueprint);
            g_replayBlueprint = nullptr;
            g_replayBlueprintSize = 0;
        }
        return;
    }

    const Vec4 kOrigin{};
    const float kNoAngles[3] = {0.0f, 0.0f, 0.0f};
    AssetId id;
    NamedAssets_Find("camera_globalsettings", &id);
    script->replayCamera = PlayerCamera_Create("Replay_Play_View_Replay_Camera", &id, &kOrigin, kNoAngles);
    script->replayCamera->viewJumped = 1;
    script->replayCamera->modeJumped = 1;
    script->replayPads = CreateFirstPlayerPad();
    World_AttachPad(script->world, script->replayPads, "replay_playback_pad", 0, 0);

    // By speed: fast, normal and slow backward, pause, then slow, normal and fast forward.
    static constexpr const char* kSpeedQuads[7] = {
        "replay_playback_fastbackward", "replay_playback_backward",    "replay_playback_slowbackward",
        "replay_playback_pause",        "replay_playback_slowforward", "replay_playback_play",
        "replay_playback_fastforward"};
    static constexpr int kCreateOrder[7] = {0, 1, 2, 4, 3, 5, 6};
    for (const int index : kCreateOrder)
    {
        NamedAssets_Find(kSpeedQuads[index], &id);
        Group823AE9F8(&script->speedQuads[index], &id, 0xFFFFFFFF);
    }
    const int32_t height = kLayoutHeight;
    for (ScreenTextureQuad* const quad : script->speedQuads)
        quad->y = static_cast<float>(height) - QuadHeight(quad) - 20.0f;
    NamedAssets_Find("replay_playback_stickplay", &id);
    Group823AE9F8(&script->stickPlayQuad, &id, 0xFFFFFFFF);
    NamedAssets_Find("replay_playback_stickpause", &id);
    Group823AE9F8(&script->stickPauseQuad, &id, 0xFFFFFFFF);
    script->stickPlayQuad->y = 420.0f;
    script->stickPauseQuad->y = 420.0f;
    PlaceAcross(script);

    script->staysAfterPlayback = 0;
    script->speed = 1.0f;
    script->showsButtonBar = 0;
    script->unk1224 = 0.0f;
    Replay_SetMenuState(script, 1);
    script->followedEntity = nullptr;
    script->unk11F4 = 0;
    script->followedInstead = nullptr;
    script->hasNextSpeed = 0;
    script->pickedRow = -1;
    script->cameraPosition = Vec4{};
    script->isChangingEffect = 0;
    script->playedBeforeQuitBox = 1;
    script->transitionHoldCount = 0;
    script->isRiding = 0;
    script->ride = nullptr;
    script->isAtEnd = 0;
    script->isAtStart = 0;
    script->hasResults = 0;
    script->wasAtEnd = 0;
    script->controlsAreOn = 0;
    script->skipsBlocks = 0;
    script->cameraRotation = Vec4{0.0f, 0.0f, 0.0f, 1.0f}; // kDefaultRotation
    script->isInChallenges = 0;
    script->isInCutscene = 0;
    for (int i = 0; i < kScoreRows; ++i)
    {
        LevelScriptScoreRow& row = script->scoreRows[i];
        row.profile = nullptr;
        row.xuid = 0;
        row.nameScene = 0xFFFFFFFF;
        row.entityIsShown = 0;
        LevelScriptEndEntry& end = script->results[i];
        end.hasResult = 0;
        end.firstSideScore = 0;
        end.secondSideScore = 0;
    }
    script->scoreSceneIsMade = 0;
    script->scoresAreSetUp = 0;

    constexpr int32_t kRecordBlockSize = sizeof(ReplayRecord); // 16 on the Xbox
    constexpr int32_t kRecordBlocks = 1024;
    constexpr int32_t kRecordBufferSize = 0x40000;
    FixedPool_Init(&script->recordPool, kRecordBlockSize, kRecordBlocks);
    for (ReplayRecordList** list : {&script->records, &script->backgroundRecords})
    {
        *list = static_cast<ReplayRecordList*>(Mem_Alloc(sizeof(ReplayRecordList)));
        (*list)->records = Array_Create(sizeof(ReplayRecord*), 1024); // 4-byte entries on the Xbox
        (*list)->cursor = 0;
        FixedBuffer_Init(&(*list)->payloadArena, kRecordBufferSize);
    }
    script->vehiclesToRemove = Array_Create(sizeof(Entity*), 30); // likewise
    script->restoresBodies = 0;

    if (g_playedReplay)
    {
        const auto* const header = static_cast<const ReplaySaveHeader*>(g_playedReplay);
        if (header->hasReplayData)
        {
            script->replayLevel = header->level;
            script->replayChallengeAsset = header->gameAsset;
            script->replayWasOnline = header->isOnline;
            script->replayRating = static_cast<int32_t>(header->rating);
            g_deepestRebuildNesting = 0;
            g_rebuildNesting = 0;
            const int32_t typeLimit = header->version > 32.0f ? 121 : 109;
            if (Group823C0DC0_82519660(&script->recordPool, &script->records, g_playedReplay, g_playedReplaySize, typeLimit,
                                       false))
                script->recordsWereParsed = 1;
            script->skipsBlocks = g_deepestRebuildNesting >= 1000;
        }
    }
    if (Array_Count(script->records->records) > 0 && *static_cast<ReplayRecord**>(Array_At(script->records->records, 0)))
        script->records->cursor = 0;
    script->replayTime = 0.0f;
}

// 0x82527B10. The Xbox doesn't set r4 for its 0x82E1020C and 0x82E10218 compares, relying on Movie_SameAsset
// leaving the world there.
void UsesStr_replay_supportedscripts(LevelScript* script)
{
    script->isRecording = 0;
    script->hasRecording = 0;
    script->keepsHandles = 0;
    script->hasRecordingArena = 0;
    script->screenWasGrabbed = 0;
    script->skipsNextGrab = 0;
    script->wantsScreenGrab = 0;
    GameWorld* const world = script->world;
    if (!world || !world->assetId || !g_recordsLevels || script->isReplay || Common_util_825481D8(&world->assetId) ||
        Movie_SameAsset(&g_garageLevelId, world) || Level_IsTransition(&world->assetId) ||
        Movie_SameAsset(&g_mainMenuSceneId, world) || Movie_SameAsset(&g_startIntroLevelId, world) ||
        Movie_SameAsset(&g_mpFrontendLevelId, world) || Level_IsMainMenu(&world->assetId))
        return;

    constexpr int32_t kArenaSize = 0x20000;
    script->keepsHandles = 1;
    FixedBuffer_Init(&script->handleArena, kArenaSize);
    script->thumbnail = nullptr;
    script->unk8D8 = nullptr;
    script->recordsEffectsAndDecals[0] = 1;
    script->recordsEffectsAndDecals[1] = 1;
    script->recordsEffects[0] = 1;
    script->unk8E8 = -999999.0f;
    script->unk8DC = -1.0f;
    script->notedAssets = Array_Create(sizeof(AssetId), 10);
    script->notedBundles = Array_Create(sizeof(AssetId), 10);
    script->notedStreamBundles = Array_Create(sizeof(AssetId), 10);
    for (uint32_t& value : script->backgroundModelIds)
        value = 0;
    script->replaySave = nullptr;
    script->cameraHandle = nullptr;
    script->challengeAsset = 0;
    script->recorder = nullptr;
    ScriptHandles_Construct(&script->handles);
    script->supportedScripts = nullptr;
    AssetId id;
    if (NamedAssets_Find("replay_supportedscripts", &id))
    {
        if (const auto* const ids = static_cast<const AssetId*>(Asset_Get(&id, 0)))
        {
            int32_t count = 0;
            while (ids[count])
                ++count;
            if (count)
            {
                script->supportedScripts = AssetIdList_Create(static_cast<uint32_t>(count));
                for (int32_t i = 0; i < count; ++i)
                    AssetIdList_Add(script->supportedScripts, &ids[i]);
            }
            Asset_Release(const_cast<AssetId*>(ids));
        }
    }
    script->scoreTimeAward.isShown = 0;
    script->forcedTimeRecords = 0;
}

namespace
{
void FreeQuad(ScreenTextureQuad*& quad)
{
    if (quad->texture)
    {
        Asset_Release(const_cast<TextureRecord*>(quad->texture));
        quad->texture = nullptr;
    }
    Mem_Free(quad);
    quad = nullptr;
}

// Calls fn with each pointer the pool holds, then frees the pool's storage.
template <typename Fn>
void DrainPointerPool(FixedPool* pool, Fn fn)
{
    ArenaCursor cursor = {&pool->arena.first, nullptr};
    void* const* entry = nullptr;
    if (pool->arena.first.start && pool->arena.first.start < pool->arena.first.cur)
    {
        cursor.element = pool->arena.first.start - pool->elementSize;
        entry = reinterpret_cast<void* const*>(Common_util_822EDC18(pool, &cursor));
    }
    for (; entry; entry = reinterpret_cast<void* const*>(Common_util_822EDC18(pool, &cursor)))
        fn(*entry);
    Common_util_822732D8(&pool->arena);
}
} // namespace

// 0x82517BE0. The Xbox checks isReplay on Level_CurrentScript's for a null script, then goes on with the null one; the
// row scenes it closes aren't checked for being found.
void WorldHook2_helper_82517BE0(LevelScript* script)
{
    constexpr int32_t kBlockKind = 1;
    constexpr int32_t kEffectKind = 10;
    const LevelScript* const flagged = script ? script : Level_CurrentScript();
    if (!flagged || !flagged->isReplay)
        return;

    for (LevelScriptScoreRow& row : script->scoreRows)
    {
        if (row.nameScene == kNoScene)
            continue;
        const uint32_t scene = row.nameScene;
        auto* const text = static_cast<MPPlayerText*>(App_FindSceneInstance(g_app->sceneTable, scene));
        text->params.entity = nullptr;
        text->params.replayEntity = nullptr;
        App_CloseScene(g_app, &scene, 1);
    }
    if (script->transitionHoldCount > 0 && g_transitionHolds-- == 1)
        Transitions_RestoreAfterHold();
    if (PlayerCamera* const camera = script->replayCamera)
    {
        if (camera->isAdded)
        {
            CameraSystem_RemoveCamera(&camera->camera);
            camera->isAdded = 0;
        }
        PlayerCamera_Destroy(&script->replayCamera);
    }
    for (ScreenTextureQuad*& quad : script->speedQuads)
        FreeQuad(quad);
    FreeQuad(script->stickPauseQuad);
    FreeQuad(script->stickPlayQuad);
    World_DetachPad(script->world, script->replayPads);
    script->replayPads->destroy(script->replayPads);
    script->menuState = 0;
    for (ReplayRecordList* list : {script->records, script->backgroundRecords})
    {
        Common_util_822732D8(&list->payloadArena);
        Mem_Free(list->records);
        Mem_Free(list);
    }
    Common_util_822732D8(&script->recordPool.arena);

    // Loose blocks and effects go after the walk, as their freeing touches the objects.
    FixedPool blocks;
    FixedPool_Init(&blocks, 8, 100);
    FixedPool effects;
    FixedPool_Init(&effects, 8, 100);
    ReplayObjectCursor cursor;
    for (ReplayObject* object = ReplayObjects_First(script, &cursor); object;
         object = ReplayObjects_Next(script, &cursor))
    {
        FixedPool* pool;
        if (object->kind == kBlockKind)
        {
            if (static_cast<VehicleBlock*>(object->key)->vehicle)
                continue;
            pool = &blocks;
        }
        else if (object->kind == kEffectKind)
        {
            pool = &effects;
        }
        else
        {
            continue;
        }
        if (auto* const slot = static_cast<void**>(FixedPool_Alloc(pool)))
            *slot = object->key;
    }
    DrainPointerPool(&blocks, [](void* block) { WorldHook2_util_8260FBC8(static_cast<VehicleBlock*>(block)); });
    EffectManager* const manager = script->world->effectManager;
    DrainPointerPool(&effects, [manager](void* effect) {
        if (manager)
            Common_util_821ED860(manager, static_cast<Effect*>(effect));
    });
    for (ReplayObject* object = ReplayObjects_First(script, &cursor); object;
         object = ReplayObjects_Next(script, &cursor))
        ScriptHandleKind_Free(object->kindId, object);
    script->objectsById.clear();
    for (auto& map : script->objectsByKey)
        map.clear();
    for (auto& set : script->objectsByKind)
        set.clear();
    Mem_Free(script->vehiclesToRemove);
}
