#include "game/ingame_view.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstring>
#include <iterator>

#include "core/asset_id.h"
#include "core/math.h"
#include "core/string_util.h"
#include "core/io/file_requests.h"
#include "core/io/file_streamer.h"
#include "game/anim_events.h"
#include "game/asset_handlers.h"
#include "game/audio.h"
#include "game/camera.h"
#include "game/challenge_start.h"
#include "game/challenges.h"
#include "game/entity.h"
#include "game/entity_math.h"
#include "game/game_hooks.h"
#include "game/garage_paints_display.h"
#include "game/garage_ui.h"
#include "game/hud_indicators.h"
#include "game/level_script.h"
#include "game/load_vehicle_display.h"
#include "game/loading_screen.h"
#include "game/loading_tips.h"
#include "game/mp_level_game.h"
#include "game/multiplayer.h"
#include "game/named_assets.h"
#include "game/profiles.h"
#include "game/replay_recorder.h"
#include "game/session.h"
#include "game/sound_effects.h"
#include "game/speech_bubble.h"
#include "game/start_menu.h"
#include "game/transitions.h"
#include "game/ui.h"
#include "game/vehicle_spawn.h"
#include "game/worlds.h"
#include "libraries/d3d.h"
#include "libraries/xui.h"

uint32_t g_loadVehicleScene = kNoScene;                          // 0x82D8BED4
int32_t g_shownButtonMenus[kButtonMenuSlots] = {-1, -1, -1, -1}; // 0x82D8BED8
int32_t g_buttonMenuShowCounts[kButtonMenuSlots];                // 0x82E19ED8
void* g_ingameViewSpClass;                                       // 0x82E10890
void* g_ingameViewSpBaseClass;                                   // 0x82E1088C
void* g_ingameViewMpHorzClass;                                   // 0x82E10880
void* g_ingameViewMpHorzBaseClass;                               // 0x82E1087C
void* g_ingameViewMpVertClass;                                   // 0x82E10888
void* g_ingameViewMpVertBaseClass;                               // 0x82E10884

namespace
{

constexpr int kCountdown = 1;       // IngameView::sceneIds index, 0xC4
constexpr int kCountdownHeld = 3; // 0xCC, the scene whose hideCount the open countdowns hold up
constexpr int32_t kCountdownSceneIndex = 54;
constexpr int kMsgBox = 8;          // 0xE0
constexpr int32_t kMsgBoxSceneIndex = 6;
constexpr int kVehicleDials = 2;    // 0xC8; kFullViewportHeld's
constexpr int kCrossHair = 3;       // 0xCC; kCountdownHeld's
constexpr int kFaceButtonMenu = 10; // 0xE8
constexpr int kReturnScene = 11;    // 0xEC
constexpr int kFullButtonMenu = 12; // 0xF0
constexpr int kFullButtonMenu2 = 13; // 0xF4
constexpr int32_t kFullButtonMenu2SceneIndex = 17;
constexpr int32_t kFaceButtonMenuSceneIndex = 15;
constexpr int32_t kFullButtonMenuSceneIndex = 16;
constexpr int kHudIndicators = 19;  // 0x10C
constexpr int kDialogFirst = 14;    // 0xF8
constexpr int kDialogSecond = 15;   // 0xFC
constexpr int32_t kDialogSceneIndex = 13;
constexpr int kChallengeScoreTime = 16;    // 0x100, hidden while a dialog or the countdown is open
constexpr int32_t kReturnUISceneIndex = 22;
constexpr int kIntroMovie = 26;     // 0x128
constexpr int kDialogHeld = 27;   // 0x12C, the scene whose hideCount the open dialogs hold up
constexpr int kNotesDisplay = 28;   // 0x130
constexpr int32_t kNotesDisplaySceneIndex = 21;
constexpr float kBoxCueVolume = 0.8f; // flt_82108A34

void SetDialogSceneValue(UIScene* scene, int32_t value)
{
    if (!scene)
        return;
    auto* const dialog = static_cast<DialogScene*>(scene);
    dialog->growsToText = value;
    dialog->speechBubble->growsToText = value;
    dialog->speechBubble->allowsPrompt = 1;
    if (!dialog->growsToText)
        dialog->targetGrowth = 0.0f;
}

UIScene* SceneOf(const IngameView* view, int index)
{
    if (view->sceneIds[index] == kNoScene)
        return nullptr;
    void* const object = App_FindScene(view->app, view->sceneIds[index]);
    return object ? UIScene_FromObject(object) : nullptr;
}

ViewportLayoutEntry* TopEntry(ViewportLayoutStack* owner)
{
    return ViewportLayoutStack_GetTop(owner);
}

void FindLayoutClass(void*& layoutClass, void*& sceneClass, const char16_t* name)
{
    if (!layoutClass)
    {
        layoutClass = XuiFindClass(name);
        sceneClass = XuiFindClass(u"XuiScene");
    }
}

UIScene* ButtonMenuScene(ViewportLayoutStack* owner, Profile* player, int index)
{
    ViewportLayoutEntry* const top = TopEntry(owner);
    if (!top || !player || !ViewportLayoutStack_HasPlayer(owner, player))
        return nullptr;
    IngameView* const view = IngameView_FromPlayer(owner, top, player);
    if (!view || view->sceneIds[index] == kNoScene)
        return nullptr;
    void* const object = App_FindScene(view->app, view->sceneIds[index]);
    return object ? UIScene_FromObject(object) : nullptr;
}

void CloseButtonMenu(Profile* player, int32_t destroy, int index, UIScene* (*find)(ViewportLayoutStack*, Profile*))
{
    const int32_t close = destroy || Game_IsLoading();
    ViewportLayoutStack* const owner = g_app->layoutStack;
    ViewportLayoutEntry* const top = TopEntry(owner);
    if (!player || !top)
        return;
    IngameView* const view = IngameView_FromPlayer(owner, top, player);
    if (!view)
        return;
    find(owner, player);
    UIScene_CloseSceneHandle(view, &view->sceneIds[index], close);
}
}

// 0x822288B0. Whether the player's slot is one of the top entry's viewports.
bool ViewportLayoutStack_HasPlayer(ViewportLayoutStack* owner, Profile* player)
{
    const uint32_t slot = Player_SlotFromController(player);
    const ViewportLayoutEntry* const top = TopEntry(owner);
    if (!top)
        return false;
    for (uint32_t i = 0; i < top->viewportCount; ++i)
    {
        if (top->playerSlots[i] == slot)
            return true;
    }
    return false;
}

// 0x82228A88. Single player always takes the first container; split screen takes the player's slot.
IngameView* IngameView_FromPlayer(ViewportLayoutStack* owner, ViewportLayoutEntry* entry, Profile* player)
{
    if (entry->sceneId == kNoScene)
        return nullptr;
    void* const object = App_FindScene(owner->app, entry->sceneId);
    if (!object || !ViewportLayoutStack_HasPlayer(owner, player))
        return nullptr;
    const uint32_t slot = Player_SlotFromController(player);
    IngameViewLayout* layout = nullptr;
    uint32_t index = 0;
    switch (entry->layout)
    {
    case 1:
        FindLayoutClass(g_ingameViewSpClass, g_ingameViewSpBaseClass, u"Xui_IngameView_SP_c");
        XuiCpp_InstanceFromHandle(object, reinterpret_cast<void**>(&layout));
        break;
    case 2:
    case 3:
        if (entry->layout == 2)
            FindLayoutClass(g_ingameViewMpHorzClass, g_ingameViewMpHorzBaseClass, u"Xui_IngameView_MPHorz_c");
        else
            FindLayoutClass(g_ingameViewMpVertClass, g_ingameViewMpVertBaseClass, u"Xui_IngameView_MPVert_c");
        XuiCpp_InstanceFromHandle(object, reinterpret_cast<void**>(&layout));
        if (slot > 1)
            return nullptr;
        index = slot;
        break;
    default:
        return nullptr;
    }
    void* const container = App_FindScene(layout->app, layout->containerScenes[index]);
    return container ? XuiIngameContainer_FromHandle(container) : nullptr;
}

// 0x823B98F0
UIScene* IngameView_GetFaceButtonMenuScene(ViewportLayoutStack* owner, Profile* player)
{
    return ButtonMenuScene(owner, player, kFaceButtonMenu);
}

// 0x823B9A50
UIScene* IngameView_GetFullButtonMenuScene(ViewportLayoutStack* owner, Profile* player)
{
    return ButtonMenuScene(owner, player, kFullButtonMenu);
}

// 0x823B99A0
UIScene* IngameView_GetReturnUIScene(ViewportLayoutStack* owner, Profile* player)
{
    return ButtonMenuScene(owner, player, kReturnScene);
}

// 0x822289D8
MapScene* IngameView_GetMapScene(ViewportLayoutStack* owner, Profile* player)
{
    return static_cast<MapScene*>(ButtonMenuScene(owner, player, kHudIndicators));
}

// 0x823BA290
UIScene* IngameView_GetIntroMovieScene(ViewportLayoutStack* owner, Profile* player)
{
    return ButtonMenuScene(owner, player, kIntroMovie);
}

// 0x823B8D80. The Xbox doesn't check for an empty stack before IngameView_FromPlayer reads the entry.
void IngameView_ShowReturnUI(ViewportLayoutStack* owner, Profile* player, const ReturnUIParams* params)
{
    ViewportLayoutEntry* const top = TopEntry(owner);
    if (!player)
        return;
    IngameView* const view = IngameView_FromPlayer(owner, top, player);
    if (!view)
        return;
    const uint32_t style = params->isOnline ? 2 : 1;
    UIScene_LoadChildSceneIfNeeded(view, u"Container_ReturnUI", kReturnUISceneIndex, &view->sceneIds[kReturnScene],
                                   player, view->returnUIHideCount, params, style, style);
}

// 0x82558458. Shows the intro movie scene of the kind (1 to 8) to the player.
void IngameView_ShowIntroMovie(Profile* player, int32_t kind)
{
    if (kind < 1 || kind > 8)
        return;
    static constexpr int32_t kSceneIndex[8] = {67, 68, 69, 71, 70, 72, 73, 74};
    ViewportLayoutStack* const owner = g_app->layoutStack;
    ViewportLayoutEntry* const top = TopEntry(owner);
    if (!player)
        return;
    if (IngameView* const view = IngameView_FromPlayer(owner, top, player))
        UIScene_LoadChildSceneIfNeeded(view, u"Container_IntroMovie", kSceneIndex[kind - 1], &view->sceneIds[kIntroMovie],
                                       player, view->introMovieHideCount, nullptr, 0, 0);
}

// 0x82552168
void IngameView_ShowBanjoHealthIndicator(Profile* player)
{
    constexpr int32_t kSceneIndex = 20;
    constexpr int kHealthIndicator = 23; // 0x11C
    ViewportLayoutStack* const owner = g_app->layoutStack;
    ViewportLayoutEntry* const top = TopEntry(owner);
    if (!player)
        return;
    if (IngameView* const view = IngameView_FromPlayer(owner, top, player))
        UIScene_LoadChildSceneIfNeeded(view, u"Container_BanjoHealthIndicator", kSceneIndex,
                                       &view->sceneIds[kHealthIndicator], player, view->healthIndicatorHideCount, nullptr, 0, 0);
}

// 0x8255A490
void IngameView_ShowMap(Profile* player)
{
    constexpr int32_t kSceneIndex = 12;
    const App* const app = g_app;
    if (!app->activeWorld->level->indicators.mapTexture)
        return;
    ViewportLayoutEntry* const top = TopEntry(app->layoutStack);
    if (!player)
        return;
    if (IngameView* const view = IngameView_FromPlayer(app->layoutStack, top, player))
        UIScene_LoadChildSceneIfNeeded(view, u"Container_Map", kSceneIndex, &view->sceneIds[kHudIndicators], player,
                                       view->hudIndicatorsHideCount, nullptr, 0, 0);
}

// 0x8255BB78. Shows the player's fuel and ammo dials.
void IngameView_ShowVehicleDials(Profile* player)
{
    constexpr int32_t kSceneIndex = 11;
    ViewportLayoutStack* const owner = g_app->layoutStack;
    ViewportLayoutEntry* const top = TopEntry(owner);
    if (!player)
        return;
    if (IngameView* const view = IngameView_FromPlayer(owner, top, player))
        UIScene_LoadChildSceneIfNeeded(view, u"Container_VehicleDials", kSceneIndex, &view->sceneIds[kVehicleDials],
                                       player, view->vehicleDialsHideCount, nullptr, 0, 0);
}

// 0x8255BC10
void IngameView_HideVehicleDials(Profile* player)
{
    ViewportLayoutStack* const owner = g_app->layoutStack;
    ViewportLayoutEntry* const top = TopEntry(owner);
    if (!player || !top)
        return;
    if (IngameView* const view = IngameView_FromPlayer(owner, top, player))
    {
        IngameView_GetVehicleDialsScene(owner, player);
        UIScene_CloseSceneHandle(view, &view->sceneIds[kVehicleDials], 0);
    }
}

// 0x8255BC98. Shows or hides the crosshair, which takes the fuel dial's place, and the ammo dial.
void IngameView_SetCrossHairVisible(Profile* player, int32_t show, int32_t ammo)
{
    constexpr int32_t kSceneIndex = 58;
    ViewportLayoutStack* const owner = g_app->layoutStack;
    if (UIScene* const scene = IngameView_GetVehicleDialsScene(owner, player))
    {
        auto* const dials = static_cast<VehicleDials*>(scene);
        VehicleDials_SetAmmoVisible(dials, ammo);
        VehicleDials_SetFuelVisible(dials, show == 0);
    }
    ViewportLayoutEntry* const top = TopEntry(owner);
    if (!player || (!show && !top))
        return;
    IngameView* const view = IngameView_FromPlayer(owner, top, player);
    if (!view)
        return;
    if (show)
    {
        UIScene_LoadChildSceneIfNeeded(view, u"Container_CrossHair", kSceneIndex, &view->sceneIds[kCrossHair], player,
                                       view->crossHairHideCount, nullptr, 0, 0);
        return;
    }
    IngameView_GetCrossHairScene(owner, player);
    UIScene_CloseSceneHandle(view, &view->sceneIds[kCrossHair], 0);
}

// 0x825B2858. Shows the challenge score and time scene in the style the params ask for; style 7 in the pointless
// collecting game.
UIScene* IngameView_ShowChallengeScoreTime(IngameView* view, Profile* player, const ChalScoreTimeParams* params)
{
    constexpr int32_t kSceneIndex = 52;
    uint32_t style = 0;
    if (params)
    {
        if (params->isOnline)
            style = params->showsScore ? 5 : 6;
        else if (params->showsRanking)
            style = 1;
        else if (params->showsTime && params->showsScore)
            style = 2;
        else if (params->showsScore)
            style = 3;
        else if (params->showsTime)
            style = 4;
    }
    AssetId pointless;
    NamedAssets_Find("pointless_collecting", &pointless);
    if (Movie_SameAsset(&g_uiWorld->level->gameId, &pointless))
        style = 7;
    return UIScene_LoadChildSceneIfNeeded(view, u"Container_ChallengeScoreTime", kSceneIndex, &view->sceneIds[16], player,
                                          view->challengeScoreHideCount, params, style, style);
}

