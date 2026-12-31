#include "game/ingame_scenes.h"

#include <cmath>
#include <cstring>
#include <iterator>

#include "core/asset_id.h"
#include "core/memory.h"
#include "core/string_util.h"
#include "core/system_clock.h"
#include "game/boggys_gym.h"
#include "game/camera.h"
#include "game/chal_score_time.h"
#include "game/challenge_countdown.h"
#include "game/challenge_info.h"
#include "game/challenge_start.h"
#include "game/combo_lock.h"
#include "game/common_shop.h"
#include "game/component_info_display.h"
#include "game/display.h"
#include "game/engine.h"
#include "game/finish_positions.h"
#include "game/frontend.h"
#include "game/garage_paints_display.h"
#include "game/garage_ui.h"
#include "game/health_indicator.h"
#include "game/humba_shop.h"
#include "game/hud_indicators.h"
#include "game/info_point_display.h"
#include "game/ingame_view.h"
#include "game/intro_movie_display.h"
#include "game/jinjo_bingo.h"
#include "game/klungos_arcade.h"
#include "game/list_msg_box.h"
#include "game/load_vehicle_display.h"
#include "game/loading_screen.h"
#include "game/localization.h"
#include "game/mp_objectives.h"
#include "game/mp_player_text.h"
#include "game/named_assets.h"
#include "game/profiles.h"
#include "game/saving_icon.h"
#include "game/session.h"
#include "game/trophy_thomas.h"
#include "game/ui.h"
#include "game/warp_pad_menu.h"
#include "game/world_challenges.h"
#include "game/world_info.h"
#include "game/worlds.h"
#include "libraries/xui.h"

namespace
{
constexpr int32_t kEOutOfMemory = static_cast<int32_t>(0x8007000Eu);
constexpr int32_t kTextCapacity = 2048;

// What every scene class's CreateInstance does: a new scene that knows its XUI object.
template <typename Scene>
int32_t CreateScene(void* object, void** instance)
{
    *instance = nullptr;
    auto* const scene = new Scene();
    if (!scene)
        return kEOutOfMemory;
    scene->object = object;
    *instance = scene;
    return 0;
}
} // namespace

// 0x825C9488
void* UIScene_SaveSceneIndex(const UIScene* scene)
{
    auto* const state = static_cast<int32_t*>(Mem_Alloc(sizeof(int32_t)));
    *state = scene->sceneIndex;
    return state;
}

// 0x825A3970. The IngameAll scene is a plain UIScene.
int32_t IngameAll_CreateInstance(void* object, void** instance)
{
    *instance = nullptr;
    auto* const scene = new UIScene(1);
    if (!scene)
        return kEOutOfMemory;
    scene->object = object;
    *instance = scene;
    return 0;
}

// 0x825C29C8
int32_t IngameLoading_c_CreateInstance(void* object, void** instance)
{
    return CreateScene<IngameLoading>(object, instance);
}

// 0x825C2A48 is IngameLoading's deleting dtor: UIScene's, then Mem_Free.

// 0x825C2AA0. Shows the loading text; the scene goes on the scene stacks.
int32_t IngameLoading::OnInit(const void*)
{
    char16_t text[kTextCapacity] = {};
    XuiElementGetChildById(object, u"loadingExtraText", &extraText);
    XuiElementGetChildById(object, u"LoadingText", &loadingText);
    usesSceneStacks = 1;
    GameText_GetIngame("loading", text, kTextCapacity, 1);
    XuiTextElement_SetText(loadingText, text);
    return 1;
}

// 0x825CB6E8
int32_t ReturnUI_c_CreateInstance(void* object, void** instance)
{
    return CreateScene<ReturnUIScene>(object, instance);
}

// 0x825CB770 is ReturnUI's deleting dtor: UIScene's, then Mem_Free.

// 0x825CB7C8. Shows the params' label and the icons they pick.
int32_t ReturnUIScene::OnInit(const void* data)
{
    const auto* const params = static_cast<const ReturnUIParams*>(data);
    char16_t text[kTextCapacity] = {};
    XuiElementGetChildById(object, u"returnText", &returnText);
    XuiElementGetChildById(object, u"returnIconBack", &backIcon);
    XuiElementGetChildById(object, u"returnIconY", &yIcon);
    usesSceneStacks = 0;
    XuiElementSetShow(backIcon, params->showsBackIcon);
    XuiElementSetShow(yIcon, params->showsYIcon);
    priority = params->priority;
    GameText_GetButtonMenu(params->label, text, kTextCapacity, 1);
    XuiTextElement_SetText(returnText, text);
    return 1;
}

