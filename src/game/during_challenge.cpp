#include "game/during_challenge.h"

#include <memory>
#include <string>

#include "core/system_clock.h"
#include "core/io/file_requests.h"
#include "core/io/file_streamer.h"
#include "game/challenge_select.h"
#include "game/entity.h"
#include "game/level_load.h"
#include "game/mp_prompts.h"
#include "game/mp_series.h"
#include "game/multiplayer.h"
#include "game/named_assets.h"
#include "game/profiles.h"
#include "game/session.h"
#include "game/ui.h"
#include "game/worlds.h"
#include "libraries/xui.h"

namespace
{
constexpr int32_t kDuringChallengeScene = 85;
constexpr int32_t kComponentSelectionScene = 29;
constexpr const char* kKeySection = "multiplayerduringchallenge"; // off_82D8C064[0]
constexpr uint8_t kSharedSlot = 255;
constexpr int32_t kKeySize = 64;
constexpr int32_t kTextSize = 2048;
constexpr int32_t kBoxTextSize = 256;
constexpr int32_t kSelectSound = 0; // frontend sound 0
constexpr int32_t kBackSound = 1;   // frontend sound 1
constexpr int32_t kConnected = 5;
constexpr int32_t kModeLive = 2;
constexpr int32_t kPlayerClass = 1;
constexpr int32_t kLeaveReason = 36; // what Common_util_82353820 is told once a leave box was answered yes
constexpr uint8_t kNavigateUser = 253;

Profile* Owner(const UIScene* scene)
{
    return scene->userIndex == kSharedSlot ? g_session.players[0] : Profile_FindLocal(scene->userIndex);
}

// A series is on: the menus offer leaving it rather than the game.
bool InSeries()
{
    const MultiplayerInfo* const info = Multiplayer_GetInfo();
    return info->isSeries && info->isSeriesRunning;
}

// The "multiplayerduringchallenge_<text>" key, narrowed and cut to 63 characters as the Xbox's 64-byte printf does.
std::string Key(const char16_t* text)
{
    std::string key = std::string(kKeySection) + "_";
    for (const char16_t* c = text; *c; ++c)
        key += static_cast<char>(*c);
    if (key.size() > kKeySize - 1)
        key.resize(kKeySize - 1);
    return key;
}

// The challenge's first type 1 record, which names it; the records end at a type 0 one.
const ChallengeGameRecord* FindType1(const ChallengeGameRecord* record)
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
} // namespace

// 0x82567708
int32_t MultiPlayerDuringChallenge_CreateInstance(void* object, void** instance)
{
    *instance = nullptr;
    auto* const scene = new MultiPlayerDuringChallenge();
    if (!scene)
        return static_cast<int32_t>(0x8007000Eu);
    scene->object = object;
    *instance = scene;
    return 0;
}

MultiPlayerDuringChallenge::MultiPlayerDuringChallenge() : UIScene(kDuringChallengeScene)
{
    AssetId id = 0;
    NamedAssets_Find("frontend_loctext", &id);
    skipsDisabledControls = 1;
    LocTextReader_Open(&locText, &id, "frontend");
}

// The vtable holds SharedVf1_825660F8 itself here.
int32_t MultiPlayerDuringChallenge::ProcessMessage(XuiMessage* message)
{
    return SharedVf1_825660F8(this, message);
}

// 0x825677D8. Pops its music, lets the records and loctext go, and forgets the pause menu.
void MultiPlayerDuringChallenge::vf5()
{
    if (g_uiWorld)
    {
        WorldMusic* const block = g_uiWorld->music;
        if (block && musicCueId != -1 && block->musicDepth)
            Common_util_823A0040(block, block->musicStack, &block->musicDepth);
    }
    musicCueId = -1;
    if (gameRecords)
    {
        Asset_Release(gameRecords);
        gameRecords = nullptr;
    }
    g_pauseMenuClosing = 0;
    g_pauseScene = kNoScene;
    if (locText.data)
    {
        Asset_Release(locText.data);
        locText.data = nullptr;
    }
}