// 0x82553C78. Shows the player the challenge score and time and the award; for the session's first player it also
// keeps them in the script's scoreTimeAward, recording them while the script records.
void IngameView_ShowScoreTimeAward(Profile* player, uint32_t showsTime, uint32_t showsScore, uint32_t showsRanking, uint32_t scoreIsPosition,
                                   uint32_t showsHealth, const int32_t* scoreIcon, uint32_t rankMode, uint32_t score, float time,
                                   uint32_t timeUpKind, const uint32_t* barValues, uint32_t lowerIsBetter, uint32_t online)
{
    constexpr int32_t kAwardSceneIndex = 53;
    constexpr uint32_t kNoColour = 232133;
    const ChalScoreTimeParams params{showsTime, showsScore, showsRanking, scoreIsPosition, showsHealth, *scoreIcon, score, time, timeUpKind, rankMode, lowerIsBetter, barValues,
                                online};
    ViewportLayoutStack* const owner = g_app->layoutStack;
    ViewportLayoutEntry* top = TopEntry(owner);
    if (player)
    {
        if (IngameView* const view = IngameView_FromPlayer(owner, top, player))
        {
            top->heldMenus[Player_SlotFromController(player)] = 0;
            IngameView_ShowChallengeScoreTime(view, player, &params);
        }
    }
    top = TopEntry(owner);
    if (player)
    {
        if (IngameView* const view = IngameView_FromPlayer(owner, top, player))
            UIScene_LoadChildSceneIfNeeded(view, u"Container_ScoreTimeAward", kAwardSceneIndex, &view->sceneIds[17], player,
                                           view->scoreTimeAwardHideCount, nullptr, 0, 0);
    }
    LevelScript* const script = Level_CurrentScript();
    if (!script || !script->keepsHandles || script->isReplay || !g_session.hasFirstPlayer || player != g_session.players[0])
        return;
    auto& block = script->scoreTimeAward;
    block.time = time;
    block.showsTime = showsTime;
    block.showsScore = showsScore;
    block.showsRanking = showsRanking;
    block.scoreIsPosition = scoreIsPosition;
    block.showsHealth = showsHealth;
    block.rankMode = rankMode;
    block.score = score;
    block.timeUpKind = timeUpKind;
    block.lowerIsBetter = lowerIsBetter;
    for (int i = 0; i < 4; ++i)
        block.barValues[i] = barValues[i];
    block.isShown = 1;
    block.scoreColour = kNoColour;
    if (script->isRecording)
        LevelScript_RecordScoreTimeAward(script);
}

// 0x8255B940. Shows the player the "skip" return UI unless one with more than one entry is up.
int32_t IngameView_ShowSkipPrompt(Profile* player)
{
    ViewportLayoutStack* const owner = g_app->layoutStack;
    const auto* const scene = static_cast<const ReturnUIScene*>(IngameView_GetReturnUIScene(owner, player));
    if (scene && scene->priority > 1)
        return 0;
    IngameView_HideReturnUI(owner, player, 1);
    ReturnUIParams params;
    String_CopyTruncated(params.label, sizeof(params.label), "skip");
    params.showsBackIcon = 0;
    params.showsYIcon = 1;
    params.priority = 1;
    params.isOnline = g_isOnline;
    IngameView_ShowReturnUI(owner, player, &params);
    return 1;
}

// 0x8255B868. Shows the player the label's return UI unless one with more than two entries is up.
int32_t IngameView_ShowBackPrompt(Profile* player, const char* label)
{
    ViewportLayoutStack* const owner = g_app->layoutStack;
    const auto* const scene = static_cast<const ReturnUIScene*>(IngameView_GetReturnUIScene(owner, player));
    if (scene && scene->priority > 2)
        return 0;
    IngameView_HideReturnUI(owner, player, 1);
    ReturnUIParams params;
    String_CopyTruncated(params.label, sizeof(params.label), label);
    params.showsBackIcon = 1;
    params.showsYIcon = 0;
    params.priority = 2;
    params.isOnline = g_isOnline;
    IngameView_ShowReturnUI(owner, player, &params);
    return 1;
}

// 0x8225E4E8
UIScene* IngameView_GetChallengeScoreTimeScene(ViewportLayoutStack* owner, Profile* player)
{
    return ButtonMenuScene(owner, player, kChallengeScoreTime);
}

// 0x823B9450
void IngameView_HideReturnUI(ViewportLayoutStack* owner, Profile* player, int32_t destroy)
{
    ViewportLayoutEntry* const top = TopEntry(owner);
    if (!player || !top)
        return;
    IngameView* const view = IngameView_FromPlayer(owner, top, player);
    if (!view)
        return;
    IngameView_GetReturnUIScene(owner, player);
    UIScene_CloseSceneHandle(view, &view->sceneIds[kReturnScene], destroy);
}

// 0x82260128. The Xbox doesn't check for an empty stack before IngameView_FromPlayer reads the entry.
UIScene* IngameView_GetDialogScene(ViewportLayoutStack* owner, Profile* player, bool first)
{
    ViewportLayoutEntry* const top = TopEntry(owner);
    if (!player)
        return nullptr;
    IngameView* const view = IngameView_FromPlayer(owner, top, player);
    return view ? SceneOf(view, first ? kDialogFirst : kDialogSecond) : nullptr;
}

// 0x823B8830. Opens the player's top right (first) or bottom left dialog scene unless it is open; the first open
// dialog raises the holder scene's hideCount.
void IngameView_ShowDialog(ViewportLayoutStack* owner, Profile* player, bool first, uint32_t joinsSceneStack, uint32_t showsContinue, uint32_t growsToText)
{
    ViewportLayoutEntry* const top = TopEntry(owner);
    if (!player)
        return;
    IngameView* const view = IngameView_FromPlayer(owner, top, player);
    if (!view)
        return;
    const int index = first ? kDialogFirst : kDialogSecond;
    if (SceneOf(view, index))
        return;
    const DialogSceneParams params{first ? 1 : 0, joinsSceneStack, showsContinue, growsToText};
    UIScene_LoadChildSceneIfNeeded(view, first ? u"Container_DialogTopRight" : u"Container_DialogBottomLeft",
                                   kDialogSceneIndex, &view->sceneIds[index], player, view->dialogHideCount, &params, 0, 0);
    if (++view->mpTimerHideCount == 1 && view->sceneIds[kDialogHeld] != kNoScene)
    {
        if (void* const object = App_FindScene(view->app, view->sceneIds[kDialogHeld]))
            ++UIScene_FromObject(object)->hideCount;
    }
}

// 0x823B8E28. Closing the last open dialog also lowers the holder scene's hideCount.
void IngameView_HideDialog(ViewportLayoutStack* owner, Profile* player, bool first)
{
    ViewportLayoutEntry* const top = TopEntry(owner);
    if (!player || !top)
        return;
    IngameView* const view = IngameView_FromPlayer(owner, top, player);
    if (!view)
        return;
    const int index = first ? kDialogFirst : kDialogSecond;
    if (SceneOf(view, index) && --view->mpTimerHideCount == 0 && view->sceneIds[kDialogHeld] != kNoScene)
    {
        if (void* const object = App_FindScene(view->app, view->sceneIds[kDialogHeld]))
            --UIScene_FromObject(object)->hideCount;
    }
    UIScene_CloseSceneHandle(view, &view->sceneIds[index], 0);
}

// 0x82554AA0. Closes the box's own scene, or both of the player's dialog scenes.
void DialogSpeechBox_Hide(DialogSpeechBox* box, Profile* player)
{
    if (box->hasOwnScene)
    {
        App_CloseScene(g_app, &box->sceneId, 0);
        box->hasOwnScene = 0;
        box->sceneId = kNoScene;
    }
    else
    {
        IngameView_HideDialog(g_app->layoutStack, player, true);
        IngameView_HideDialog(g_app->layoutStack, player, false);
    }
    box->isShown = 0;
}

// 0x82554EB0. Hands the value to the shown box's scenes: its own one twice, or the player's two dialog scenes.
void DialogSpeechBox_SetGrowsToText(DialogSpeechBox* box, Profile* player, int32_t growsToText)
{
    if (!box->isShown)
        return;
    App* const app = g_app;
    UIScene* const first = box->hasOwnScene ? App_FindSceneInstance(app->sceneTable, box->sceneId)
                                      : IngameView_GetDialogScene(app->layoutStack, player, true);
    UIScene* const second = box->hasOwnScene ? App_FindSceneInstance(app->sceneTable, box->sceneId)
                                       : IngameView_GetDialogScene(app->layoutStack, player, false);
    SetDialogSceneValue(first, growsToText);
    SetDialogSceneValue(second, growsToText);
}

DialogScene* DialogSpeechBox_Scene(const DialogSpeechBox* box, Profile* player, bool first)
{
    App* const app = g_app;
    UIScene* const scene = box->hasOwnScene ? App_FindSceneInstance(app->sceneTable, box->sceneId)
                                      : IngameView_GetDialogScene(app->layoutStack, player, first);
    return static_cast<DialogScene*>(scene);
}

// 0x825B3930. Plays the scene's timeline from one of its frames to another, once it has them.
bool DialogDisplay_PlayTimeline(DialogScene* scene, int32_t start, int32_t end)
{
    if (!scene->framesFound)
        return false;
    XuiElementPlayTimeline(scene->object, scene->frames[start], scene->frames[start], scene->frames[end], 0, 0);
    return true;
}

// 0x825B36D8. Sets the bubble's text and whether any of it shows. With growsToText set the box and the text shrink by
// growth while the text is measured, then go back; the Xbox moves the text with only y set (none for isTopRight).
bool DialogDisplay_ShowSpeechText(DialogScene* scene, const char16_t* text)
{
    void* const box = scene->isTopRight ? scene->topRightBox : scene->box;
    void* const control = scene->speechBubble->object;
    float width = 0.0f;
    float height = 0.0f;
    XuiSend_XM_GET_BOUNDS(box, &width, &height);
    float textWidth = 0.0f;
    float textHeight = 0.0f;
    XuiSend_XM_GET_BOUNDS(control, &textWidth, &textHeight);
    Vec4 position{};
    XuiElementGetPosition(control, &position);
    if (scene->growsToText)
    {
        const float shrink = scene->growth;
        Vec4 shifted = position;
        if (!scene->isTopRight)
            shifted.y = shrink + position.y;
        XuiElementSetBounds(box, width, height - shrink);
        XuiElement_SetPositionFromHandle(control, &shifted);
        XuiElementSetBounds(control, textWidth, textHeight - shrink);
    }
    const float count = static_cast<float>(SpeechBubble_ShowSpeech(scene->speechBubble, text));
    scene->targetGrowth = count;
    if (scene->growsToText)
    {
        XuiElementSetBounds(box, width, height);
        XuiElement_SetPositionFromHandle(control, &position);
        XuiElementSetBounds(control, textWidth, textHeight);
        return false;
    }
    scene->targetGrowth = 0.0f;
    return count != 0.0f;
}

// 0x825B3880. Once done, restarts the bubble's typing if it isn't running; then sends its control the value.
void DialogDisplay_SetRevealedLength(DialogScene* scene, int32_t shown, bool done)
{
    SpeechBubble* const bubble = scene->speechBubble;
    if (done && !bubble->isTyping)
    {
        XuiHtmlInfo info;
        XuiHtmlControl_GetInfo(bubble->object, &info);
        const int32_t count = info.maxScroll;
        bubble->isTyping = count > 0;
        bubble->allowsPrompt = bubble->growsToText || count == 0;
        bubble->stepDelay = bubble->startStepDelay;
        bubble->eraseDelay = bubble->startEraseDelay;
        bubble->isErased = count > 0;
        bubble->isTyped = 0;
    }
    HtmlControl_SetRevealedLength(bubble->object, shown);
}

void* g_menuTipsDialogBaseClass; // 0x82E1063C
void* g_menuTipsDialogClass;     // 0x82E10640
void* g_frontendDialogBaseClass; // 0x82E10644
void* g_frontendDialogClass;     // 0x82E10648
void* g_ingameDialogBaseClass;   // 0x82E1064C
void* g_ingameDialogClass;       // 0x82E10650

namespace
{
constexpr int32_t kIngameDialogScene = 13;
constexpr int32_t kFrontendDialogScene = 95;
constexpr int32_t kMenuTipsDialogScene = 87;
constexpr float kModelFadeRate = 10.0f;     // the model's fade per second of fadeTime
constexpr float kCallbackFadeTime = 0.1f;   // the fade after onFadedOut ran
constexpr float kResizeStepLimit = 0.4f;    // a bigger resize goes an eighth of the way each frame
constexpr float kResizeStepFraction = 0.125f;

// off_82D8B560: the timelines' named frames, in the order of DialogScene::frames.
const char16_t* const kDialogFrames[kDialogFrameCount] = {
    u"DoNothing",
    u"IconFadeInLeftStart",    u"IconFadeInLeftEnd",    u"IconFadeInLeftDone",
    u"IconFadeOutLeftStart",   u"IconFadeOutLeftEnd",   u"IconFadeOutLeftDone",
    u"IconFadeInRightStart",   u"IconFadeInRightEnd",   u"IconFadeInRightDone",
    u"IconFadeOutRightStart",  u"IconFadeOutRightEnd",  u"IconFadeOutRightDone",
    u"TextTransInLeftStart",   u"TextTransInLeftEnd",   u"TextTransInLeftDone",
    u"TextTransOutLeftStart",  u"TextTransOutLeftEnd",  u"TextTransOutLeftDone",
    u"TextTransInRightStart",  u"TextTransInRightEnd",  u"TextTransInRightDone",
    u"TextTransOutRightStart", u"TextTransOutRightEnd", u"TextTransOutRightDone",
};

// 0x825B3998. Reaching a transition's Done frame ends it: the box's first, else the text's.
void DialogDisplay_FinishTransition(DialogScene* scene, const char16_t* frame)
{
    const bool right = scene->isTopRight != 0;
    if (scene->boxState == 1)
    {
        if (WString_Compare(kDialogFrames[right ? 9 : 3], frame) == 0)
            scene->boxState = 2;
    }
    else if (scene->boxState == 3)
    {
        if (WString_Compare(kDialogFrames[right ? 12 : 6], frame) == 0)
            scene->boxState = 0;
    }
    else if (scene->textState == 1)
    {
        if (WString_Compare(kDialogFrames[right ? 21 : 15], frame) == 0)
            scene->textState = 2;
    }
    else if (scene->textState == 3)
    {
        if (WString_Compare(kDialogFrames[right ? 24 : 18], frame) == 0)
            scene->textState = 0;
    }
}

template <typename Scene>
int32_t CreateDialogScene(void* object, void** instance, int32_t sceneIndex)
{
    *instance = nullptr;
    auto* const scene = new Scene(sceneIndex);
    if (!scene)
        return static_cast<int32_t>(0x8007000Eu);
    scene->object = object;
    *instance = scene;
    return 0;
}
} // namespace

// 0x825B3078
DialogScene::DialogScene(int32_t sceneIndex) : UIScene(sceneIndex)
{
    horizontalAlign = 2;
    verticalAlign = 2;
}

// 0x825B3170
// 0x825B3120 is DialogScene's deleting dtor: the destructor, then Mem_Free.
DialogScene::~DialogScene()
{
    if (maskTexture)
    {
        Asset_Release(maskTexture);
        maskTexture = nullptr;
    }
    if (modelView)
        Mem_Free(modelView);
}