// 0x825B42F8
int32_t FaceButtonMenu_c_CreateInstance(void* object, void** instance)
{
    return CreateScene<FaceButtonMenu>(object, instance);
}

// 0x825B4378 is FaceButtonMenu's deleting dtor: UIScene's, then Mem_Free.

// 0x825B43D0
int32_t FaceButtonMenu::OnInit(const void*)
{
    XuiElementGetChildById(object, u"buttonAssignments", &buttonAssignments);
    usesSceneStacks = 0;
    return 1;
}

// The vtable holds UIScene_SaveSceneIndex itself.
void* FaceButtonMenu::SaveState()
{
    return UIScene_SaveSceneIndex(this);
}

// 0x825CB0A0
int32_t PortalInfo_c_CreateInstance(void* object, void** instance)
{
    return CreateScene<PortalInfo>(object, instance);
}

// 0x825CB148 is PortalInfo's deleting dtor: UIScene's, then Mem_Free.

namespace
{
constexpr Vec4 kPortalInfoPosition{458.235f, 200.0f, 0.0f, 0.0f};
constexpr size_t kPortalTextCapacity = 256;

bool ProgressFlagSet(const Profile* player, uint32_t flag)
{
    return flag && (player->flags->data[flag >> 3] & (1 << (flag & 7))) != 0;
}

// The act's challenges' jiggyCount, for those whose flag at the given member is set.
int32_t SumWonChallenges(const WorldChallengesAct& act, int32_t WorldChallenge::* flag)
{
    const Profile* const player = g_session.players[0];
    int32_t sum = 0;
    for (int32_t i = 0; i < act.challengeCount; ++i)
    {
        const WorldChallenge& challenge = act.challenges[i];
        if (ProgressFlagSet(player, static_cast<uint32_t>(challenge.*flag)))
            sum += challenge.jiggyCount;
    }
    return sum;
}

void SetCount(void* element, int32_t count, int32_t total)
{
    char16_t text[kPortalTextCapacity] = {};
    WString_Printf(text, kPortalTextCapacity, u"%d/%d", count, total);
    XuiTextElement_SetText(element, text);
}
} // namespace

// 0x825CB1A0. Fills the box from the world whose act matches the params, and the act's name; nothing when none do.
int32_t PortalInfo::OnInit(const void* data)
{
    const auto* const params = static_cast<const PortalInfoParams*>(data);
    XuiElementGetChildById(object, u"PortalInfoBox", &infoBox);
    XuiElementGetChildById(object, u"WorldName", &worldName);
    XuiElementGetChildById(object, u"jiggiesWonIcon", &jiggiesWonIcon);
    XuiElementGetChildById(object, u"ttWonIcon", &trophiesWonIcon);
    XuiElementGetChildById(object, u"jinjoWonIcon", &jinjosWonIcon);
    XuiElementGetChildById(object, u"notesCollectedIcon", &notesCollectedIcon);
    XuiElementGetChildById(object, u"timeInLevelIcon", &timeInLevelIcon);
    XuiElementGetChildById(object, u"jiggiesWonText", &jiggiesWonText);
    XuiElementGetChildById(object, u"ttWonText", &trophiesWonText);
    XuiElementGetChildById(object, u"jinjoWonText", &jinjosWonText);
    XuiElementGetChildById(object, u"notesCollectedText", &notesCollectedText);
    XuiElementGetChildById(object, u"timeInLevelText", &timeInLevelText);
    usesSceneStacks = 0;
    playerAddress = params->playerAddress;
    unkF4 = params->unk08;
    XuiSend_XM_GET_BOUNDS(infoBox, &boxHalfWidth, &boxHalfHeight);
    boxHalfWidth *= 0.5f;
    boxHalfHeight *= 0.5f;
    XuiElement_SetPositionFromHandle(object, &kPortalInfoPosition);

    for (int32_t world = 0; world < kWorldInfoCount; ++world)
    {
        const WorldChallenges* const challenges = g_worldChallenges[world];
        if (!challenges || !challenges->actCount)
            continue;
        for (uint32_t index = 0; index < static_cast<uint32_t>(challenges->actCount); ++index)
        {
            const WorldChallengesAct& act = challenges->acts[index];
            if (!Movie_SameAsset(&act.challenges->levelAsset, params))
                continue;

            const Profile* const player = g_session.players[0];
            const WorldInfo& info = g_worldInfo[world];
            SetCount(jiggiesWonText, SumWonChallenges(act, &WorldChallenge::jiggyFlag), act.jiggyTotal);
            SetCount(trophiesWonText, SumWonChallenges(act, &WorldChallenge::trophyFlag), act.jiggyTotal);
            SetCount(notesCollectedText, player->counters[info.notesCounter], info.noteCount);
            int32_t extrasWon = 0;
            for (int32_t i = 0; i < act.extraCount; ++i)
            {
                if (ProgressFlagSet(player, static_cast<uint32_t>(act.extras[i].wonFlag)))
                    ++extrasWon;
            }
            SetCount(jinjosWonText, extrasWon, act.extraCount);

            char time[kPortalTextCapacity];
            char16_t text[kPortalTextCapacity] = {};
            String_FormatMsAsHMS(time, static_cast<uint32_t>(player->counters[info.playTimeCounter]));
            String_AsciiToWide(text, time, kPortalTextCapacity);
            XuiTextElement_SetText(timeInLevelText, text);

            if (Movie_SameAsset(&g_dlcTestTrackLevelId, params))
            {
                WString_Printf(text, kPortalTextCapacity, u"%ls", challenges->worldName);
            }
            else
            {
                char16_t actName[kPortalTextCapacity] = {};
                char key[20] = {};
                String_Printf(key, sizeof(key), "act%d", index + 1);
                GameText_GetChallenge(key, actName, kPortalTextCapacity, 1);
                WString_Printf(text, kPortalTextCapacity, u"%ls %ls", challenges->worldName, actName);
            }
            XuiTextElement_SetText(worldName, text);
            return 1;
        }
    }
    return 1;
}