// 0x82567878. Its data is the challenge: shows its name, and enables the component selection while the avatar's
// ride has blocks for it.
int32_t MultiPlayerDuringChallenge::OnInit(const void* data)
{
    auto text = std::make_unique<char16_t[]>(kTextSize);
    musicCueId = -1;
    challenge = *static_cast<const AssetId*>(data);
    XuiElementGetChildById(object, u"navButton_QuitToLobby", &quitToLobbyButton);
    XuiElementGetChildById(object, u"navButton_ComponentSelection", &componentSelectionButton);
    XuiElementGetChildById(object, u"backButton", &backButton);
    XuiElementGetChildById(object, u"currentChallengeText", &currentChallengeText);
    XuiElementGetChildById(object, u"currentVehicleText", &currentVehicleText);
    XuiElementGetChildById(object, u"currentChallengeTitleText", &currentChallengeTitleText);
    XuiElementGetChildById(object, u"currentVehicleTitleText", &currentVehicleTitleText);
    XuiElementGetChildById(object, u"duringChallengeTitleText", &titleText);
    MultiPlayerDuringChallenge_LocalizeTexts(this);

    bool components = false;
    if (const Profile* const owner = Owner(this); owner && !owner->isAI)
    {
        const auto pad = static_cast<uint32_t>(owner->padIndex);
        if (Entity* const avatar = pad < 4 ? g_uiWorld->players[pad].entity : nullptr)
            components = MultiPlayerDuringChallenge_util(avatar);
    }
    XuiSend_XM_CONTROL_SET_ENABLE(componentSelectionButton, components);

    gameRecords = Asset_Get(&challenge, 1);
    // The Xbox reads the name from a null record when the challenge has no type 1 one.
    const ChallengeGameRecord* const record = FindType1(static_cast<const ChallengeGameRecord*>(gameRecords));
    GameText_GetChallenge(record ? record->nameKey : "", text.get(), kTextSize, 1);
    Common_util_82A25780(currentChallengeText, text.get());
    Common_util_82A25780(currentVehicleText, u"Vehicle in Level!");
    return 1;
}

// 0x82567A70. After a leave box's yes: closes the pause menu and leaves.
void MultiPlayerDuringChallenge::vf6(float)
{
    if (!isLeaving)
        return;
    if (g_pauseScene != kNoScene && g_pauseMenuClosing == 0)
        PauseMenu_Close(Owner(this), 1);
    Common_util_82353820(kLeaveReason);
    isLeaving = 0;
}

// 0x82567B10. Pushes the pause music once, and holds the multiplayer timer while every player is local.
void MultiPlayerDuringChallenge::OnTransitionIn()
{
    if (musicCueId == -1)
        musicCueId = Common_util_8255BF18(g_frontendSounds, g_uiWorld);
    PartyNetObjects* const objects = g_slaveParty->netObjects;
    if (Common_util_82266F78(objects->objectsByClass, kPlayerClass).size() ==
        Common_util_82266F78(objects->localObjectsByClass, kPlayerClass).size())
    {
        if (Common_util_823D5520()->state == 1)
        {
            Common_util_823AE8A0();
            PausableTimer* const timer = Common_util_823D5520();
            timer->holdTime = SystemClock_GetInstance()->GetMilliseconds();
            timer->state = 2;
            holdsTimer = 1;
        }
    }
    UIScene::OnTransitionIn();
}

// 0x82567C00. Lets the multiplayer timer go again.
void MultiPlayerDuringChallenge::vf9()
{
    if (!holdsTimer)
        return;
    if (g_uiPauseHolds > 0 && --g_uiPauseHolds == 0)
        Common_util_8228A1A0();
    Common_util_823D5590(Common_util_823D5520());
    holdsTimer = 0;
}