// 0x825B31D8. Finds its elements, sets the bubble typing and shows the model on the side isTopRight picks.
int32_t DialogScene::OnInit(const void* data)
{
    const auto& params = *static_cast<const DialogSceneParams*>(data);
    void* text = nullptr;
    XuiElementGetChildById(object, u"dialogBackground", &box);
    XuiElementGetChildById(object, u"background2", &topRightBox);
    XuiElementGetChildById(object, u"dialogText", &text);
    XuiElementGetChildById(object, u"dialogModelLeft", &modelLeft);
    XuiElementGetChildById(object, u"dialogModelRight", &modelRight);
    XuiElementGetChildById(object, u"dialogContinueIcon", &continueIcon);
    XuiElementGetChildById(object, u"scrollUpArrow", &scrollUpArrow);
    XuiElementGetChildById(object, u"scrollDownArrow", &scrollDownArrow);
    speechBubble = SpeechBubble_FromObject(text);
    usesSceneStacks = static_cast<int32_t>(params.joinsSceneStack);
    SpeechBubbleText start{};
    start.text = u"";
    start.unk0C = 3;
    SpeechBubbleTyping typing{};
    typing.typeFraction = 0.05f;
    typing.startStepDelay = 4.0f;
    typing.startEraseDelay = 4.0f;
    typing.growsToText = static_cast<int32_t>(params.growsToText);
    SpeechBubble_SetTyping(speechBubble, &start, &typing);
    textState = 0;
    boxState = 0;
    isTopRight = params.isTopRight;
    showsContinue = static_cast<int32_t>(params.showsContinue);
    XuiElementSetShow(modelRight, isTopRight);
    XuiElementSetShow(modelLeft, isTopRight == 0);
    hasFocus = 0;
    UIScene_UnregisterFocus(this);
    mayShowContinue = hasFocus || (showsContinue && !isTopRight);
    growsToText = static_cast<int32_t>(params.growsToText);
    XuiClassDynamicTexture* const texture = XuiClass_DynamicTexture_c_FromHandle(isTopRight ? modelRight : modelLeft);
    AssetId mask{};
    NamedAssets_Find("dialogueMaskTexture", &mask);
    maskTexture = Asset_Get(&mask, 0);
    texture->maskTexture = maskTexture;
    modelView = DialogSceneView_Create(texture, nullptr, nullptr, 0.0f, nullptr, nullptr);
    return 1;
}

// 0x825B33E8. Follows the timelines, types the text, fades the model and eases the box toward its measured size.
void DialogScene::Update(float frameTime)
{
    XuiTimeline* timeline = nullptr;
    if (XuiElementGetTimeline(object, &timeline) >= 0 && timeline->reachedFrame >= 0)
        DialogDisplay_FinishTransition(this, timeline->namedFrames[timeline->reachedFrame].name);
    if (!framesFound)
    {
        framesFound = 1;
        for (int i = 0; i < kDialogFrameCount; ++i)
        {
            if (XuiElementFindNamedFrame(object, kDialogFrames[i], &frames[i]) < 0)
            {
                framesFound = 0;
                break;
            }
        }
    }
    if (textState == 2)
        SpeechBubble_Update(speechBubble, frameTime);
    if (fadeTime > 0.0f)
    {
        const float left = std::max(fadeTime - frameTime, 0.0f);
        fadeTime = left;
        float opacity;
        if (callbackPending)
        {
            opacity = left * kModelFadeRate;
            if (left == 0.0f)
            {
                onFadedOut(dialog, line);
                callbackPending = 0;
                fadeTime = kCallbackFadeTime;
            }
        }
        else
        {
            opacity = 1.0f - left * kModelFadeRate;
        }
        XuiElementSetOpacity(isTopRight ? modelRight : modelLeft, opacity);
    }
    const SpeechBubble* const bubble = speechBubble;
    const bool waiting = bubble->isErased && bubble->isTyping;
    XuiElementSetShow(scrollDownArrow, waiting && !growsToText && textState == 2 && boxState == 2);
    XuiElementSetShow(continueIcon, mayShowContinue && bubble->allowsPrompt);
    if (targetGrowth == growth)
        return;
    float step = targetGrowth - growth;
    if (step > kResizeStepLimit || step < -kResizeStepLimit)
        step *= kResizeStepFraction;
    void* const box = isTopRight ? topRightBox : this->box;
    float width = 0.0f;
    float height = 0.0f;
    XuiSend_XM_GET_BOUNDS(box, &width, &height);
    float textWidth = 0.0f;
    float textHeight = 0.0f;
    XuiSend_XM_GET_BOUNDS(speechBubble->object, &textWidth, &textHeight);
    Vec4 position{};
    XuiElementGetPosition(speechBubble->object, &position);
    growth += step;
    if (!isTopRight)
        position.y -= step;
    XuiElementSetBounds(box, width, height + step);
    XuiElement_SetPositionFromHandle(speechBubble->object, &position);
    XuiElementSetBounds(speechBubble->object, textWidth, textHeight + step);
}

// 0x825B2E70
int32_t Ingame_DialogDisplay_c_CreateInstance(void* object, void** instance)
{
    return CreateDialogScene<DialogDisplay>(object, instance, kIngameDialogScene);
}

// 0x825B2F00
int32_t Frontend_DialogDisplay_c_CreateInstance(void* object, void** instance)
{
    return CreateDialogScene<DialogDisplay>(object, instance, kFrontendDialogScene);
}

// 0x825B2F90
int32_t Frontend_MultiPlayer_MenuTipsDialog_c_CreateInstance(void* object, void** instance)
{
    return CreateDialogScene<DialogDisplay>(object, instance, kMenuTipsDialogScene);
}

// 0x825B3AD0
void Ingame_DialogDisplay_c_RegisterClasses()
{
    const auto registerScene = [](const char16_t* name, int32_t (*create)(void*, void**), void*& nameClass,
                                  void*& baseClass) {
        XuiClassInfo info{};
        info.name = name;
        info.baseName = u"XuiScene";
        info.objectProc = XuiCpp_ObjectProc;
        info.create = create;
        info.destroy = XuiCppScene_DestroyInstance;
        void* handle = nullptr;
        XuiRegisterClass(&info, &handle);
        nameClass = XuiFindClass(name);
        baseClass = XuiFindClass(u"XuiScene");
    };
    registerScene(u"Ingame_DialogDisplay_c", Ingame_DialogDisplay_c_CreateInstance, g_ingameDialogClass, g_ingameDialogBaseClass);
    registerScene(u"Frontend_DialogDisplay_c", Frontend_DialogDisplay_c_CreateInstance, g_frontendDialogClass,
                  g_frontendDialogBaseClass);
    registerScene(u"Frontend_MultiPlayer_MenuTipsDialog_c", Frontend_MultiPlayer_MenuTipsDialog_c_CreateInstance,
                  g_menuTipsDialogClass, g_menuTipsDialogBaseClass);
}

void* g_crossHairBaseClass;    // 0x82E1086C
void* g_crossHairClass;        // 0x82E10870
void* g_vehicleDialsBaseClass; // 0x82E10874
void* g_vehicleDialsClass;     // 0x82E10878

// 0x825D7520 is VehicleDials' deleting dtor: UIScene's destructor, then Mem_Free.
// 0x825D7758 is CrossHair's deleting dtor, the same.

// 0x825D7578. Finds the dials and hides both.
int32_t VehicleDials::OnInit(const void*)
{
    XuiElementGetChildById(object, u"ammoDial", &ammoDial);
    XuiElementGetChildById(object, u"fuelDial", &fuelDial);
    showsFuel = 1;
    VehicleDials_SetFuelVisible(this, 0);
    showsAmmo = 1;
    VehicleDials_SetAmmoVisible(this, 0);
    usesSceneStacks = 0;
    return 1;
}

// 0x825D75F0
void* VehicleDials::SaveState()
{
    auto* const state = static_cast<VehicleDialsState*>(Mem_Alloc(sizeof(VehicleDialsState)));
    state->sceneIndex = sceneIndex;
    state->showsFuel = showsFuel;
    state->showsAmmo = showsAmmo;
    return state;
}

// 0x825D7640
void VehicleDials::RestoreState(const void* state)
{
    const auto* const saved = static_cast<const VehicleDialsState*>(state);
    VehicleDials_SetFuelVisible(this, saved->showsFuel);
    VehicleDials_SetAmmoVisible(this, saved->showsAmmo);
}

// 0x825D7688
void VehicleDials_SetFuelVisible(VehicleDials* dials, int32_t show)
{
    if ((dials->showsFuel != 0) == (show != 0))
        return;
    XuiElementSetShow(dials->fuelDial, show);
    dials->showsFuel = show;
}

// 0x825D76F0
void VehicleDials_SetAmmoVisible(VehicleDials* dials, int32_t show)
{
    if ((dials->showsAmmo != 0) == (show != 0))
        return;
    XuiElementSetShow(dials->ammoDial, show);
    dials->showsAmmo = show;
}

// 0x825D7408
int32_t VehicleDials_c_CreateInstance(void* object, void** instance)
{
    *instance = nullptr;
    auto* const scene = new VehicleDials();
    if (!scene)
        return static_cast<int32_t>(0x8007000Eu);
    scene->object = object;
    *instance = scene;
    return 0;
}

// 0x825D7490
int32_t CrossHair_c_CreateInstance(void* object, void** instance)
{
    *instance = nullptr;
    auto* const scene = new CrossHair();
    if (!scene)
        return static_cast<int32_t>(0x8007000Eu);
    scene->object = object;
    *instance = scene;
    return 0;
}

// 0x825D77B0
void VehicleDials_c_RegisterClasses()
{
    const auto registerScene = [](const char16_t* name, int32_t (*create)(void*, void**), void*& nameClass,
                                  void*& baseClass) {
        XuiClassInfo info{};
        info.name = name;
        info.baseName = u"XuiScene";
        info.objectProc = XuiCpp_ObjectProc;
        info.create = create;
        info.destroy = XuiCppScene_DestroyInstance;
        void* handle = nullptr;
        XuiRegisterClass(&info, &handle);
        nameClass = XuiFindClass(name);
        baseClass = XuiFindClass(u"XuiScene");
    };
    registerScene(u"VehicleDials_c", VehicleDials_c_CreateInstance, g_vehicleDialsClass, g_vehicleDialsBaseClass);
    registerScene(u"CrossHair_c", CrossHair_c_CreateInstance, g_crossHairClass, g_crossHairBaseClass);
}

// 0x82554B28. Plays sound effect 2 and opens the box unless it's opening or open.
void DialogSpeechBox_OpenBox(DialogSpeechBox* box, Profile* player, bool first)
{
    DialogScene* const scene = DialogSpeechBox_Scene(box, player, first);
    if (!scene)
        return;
    if (g_ingameCues[2])
        Audio_PlayCueHash(&g_ingameCues[2], 0, kBoxCueVolume);
    if (scene->boxState == 0 || scene->boxState == 3)
    {
        if (scene->isTopRight)
            DialogDisplay_PlayTimeline(scene, 7, 8);
        else
            DialogDisplay_PlayTimeline(scene, 1, 2);
        scene->boxState = 1;
    }
}

// 0x82554C00. Empties the text, shows it unless it's showing or shown, and plays sound effect 0.
void DialogSpeechBox_ShowText(DialogSpeechBox* box, Profile* player, bool first)
{
    DialogScene* const scene = DialogSpeechBox_Scene(box, player, first);
    if (!scene)
        return;
    SpeechBubble_SetText(scene->speechBubble, u"", 1, 1);
    if (scene->textState == 0 || scene->textState == 3)
    {
        if (scene->isTopRight)
            DialogDisplay_PlayTimeline(scene, 19, 20);
        else
            DialogDisplay_PlayTimeline(scene, 13, 14);
        scene->textState = 1;
    }
    if (g_ingameCues[0])
        Audio_PlayCueHash(&g_ingameCues[0], 0, kBoxCueVolume);
}

// 0x82554DC0. Plays sound effect 1 and clears the text while it's showing or shown.
void DialogSpeechBox_HideText(DialogSpeechBox* box, Profile* player, bool first)
{
    DialogScene* const scene = DialogSpeechBox_Scene(box, player, first);
    if (!scene)
        return;
    if (g_ingameCues[1])
        Audio_PlayCueHash(&g_ingameCues[1], 0, kBoxCueVolume);
    if (scene->growsToText)
        scene->targetGrowth = 0.0f;
    if (scene->textState > 0 && scene->textState <= 2)
    {
        if (scene->isTopRight)
            DialogDisplay_PlayTimeline(scene, 22, 23);
        else
            DialogDisplay_PlayTimeline(scene, 16, 17);
        scene->textState = 3;
    }
}

// 0x82554FA8. Gives the box's scene the focus or takes it away.
void DialogSpeechBox_SetFocus(DialogSpeechBox* box, Profile* player, bool first, int32_t focus)
{
    DialogScene* const scene = DialogSpeechBox_Scene(box, player, first);
    if (!scene || focus == scene->hasFocus)
        return;
    scene->hasFocus = focus;
    if (focus)
        UIScene_RegisterFocus(scene);
    else
        UIScene_UnregisterFocus(scene);
    scene->mayShowContinue = scene->hasFocus || (scene->showsContinue && !scene->isTopRight);
}

// 0x82554CF0. Closes the box while it's opening or open, then plays sound effect 3.
void DialogSpeechBox_CloseBox(DialogSpeechBox* box, Profile* player, bool first)
{
    DialogScene* const scene = DialogSpeechBox_Scene(box, player, first);
    if (!scene)
        return;
    if (scene->boxState > 0 && scene->boxState <= 2)
    {
        if (scene->isTopRight)
            DialogDisplay_PlayTimeline(scene, 10, 11);
        else
            DialogDisplay_PlayTimeline(scene, 4, 5);
        scene->boxState = 3;
    }
    if (g_ingameCues[3])
        Audio_PlayCueHash(&g_ingameCues[3], 0, kBoxCueVolume);
}

// 0x823B9580
UIScene* IngameView_GetCountdownScene(ViewportLayoutStack* owner, Profile* player)
{
    return ButtonMenuScene(owner, player, kCountdown);
}

// 0x823B90A0. Closing the last open countdown also lowers the holder scene's hideCount.
void IngameView_HideCountdown(ViewportLayoutStack* owner, Profile* player, int32_t destroy)
{
    ViewportLayoutEntry* const top = TopEntry(owner);
    if (!player || !top)
        return;
    IngameView* const view = IngameView_FromPlayer(owner, top, player);
    if (!view)
        return;
    if (IngameView_GetCountdownScene(owner, player) && --view->crossHairHideCount == 0 &&
        view->sceneIds[kCountdownHeld] != kNoScene)
    {
        if (void* const object = App_FindScene(view->app, view->sceneIds[kCountdownHeld]))
            --UIScene_FromObject(object)->hideCount;
    }
    UIScene_CloseSceneHandle(view, &view->sceneIds[kCountdown], destroy);
}

// 0x823B8AC8. The Xbox doesn't check for an empty stack before IngameView_FromPlayer reads the entry.
void IngameView_ShowCountdown(ViewportLayoutStack* owner, Profile* player, const ChallengeCountdownParams* params)
{
    ViewportLayoutEntry* const top = TopEntry(owner);
    if (!player)
        return;
    IngameView* const view = IngameView_FromPlayer(owner, top, player);
    if (!view)
        return;
    uint32_t style = 0;
    const int32_t kind = params->state;
    if (kind >= 1 && kind <= 3)
        style = 1;
    else if ((kind >= 4 && kind <= 5) || (kind >= 7 && kind <= 9))
        style = 2;
    else if (kind == 6)
        style = 3;
    UIScene_LoadChildSceneIfNeeded(view, u"Container_Countdown", kCountdownSceneIndex, &view->sceneIds[kCountdown],
                                   player, view->countdownHideCount, params, style, style);
    IngameView_HoldCrossHairHidden(view, true);
}