// 0x825C9730
int32_t MPTimer_c_CreateInstance(void* object, void** instance)
{
    return CreateScene<MPTimer>(object, instance);
}

// 0x825C97B0 is MPTimer's deleting dtor: UIScene's, then Mem_Free.

// 0x825C9808. Starts the countdown with the dial's thresholds spread up to the time.
int32_t MPTimer::OnInit(const void* data)
{
    const auto* const params = static_cast<const MPTimerParams*>(data);
    char16_t text[kTextCapacity] = {};
    XuiElementGetChildById(object, u"clockDial", &clockDial);
    XuiElementGetChildById(object, u"text", &labelText);
    usesSceneStacks = 0;
    timeLeft = params->time;
    onTimeUp = params->onTimeUp;
    callbackData = params->callbackData;
    isRunning = 1;
    StatusDial_SetBandForValue(StatusDial_FromHandle(clockDial), params->time, true);
    StatusDial* const dial = StatusDial_FromHandle(clockDial);
    StatusDial_ValueToNeedle(dial, params->time, &dial->targetNeedle);
    GameText_GetIngame(params->label, text, kTextCapacity, 1);
    XuiTextElement_SetText(labelText, text);
    return 1;
}

// 0x825C9908. Ticks through the last five seconds; once the time is out it calls back and closes.
void MPTimer::Update(float frameTime)
{
    constexpr int32_t kCueTick = 19;
    constexpr int32_t kCueTimeUp = 20;
    if (!isRunning)
        return;
    const float before = timeLeft;
    timeLeft -= frameTime;
    const auto seconds = static_cast<int32_t>(timeLeft);
    if (seconds <= 5 && seconds < static_cast<int32_t>(before))
    {
        WorldLevel* const level = g_uiWorld->level;
        if (level->world)
            LevelGame_PlayCue(level, level->world, kCueTick);
    }
    StatusDial* const dial = StatusDial_FromHandle(clockDial);
    StatusDial_ValueToNeedle(dial, timeLeft, &dial->targetNeedle);
    if (timeLeft > 0.0f || !onTimeUp)
        return;

    WorldLevel* const level = g_uiWorld->level;
    if (level->world)
        LevelGame_PlayCue(level, level->world, kCueTimeUp);
    Profile* const player = userIndex == kSharedSceneSlot ? g_session.players[0] : Profile_FindLocal(userIndex);
    onTimeUp(player, callbackData);
    isRunning = 0;
    IngameView_CloseMPTimer(player);
}

// The vtable holds UIScene_SaveSceneIndex itself.
void* MPTimer::SaveState()
{
    return UIScene_SaveSceneIndex(this);
}

// 0x825CA7B0
int32_t MultiPlayerCollectPoints_c_CreateInstance(void* object, void** instance)
{
    return CreateScene<MultiPlayerCollectPoints>(object, instance);
}