// 0x82567C68. While connected: back closes the pause menu, the component button opens ComponentSelection and quit
// asks whether to leave the game, or the series.
int32_t MultiPlayerDuringChallenge::vf12(void* source, int32_t, uint8_t)
{
    if (g_slaveParty->state != kConnected)
        return 1;
    if (source == backButton)
    {
        if (g_pauseScene != kNoScene && g_pauseMenuClosing == 0)
        {
            Audio_PlayCueFromTable(g_frontendSounds, kBackSound);
            PauseMenu_Close(Owner(this), 0);
        }
    }
    else if (source == componentSelectionButton)
    {
        MultiPlayerDuringChallenge_OpenComponentSelection(this);
    }
    else if (source == quitToLobbyButton && g_pauseScene != kNoScene)
    {
        char16_t text[kBoxTextSize] = {};
        void* const world = reinterpret_cast<void*>(ownerWorld);
        if (InSeries())
        {
            const MultiplayerSession* const party = g_partyParty;
            const bool host = party->localMachine && party->localMachine->isHost;
            GameText_GetIngame(host ? "duringmpchallenge_hostleaveseries" : "duringmpchallenge_nonhostleaveseries",
                               text, kBoxTextSize, 1);
            MessageBox_ShowYesNo(Owner(this), world, text, "leaveseries",
                                 MultiPlayerDuringChallenge_vf12_callback_82567EE0, this, "dontleaveseries", nullptr,
                                 nullptr, nullptr, nullptr, 0);
        }
        else
        {
            GameText_GetIngame("duringmpchallenge_leavenormal", text, kBoxTextSize, 1);
            MessageBox_ShowYesNo(Owner(this), world, text, "leavempgame", MultiPlayerDuringChallenge_vf12_callback,
                                 this, "dontleavempgame", nullptr, nullptr, nullptr, nullptr, 0);
        }
    }
    return 1;
}

// 0x82567EC8
bool MultiPlayerDuringChallenge_vf12_callback(void* data, Profile*)
{
    static_cast<MultiPlayerDuringChallenge*>(data)->isLeaving = 1;
    return true;
}

// 0x82567EE0. Leaves the series first; on Live the UI manager is told too.
bool MultiPlayerDuringChallenge_vf12_callback_82567EE0(void* data, Profile*)
{
    Common_util_824E4558(Multiplayer_GetInfo());
    if (g_partyParty->mode == kModeLive)
        Class8214E268_util(UIManager_Get());
    static_cast<MultiPlayerDuringChallenge*>(data)->isLeaving = 1;
    return true;
}

// 0x82567F40
void MultiPlayerDuringChallenge_LocalizeTexts(MultiPlayerDuringChallenge* scene)
{
    auto text = std::make_unique<char16_t[]>(kTextSize);
    const char16_t* const quit = InSeries() ? u"buttonleaveseries" : u"buttonquit";
    LocTextReader_Get(&scene->locText, Key(quit).c_str(), text.get(), kTextSize, 1);
    XuiControlSetText_Inline(scene->quitToLobbyButton, text.get());

    text[0] = 0;
    LocTextReader_Get(&scene->locText, Key(XuiSend_XM_CONTROL_GET_TEXT(scene->componentSelectionButton)).c_str(), text.get(), kTextSize,
                      1);
    XuiControlSetText_Inline(scene->componentSelectionButton, text.get());

    for (void* const element : {scene->currentChallengeTitleText, scene->currentVehicleTitleText, scene->titleText})
    {
        text[0] = 0;
        LocTextReader_Get(&scene->locText, Key(Common_util_82A257D0(element)).c_str(), text.get(), kTextSize, 1);
        Common_util_82A25780(element, text.get());
    }
}

// 0x82568130. Opens ComponentSelection as its child and navigates there.
void MultiPlayerDuringChallenge_OpenComponentSelection(MultiPlayerDuringChallenge* scene)
{
    Audio_PlayCueFromTable(g_frontendSounds, kSelectSound);
    SceneOpenParams params;
    params.childSceneId = static_cast<int32_t>(scene->sceneId);
    params.slot = scene->userIndex;
    params.hasOwnRenderPass = 0;
    params.drawsOncePerFrame = 0;
    params.atBottom = 0;
    params.ownerWorld = scene->ownerWorld;
    params.initData = nullptr;
    void* object = nullptr;
    scene->componentSelectionScene = App_LoadScene(scene->app, kComponentSelectionScene, &object, &params, 0, 0);
    void* const child = App_FindScene(scene->app, scene->componentSelectionScene);
    XuiScene_NavigateForward(scene->object, 0, child, kNavigateUser);
}

// 0x8253C4D0
bool MultiPlayerDuringChallenge_util(Entity* avatar)
{
    const Entity_C40* const seat = avatar->seat;
    if (!seat || (seat->firstPoint && (seat->flags & 1)))
        return false;
    const Entity* const ride = avatar->ride;
    if (!ride)
        return false;
    for (const Entity_1498* entry = ride->blocks; entry < ride->blocksEnd; ++entry)
    {
        if (entry->flags & 4)
            return true;
    }
    return false;
}