// 0x825B2A58. The first countdown raises the holder scene's hideCount and the last lowers it.
void IngameView_HoldCrossHairHidden(IngameView* view, bool raise)
{
    view->crossHairHideCount += raise ? 1 : -1;
    if (view->crossHairHideCount != (raise ? 1 : 0) || view->sceneIds[kCountdownHeld] == kNoScene)
        return;
    if (void* const object = App_FindScene(view->app, view->sceneIds[kCountdownHeld]))
        UIScene_FromObject(object)->hideCount += raise ? 1 : -1;
}

namespace
{
constexpr int kLoadVehicle = 5;       // IngameView::sceneIds index, 0xD4
constexpr int kLoadVehicleHeld = 6; // 0xD8
constexpr int kComponentInfoHeld = 18; // 0x108
constexpr int kComponentInfo = 21;      // 0x114
constexpr int kScoreTimeAward = 17;     // 0x104
constexpr int kGarageScene = 0; // 0xC0
constexpr int kFullViewport = 24; // 0x120
constexpr int32_t kLoadVehicleSceneIndex = 14;
constexpr int32_t kComponentInfoSceneIndex = 18;
constexpr int32_t kLoadVehicleOpenSound = 6;

// The first of a count raises the scene's hideCount and the last lowers it.
void HoldScene(IngameView* view, int32_t& count, uint32_t sceneId, bool raise)
{
    count += raise ? 1 : -1;
    if (count != (raise ? 1 : 0) || sceneId == kNoScene)
        return;
    if (void* const object = App_FindScene(view->app, sceneId))
        UIScene_FromObject(object)->hideCount += raise ? 1 : -1;
}
} // namespace

// 0x825B29C8
void IngameView_HoldGarageHidden(IngameView* view, bool raise)
{
    HoldScene(view, view->garageHideCount, view->sceneIds[kGarageScene], raise);
}

// 0x825B2AE8
void IngameView_HoldFullViewportHidden(IngameView* view, bool raise)
{
    HoldScene(view, view->fullViewportHideCount, view->sceneIds[kFullViewport], raise);
}

// 0x823B8C38. The Xbox doesn't check for an empty stack before IngameView_FromPlayer reads the entry.
void IngameView_ShowComponentInfo(ViewportLayoutStack* owner, Profile* player, const ComponentInfoParams* params)
{
    ViewportLayoutEntry* const top = TopEntry(owner);
    if (!player)
        return;
    IngameView* const view = IngameView_FromPlayer(owner, top, player);
    if (!view)
        return;
    uint32_t style = 1;
    if (params->listsSettings)
        style = 2;
    else if (params->canToggleClass || params->canPick)
        style = 3;
    UIScene_LoadChildSceneIfNeeded(view, u"Container_ComponentInfo", kComponentInfoSceneIndex,
                                   &view->sceneIds[kComponentInfo], player, view->componentInfoHideCount, params, style, style);
    IngameView_HoldGarageHidden(view, true);
    HoldScene(view, view->editorDisplayHideCount, view->sceneIds[kComponentInfoHeld], true);
    IngameView_HoldFullViewportHidden(view, true);
    HoldScene(view, view->previewerHideCount, view->previewerSceneId, true);
}

// 0x823B9308. Lowers what IngameView_ShowComponentInfo raised while the scene is up, then closes it.
void IngameView_HideComponentInfo(ViewportLayoutStack* owner, Profile* player)
{
    ViewportLayoutEntry* const top = TopEntry(owner);
    if (!player || !top)
        return;
    IngameView* const view = IngameView_FromPlayer(owner, top, player);
    if (!view)
        return;
    if (IngameView_GetComponentInfoScene(owner, player))
    {
        IngameView_HoldGarageHidden(view, false);
        HoldScene(view, view->editorDisplayHideCount, view->sceneIds[kComponentInfoHeld], false);
        IngameView_HoldFullViewportHidden(view, false);
        HoldScene(view, view->previewerHideCount, view->previewerSceneId, false);
    }
    UIScene_CloseSceneHandle(view, &view->sceneIds[kComponentInfo], 0);
}

// 0x823B96E0
UIScene* IngameView_GetLoadVehicleScene(ViewportLayoutStack* owner, Profile* player)
{
    return ButtonMenuScene(owner, player, kLoadVehicle);
}

// 0x823B9F20
UIScene* IngameView_GetComponentInfoScene(ViewportLayoutStack* owner, Profile* player)
{
    return ButtonMenuScene(owner, player, kComponentInfo);
}

// 0x823B9D10
UIScene* IngameView_GetScoreTimeAwardScene(ViewportLayoutStack* owner, Profile* player)
{
    return ButtonMenuScene(owner, player, kScoreTimeAward);
}

// 0x825CBD30. Adds the bonus to the award's, shows it signed and plays the timeline.
void ScoreTimeAwardScene_AddTimeBonus(ScoreTimeAwardScene* scene, float bonus)
{
    constexpr int32_t kBonusSound = 0;
    constexpr int32_t kPenaltySound = 5;
    char16_t text[2048] = {};
    Audio_PlayCueFromTable(g_frontendSounds, bonus > 0.0f ? kBonusSound : kPenaltySound);
    scene->timeTotal += bonus;
    scene->timePlaying = 1;
    WString_Printf(text, 2048, scene->timeTotal < 0.0f ? u"%.0f" : u"+%.0f", static_cast<double>(scene->timeTotal));
    XuiTextElement_SetText(scene->timeBonusText, text);
    if (scene->framesFound)
        XuiElementPlayTimeline(scene->object, scene->frames[3], scene->frames[3], scene->frames[4], 0, 0);
}

// 0x825CBC28. Adds the score to the award's, shows it signed and plays the timeline.
void ScoreTimeAwardScene_AddScoreBonus(ScoreTimeAwardScene* scene, int32_t score)
{
    constexpr int32_t kBonusSound = 0;
    constexpr int32_t kPenaltySound = 5;
    char16_t text[2048] = {};
    Audio_PlayCueFromTable(g_frontendSounds, score > 0 ? kBonusSound : kPenaltySound);
    scene->scoreTotal += score;
    scene->scorePlaying = 1;
    WString_Printf(text, 2048, scene->scoreTotal < 0 ? u"%d" : u"+%d", scene->scoreTotal);
    XuiTextElement_SetText(scene->scoreBonusText, text);
    if (scene->framesFound)
        XuiElementPlayTimeline(scene->object, scene->frames[0], scene->frames[0], scene->frames[1], 0, 0);
}

namespace
{
constexpr int kScoreDoneFrame = 2;
constexpr int kTimeDoneFrame = 5;

// The table at 0x82D8B440: the award's named frames, found into ScoreTimeAwardScene::frames.
const char16_t* const kScoreTimeAwardFrames[kScoreTimeAwardFrameCount] = {
    u"AwardBonusScoreStart", u"AwardBonusScoreEnd", u"AwardBonusScoreDone",
    u"AwardBonusTimeStart",  u"AwardBonusTimeEnd",  u"AwardBonusTimeDone",
};
} // namespace

// 0x825CB9C8
int32_t ScoreTimeAward_c_CreateInstance(void* object, void** instance)
{
    *instance = nullptr;
    auto* const scene = new ScoreTimeAwardScene();
    if (!scene)
        return static_cast<int32_t>(0x8007000Eu);
    scene->object = object;
    *instance = scene;
    return 0;
}

// 0x825CBA50 is ScoreTimeAward's deleting dtor: UIScene's, then Mem_Free.

// 0x825CBAA8
int32_t ScoreTimeAwardScene::OnInit(const void*)
{
    XuiElementGetChildById(object, u"scoreBonusText", &scoreBonusText);
    XuiElementGetChildById(object, u"timeBonusText", &timeBonusText);
    scoreTotal = 0;
    scorePlaying = 0;
    timePlaying = 0;
    timeTotal = 0.0f;
    usesSceneStacks = 0;
    return 1;
}

// 0x825CBB20. Finds the named frames once; a timeline reaching its done frame clears what it showed.
void ScoreTimeAwardScene::Update(float)
{
    if (!framesFound)
    {
        framesFound = 1;
        for (int i = 0; i < kScoreTimeAwardFrameCount; ++i)
        {
            if (XuiElementFindNamedFrame(object, kScoreTimeAwardFrames[i], &frames[i]) < 0)
            {
                framesFound = 0;
                break;
            }
        }
    }
    if (!framesFound)
        return;
    XuiTimeline* timeline = nullptr;
    if (XuiElementGetTimeline(object, &timeline) < 0 || timeline->reachedFrame < 0)
        return;
    const char16_t* const frame = timeline->namedFrames[timeline->reachedFrame].name;
    if (scorePlaying)
    {
        if (WString_Compare(kScoreTimeAwardFrames[kScoreDoneFrame], frame) == 0)
        {
            scoreTotal = 0;
            scorePlaying = 0;
        }
    }
    else if (timePlaying)
    {
        if (WString_Compare(kScoreTimeAwardFrames[kTimeDoneFrame], frame) == 0)
        {
            timePlaying = 0;
            timeTotal = 0.0f;
        }
    }
}

// 0x823BA130
UIScene* IngameView_GetFullViewportScene(ViewportLayoutStack* owner, Profile* player)
{
    return ButtonMenuScene(owner, player, kFullViewport);
}

namespace
{
constexpr int kFullViewportHeld = 2;   // IngameView::sceneIds index, 0xC8
constexpr int kFullViewportHeldHealth = 23; // 0x11C
constexpr int32_t kFullViewportSceneIndices[19] = {0x21, 0x23, 0x22, 0x24, 0x25, 0x32, 0x4B, 0x26, 0x27, 0x28,
                                                   0x29, 0x2A, 0x2B, 0x2C, 0x2D, 0x2E, 0x2F, 0x30, 0x31};
constexpr int32_t kFullViewportDefaultSceneIndex = 0x6B;
} // namespace

// 0x823B8970. Opens the full viewport scene for the player, holding up the scenes under it.
// The Xbox doesn't check for an empty stack before IngameView_FromPlayer reads the entry.
void IngameView_ShowFullViewport(ViewportLayoutStack* owner, const void* sceneData, int32_t sceneIndex, Profile* player)
{
    ViewportLayoutEntry* const top = TopEntry(owner);
    if (!player)
        return;
    IngameView* const view = IngameView_FromPlayer(owner, top, player);
    if (!view)
        return;
    UIScene_LoadChildSceneIfNeeded(view, u"Container_FullViewport", sceneIndex, &view->sceneIds[kFullViewport],
                                   player, view->fullViewportHideCount, sceneData, 0, 0);
    HoldScene(view, view->vehicleDialsHideCount, view->sceneIds[kFullViewportHeld], true);
    IngameView_HoldCrossHairHidden(view, true);
    HoldScene(view, view->hudIndicatorsHideCount, view->sceneIds[kHudIndicators], true);
    HoldScene(view, view->healthIndicatorHideCount, view->sceneIds[kFullViewportHeldHealth], true);
}

// 0x823B8F38. Lets the held scenes go and closes the player's full viewport scene.
void IngameView_HideFullViewport(ViewportLayoutStack* owner, Profile* player)
{
    ViewportLayoutEntry* const top = TopEntry(owner);
    if (!player || !top)
        return;
    IngameView* const view = IngameView_FromPlayer(owner, top, player);
    if (!view)
        return;
    HoldScene(view, view->vehicleDialsHideCount, view->sceneIds[kFullViewportHeld], false);
    IngameView_HoldCrossHairHidden(view, false);
    HoldScene(view, view->hudIndicatorsHideCount, view->sceneIds[kHudIndicators], false);
    HoldScene(view, view->healthIndicatorHideCount, view->sceneIds[kFullViewportHeldHealth], false);
    UIScene_CloseSceneHandle(view, &view->sceneIds[kFullViewport], 0);
}

// 0x825559A0. The full viewport scene index for 0 to 18; the Xbox has no bound check.
int32_t IngameView_GetFullViewportSceneIndex(uint32_t index)
{
    return index < std::size(kFullViewportSceneIndices) ? kFullViewportSceneIndices[index]
                                                         : kFullViewportDefaultSceneIndex;
}

// 0x82555850. Shows the full viewport scene for the index, 0x6B past 18, for the player.
void IngameView_ShowFullViewportByIndex(Profile* player, uint32_t index, const void* sceneData)
{
    const int32_t sceneIndex = index > 18 ? kFullViewportDefaultSceneIndex : kFullViewportSceneIndices[index];
    IngameView_ShowFullViewport(g_app->layoutStack, sceneData, sceneIndex, player);
}

namespace
{
constexpr int kChallengeStart = 6; // IngameView::sceneIds index, 0xD8; the load-vehicle display holds the same scene up
constexpr int32_t kChallengeStartSceneIndex = 57;
constexpr int32_t kChallengeStartOpenSound = 6;
} // namespace

// 0x823B9790
UIScene* IngameView_GetChallengeStartScene(ViewportLayoutStack* owner, Profile* player)
{
    return ButtonMenuScene(owner, player, kChallengeStart);
}

// 0x82553448. Opens the challenge start display for the player, then sets its challenge and vehicle.
// The Xbox doesn't check for an empty stack before IngameView_FromPlayer reads the entry.
void IngameView_ShowChallengeStart(Profile* player, const AssetId* challenge, const AssetId* vehicle, bool queuesDialog)
{
    ViewportLayoutStack* const owner = g_app->layoutStack;
    ViewportLayoutEntry* const top = TopEntry(owner);
    if (player)
    {
        if (IngameView* const view = IngameView_FromPlayer(owner, top, player))
        {
            const uint32_t demo = g_demoFlag[0] != 0;
            UIScene_LoadChildSceneIfNeeded(view, u"Container_ChallengeStart", kChallengeStartSceneIndex,
                                           &view->sceneIds[kChallengeStart], player, view->challengeStartHideCount, nullptr, demo, demo);
        }
    }
    auto* const display =
        static_cast<ChallengeStartDisplay*>(IngameView_GetChallengeStartScene(g_app->layoutStack, player));
    if (!display)
        return;
    Audio_PlayCueFromTable(g_frontendSounds, kChallengeStartOpenSound);
    if (g_isOnline && vehicle && *vehicle)
        display->vehicle = *vehicle;
    ChallengeStartDisplay_c_SetChallenge(display, challenge, queuesDialog);
    if (vehicle)
        ChallengeStartDisplay_c_SetSelectedVehicle(display, vehicle, 0, 0);
}

// 0x82553560. With endRound set it first ends the frontend world's game round, then closes the player's
// challenge start display.
void IngameView_HideChallengeStart(Profile* player, int32_t queuesDialog, int32_t respawn, int32_t endRound)
{
    if (g_uiWorld && endRound)
        LevelGame_Abandon(g_uiWorld->level, queuesDialog, respawn);
    if (player)
    {
        if (auto* const display =
                static_cast<ChallengeStartDisplay*>(IngameView_GetChallengeStartScene(g_app->layoutStack, player)))
            display->isHidden = 1;
    }
    ViewportLayoutStack* const owner = g_app->layoutStack;
    ViewportLayoutEntry* const top = TopEntry(owner);
    if (!player || !top)
        return;
    IngameView* const view = IngameView_FromPlayer(owner, top, player);
    if (!view)
        return;
    IngameView_GetChallengeStartScene(owner, player);
    UIScene_CloseSceneHandle(view, &view->sceneIds[kChallengeStart], 0);
}