// 0x82553B78. The Xbox reads through a null player when a slot is empty.
void MultiPlayerCollectPoints_Show(int32_t points, const Vec4& position)
{
    constexpr int32_t kCollectPointsScene = 92;
    const ViewportLayoutEntry* const counted = ViewportLayoutStack_GetTop(g_app->layoutStack);
    const uint32_t count = counted ? counted->viewportCount : 0;
    for (uint32_t i = 0; i < count; ++i)
    {
        const uint32_t slot = ViewportLayoutStack_GetTop(g_app->layoutStack)->playerSlots[i];
        const Profile* const player = Session_GetLocalPlayerInSlot(slot, false);
        if (!player)
            continue;
        const MultiPlayerCollectPointsParams params{position, points, static_cast<int32_t>(slot), {}};
        App_OpenScene(g_app, kCollectPointsScene, &params, static_cast<uint32_t>(player->padIndex), 0,
                      static_cast<uint32_t>(points), static_cast<uint32_t>(points), 0, 0);
    }
}

// 0x825CA830 is MultiPlayerCollectPoints' deleting dtor: UIScene's, then Mem_Free.

// 0x825CA888. Keeps the params, notes the time and halves the image's scaled size.
int32_t MultiPlayerCollectPoints::OnInit(const void* data)
{
    XuiElementGetChildById(object, u"image_onePoint", &pointImage);
    std::memcpy(&params, data, sizeof(params));
    openedTime = SystemClock_GetInstance()->GetMilliseconds();
    XuiSend_XM_GET_BOUNDS(pointImage, &halfWidth, &halfHeight);
    float scale[3];
    XuiElementGetScale(pointImage, scale);
    if (halfWidth > 0.0f)
        halfWidth = halfWidth * scale[0] * 0.5f;
    if (halfHeight > 0.0f)
        halfHeight = halfHeight * scale[1] * 0.5f;
    usesSceneStacks = 0;
    return 1;
}

namespace
{
void SelectCamera(Camera* camera)
{
    g_currentCamera = camera;
    g_viewIsStale = 1;
    g_projectionIsStale = 1;
    g_hasPixelProjection = 0;
    dword_82E1B6C8 = 1;
    g_viewportIsStale = 1;
}
} // namespace

// 0x825CA958. Closes after two seconds; until then follows its point on screen, half size from 100 units away.
void MultiPlayerCollectPoints::Update(float)
{
    constexpr uint64_t kLifetimeMs = 2000;
    constexpr float kFarDistance = 100.0f;
    if (SystemClock_GetInstance()->GetMilliseconds() - openedTime > kLifetimeMs)
    {
        UIScene_Close(this);
        return;
    }
    Camera* const camera = g_viewportCameras[params.viewport];
    Camera* const saved = g_currentCamera;
    if (!camera)
    {
        XuiElementSetShow(object, 0);
        return;
    }

    SelectCamera(camera);
    Restart_Begin();
    Viewport_ApplyAspect();
    Restart_Finish();
    float screen[4] = {};
    int32_t visible = 0;
    if (Viewport_ProjectToScreen(&params.position.x, screen, &visible, 0, 0, 1.0f, 1.0f, 0.0f, 0) && visible)
    {
        const float dx = params.position.x - camera->position.x;
        const float dy = params.position.y - camera->position.y;
        const float dz = params.position.z - camera->position.z;
        const float distance = std::sqrt(dx * dx + dy * dy + dz * dz);
        const float size = distance > kFarDistance ? 0.5f : (kFarDistance - distance) * 0.01f * 0.5f + 0.5f;
        const float scale[3] = {size, size, 1.0f};
        XuiElementSetScale(object, scale);
        const float halfWidth = this->halfWidth * size;
        const float halfHeight = this->halfHeight * size;
        const float left = g_safeAreas.left90 + halfWidth;
        const float top = g_safeAreas.top90 + halfHeight;
        const float right = g_safeAreas.right90 - halfWidth;
        const float bottom = g_safeAreas.bottom90 - halfHeight;
        float x = screen[0] - left >= 0.0f ? screen[0] : left;
        float y = screen[1] - top >= 0.0f ? screen[1] : top;
        x = x - right >= 0.0f ? right : x;
        y = y - bottom >= 0.0f ? bottom : y;
        const Vec4 position{x - Layout_MenuCanvasLeft(), y, 0.0f, 0.0f};
        XuiElement_SetPositionFromHandle(object, &position);
    }
    else
    {
        XuiElementSetShow(object, 0);
    }
    if (saved)
        SelectCamera(saved);
    else
        g_currentCamera = &g_mainCamera;
}

