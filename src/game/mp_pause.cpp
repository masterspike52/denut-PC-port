#include "game/mp_pause.h"

#include <initializer_list>
#include <memory>
#include <string>

#include "core/io/file_streamer.h"
#include "game/challenge_select.h"
#include "game/during_challenge.h"
#include "game/entity.h"
#include "game/game_hooks.h"
#include "game/hud_indicators.h"
#include "game/loading_screen.h"
#include "game/multiplayer.h"
#include "game/named_assets.h"
#include "game/profiles.h"
#include "game/session.h"
#include "game/ui.h"
#include "game/worlds.h"
#include "libraries/xui.h"

namespace
{
constexpr int32_t kPauseScene = 84;
constexpr int32_t kComponentSelectionScene = 29;
constexpr const char* kKeySection = "multiplayerpause"; // off_82D8C058[0]
constexpr uint8_t kSharedSlot = 255;
constexpr int32_t kKeySize = 64;
constexpr int32_t kTextSize = 2048;
constexpr int32_t kSelectSound = 0; // frontend sound 0
constexpr int32_t kBackSound = 1;   // frontend sound 1
constexpr int32_t kConnected = 5;
constexpr int32_t kLobbyDone = 5;
constexpr int32_t kLeaveReason = 36; // as the during-challenge screen's leave
constexpr uint8_t kNavigateUser = 253;

Profile* Owner(const UIScene* scene)
{
    return scene->userIndex == kSharedSlot ? g_session.players[0] : Profile_FindLocal(scene->userIndex);
}

// The "multiplayerpause_<text>" key, narrowed and cut to 63 characters as the Xbox's 64-byte printf does.
std::string Key(const char16_t* text)
{
    std::string key = std::string(kKeySection) + "_";
    for (const char16_t* c = text; *c; ++c)
        key += static_cast<char>(*c);
    if (key.size() > kKeySize - 1)
        key.resize(kKeySize - 1);
    return key;
}
} // namespace

// 0x82584FF8
int32_t MultiPlayerPause_CreateInstance(void* object, void** instance)
{
    *instance = nullptr;
    auto* const scene = new MultiPlayerPause();
    if (!scene)
        return static_cast<int32_t>(0x8007000Eu);
    scene->object = object;
    *instance = scene;
    return 0;
}

MultiPlayerPause::MultiPlayerPause() : UIScene(kPauseScene)
{
    AssetId id = 0;
    NamedAssets_Find("frontend_loctext", &id);
    LocTextReader_Open(&texts, &id, "frontend");
    skipsDisabledControls = 1;
}

// The vtable holds UIScene_ProcessMessageWithMoveSound itself here.
int32_t MultiPlayerPause::ProcessMessage(XuiMessage* message)
{
    return UIScene_ProcessMessageWithMoveSound(this, message);
}

// 0x825850B0. Pops its music, lets the loctext go, and forgets the pause menu.
void MultiPlayerPause::OnDestroy()
{
    if (g_uiWorld)
    {
        WorldMusic* const block = g_uiWorld->music;
        if (block && musicCue != -1 && block->musicDepth)
            WorldMusic_PopTrack(block, block->musicStack, &block->musicDepth);
    }
    musicCue = -1;
    g_pauseScene = kNoScene;
    g_pauseMenuClosing = 0;
    if (texts.data)
    {
        Asset_Release(texts.data);
        texts.data = nullptr;
    }
}