// 0x82555940. The first player's full viewport scene while it shows the scene index, else null.
UIScene* IngameView_FindFullViewportScene(int32_t sceneIndex)
{
    UIScene* const scene = IngameView_GetFullViewportScene(g_app->layoutStack, g_session.players[0]);
    return scene && scene->sceneIndex == sceneIndex ? scene : nullptr;
}

// 0x82559D48. Opens the load-vehicle display with its button menu, then puts it in the mode.
// The Xbox doesn't check for an empty stack before IngameView_FromPlayer reads the entry.
void IngameView_ShowLoadVehicle(Profile* player, LoadVehicleCallback callback, void* callbackData, uint32_t mode,
                                const uint32_t* firstVehicle, int32_t saveSize)
{
    IngameView_ShowButtonMenu(player, CameraSystem_IsSplitScreen() ? 2 : 4);
    ViewportLayoutStack* const owner = g_app->layoutStack;
    ViewportLayoutEntry* const top = TopEntry(owner);
    if (player)
    {
        if (IngameView* const view = IngameView_FromPlayer(owner, top, player))
        {
            UIScene_LoadChildSceneIfNeeded(view, u"Container_LoadVehicle", kLoadVehicleSceneIndex,
                                           &view->sceneIds[kLoadVehicle], player, view->loadVehicleHideCount, nullptr, 0, 0);
            IngameView_HoldGarageHidden(view, true);
            HoldScene(view, view->challengeStartHideCount, view->sceneIds[kLoadVehicleHeld], true);
            IngameView_HoldFullViewportHidden(view, true);
        }
    }
    UIScene* const scene = IngameView_GetLoadVehicleScene(g_app->layoutStack, player);
    if (!scene)
        return;
    Audio_PlayCueFromTable(g_frontendSounds, kLoadVehicleOpenSound);
    auto* const display = static_cast<IngameLoadVehicleDisplay*>(scene);
    IngameLoadVehicleDisplay_c_SetMenuMode(display, mode, firstVehicle, saveSize);
    display->callback = callback;
    display->callbackData = callbackData;
    display->holdsWorldGroups = 0;
}

// 0x823B9200. Lets go of what showing the load-vehicle display held, then closes it.
void IngameView_HideLoadVehicle(ViewportLayoutStack* owner, Profile* player)
{
    ViewportLayoutEntry* const top = TopEntry(owner);
    if (!player || !top)
        return;
    IngameView* const view = IngameView_FromPlayer(owner, top, player);
    if (!view)
        return;
    if (IngameView_GetLoadVehicleScene(owner, player))
    {
        IngameView_HoldGarageHidden(view, false);
        HoldScene(view, view->challengeStartHideCount, view->sceneIds[kLoadVehicleHeld], false);
        IngameView_HoldFullViewportHidden(view, false);
    }
    UIScene_CloseSceneHandle(view, &view->sceneIds[kLoadVehicle], 0);
}

// 0x82559EA8. Closes the load-vehicle display and its button menu.
void IngameView_CloseLoadVehicle(Profile* player)
{
    IngameView_HideButtonMenu(player, CameraSystem_IsSplitScreen() ? 2 : 4, 0);
    IngameView_HideLoadVehicle(g_app->layoutStack, player);
}

// 0x823BA3F0
UIScene* IngameView_GetNotesDisplayScene(ViewportLayoutStack* owner, Profile* player)
{
    return ButtonMenuScene(owner, player, kNotesDisplay);
}

namespace
{
constexpr int kFinishPositions = 29; // IngameView::sceneIds index, 0x134
constexpr int32_t kFinishPositionsSceneIndex = 90;
constexpr uint32_t kFinishPositionsScoreStyle = 8;
} // namespace

// 0x823BA4A0
UIScene* IngameView_GetFinishPositionsScene(ViewportLayoutStack* owner, Profile* player)
{
    return ButtonMenuScene(owner, player, kFinishPositions);
}

// 0x82555070. The rows and whether they show scores go to the scene, and pick its style too.
void IngameView_ShowFinishPositions(Profile* player, int32_t rows, bool scores)
{
    ViewportLayoutStack* const owner = g_app->layoutStack;
    ViewportLayoutEntry* const top = TopEntry(owner);
    if (!player)
        return;
    IngameView* const view = IngameView_FromPlayer(owner, top, player);
    if (!view)
        return;
    const FinishPositionsParams params{rows, scores};
    const uint32_t style = static_cast<uint32_t>(rows) + (scores ? kFinishPositionsScoreStyle : 0);
    UIScene_LoadChildSceneIfNeeded(view, u"Container_FinishPositions", kFinishPositionsSceneIndex,
                                   &view->sceneIds[kFinishPositions], player, view->finishPositionsHideCount, &params, style, style);
}

// 0x82555128. The Xbox looks the scene up first and drops what it finds.
void IngameView_HideFinishPositions(Profile* player)
{
    ViewportLayoutStack* const owner = g_app->layoutStack;
    ViewportLayoutEntry* const top = TopEntry(owner);
    if (!player || !top)
        return;
    IngameView* const view = IngameView_FromPlayer(owner, top, player);
    if (!view)
        return;
    IngameView_GetFinishPositionsScene(owner, player);
    UIScene_CloseSceneHandle(view, &view->sceneIds[kFinishPositions], 0);
}

// 0x82553E88. Closes the player's score and time and their award; for the first local player of a recording level
// it also stops the keyframes' extra records.
void IngameView_HideScoreTimeAward(Profile* player)
{
    for (int scene : {kChallengeScoreTime, kScoreTimeAward})
    {
        ViewportLayoutStack* const owner = g_app->layoutStack;
        ViewportLayoutEntry* const top = TopEntry(owner);
        if (!player || !top)
            continue;
        IngameView* const view = IngameView_FromPlayer(owner, top, player);
        if (!view)
            continue;
        if (scene == kChallengeScoreTime)
            IngameView_GetChallengeScoreTimeScene(owner, player);
        else
            IngameView_GetScoreTimeAwardScene(owner, player);
        UIScene_CloseSceneHandle(view, &view->sceneIds[scene], 0);
    }
    LevelScript* const script = Level_CurrentScript();
    if (script && script->keepsHandles && !script->isReplay && g_session.hasFirstPlayer && player == g_session.players[0])
        script->scoreTimeAward.isShown = 0;
}

// 0x82554828. An open display made with the same first three values counts on to the new one; else one opens.
// The Xbox doesn't check for an empty stack before IngameView_FromPlayer reads the entry.
void IngameView_ShowNotesDisplay(Profile* player, int32_t itemIcon, int32_t worldIcon, int32_t tokenIcon, int32_t cycleStep,
                                 int32_t cycleLength, int32_t total, int32_t before, int32_t after, float startDelay,
                                 float stayTime, float stepInterval, int32_t closesItself)
{
    ViewportLayoutStack* const owner = g_app->layoutStack;
    if (UIScene* const open = IngameView_GetNotesDisplayScene(owner, player))
    {
        auto* const scene = static_cast<NotesDisplay*>(open);
        if (itemIcon != scene->itemIcon || worldIcon != scene->worldIcon || tokenIcon != scene->tokenIcon)
            return;
        const int32_t from = scene->count;
        scene->stayTime = stayTime;
        scene->stepInterval = stepInterval;
        scene->targetCount = after;
        scene->halfwayCount = static_cast<int32_t>(std::nearbyint(static_cast<float>(after - from) * 0.5f +
                                                            static_cast<float>(from)));
        if (!closesItself)
            ++scene->holdCount;
        return;
    }
    NotesDisplayParams params{itemIcon, worldIcon, tokenIcon, cycleStep, cycleLength, total, startDelay, stayTime, stepInterval, closesItself, before, after};
    ViewportLayoutEntry* const top = TopEntry(owner);
    if (!player)
        return;
    IngameView* const view = IngameView_FromPlayer(owner, top, player);
    if (!view)
        return;
    UIScene_LoadChildSceneIfNeeded(view, u"Container_NotesDisplay", kNotesDisplaySceneIndex, &view->sceneIds[kNotesDisplay],
                                   player, view->notesDisplayHideCount, &params, 0, 0);
}

// 0x825549E8. The Xbox doesn't check for an empty stack's entry either.
void IngameView_HideNotesDisplay(Profile* player, int32_t close)
{
    ViewportLayoutStack* const owner = g_app->layoutStack;
    if (!close)
    {
        if (UIScene* const open = IngameView_GetNotesDisplayScene(owner, player))
            --static_cast<NotesDisplay*>(open)->holdCount;
        return;
    }
    ViewportLayoutEntry* const top = TopEntry(owner);
    if (!player || !top)
        return;
    if (IngameView* const view = IngameView_FromPlayer(owner, top, player))
    {
        IngameView_GetNotesDisplayScene(owner, player);
        UIScene_CloseSceneHandle(view, &view->sceneIds[kNotesDisplay], 0);
    }
}

// 0x823B9BB0
UIScene* IngameView_GetMsgBoxScene(ViewportLayoutStack* owner, Profile* player)
{
    return ButtonMenuScene(owner, player, kMsgBox);
}

// 0x823B8B98. The Xbox doesn't check for an empty stack before IngameView_FromPlayer reads the entry.
void IngameView_ShowMsgBox(ViewportLayoutStack* owner, Profile* player)
{
    ViewportLayoutEntry* const top = TopEntry(owner);
    if (!player)
        return;
    IngameView* const view = IngameView_FromPlayer(owner, top, player);
    if (!view)
        return;
    UIScene_LoadChildSceneIfNeeded(view, u"Container_MsgBox", kMsgBoxSceneIndex, &view->sceneIds[kMsgBox], player,
                                   view->msgBoxHideCount, nullptr, 0, 0);
    IngameView_HoldGarageHidden(view, true);
}

// 0x823B9B00
UIScene* IngameView_GetFullButtonMenu2Scene(ViewportLayoutStack* owner, Profile* player)
{
    return ButtonMenuScene(owner, player, kFullButtonMenu2);
}

// 0x82552F00. The first one shown raises the full button menu's hideCount.
// The Xbox doesn't check for an empty stack before IngameView_FromPlayer reads the entry.
void IngameView_ShowFullButtonMenu2(Profile* player, int32_t menus)
{
    ViewportLayoutStack* const owner = g_app->layoutStack;
    ViewportLayoutEntry* const top = TopEntry(owner);
    if (!player)
        return;
    IngameView* const view = IngameView_FromPlayer(owner, top, player);
    if (!view)
        return;
    top->showsSecondButtonMenu = 1;
    const int32_t params = menus;
    const uint32_t style = ButtonMenu_FlagToIndex(params);
    UIScene_LoadChildSceneIfNeeded(view, u"Container_FullButtonMenu2", kFullButtonMenu2SceneIndex,
                                   &view->sceneIds[kFullButtonMenu2], player, view->secondButtonMenuHideCount, &params, style, style);
    if (++view->buttonMenuHideCount == 1 && view->sceneIds[kFullButtonMenu] != kNoScene)
    {
        if (void* const object = App_FindScene(view->app, view->sceneIds[kFullButtonMenu]))
            ++UIScene_FromObject(object)->hideCount;
    }
}

// 0x82552FE8. Undoes what showing it raised, then closes it.
void IngameView_HideFullButtonMenu2(Profile* player, int32_t destroy)
{
    ViewportLayoutStack* const owner = g_app->layoutStack;
    ViewportLayoutEntry* const top = TopEntry(owner);
    if (!player || !top)
        return;
    IngameView* const view = IngameView_FromPlayer(owner, top, player);
    if (!view)
        return;
    if (top->showsSecondButtonMenu)
    {
        if (--view->buttonMenuHideCount == 0 && view->sceneIds[kFullButtonMenu] != kNoScene)
        {
            if (void* const object = App_FindScene(view->app, view->sceneIds[kFullButtonMenu]))
                --UIScene_FromObject(object)->hideCount;
        }
        top->showsSecondButtonMenu = 0;
    }
    UIScene_CloseSceneHandle(view, &view->sceneIds[kFullButtonMenu2], destroy);
}

namespace
{
FullButtonMenu* FullButtonMenu2_ForPlayer(Profile* player)
{
    return static_cast<FullButtonMenu*>(IngameView_GetFullButtonMenu2Scene(g_app->layoutStack, player));
}

void SetMenuLabel(FullButtonMenu* menu, const char* label, int element, int text, int hidden)
{
    FullButtonMenu_SetLabel(menu, label, &menu->buttons[element], &menu->labels[text], &menu->labelHidden[hidden]);
}
} // namespace

// 0x825530B8. Empties every label of the second full button menu, as ButtonBar_SetAllLabels lays them out.
void FullButtonMenu2_ClearAllTexts(Profile* player)
{
    FullButtonMenu* const menu = FullButtonMenu2_ForPlayer(player);
    if (!menu)
        return;
    SetMenuLabel(menu, "", 0, 8, 0);
    SetMenuLabel(menu, "", 0, 12, 0);
    SetMenuLabel(menu, "", 1, 7, 1);
    SetMenuLabel(menu, "", 1, 11, 1);
    SetMenuLabel(menu, "", 2, 6, 2);
    SetMenuLabel(menu, "", 2, 10, 2);
    SetMenuLabel(menu, "", 3, 5, 3);
    SetMenuLabel(menu, "", 3, 9, 3);
    SetMenuLabel(menu, "", 5, 3, 5);
    SetMenuLabel(menu, "", 4, 4, 4);
    SetMenuLabel(menu, "", 7, 1, 7);
    SetMenuLabel(menu, "", 6, 2, 6);
    SetMenuLabel(menu, "", 8, 0, 10);
    SetMenuLabel(menu, "", 9, 14, 8);
    SetMenuLabel(menu, "", 9, 13, 8);
}

// 0x82553288. Labels the second full button menu's A button.
void FullButtonMenu2_SetALabel(Profile* player, const char* label)
{
    if (FullButtonMenu* const menu = FullButtonMenu2_ForPlayer(player))
    {
        SetMenuLabel(menu, label, 0, 8, 0);
        SetMenuLabel(menu, label, 0, 12, 0);
    }
}

// 0x825532F8. Labels the second full button menu's B button.
void FullButtonMenu2_SetBLabel(Profile* player, const char* label)
{
    if (FullButtonMenu* const menu = FullButtonMenu2_ForPlayer(player))
    {
        SetMenuLabel(menu, label, 1, 7, 1);
        SetMenuLabel(menu, label, 1, 11, 1);
    }
}

namespace
{
// Opens the player's message box if it isn't open, and drops its old button menu.
void PrepareMsgBox(Profile* player)
{
    if (!IngameView_GetMsgBoxScene(g_app->layoutStack, player))
        IngameView_ShowMsgBox(g_app->layoutStack, player);
    IngameView_HideFullButtonMenu2(player, 1);
}

MessageBoxScene* MsgBox(Profile* player)
{
    return static_cast<MessageBoxScene*>(IngameView_GetMsgBoxScene(g_app->layoutStack, player));
}
} // namespace

// 0x8255A948. Shows the text in the player's message box, without buttons.
void IngameView_ShowMsgBoxText(Profile* player, const char16_t* text, MessageBoxTextSource source)
{
    PrepareMsgBox(player);
    if (MessageBoxScene* const box = MsgBox(player))
    {
        XuiTextElement_SetText(box->titleText, text);
        box->textSource = source;
        box->textSourceData = nullptr;
    }
}