// 0x825CB8A8
int32_t RewindDial_c_CreateInstance(void* object, void** instance)
{
    return CreateScene<RewindDial>(object, instance);
}

// 0x825CB928 is RewindDial's deleting dtor: UIScene's, then Mem_Free.

// 0x825CB980
int32_t RewindDial::OnInit(const void*)
{
    XuiElementGetChildById(object, u"rewindDial", &rewindDial);
    usesSceneStacks = 0;
    return 1;
}

// The vtable holds UIScene_SaveSceneIndex itself.
void* RewindDial::SaveState()
{
    return UIScene_SaveSceneIndex(this);
}

// 0x825D7258
int32_t TextDisplay_c_CreateInstance(void* object, void** instance)
{
    return CreateScene<TextDisplay>(object, instance);
}

// 0x825D72D8 is TextDisplay's deleting dtor: UIScene's, then Mem_Free.

// 0x825D7330
int32_t TextDisplay::OnInit(const void*)
{
    XuiElementGetChildById(object, u"Text", &text);
    usesSceneStacks = 0;
    XuiTextElement_SetText(text, u"");
    return 1;
}

// 0x825D7388. Saves the text; one over 15 characters saves as empty.
void* TextDisplay::SaveState()
{
    auto* const state = static_cast<TextDisplayState*>(Mem_Alloc(sizeof(TextDisplayState)));
    state->sceneIndex = sceneIndex;
    const char16_t* text = XuiTextElement_GetText(this->text);
    if (!text)
        text = u"";
    WString_CopyS(state->text, std::size(state->text), text);
    return state;
}

// 0x825D73F8
void TextDisplay::RestoreState(const void* data)
{
    XuiTextElement_SetText(text, static_cast<const TextDisplayState*>(data)->text);
}