// 0x82585158. Enables the component selection while the first player's ride has blocks for it.
int32_t MultiPlayerPause::OnInit(const void*)
{
    XuiElementGetChildById(object, u"navButton_QuitToLobby", &quitToLobbyButton);
    XuiElementGetChildById(object, u"navButton_ComponentSelection", &componentSelectionButton);
    XuiElementGetChildById(object, u"navButton_QuitToMainMenu", &quitToMainMenuButton);
    XuiElementGetChildById(object, u"backButton", &backButton);
    XuiElementGetChildById(object, u"afterChallengeTitleText", &titleText);
    MultiPlayerPause_LocalizeTexts(this);

    // Unlike the during-challenge screen, it looks at the first player rather than its owner.
    Entity* avatar = nullptr;
    if (const Profile* const first = g_session.players[0]; first && !first->isAI)
    {
        const auto pad = static_cast<uint32_t>(first->padIndex);
        if (pad < 4)
            avatar = g_uiWorld->players[pad].entity;
    }
    musicCue = -1;
    XuiSend_XM_CONTROL_SET_ENABLE(componentSelectionButton, avatar ? Entity_CanAssignComponents(avatar) : false);
    Multiplayer_Get();
    XuiSend_XM_CONTROL_SET_ENABLE(quitToLobbyButton, true);
    return 1;
}

// 0x82585270. Pushes the pause music once and holds up the owner's indicator scene; it doesn't call
// UIScene::OnTransitionIn, only its focus half.
void MultiPlayerPause::OnTransitionIn()
{
    if (musicCue == -1)
        musicCue = Audio_PushMusicFromTable(g_frontendSounds, g_uiWorld);
    if (MapScene* const scene = IngameView_GetMapScene(g_app->layoutStack, Owner(this)))
        ++scene->hideCount;
    if (usesSceneStacks)
        UIScene_RegisterFocus(this);
}

// 0x82585320
void MultiPlayerPause::OnTransitionedOut()
{
    if (MapScene* const scene = IngameView_GetMapScene(g_app->layoutStack, Owner(this)))
        --scene->hideCount;
}

// 0x82585388. While connected: back closes the pause menu, the lobby button runs the lobby to its end first, the
// component button opens ComponentSelection and the main menu button leaves.
int32_t MultiPlayerPause::OnPress(void* source, int32_t, uint8_t)
{
    const int32_t state = g_slaveParty->state;
    if (state == kConnected)
    {
        if (source == backButton)
        {
            Audio_PlayCueFromTable(g_frontendSounds, kBackSound);
            PauseMenu_Close(Owner(this), 0);
        }
        else if (source == quitToLobbyButton)
        {
            if (g_lobby)
            {
                while (LobbyNetObject_GetLoadState(g_lobby) < kLobbyDone)
                    LobbyNetObject_AdvanceState(g_lobby, false);
            }
            PauseMenu_Close(Owner(this), 0);
        }
        else if (source == componentSelectionButton)
        {
            MultiPlayerPause_OpenComponentSelection(this);
        }
        else if (source == quitToMainMenuButton)
        {
            Audio_PlayCueFromTable(g_frontendSounds, kSelectSound);
            SlaveParty_Leave(kLeaveReason);
        }
    }
    else if (state == 0)
    {
        Game_GoToMainMenu();
    }
    else
    {
        const bool split = g_isOnline && UIManager_Get()->isInLobby;
        if (split)
            Game_GoToMainMenu();
    }
    return 1;
}

// 0x825854F0. Looks up the title's and the three buttons' own texts under "multiplayerpause_".
void MultiPlayerPause_LocalizeTexts(MultiPlayerPause* scene)
{
    auto text = std::make_unique<char16_t[]>(kTextSize);
    LocTextReader_Get(&scene->texts, Key(XuiTextElement_GetText(scene->titleText)).c_str(), text.get(), kTextSize, 1);
    XuiTextElement_SetText(scene->titleText, text.get());

    for (void* const button : {scene->quitToLobbyButton, scene->quitToMainMenuButton, scene->componentSelectionButton})
    {
        text[0] = 0;
        LocTextReader_Get(&scene->texts, Key(XuiSend_XM_CONTROL_GET_TEXT(button)).c_str(), text.get(), kTextSize, 1);
        XuiControlSetText_Inline(button, text.get());
    }
}

// 0x82585658. Opens ComponentSelection as its child and navigates there.
void MultiPlayerPause_OpenComponentSelection(MultiPlayerPause* scene)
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