// 0x8255A9D8. Shows the text with one button labelled from the label, on B when onB is set and on A otherwise.
void IngameView_ShowMsgBoxOneButton(Profile* player, const char16_t* text, const char* label, MessageBoxCallback onFirst,
                          void* firstData, int32_t onB, MessageBoxNotify notify, void* notifyData)
{
    PrepareMsgBox(player);
    if (onB)
    {
        IngameView_ShowFullButtonMenu2(player, 256);
        FullButtonMenu2_ClearAllTexts(player);
        FullButtonMenu2_SetBLabel(player, label);
    }
    else
    {
        IngameView_ShowFullButtonMenu2(player, 128);
        FullButtonMenu2_ClearAllTexts(player);
        FullButtonMenu2_SetALabel(player, label);
    }
    if (MessageBoxScene* const box = MsgBox(player))
    {
        XuiTextElement_SetText(box->titleText, text);
        MessageBox_SetOneButtonCallback(box, onFirst, firstData, onB, notify, notifyData);
        box->textSourceData = 0;
        box->textSource = 0;
    }
}

// 0x8255AAE0. Shows the text with two buttons, first on A and second on B, each with its callback.
void IngameView_ShowMsgBoxTwoButtons(Profile* player, const char16_t* text, const char* first,
                                     MessageBoxCallback onFirst, void* firstData, const char* second,
                                     MessageBoxCallback onSecond, void* secondData)
{
    PrepareMsgBox(player);
    IngameView_ShowFullButtonMenu2(player, 64);
    FullButtonMenu2_ClearAllTexts(player);
    FullButtonMenu2_SetALabel(player, first);
    FullButtonMenu2_SetBLabel(player, second);
    if (MessageBoxScene* const box = MsgBox(player))
    {
        XuiTextElement_SetText(box->titleText, text);
        MessageBox_SetButtonCallbacks(box, onFirst, firstData, onSecond, secondData, nullptr, nullptr, nullptr, nullptr);
        box->textSourceData = 0;
        box->textSource = 0;
    }
}

// 0x8255AD38. Hides the message box's button menu; with destroy also closes the box, else marks the player's slot.
void IngameView_HideMsgBox(Profile* player, int32_t destroy)
{
    IngameView_HideFullButtonMenu2(player, destroy);
    ViewportLayoutStack* const owner = g_app->layoutStack;
    ViewportLayoutEntry* const top = TopEntry(owner);
    if (!player || !top)
        return;
    if (!destroy)
    {
        if (ViewportLayoutStack_HasPlayer(owner, player))
            top->closesMessageBox[Player_SlotFromController(player)] = 1;
        return;
    }
    IngameView* const view = IngameView_FromPlayer(owner, top, player);
    if (!view)
        return;
    if (IngameView_GetMsgBoxScene(owner, player))
        IngameView_HoldGarageHidden(view, false);
    UIScene_CloseSceneHandle(view, &view->sceneIds[kMsgBox], 0);
}

// 0x82552370. Bit 0 of menus is the face button menu, bits 1-11 the full one.
void IngameView_HideButtonMenu(Profile* player, int32_t menus, int32_t destroy)
{
    const uint32_t slot = player ? Player_SlotFromController(player) : 0;
    const int32_t shown = g_shownButtonMenus[slot];
    if (menus == shown && menus != -1)
        --g_buttonMenuShowCounts[slot];
    if (!(shown & menus))
        return;
    if (menus & 1)
        CloseButtonMenu(player, destroy, kFaceButtonMenu, IngameView_GetFaceButtonMenuScene);
    if (menus & 0xFFE)
        CloseButtonMenu(player, destroy, kFullButtonMenu, IngameView_GetFullButtonMenuScene);
    g_shownButtonMenus[slot] = -1;
    g_buttonMenuShowCounts[slot] = 0;
}

// 0x825B2C00. The full button menu's style for a single menu bit, or 0.
uint32_t ButtonMenu_FlagToIndex(int32_t menus)
{
    switch (menus)
    {
    case 4: return 1;
    case 8: return 2;
    case 64: return 3;
    case 128: return 4;
    case 2: return 5;
    case 16: return 6;
    case 32: return 7;
    case 256: return 8;
    case 512: return 9;
    case 1024: return 11;
    case 2048: return 12;
    default: return 0;
    }
}

// 0x82552200. Showing the menus already shown only counts up; otherwise the old ones close first.
// The Xbox doesn't check for an empty stack before IngameView_FromPlayer reads the entry.
void IngameView_ShowButtonMenu(Profile* player, int32_t menus)
{
    const uint32_t slot = Player_SlotFromController(player);
    if (menus == g_shownButtonMenus[slot])
    {
        ++g_buttonMenuShowCounts[slot];
        return;
    }
    IngameView_HideButtonMenu(player, -1, 1);
    ViewportLayoutStack* const owner = g_app->layoutStack;
    if (menus == 1)
    {
        ViewportLayoutEntry* const top = TopEntry(owner);
        if (player)
        {
            if (IngameView* const view = IngameView_FromPlayer(owner, top, player))
                UIScene_LoadChildSceneIfNeeded(view, u"Container_FaceButtonMenu", kFaceButtonMenuSceneIndex,
                                               &view->sceneIds[kFaceButtonMenu], player, view->faceButtonMenuHideCount, nullptr, 0, 0);
        }
    }
    else if (menus & 0xFFE)
    {
        const int32_t params = menus;
        ViewportLayoutEntry* const top = TopEntry(owner);
        if (player)
        {
            if (IngameView* const view = IngameView_FromPlayer(owner, top, player))
            {
                const uint32_t style = ButtonMenu_FlagToIndex(params);
                UIScene_LoadChildSceneIfNeeded(view, u"Container_FullButtonMenu", kFullButtonMenuSceneIndex,
                                               &view->sceneIds[kFullButtonMenu], player, view->buttonMenuHideCount, &params, style,
                                               style);
            }
        }
    }
    g_shownButtonMenus[slot] = menus;
    g_buttonMenuShowCounts[slot] = 1;
}

void* g_faceButtonControlClass;     // 0x82E0BC2C, "XuiClass_FaceButtonMenu_c", looked up on first use
void* g_faceButtonControlBaseClass; // 0x82E0BC28, "XuiControl"

namespace
{
// Whether the vehicle has a block entry flagged 4, one that can take an asset button.
bool HasAssetBlocks(const Entity* vehicle)
{
    for (const VehicleBlockEntry* entry = vehicle->blocks; entry < vehicle->blocksEnd; ++entry)
    {
        if (entry->flags & 4)
            return true;
    }
    return false;
}

void ClearAssetButtons(Profile* player)
{
    constexpr AssetId kNone = 0; // dword_82108278
    IngameView_SetFaceButtonAsset(player, 0x1000, &kNone, 0);
    IngameView_SetFaceButtonAsset(player, 0x2000, &kNone, 0);
    IngameView_SetFaceButtonAsset(player, 0x4000, &kNone, 0);
}
} // namespace

// 0x823B1450. The old texture's brush is only deleted along with an old asset.
void FaceButtonMenu_ReplaceTexture(void** asset, const AssetId* id, int32_t frame, void** brush)
{
    void* const oldBrush = *brush;
    void* const oldAsset = *asset;
    if (!id || !*id)
    {
        *asset = nullptr;
        *brush = nullptr;
    }
    else
    {
        *asset = Asset_Get(id, 0);
        D3DTexture* texture = nullptr;
        TextureResource_D3DTexture(static_cast<const TextureAsset*>(*asset), &texture);
        XuiTexture_CreateFromD3DTexture(texture + frame, brush);
    }
    if (oldAsset)
    {
        Asset_Release(oldAsset);
        XuiBrush_Delete(oldBrush);
    }
}

namespace
{
// The menu's control, or null.
FaceButtonMenuControl* FaceButtonControl(const FaceButtonMenu* menu)
{
    void* const handle = menu->buttonAssignments;
    if (!g_faceButtonControlClass)
    {
        g_faceButtonControlClass = XuiFindClass(u"XuiClass_FaceButtonMenu_c");
        g_faceButtonControlBaseClass = XuiFindClass(u"XuiControl");
    }
    FaceButtonMenuControl* control = nullptr;
    XuiCpp_InstanceFromHandle(handle, reinterpret_cast<void**>(&control));
    return control;
}

// Which of the control's asset buttons the button is, or -1.
int32_t AssetButtonIndex(uint32_t button)
{
    switch (button)
    {
    case 0x1000: return 0;
    case 0x2000: return 1;
    case 0x4000: return 2;
    default: return -1;
    }
}
} // namespace

// 0x825B4418
void FaceButtonMenu_SetButtonAsset(FaceButtonMenu* menu, uint32_t button, const AssetId* id, int32_t frame)
{
    FaceButtonMenuControl* const control = FaceButtonControl(menu);
    const int32_t index = AssetButtonIndex(button);
    if (!control || index < 0)
        return;
    FaceButtonMenu_ReplaceTexture(&control->textures[index], id, frame, &control->brushes[index]);
    control->overlays[index] = 3;
}

// 0x825529E0
void IngameView_SetFaceButtonAsset(Profile* player, uint32_t button, const AssetId* id, int32_t frame)
{
    if (UIScene* const scene = IngameView_GetFaceButtonMenuScene(g_app->layoutStack, player))
        FaceButtonMenu_SetButtonAsset(static_cast<FaceButtonMenu*>(scene), button, id, frame);
}

// 0x82552A30
void IngameView_SetFaceButtonOverlay(Profile* player, uint32_t button, int32_t state)
{
    UIScene* const scene = IngameView_GetFaceButtonMenuScene(g_app->layoutStack, player);
    if (!scene)
        return;
    FaceButtonMenuControl* const control = FaceButtonControl(static_cast<FaceButtonMenu*>(scene));
    const int32_t index = AssetButtonIndex(button);
    if (control && index >= 0)
        control->overlays[index] = state;
}

// 0x82552AE8. The asset's icon id sits at 0x3B8 in its data; the entry picks the texture's frame.
void IngameView_SetFaceButtonFromVehicle(Entity* vehicle, Profile* player, uint32_t button)
{
    constexpr AssetId kNone = 0; // dword_82108278
    AssetId asset;
    uint32_t entry;
    if (!Vehicle_GetButtonAsset(vehicle, button, &asset, &entry))
    {
        IngameView_SetFaceButtonAsset(player, button, &kNone, 0);
        return;
    }
    void* const data = Asset_Get(&asset, 1);
    IngameView_SetFaceButtonAsset(player, button,
                                     reinterpret_cast<const AssetId*>(static_cast<uint8_t*>(data) + 0x3B8),
                                     static_cast<int32_t>(entry));
    Asset_Release(data);
}

// 0x82552B68. Nothing changes while the driver's seat has firstPoint and flags bit 0 set.
void IngameView_SetAllFaceButtonsFromVehicle(Entity* vehicle, Entity* driver)
{
    Profile* const player = driver->player;
    if (vehicle)
    {
        const VehicleSeat* seat = nullptr;
        for (const VehiclePart* part = vehicle->parts; part < vehicle->partsEnd; ++part)
        {
            const VehicleSeat* const candidate = part->block;
            if (candidate->firstRider == driver || candidate->secondRider == driver || candidate->thirdRider == driver)
            {
                seat = candidate;
                break;
            }
        }
        if (seat && seat->firstPoint && (seat->flags & 1))
            return;
        if (HasAssetBlocks(vehicle))
        {
            IngameView_SetFaceButtonFromVehicle(vehicle, player, 0x1000);
            IngameView_SetFaceButtonFromVehicle(vehicle, player, 0x2000);
            IngameView_SetFaceButtonFromVehicle(vehicle, player, 0x4000);
            return;
        }
    }
    ClearAssetButtons(player);
}

// 0x82552D70
void IngameView_UpdateFaceButtonMenu(Entity* driver)
{
    Profile* const player = driver->player;
    if (!player)
        return;
    UIScene* const scene = IngameView_GetFaceButtonMenuScene(g_app->layoutStack, player);
    VehicleSeat* const seat = driver->seat;
    Entity* const vehicle = seat ? seat->vehicle : nullptr;
    if (!vehicle)
    {
        if (scene)
            IngameView_HideButtonMenu(player, 1, 0);
        return;
    }
    if (HasAssetBlocks(vehicle))
    {
        if (!scene)
            IngameView_ShowButtonMenu(player, 1);
        IngameView_SetAllFaceButtonsFromVehicle(vehicle, driver);
        return;
    }
    if (!(seat->firstPoint && (seat->flags & 1)))
    {
        ClearAssetButtons(player);
        IngameView_HideButtonMenu(player, 1, 0);
        return;
    }
    if (!scene)
        IngameView_ShowButtonMenu(player, 1);
}

// 0x82552510. Labels the full button menu's A button.
void FullButtonMenu_SetALabel(Profile* player, const char* label)
{
    UIScene* const scene = IngameView_GetFullButtonMenuScene(g_app->layoutStack, player);
    if (!scene)
        return;
    auto* const menu = static_cast<FullButtonMenu*>(scene);
    FullButtonMenu_SetLabel(menu, label, &menu->buttons[0], &menu->labels[8], &menu->labelHidden[0]);
    FullButtonMenu_SetLabel(menu, label, &menu->buttons[0], &menu->labels[12], &menu->labelHidden[0]);
}

// 0x82552580. Labels the full button menu's B button.
void FullButtonMenu_SetBLabel(Profile* player, const char* label)
{
    UIScene* const scene = IngameView_GetFullButtonMenuScene(g_app->layoutStack, player);
    if (!scene)
        return;
    auto* const menu = static_cast<FullButtonMenu*>(scene);
    FullButtonMenu_SetLabel(menu, label, &menu->buttons[1], &menu->labels[7], &menu->labelHidden[1]);
    FullButtonMenu_SetLabel(menu, label, &menu->buttons[1], &menu->labels[11], &menu->labelHidden[1]);
}

// 0x825526D0. Labels the full button menu's eighth button "info".
void FullButtonMenu_SetRightBumperToInfo(Profile* player)
{
    UIScene* const scene = IngameView_GetFullButtonMenuScene(g_app->layoutStack, player);
    if (!scene)
        return;
    auto* const menu = static_cast<FullButtonMenu*>(scene);
    FullButtonMenu_SetLabel(menu, "info", &menu->buttons[7], &menu->labels[1], &menu->labelHidden[7]);
}

// 0x825525F0. Labels the full button menu's third button, both texts.
void FullButtonMenu_SetXLabel(Profile* player, const char* label)
{
    UIScene* const scene = IngameView_GetFullButtonMenuScene(g_app->layoutStack, player);
    if (!scene)
        return;
    auto* const menu = static_cast<FullButtonMenu*>(scene);
    FullButtonMenu_SetLabel(menu, label, &menu->buttons[2], &menu->labels[6], &menu->labelHidden[2]);
    FullButtonMenu_SetLabel(menu, label, &menu->buttons[2], &menu->labels[10], &menu->labelHidden[2]);
}

// 0x82552660. Labels the full button menu's fourth button, both texts.
void FullButtonMenu_SetYLabel(Profile* player, const char* label)
{
    UIScene* const scene = IngameView_GetFullButtonMenuScene(g_app->layoutStack, player);
    if (!scene)
        return;
    auto* const menu = static_cast<FullButtonMenu*>(scene);
    FullButtonMenu_SetLabel(menu, label, &menu->buttons[3], &menu->labels[5], &menu->labelHidden[3]);
    FullButtonMenu_SetLabel(menu, label, &menu->buttons[3], &menu->labels[9], &menu->labelHidden[3]);
}