void* g_ingameAllClass;                  // 0x82E105B0
void* g_ingameAllBaseClass;              // 0x82E105AC
void* g_faceButtonMenuClass;             // 0x82E10660
void* g_faceButtonMenuBaseClass;         // 0x82E1065C
void* g_rewindDialClass;                 // 0x82E107D0
void* g_rewindDialBaseClass;             // 0x82E107CC
void* g_ingameLoadingClass;              // 0x82E10758
void* g_ingameLoadingBaseClass;          // 0x82E10754
void* g_mapClass;                        // 0x82E10788
void* g_mapBaseClass;                    // 0x82E10784
void* g_mpPlayerTextClass;               // 0x82E10790
void* g_mpPlayerTextBaseClass;           // 0x82E1078C
void* g_editorDisplayClass;              // 0x82E10658
void* g_editorDisplayBaseClass;          // 0x82E10654
void* g_healthIndicatorClass;            // 0x82E106C8
void* g_healthIndicatorBaseClass;        // 0x82E106C4
void* g_banjoHealthIndicatorClass;       // 0x82E105B8
void* g_banjoHealthIndicatorBaseClass;   // 0x82E105B4
void* g_infoPointDisplayClass;           // 0x82E106D0
void* g_infoPointDisplayBaseClass;       // 0x82E106CC
void* g_mpTimerClass;                    // 0x82E10798
void* g_mpTimerBaseClass;                // 0x82E10794
void* g_comboLockClass;                  // 0x82E105F8
void* g_comboLockBaseClass;              // 0x82E105F4
void* g_notesDisplayClass;               // 0x82E107B8
void* g_notesDisplayBaseClass;           // 0x82E107B4
void* g_finishPositionsClass;            // 0x82E10668
void* g_finishPositionsBaseClass;        // 0x82E10664
void* g_portalInfoClass;                 // 0x82E107C0
void* g_portalInfoBaseClass;             // 0x82E107BC
void* g_returnUIClass;                   // 0x82E107C8
void* g_returnUIBaseClass;               // 0x82E107C4
void* g_boggysGymClass;                  // 0x82E107E0
void* g_boggysGymBaseClass;              // 0x82E107DC
void* g_humbaShopClass;                  // 0x82E107F8
void* g_humbaShopBaseClass;              // 0x82E107F4
void* g_arcadeSplashScreenClass;         // 0x82E10838
void* g_arcadeSplashScreenBaseClass;     // 0x82E10834
void* g_arcadeMainMenuClass;             // 0x82E10830
void* g_arcadeMainMenuBaseClass;         // 0x82E1082C
void* g_arcadeLevelMenuClass;            // 0x82E10820
void* g_arcadeLevelMenuBaseClass;        // 0x82E1081C
void* g_arcadeCreditsClass;              // 0x82E10810
void* g_arcadeCreditsBaseClass;          // 0x82E1080C
void* g_arcadeLevelWonClass;             // 0x82E10828
void* g_arcadeLevelWonBaseClass;         // 0x82E10824
void* g_arcadeGamePausedClass;           // 0x82E10818
void* g_arcadeGamePausedBaseClass;       // 0x82E10814
void* g_klungosDlcSplashScreenClass;     // 0x82E10740
void* g_klungosDlcSplashScreenBaseClass; // 0x82E1073C
void* g_klungosDlcMainMenuClass;         // 0x82E10738
void* g_klungosDlcMainMenuBaseClass;     // 0x82E10734
void* g_klungosDlcLevelMenuClass;        // 0x82E10728
void* g_klungosDlcLevelMenuBaseClass;    // 0x82E10724
void* g_klungosDlcCreditsClass;          // 0x82E10718
void* g_klungosDlcCreditsBaseClass;      // 0x82E10714
void* g_klungosDlcLevelWonClass;         // 0x82E10730
void* g_klungosDlcLevelWonBaseClass;     // 0x82E1072C
void* g_klungosDlcGamePausedClass;       // 0x82E10720
void* g_klungosDlcGamePausedBaseClass;   // 0x82E1071C
void* g_challengeInfoClass;              // 0x82E105C8
void* g_challengeInfoBaseClass;          // 0x82E105C4
void* g_challengeInfoDlcClass;           // 0x82E105D0
void* g_challengeInfoDlcBaseClass;       // 0x82E105CC
void* g_challengeStartDisplayClass;      // 0x82E105E8
void* g_challengeStartDisplayBaseClass;  // 0x82E105E4
void* g_chalScoreTimeClass;              // 0x82E105F0
void* g_chalScoreTimeBaseClass;          // 0x82E105EC
void* g_scoreTimeAwardClass;             // 0x82E107D8
void* g_scoreTimeAwardBaseClass;         // 0x82E107D4
void* g_challengeCountdownClass;         // 0x82E105C0
void* g_challengeCountdownBaseClass;     // 0x82E105BC
void* g_mpCollectPointsClass;            // 0x82E107B0
void* g_mpCollectPointsBaseClass;        // 0x82E107AC
void* g_garagePreviewerClass;            // 0x82E106C0
void* g_garagePreviewerBaseClass;        // 0x82E106BC
void* g_garageBlueprintsClass;           // 0x82E10680
void* g_garageBlueprintsBaseClass;       // 0x82E1067C
void* g_garageGuidesClass;               // 0x82E10688
void* g_garageGuidesBaseClass;           // 0x82E10684
void* g_garageModeDisplayClass;          // 0x82E10690
void* g_garageModeDisplayBaseClass;      // 0x82E1068C
void* g_ingameContainerClass;            // 0x82E10620
void* g_ingameContainerBaseClass;        // 0x82E1061C
void* g_ingameContainerSpClass;          // 0x82E10638
void* g_ingameContainerSpBaseClass;      // 0x82E10634
void* g_ingameContainerMpHorzClass;      // 0x82E10628
void* g_ingameContainerMpHorzBaseClass;  // 0x82E10624
void* g_ingameContainerMpVertClass;      // 0x82E10630
void* g_ingameContainerMpVertBaseClass;  // 0x82E1062C

namespace
{
// Registers one XuiScene class, then keeps it and the XuiScene class.
void RegisterScene(const char16_t* name, int32_t (*create)(void* object, void** instance), void*& nameClass,
                   void*& baseClass)
{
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
}
} // namespace