// 0x82552728. Labels the full button menu's seventh button.
void FullButtonMenu_SetLeftBumperLabel(Profile* player, const char* label)
{
    UIScene* const scene = IngameView_GetFullButtonMenuScene(g_app->layoutStack, player);
    if (!scene)
        return;
    auto* const menu = static_cast<FullButtonMenu*>(scene);
    FullButtonMenu_SetLabel(menu, label, &menu->buttons[6], &menu->labels[2], &menu->labelHidden[6]);
}

// 0x82552788. Labels the full button menu's tenth button, both texts, with the ninth hidden flag.
void FullButtonMenu_SetBackLabel(Profile* player, const char* label)
{
    UIScene* const scene = IngameView_GetFullButtonMenuScene(g_app->layoutStack, player);
    if (!scene)
        return;
    auto* const menu = static_cast<FullButtonMenu*>(scene);
    FullButtonMenu_SetLabel(menu, label, &menu->buttons[9], &menu->labels[14], &menu->labelHidden[8]);
    FullButtonMenu_SetLabel(menu, label, &menu->buttons[9], &menu->labels[13], &menu->labelHidden[8]);
}

// 0x825527F8. Labels every button of the full button menu; A to Y and the last show their label twice.
void FullButtonMenu_SetAllLabels(Profile* player, const char* a, const char* b, const char* x, const char* y,
                                 const char* rightTrigger, const char* leftTrigger, const char* rightBumper, const char* leftBumper,
                                 const char* dPad, const char* back)
{
    UIScene* const scene = IngameView_GetFullButtonMenuScene(g_app->layoutStack, player);
    if (!scene)
        return;
    auto* const menu = static_cast<FullButtonMenu*>(scene);
    auto set = [menu](const char* label, int element, int text, int hidden) {
        FullButtonMenu_SetLabel(menu, label, &menu->buttons[element], &menu->labels[text], &menu->labelHidden[hidden]);
    };
    set(a, 0, 8, 0);
    set(a, 0, 12, 0);
    set(b, 1, 7, 1);
    set(b, 1, 11, 1);
    set(x, 2, 6, 2);
    set(x, 2, 10, 2);
    set(y, 3, 5, 3);
    set(y, 3, 9, 3);
    set(rightTrigger, 5, 3, 5);
    set(leftTrigger, 4, 4, 4);
    set(rightBumper, 7, 1, 7);
    set(leftBumper, 6, 2, 6);
    set(dPad, 8, 0, 10);
    set(back, 9, 14, 8);
    set(back, 9, 13, 8);
}

// 0x82552EB0
void FullButtonMenu_ClearAllTexts(Profile* player)
{
    FullButtonMenu_SetAllLabels(player, "", "", "", "", "", "", "", "", "", "");
}

// 0x8255A2B8
void FrontendLoadVehicleDisplay_Close(Profile* player, int32_t destroy)
{
    if (g_loadVehicleScene == kNoScene)
        return;
    IngameView_HideButtonMenu(player, CameraSystem_IsSplitScreen() ? 2 : 4, 0);
    App_CloseScene(g_app, &g_loadVehicleScene, destroy);
    g_loadVehicleScene = kNoScene;
}

// 0x824F26B8. Closes every session player's load-vehicle display.
void FrontendLoadVehicleDisplay_CloseAll(intptr_t)
{
    for (uint32_t i = 0; i < static_cast<uint32_t>(g_session.playerCount); ++i)
        FrontendLoadVehicleDisplay_Close(g_session.players[i], 1);
}

// 0x823B1100. Zeroes the target's texture.
void XuiClassDynamicTexture_Clear(XuiClassDynamicTexture* target)
{
    D3DTexture* const texture = target->texture;
    void* data = nullptr;
    uint32_t pitch = 0;
    uint32_t layout[2] = {};
    D3DTexture_LockLevel(texture, 0, 0, 0, &data, &pitch, &layout[0], &layout[1]);
    std::memset(data, 0, static_cast<size_t>(target->surfaceHeight) * pitch);
    D3DResource_Unlock(texture, texture->baseAddressWord & ~0xFFFu, texture->mipAddressWord & ~0xFFFu);
}

// 0x823B5200. Points the view at the model from in front of its bounds, seven radii back.
void DialogSceneView_SetModel(DialogSceneView* view, ModelInstance* model, const float* offset, const Vec4*,
                              const Vec4* center, float radius)
{
    constexpr float kNear = 0.5f;          // flt_82000B88
    constexpr float kFar = 100.0f;         // flt_82000AD8
    constexpr float kFov = 0.33f;          // flt_820FF038
    constexpr float kDistance = -7.0f;     // flt_82109B04
    view->model = model;
    view->view = g_identityMatrix;
    view->view.r[2].z = -1.0f;
    DialogSceneView_SetProjection(view, kNear, kFar, kFov, kFov);
    const Vec4 at = *center;
    view->view.r[3].x = -at.x;
    view->view.r[3].y = -at.y;
    view->view.r[3].z = -(radius * kDistance);
    view->centre = at;
    view->angles[0] = offset[0];
    view->angles[1] = offset[1];
    view->angles[2] = offset[2];
    view->lightDirection = Vec4{-1.0f, 0.4f, 0.7f, 0.0f};
}

// 0x823B5340. Looks from the position away from the origin, mirrored in z, with lightDirection the raised direction.
void DialogSceneView_LookFrom(DialogSceneView* view, Vec4 position, Vec4 origin, Vec4 up)
{
    constexpr float kRaise = 0.7f; // flt_8210050C
    const Vec4 direction{position.x - origin.x, position.y - origin.y, position.z - origin.z, position.w - origin.w};
    view->view = Matrix44_LookTo(position, direction, up);
    view->lightDirection = Vec3_Normalize(direction);
    view->lightDirection.y += kRaise;
    view->lightDirection = Vec3_Normalize(view->lightDirection);
    Matrix44 mirror = g_identityMatrix;
    mirror.r[2].z = -1.0f;
    view->view = Matrix44_Multiply(view->view, mirror);
}

// 0x823B5530. Sets the view's projection: a scale per axis from the fields of view, z mapped from near to far.
void DialogSceneView_SetProjection(DialogSceneView* view, float nearZ, float farZ, float fovX, float fovY)
{
    const float scaleX = 1.0f / Math_Tan(fovX * 0.5f);
    const float scaleY = 1.0f / Math_Tan(fovY * 0.5f);
    const float depth = farZ / (farZ - nearZ);
    view->projection = Matrix44{{{scaleX, 0.0f, 0.0f, 0.0f},
                            {0.0f, scaleY, 0.0f, 0.0f},
                            {0.0f, 0.0f, depth, 1.0f},
                            {0.0f, 0.0f, -(depth * nearZ), 0.0f}}};
}

namespace
{
constexpr int kGarage = 0;             // IngameView::sceneIds index, 0xC0; kGarageScene's
constexpr int kRewindDialScene = 4;     // 0xD0
constexpr int kTimedScene = 7;         // 0xDC, closed once the entry's sceneCloseTimers run out
constexpr int kListMsgBox = 9;         // 0xE4
constexpr int kGarageModeDisplay = 20; // 0x110
constexpr int kScene22 = 22; // 0x118
constexpr int kBanjoHealthIndicator = 23;  // 0x11C; kFullViewportHeldHealth's
constexpr int kInfoPointDisplay = 25; // 0x124
constexpr int kMPTimer = 27;          // 0x12C; kDialogHeld's
constexpr int kPreviewer = 30;        // 0x138
constexpr int kDialogBoxOpen = 2;     // DialogScene::boxState
} // namespace

// 0x823B94D0
UIScene* IngameView_GetGarageScene(ViewportLayoutStack* owner, Profile* player)
{
    return ButtonMenuScene(owner, player, kGarage);
}

// 0x823B9630
UIScene* IngameView_GetCrossHairScene(ViewportLayoutStack* owner, Profile* player)
{
    return ButtonMenuScene(owner, player, kCrossHair);
}

// 0x82256990
UIScene* IngameView_GetVehicleDialsScene(ViewportLayoutStack* owner, Profile* player)
{
    return ButtonMenuScene(owner, player, kVehicleDials);
}

// 0x821C7E68
UIScene* IngameView_GetRewindDialScene(ViewportLayoutStack* owner, Profile* player)
{
    return ButtonMenuScene(owner, player, kRewindDialScene);
}

// 0x823B9840
UIScene* IngameView_GetTimedScene(ViewportLayoutStack* owner, Profile* player)
{
    return ButtonMenuScene(owner, player, kTimedScene);
}

// 0x823B9C60
UIScene* IngameView_GetListMsgBoxScene(ViewportLayoutStack* owner, Profile* player)
{
    return ButtonMenuScene(owner, player, kListMsgBox);
}

// 0x823B9E70
UIScene* IngameView_GetGarageModeDisplayScene(ViewportLayoutStack* owner, Profile* player)
{
    return ButtonMenuScene(owner, player, kGarageModeDisplay);
}

// 0x823B9FD0
UIScene* IngameView_GetScene22(ViewportLayoutStack* owner, Profile* player)
{
    return ButtonMenuScene(owner, player, kScene22);
}

// 0x823BA080
UIScene* IngameView_GetBanjoHealthIndicatorScene(ViewportLayoutStack* owner, Profile* player)
{
    return ButtonMenuScene(owner, player, kBanjoHealthIndicator);
}

// 0x823BA1E0
UIScene* IngameView_GetInfoPointScene(ViewportLayoutStack* owner, Profile* player)
{
    return ButtonMenuScene(owner, player, kInfoPointDisplay);
}

// 0x823BA340
UIScene* IngameView_GetMPTimerScene(ViewportLayoutStack* owner, Profile* player)
{
    return ButtonMenuScene(owner, player, kMPTimer);
}

// 0x82553AC0. Opens the player's multiplayer timer with ChallengeStartDisplay_c_OnTimeUp and the data.
// The Xbox doesn't check for an empty stack before IngameView_FromPlayer reads the entry.
void IngameView_ShowMPTimer(Profile* player, float time, const char* label, void* data)
{
    constexpr int32_t kMPTimerSceneIndex = 89;
    const MPTimerParams params{time, label, ChallengeStartDisplay_c_OnTimeUp, data};
    ViewportLayoutStack* const owner = g_app->layoutStack;
    ViewportLayoutEntry* const top = TopEntry(owner);
    if (!player)
        return;
    IngameView* const view = IngameView_FromPlayer(owner, top, player);
    if (!view)
        return;
    UIScene_LoadChildSceneIfNeeded(view, u"Container_MPTimer", kMPTimerSceneIndex, &view->sceneIds[kMPTimer], player,
                                   view->mpTimerHideCount, &params, 0, 0);
}

// Inlined on the Xbox into ChallengeStartDisplay_c_OnPressing, which looks the scene up without using it.
void IngameView_CloseMPTimer(Profile* player)
{
    ViewportLayoutStack* const owner = g_app->layoutStack;
    ViewportLayoutEntry* const top = TopEntry(owner);
    if (!player || !top)
        return;
    IngameView* const view = IngameView_FromPlayer(owner, top, player);
    if (!view)
        return;
    IngameView_GetMPTimerScene(owner, player);
    UIScene_CloseSceneHandle(view, &view->sceneIds[kMPTimer], 0);
}

// 0x823BA550
UIScene* IngameView_GetPreviewerScene(ViewportLayoutStack* owner, Profile* player)
{
    return ButtonMenuScene(owner, player, kPreviewer);
}

namespace
{
constexpr int kEditorDisplay = 18; // IngameView::sceneIds index, 0x108
constexpr int32_t kPreviewerSceneIndex = 65;

// The scene behind the player's IngameView slot, without checking the stack; the Xbox looks it up and drops it.
IngameView* GarageView(Profile* player)
{
    ViewportLayoutStack* const owner = g_app->layoutStack;
    ViewportLayoutEntry* const top = TopEntry(owner);
    if (!player || !top)
        return nullptr;
    return IngameView_FromPlayer(owner, top, player);
}

UIScene* SceneAt(IngameView* view, uint32_t sceneId)
{
    if (sceneId == kNoScene)
        return nullptr;
    void* const object = App_FindScene(view->app, sceneId);
    return object ? UIScene_FromObject(object) : nullptr;
}

void RaiseGarageScenes(Profile* player, int32_t by)
{
    ViewportLayoutStack* const owner = g_app->layoutStack;
    if (UIScene* const garage = IngameView_GetGarageScene(owner, player))
        garage->hideCount += by;
    if (UIScene* const menu = IngameView_GetFullButtonMenuScene(owner, player))
        menu->hideCount += by;
}
} // namespace

// 0x823B9DC0
UIScene* IngameView_GetEditorDisplayScene(ViewportLayoutStack* owner, Profile* player)
{
    return ButtonMenuScene(owner, player, kEditorDisplay);
}

// Inlined in VehicleEditor_SetMode on the Xbox, which doesn't check for an empty stack here.
void IngameView_OpenEditorDisplay(Profile* player)
{
    ViewportLayoutStack* const owner = g_app->layoutStack;
    if (!player)
        return;
    IngameView* const view = IngameView_FromPlayer(owner, TopEntry(owner), player);
    if (!view)
        return;
    UIScene_LoadChildSceneIfNeeded(view, u"Container_EditorDisplay", 59, &view->sceneIds[kEditorDisplay], player,
                                   view->editorDisplayHideCount, nullptr, 0, 0);
}

// Inlined there too.
void IngameView_CloseEditorDisplay(Profile* player)
{
    IngameView* const view = GarageView(player);
    if (!view)
        return;
    IngameView_GetEditorDisplayScene(g_app->layoutStack, player);
    UIScene_CloseSceneHandle(view, &view->sceneIds[kEditorDisplay], 0);
}

// 0x82555B48. The garage scene gets the garage and the player; the Xbox doesn't check for an empty stack.
void IngameView_ShowGarage(PitStopGarage* garage, int32_t sceneIndex, Profile* player)
{
    struct Params
    {
        PitStopGarage* unk00;
        Profile* unk04;
    };
    const Params params{garage, player};
    ViewportLayoutStack* const owner = g_app->layoutStack;
    if (!player)
        return;
    IngameView* const view = IngameView_FromPlayer(owner, TopEntry(owner), player);
    if (!view)
        return;
    UIScene_LoadChildSceneIfNeeded(view, u"Container_Garage", sceneIndex, &view->sceneIds[kGarage], player,
                                   view->garageHideCount, &params, 0, 0);
}

// 0x82555BF8
void IngameView_HideGarage(Profile* player)
{
    IngameView* const view = GarageView(player);
    if (!view)
        return;
    IngameView_GetGarageScene(g_app->layoutStack, player);
    UIScene_CloseSceneHandle(view, &view->sceneIds[kGarage], 0);
}

// 0x82555A68
void IngameView_HideGarageModeDisplay(Profile* player)
{
    IngameView* const view = GarageView(player);
    if (!view)
        return;
    IngameView_GetGarageModeDisplayScene(g_app->layoutStack, player);
    UIScene_CloseSceneHandle(view, &view->sceneIds[kGarageModeDisplay], 0);
}

// 0x82555AF0
void IngameView_SetGarageDisplayMode(PitStopGarage* garage, Profile* player, int32_t mode, int32_t lit, int32_t icons)
{
    if (UIScene* const scene = IngameView_GetGarageModeDisplayScene(g_app->layoutStack, player))
        GarageModeDisplay_c_SetMode(static_cast<GarageModeDisplay*>(scene), garage, mode, lit, icons);
}