// 0x825A3A00. The Xbox returns the last XuiScene class found; whether it was found is what's kept here.
int32_t IngameAll_RegisterClasses()
{
    RegisterScene(u"IngameAll", IngameAll_CreateInstance, g_ingameAllClass, g_ingameAllBaseClass);
    RegisterScene(u"FaceButtonMenu_c", FaceButtonMenu_c_CreateInstance, g_faceButtonMenuClass, g_faceButtonMenuBaseClass);
    Ingame_FullButtonMenu_c_RegisterClasses();
    Ingame_DialogDisplay_c_RegisterClasses();
    LoadVehicleDisplay_ListVehicles_c_RegisterClasses();
    RegisterScene(u"TextDisplay_c", TextDisplay_c_CreateInstance, g_textDisplayClass, g_textDisplayBaseClass);
    RegisterScene(u"RewindDial_c", RewindDial_c_CreateInstance, g_rewindDialClass, g_rewindDialBaseClass);
    VehicleDials_c_RegisterClasses();
    RegisterScene(u"IngameLoading_c", IngameLoading_c_CreateInstance, g_ingameLoadingClass, g_ingameLoadingBaseClass);
    RegisterScene(u"Map_c", Map_c_CreateInstance, g_mapClass, g_mapBaseClass);
    RegisterScene(u"MPPlayerText_c", MPPlayerText_c_CreateInstance, g_mpPlayerTextClass, g_mpPlayerTextBaseClass);
    RegisterScene(u"EditorDisplay_c", EditorDisplay_c_CreateInstance, g_editorDisplayClass, g_editorDisplayBaseClass);
    ComponentInfoDisplay_ListCategories_c_RegisterClasses();
    RegisterScene(u"HealthIndicator_c", HealthIndicator_c_CreateInstance, g_healthIndicatorClass, g_healthIndicatorBaseClass);
    RegisterScene(u"BanjoHealthIndicator_c", BanjoHealthIndicator_c_CreateInstance, g_banjoHealthIndicatorClass, g_banjoHealthIndicatorBaseClass);
    RegisterScene(u"InfoPointDisplay_c", InfoPointDisplay_c_CreateInstance, g_infoPointDisplayClass, g_infoPointDisplayBaseClass);
    RegisterScene(u"MPTimer_c", MPTimer_c_CreateInstance, g_mpTimerClass, g_mpTimerBaseClass);
    RegisterScene(u"ComboLock_c", ComboLock_c_CreateInstance, g_comboLockClass, g_comboLockBaseClass);
    RegisterScene(u"NotesDisplay_c", NotesDisplay_c_CreateInstance, g_notesDisplayClass, g_notesDisplayBaseClass);
    RegisterScene(u"FinishPositions_c", FinishPositions_c_CreateInstance, g_finishPositionsClass, g_finishPositionsBaseClass);
    RegisterScene(u"PortalInfo_c", PortalInfo_c_CreateInstance, g_portalInfoClass, g_portalInfoBaseClass);
    RegisterScene(u"ReturnUI_c", ReturnUI_c_CreateInstance, g_returnUIClass, g_returnUIBaseClass);
    RegisterScene(u"BoggysGym_c", BoggysGym_c_CreateInstance, g_boggysGymClass, g_boggysGymBaseClass);
    TrophyThomas_c_RegisterClasses();
    WarpPadMenu_c_RegisterClasses();
    RegisterScene(u"HumbaShop_c", HumbaShop_c_CreateInstance, g_humbaShopClass, g_humbaShopBaseClass);
    JinjoBingo_c_RegisterClasses();
    RegisterScene(u"KlungosArcadeSplashScreen_c", KlungosArcadeSplashScreen_c_CreateInstance, g_arcadeSplashScreenClass,
                  g_arcadeSplashScreenBaseClass);
    RegisterScene(u"KlungosArcadeMainMenu_c", KlungosArcadeMainMenu_c_CreateInstance, g_arcadeMainMenuClass, g_arcadeMainMenuBaseClass);
    RegisterScene(u"KlungosArcadeLevelMenu_c", KlungosArcadeLevelMenu_c_CreateInstance, g_arcadeLevelMenuClass,
                  g_arcadeLevelMenuBaseClass);
    RegisterScene(u"KlungosArcadeCredits_c", KlungosArcadeCredits_c_CreateInstance, g_arcadeCreditsClass, g_arcadeCreditsBaseClass);
    RegisterScene(u"KlungosArcadeLevelWon_c", KlungosArcadeLevelWon_c_CreateInstance, g_arcadeLevelWonClass, g_arcadeLevelWonBaseClass);
    RegisterScene(u"KlungosArcadeGamePaused_c", KlungosArcadeGamePaused_c_CreateInstance, g_arcadeGamePausedClass,
                  g_arcadeGamePausedBaseClass);
    RegisterScene(u"KlungosDLCSplashScreen_c", KlungosDLCSplashScreen_c_CreateInstance, g_klungosDlcSplashScreenClass,
                  g_klungosDlcSplashScreenBaseClass);
    RegisterScene(u"KlungosDLCMainMenu_c", KlungosDLCMainMenu_c_CreateInstance, g_klungosDlcMainMenuClass, g_klungosDlcMainMenuBaseClass);
    RegisterScene(u"KlungosDLCLevelMenu_c", KlungosDLCLevelMenu_c_CreateInstance, g_klungosDlcLevelMenuClass, g_klungosDlcLevelMenuBaseClass);
    RegisterScene(u"KlungosDLCCredits_c", KlungosDLCCredits_c_CreateInstance, g_klungosDlcCreditsClass, g_klungosDlcCreditsBaseClass);
    RegisterScene(u"KlungosDLCLevelWon_c", KlungosDLCLevelWon_c_CreateInstance, g_klungosDlcLevelWonClass, g_klungosDlcLevelWonBaseClass);
    RegisterScene(u"KlungosDLCGamePaused_c", KlungosDLCGamePaused_c_CreateInstance, g_klungosDlcGamePausedClass, g_klungosDlcGamePausedBaseClass);
    CommonShop_RegisterClasses();
    RegisterScene(u"ChallengeInfo_c", ChallengeInfo_c_CreateInstance, g_challengeInfoClass, g_challengeInfoBaseClass);
    RegisterScene(u"ChallengeInfoDLC_c", ChallengeInfoDLC_c_CreateInstance, g_challengeInfoDlcClass, g_challengeInfoDlcBaseClass);
    RegisterScene(u"ChallengeStartDisplay_c", ChallengeStartDisplay_c_CreateInstance, g_challengeStartDisplayClass, g_challengeStartDisplayBaseClass);
    RegisterScene(u"ChalScoreTime_c", ChalScoreTime_c_CreateInstance, g_chalScoreTimeClass, g_chalScoreTimeBaseClass);
    RegisterScene(u"ScoreTimeAward_c", ScoreTimeAward_c_CreateInstance, g_scoreTimeAwardClass, g_scoreTimeAwardBaseClass);
    RegisterScene(u"ChallengeCountdown_c", ChallengeCountdown_c_CreateInstance, g_challengeCountdownClass, g_challengeCountdownBaseClass);
    RegisterScene(u"MultiPlayerCollectPoints_c", MultiPlayerCollectPoints_c_CreateInstance, g_mpCollectPointsClass,
                  g_mpCollectPointsBaseClass);
    RegisterScene(u"GaragePreviewer_c", GaragePreviewer_c_CreateInstance, g_garagePreviewerClass, g_garagePreviewerBaseClass);
    GaragePartsDisplay_c_RegisterClasses();
    GaragePaintsDisplay_c_RegisterClasses();
    RegisterScene(u"GarageBlueprintsDisplay_c", GarageBlueprintsDisplay_c_CreateInstance, g_garageBlueprintsClass,
                  g_garageBlueprintsBaseClass);
    RegisterScene(u"GarageGuidesDisplay_c", GarageGuidesDisplay_c_CreateInstance, g_garageGuidesClass, g_garageGuidesBaseClass);
    RegisterScene(u"GarageModeDisplay_c", GarageModeDisplay_c_CreateInstance, g_garageModeDisplayClass, g_garageModeDisplayBaseClass);
    IntroMovieDisplay_NuttyAcres_c_RegisterClasses();
    RegisterScene(u"Xui_IngameContainer_c", Xui_IngameContainer_c_CreateInstance, g_ingameContainerClass, g_ingameContainerBaseClass);
    RegisterScene(u"Xui_IngameContainer_SP", Xui_IngameContainer_SP_CreateInstance, g_ingameContainerSpClass, g_ingameContainerSpBaseClass);
    RegisterScene(u"Xui_IngameContainer_MPHorz", Xui_IngameContainer_MPHorz_CreateInstance, g_ingameContainerMpHorzClass,
                  g_ingameContainerMpHorzBaseClass);
    RegisterScene(u"Xui_IngameContainer_MPVert", Xui_IngameContainer_MPVert_CreateInstance, g_ingameContainerMpVertClass,
                  g_ingameContainerMpVertBaseClass);
    ListMsgBox_c_RegisterClasses();
    Ingame_MsgBox_c_RegisterClasses();
    RegisterScene(u"Xui_IngameView_SP_c", Xui_IngameView_SP_c_CreateInstance, g_ingameViewSpClass, g_ingameViewSpBaseClass);
    RegisterScene(u"Xui_IngameView_MPHorz_c", Xui_IngameView_MPHorz_c_CreateInstance, g_ingameViewMpHorzClass,
                  g_ingameViewMpHorzBaseClass);
    RegisterScene(u"Xui_IngameView_MPVert_c", Xui_IngameView_MPVert_c_CreateInstance, g_ingameViewMpVertClass,
                  g_ingameViewMpVertBaseClass);
    return g_ingameViewMpVertBaseClass != nullptr;
}