// 0x82555C80. Gives the garage scene the focus; lower takes it and the full button menu down a hold, then the parts
// display moves on to its next timeline, or the paints display shows again.
void IngameView_FocusGarage(Profile* player, int32_t refresh, int32_t timeline, int32_t lower)
{
    ViewportLayoutStack* const owner = g_app->layoutStack;
    ViewportLayoutEntry* const top = TopEntry(owner);
    if (player)
    {
        if (IngameView* const view = IngameView_FromPlayer(owner, top, player))
        {
            if (UIScene* const scene = SceneAt(view, view->sceneIds[kGarage]))
                UIScene_RegisterFocus(scene);
        }
    }
    if (lower)
        RaiseGarageScenes(player, -1);
    if (refresh)
    {
        if (UIScene* const scene = IngameView_GetGarageScene(g_app->layoutStack, player))
            GaragePartsDisplay_c_ShowPage(static_cast<GaragePartsDisplay*>(scene));
    }
    else if (timeline)
    {
        if (UIScene* const scene = IngameView_GetGarageScene(g_app->layoutStack, player))
        {
            // Its ShowStart to ShowEnd frames, then the colour pick's showing state.
            auto* const display = static_cast<GaragePaintsDisplay*>(scene);
            if (display->foundFrames)
                XuiElementPlayTimeline(display->object, display->frames[10], display->frames[10], display->frames[11], 0, 0);
            display->pickState = 3;
        }
    }
}

// 0x82555DE8. Takes the garage scene's focus; raise holds it and the full button menu up, and with page set a
// scene on its first or last frame gets its page's timeline due.
void IngameView_UnfocusGarage(Profile* player, int32_t page, int32_t raise)
{
    ViewportLayoutStack* const owner = g_app->layoutStack;
    ViewportLayoutEntry* const top = TopEntry(owner);
    if (player)
    {
        if (IngameView* const view = IngameView_FromPlayer(owner, top, player))
        {
            if (UIScene* const scene = SceneAt(view, view->sceneIds[kGarage]))
                UIScene_UnregisterFocus(scene);
        }
    }
    if (raise)
        RaiseGarageScenes(player, 1);
    if (!page)
        return;
    UIScene* const scene = IngameView_GetGarageScene(g_app->layoutStack, player);
    if (!scene)
        return;
    auto* const display = static_cast<GaragePartsDisplay*>(scene);
    if (display->pageHideState != 3 && display->pageHideState != 0)
        return;
    switch (display->page)
    {
    case 0:
        display->pageStartFrame = 31;
        display->pageEndFrame = 32;
        break;
    case 1:
        display->pageStartFrame = 13;
        display->pageEndFrame = 14;
        break;
    case 2:
        display->pageStartFrame = 25;
        display->pageEndFrame = 26;
        break;
    default:
        break;
    }
    display->pageComesBack = 0;
}

// 0x82555FC8. The Xbox doesn't check for an empty stack.
void IngameView_ShowPreviewer(Profile* player)
{
    ViewportLayoutStack* const owner = g_app->layoutStack;
    if (!player)
        return;
    IngameView* const view = IngameView_FromPlayer(owner, TopEntry(owner), player);
    if (!view)
        return;
    UIScene_LoadChildSceneIfNeeded(view, u"Container_Previewer", kPreviewerSceneIndex, &view->previewerSceneId, player,
                                   view->previewerHideCount, nullptr, 0, 0);
}

// 0x82556060
void IngameView_HidePreviewer(Profile* player)
{
    IngameView* const view = GarageView(player);
    if (!view)
        return;
    IngameView_GetPreviewerScene(g_app->layoutStack, player);
    UIScene_CloseSceneHandle(view, &view->previewerSceneId, 0);
}

// 0x825560E8
void IngameView_PreviewerSetBlockSize(Profile* player, const AssetId* block, int32_t show)
{
    if (UIScene* const scene = IngameView_GetPreviewerScene(g_app->layoutStack, player))
        GaragePreviewer_c_SetBlock(static_cast<GaragePreviewer*>(scene), block, show != 0);
}

// 0x82556148. Fills the swatch with the RGBA colour and shows it with the text.
void IngameView_PreviewerSetPaintColour(Profile* player, int32_t show, uint32_t colour, const char16_t* text)
{
    UIScene* const scene = IngameView_GetPreviewerScene(g_app->layoutStack, player);
    if (!scene)
        return;
    auto* const previewer = static_cast<GaragePreviewer*>(scene);
    constexpr int32_t kSolid = 1;
    const float scale[2] = {1.0f, 1.0f};
    const float offset[2] = {0.0f, 0.0f};
    XuiFigure_SetFill(previewer->paintColourBack, kSolid, std::rotr(colour, 8), nullptr, 0, 0.0f, scale, offset);
    XuiTextElement_SetText(previewer->paintColourName, text);
    XuiElementSetShow(previewer->paintColourBack, show);
    XuiElementSetShow(previewer->paintColourName, show);
}

// 0x825562A8. Shows the block size text and hides partSettingText, or hides the block size text alone.
void IngameView_PreviewerShowPartSize(Profile* player, int32_t show)
{
    UIScene* const scene = IngameView_GetPreviewerScene(g_app->layoutStack, player);
    if (!scene)
        return;
    auto* const previewer = static_cast<GaragePreviewer*>(scene);
    if (show)
    {
        XuiElementSetShow(previewer->partSizeText, 1);
        XuiElementSetShow(previewer->partSettingText, 0);
    }
    else
        XuiElementSetShow(previewer->partSizeText, 0);
}

// 0x823B9168. Closes the list message box, letting go of the audio listener holder while it's open.
void IngameView_HideListMsgBox(ViewportLayoutStack* owner, Profile* player, int32_t destroy)
{
    ViewportLayoutEntry* const top = TopEntry(owner);
    if (!player || !top)
        return;
    IngameView* const view = IngameView_FromPlayer(owner, top, player);
    if (!view)
        return;
    if (IngameView_GetListMsgBoxScene(owner, player))
        IngameView_HoldGarageHidden(view, false);
    UIScene_CloseSceneHandle(view, &view->sceneIds[kListMsgBox], destroy);
}

namespace
{
constexpr int32_t kListMsgBoxSceneIndex = 7;
constexpr int32_t kListMsgBoxAloneScene = 82;
constexpr int32_t kButtonsABXY = 4;
constexpr int32_t kButtonsABX = 8;
constexpr int32_t kButtonsABY = 16;
constexpr int32_t kButtonsAB = 64;
constexpr int32_t kButtonsB = 256;

void FillListMsgBoxParams(ListMsgBoxParams& params, const char16_t* text, const char* a, const char* b,
                          const char* x, const char* y)
{
    WString_CopyS(params.text, std::size(params.text), text);
    String_CopyTruncated(params.buttonLabels[0], sizeof(params.buttonLabels[0]), a);
    String_CopyTruncated(params.buttonLabels[1], sizeof(params.buttonLabels[1]), b);
    String_CopyTruncated(params.buttonLabels[2], sizeof(params.buttonLabels[2]), x ? x : "");
    String_CopyTruncated(params.buttonLabels[3], sizeof(params.buttonLabels[3]), y ? y : "");
}
} // namespace

// 0x82558568. Any list message box the player has is closed first.
void IngameView_ShowListMsgBox(Profile* player, const char16_t* text, const char* a, const char* b, const char* x,
                               const char* y, ListMsgBoxCallback callback, void* context, int32_t count,
                               ListMsgBoxItemText itemText)
{
    ViewportLayoutStack* owner = g_app->layoutStack;
    if (IngameView_GetListMsgBoxScene(owner, player))
        IngameView_HideListMsgBox(owner, player, 1);
    int32_t menus;
    if (x)
        menus = y ? kButtonsABXY : kButtonsABX;
    else if (y)
        menus = kButtonsABY;
    else
        menus = count > 0 ? kButtonsAB : kButtonsB;
    IngameView_ShowButtonMenu(player, menus);

    ListMsgBoxParams params{};
    params.callback = callback;
    params.context = context;
    params.itemCount = count;
    params.itemText = itemText;
    params.firstItem = 0;
    FillListMsgBoxParams(params, text, a, b, x, y);

    owner = g_app->layoutStack;
    ViewportLayoutEntry* const top = TopEntry(owner);
    if (!player)
        return;
    if (IngameView* const view = IngameView_FromPlayer(owner, top, player))
    {
        UIScene_LoadChildSceneIfNeeded(view, u"Container_ListMsgBox", kListMsgBoxSceneIndex,
                                       &view->sceneIds[kListMsgBox], player, view->listMsgBoxHideCount, &params, 0, 0);
        IngameView_HoldGarageHidden(view, true);
    }
}

// 0x825587D8
void IngameView_CloseListMsgBox(Profile* player, int32_t destroy)
{
    IngameView_HideButtonMenu(player, 0xFFE, destroy);
    ViewportLayoutStack* const owner = g_app->layoutStack;
    if (destroy)
    {
        IngameView_HideListMsgBox(owner, player, 0);
        return;
    }
    ViewportLayoutEntry* const top = TopEntry(owner);
    if (player && top && ViewportLayoutStack_HasPlayer(owner, player))
        top->closesMessageBox[2 + Player_SlotFromController(player)] = 1;
}

// 0x82558898. Two items, "yescancelgame" and "nodontcancelgame", under the "confirm" and "cancel" buttons.
uint32_t StartMenu_AskOverwriteGame(Profile* player, const char16_t* text, void* menu)
{
    ViewportLayoutStack* const owner = g_app->layoutStack;
    if (IngameView_GetListMsgBoxScene(owner, player))
        IngameView_HideListMsgBox(owner, player, 1);
    IngameView_ShowButtonMenu(player, kButtonsAB);

    ListMsgBoxParams params{};
    params.callback = StartMenu_OnOverwriteChoicePicked;
    params.context = menu;
    params.itemCount = 2;
    params.itemText = StartMenu_GetOverwriteChoiceText;
    params.firstItem = 1;
    FillListMsgBoxParams(params, text, "confirm", "cancel", "", "");
    const uint32_t slot = player ? static_cast<uint8_t>(player->padIndex) : kSharedSceneSlot;
    return App_OpenScene(g_app, kListMsgBoxAloneScene, &params, slot, 0, 0, 0, 0, 0);
}

// 0x8225DBB8. Once the top entry's wanted hold changes, every viewport's scenes are raised or lowered by it. Then per
// viewport it counts scene 7 down, closes the flagged message boxes, and hides the score and face button scenes.
void ViewportLayoutStack_Update(ViewportLayoutStack* owner, float frameTime)
{
    ViewportLayoutEntry* const top = TopEntry(owner);
    if (!top)
        return;
    if (top->viewportCount && top->wantedHold != top->appliedHold)
    {
        top->appliedHold = top->wantedHold;
        for (uint32_t i = 0; i < top->viewportCount; ++i)
        {
            Profile* const player = Session_GetLocalPlayerInSlot(TopEntry(owner)->playerSlots[i], false);
            UIScene* const scenes[] = {
                IngameView_GetGarageScene(owner, player),
                IngameView_GetCrossHairScene(owner, player),
                IngameView_GetVehicleDialsScene(owner, player),
                IngameView_GetRewindDialScene(owner, player),
                IngameView_GetLoadVehicleScene(owner, player),
                IngameView_GetChallengeStartScene(owner, player),
                IngameView_GetTimedScene(owner, player),
                IngameView_GetFaceButtonMenuScene(owner, player),
                IngameView_GetReturnUIScene(owner, player),
                IngameView_GetFullButtonMenuScene(owner, player),
                IngameView_GetFullButtonMenu2Scene(owner, player),
                IngameView_GetDialogScene(owner, player, true),
                IngameView_GetDialogScene(owner, player, false),
                IngameView_GetMsgBoxScene(owner, player),
                IngameView_GetListMsgBoxScene(owner, player),
                IngameView_GetMapScene(owner, player),
                IngameView_GetGarageModeDisplayScene(owner, player),
                IngameView_GetComponentInfoScene(owner, player),
                IngameView_GetScene22(owner, player),
                IngameView_GetBanjoHealthIndicatorScene(owner, player),
                IngameView_GetFullViewportScene(owner, player),
                IngameView_GetChallengeScoreTimeScene(owner, player),
                IngameView_GetScoreTimeAwardScene(owner, player),
                IngameView_GetMPTimerScene(owner, player),
                IngameView_GetNotesDisplayScene(owner, player),
                IngameView_GetFinishPositionsScene(owner, player),
                IngameView_GetPreviewerScene(owner, player),
            };
            for (UIScene* const scene : scenes)
            {
                if (scene)
                    scene->hideCount += top->appliedHold ? 1 : -1;
            }
        }
    }

    for (uint32_t i = 0; i < top->viewportCount; ++i)
    {
        const uint32_t slot = TopEntry(owner)->playerSlots[i];
        Profile* const player = Session_GetLocalPlayerInSlot(slot, false);
        if (top->sceneCloseTimers[slot] != -1.0f)
        {
            top->sceneCloseTimers[slot] -= frameTime;
            if (top->sceneCloseTimers[slot] <= 0.0f)
            {
                top->sceneCloseTimers[slot] = -1.0f;
                ViewportLayoutEntry* const entry = TopEntry(owner);
                if (player && entry)
                {
                    if (IngameView* const view = IngameView_FromPlayer(owner, entry, player))
                    {
                        IngameView_GetTimedScene(owner, player);
                        UIScene_CloseSceneHandle(view, &view->sceneIds[kTimedScene], 0);
                    }
                }
            }
        }
        if (top->closesMessageBox[slot])
        {
            ViewportLayoutEntry* const entry = TopEntry(owner);
            if (player && entry)
            {
                if (IngameView* const view = IngameView_FromPlayer(owner, entry, player))
                {
                    if (IngameView_GetMsgBoxScene(owner, player))
                        IngameView_HoldGarageHidden(view, false);
                    UIScene_CloseSceneHandle(view, &view->sceneIds[kMsgBox], 0);
                }
            }
            top->closesMessageBox[slot] = 0;
        }
        if (top->closesMessageBox[2 + slot])
        {
            IngameView_HideListMsgBox(owner, player, 0);
            top->closesMessageBox[2 + slot] = 0;
        }

        UIScene* const dialog = IngameView_GetDialogScene(owner, player, true);
        UIScene* const countdown = IngameView_GetCountdownScene(owner, player);
        const bool dialogOpen = dialog && static_cast<DialogScene*>(dialog)->boxState == kDialogBoxOpen;
        const uint32_t scoreHeld = IngameView_GetChallengeScoreTimeScene(owner, player) && (dialogOpen || countdown);
        const uint32_t faceHeld = IngameView_GetFaceButtonMenuScene(owner, player) && dialogOpen;
        if (scoreHeld != top->heldMenus[slot])
        {
            if (UIScene* const scene = IngameView_GetChallengeScoreTimeScene(owner, player))
                scene->hideCount += scoreHeld ? 1 : -1;
            top->heldMenus[slot] = scoreHeld;
        }
        if (faceHeld != top->heldMenus[2 + slot])
        {
            if (UIScene* const scene = IngameView_GetFaceButtonMenuScene(owner, player))
                scene->hideCount += faceHeld ? 1 : -1;
            top->heldMenus[2 + slot] = faceHeld;
        }
    }
}
