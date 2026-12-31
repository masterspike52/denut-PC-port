#include "game/mp_match_starting.h"

#include <string>

#include "core/system_clock.h"
#include "game/localization.h"
#include "game/mp_game_info.h"
#include "game/mp_prompts.h"
#include "game/multiplayer.h"
#include "game/party_party.h"
#include "game/profiles.h"
#include "game/session.h"
#include "game/ui.h"
#include "libraries/xui.h"

namespace
{
constexpr int32_t kMatchStartingScene = 94;
constexpr int32_t kGameInfoScene = 98;
constexpr int32_t kHostStartingType = 5;
constexpr int32_t kConnected = 5;
constexpr int32_t kLiveMode = 2;
constexpr int32_t kTextSize = 256;
constexpr int32_t kOpenSound = 6;
constexpr int32_t kAKey = 0x5800;
constexpr int32_t kBKey = 0x5801;
constexpr uint64_t kCountdownMs = 15000;

// dword_820FFC00: the game info's page by the box's type, 0 for none.
constexpr int32_t kInfoPages[] = {1, 1, 2, 3, 4, 0};

uint64_t NowMs()
{
    return SystemClock_GetInstance()->GetMilliseconds();
}

std::u16string Widen(const std::string& text)
{
    std::u16string wide;
    for (const char c : text)
        wide += static_cast<char16_t>(static_cast<unsigned char>(c));
    return wide;
}

bool IsHost(const MultiplayerSession* party)
{
    return party->localMachine && party->localMachine->isHost;
}

// The user's profile handed to the callbacks: none outside a session.
Profile* CallbackProfile(uint8_t user)
{
    if (!g_session.hasFirstPlayer)
        return nullptr;
    return user == kSharedSceneSlot ? g_session.players[0] : Profile_FindLocal(user);
}

// The countdown's or closing's callback, once.
void RunCloseCallback(MultiPlayerMenu_MatchStarting_c* scene)
{
    auto& close = scene->callbacks[2];
    if (!close.callback)
        return;
    close.callback(close.context, CallbackProfile(scene->userIndex));
    close.callback = nullptr;
    close.context = nullptr;
}

// Lets the game info's images go, closes the box and marks it answered.
void Finish(MultiPlayerMenu_MatchStarting_c* scene)
{
    if (scene->gameInfo)
    {
        scene->gameInfo->wantedPage = 0;
        MultiPlayerMenu_GameInfo_c_ReleaseImages(scene->gameInfo);
    }
    UIScene_Close(scene);
    scene->isAnswered = 1;
}
} // namespace

// 0x82569710
int32_t MultiPlayerMenu_MatchStarting_c_CreateInstance(void* object, void** instance)
{
    *instance = nullptr;
    auto* const scene = new MultiPlayerMenu_MatchStarting_c();
    if (!scene)
        return static_cast<int32_t>(0x8007000Eu);
    scene->object = object;
    *instance = scene;
    return 0;
}

// 0x82569790
MultiPlayerMenu_MatchStarting_c::MultiPlayerMenu_MatchStarting_c() : UIScene(kMatchStartingScene) {}

// 0x82569890
// 0x82569840 is the deleting form: the destructor and Mem_Free.
MultiPlayerMenu_MatchStarting_c::~MultiPlayerMenu_MatchStarting_c() = default;

// 0x82569908. Takes the MatchStartingParams, sets the texts, starts the 15 second countdown and opens the game info on
// the page the type picks; for the host starting the match, the page of the match type.
int32_t MultiPlayerMenu_MatchStarting_c::OnInit(const void* data)
{
    const auto* const params = static_cast<const MatchStartingParams*>(data);
    boxType = params->kind;
    title = params->title;
    aLabel = params->firstChoice;
    bLabel = params->secondChoice;
    for (int32_t i = 0; i < 3; ++i)
    {
        callbacks[i].callback = params->buttons[i].callback;
        callbacks[i].context = params->buttons[i].context;
    }
    XuiElementGetChildById(object, u"mainText", &mainText);
    XuiElementGetChildById(object, u"countdownLabelText", &countdownLabelText);
    XuiElementGetChildById(object, u"countdownText", &countdownText);
    XuiElementGetChildById(object, u"aButtonLabel", &aButtonLabel);
    XuiElementGetChildById(object, u"bButtonLabel", &bButtonLabel);
    XuiTextElement_SetText(mainText, params->title.c_str());
    XuiTextElement_SetText(aButtonLabel, params->firstChoice.c_str());
    XuiTextElement_SetText(bButtonLabel, params->secondChoice.c_str());
    char16_t label[kTextSize] = {};
    LocTextReader_Get(&g_multiplayerText, "mpmenus_HostStartingMatchCountdownLabel", label, kTextSize, 1);
    XuiTextElement_SetText(countdownLabelText, label);

    openTime = NowMs();
    countdownEndTime = openTime + kCountdownMs;
    const uint8_t infoParams[3] = {0, 0, 0};
    UIScene_LoadChildScene(this, u"gameInfoScene", kGameInfoScene, &gameInfoScene, userIndex, ownerWorld, 0, 0, infoParams, 0);
    gameInfo = MultiPlayerMenu_GameInfo_c_FromHandle(App_FindScene(app, gameInfoScene));
    if (boxType == kHostStartingType)
    {
        const uint32_t type = static_cast<uint32_t>(UIManager_Get()->menu->matchTypeMenu->matchType);
        if (type < 2)
            gameInfo->wantedPage = 1;
        else if (type == 2)
            gameInfo->wantedPage = 2;
        else if (type == 3)
            gameInfo->wantedPage = 3;
        else if (type == 4)
            gameInfo->wantedPage = 4;
    }
    else
    {
        gameInfo->wantedPage = kInfoPages[boxType];
        if (!gameInfo->wantedPage)
            MultiPlayerMenu_GameInfo_c_ReleaseImages(gameInfo);
    }
    Audio_PlayCueFromTable(g_frontendSounds, kOpenSound);
    return 1;
}

// 0x82569BD0. Going unanswered takes the closing callback; the game info goes with it.
void MultiPlayerMenu_MatchStarting_c::OnDestroy()
{
    RunCloseCallback(this);
    App_CloseScene(app, &gameInfoScene, 1);
    gameInfo = nullptr;
    gameInfoScene = kNoScene;
}

// 0x82569C80. Counts down while a client of a connected party whose search is done; at zero, or once that stops
// holding, the closing callback runs and the box closes. At zero a Live private series also rejoins the party.
void MultiPlayerMenu_MatchStarting_c::Update(float)
{
    if (isAnswered)
        return;
    MultiplayerSession* const party = g_partyParty;
    MatchmakingState* const search = party->state == kConnected && !IsHost(party) ? UIManager_Get()->matchmaking : nullptr;
    if (search && search->manager->party->state == kConnected && MultiplayerPrompts_GetHostMachineMMState(search))
    {
        const uint64_t now = NowMs();
        if (countdownEndTime > now)
        {
            const auto seconds = static_cast<uint32_t>((countdownEndTime - now + 500) / 1000);
            XuiTextElement_SetText(countdownText, Widen(std::to_string(seconds)).c_str());
            return;
        }
        XuiTextElement_SetText(countdownText, u"0");
        RunCloseCallback(this);
        if (party->state == kConnected && party->mode == kLiveMode && MultiplayerSession_HasHost(party) &&
            !IsHost(party) && static_cast<uint8_t>(PartyFields(party)->matchType.GetLocalValue()) == 3)
            UIManager_RejoinParty(UIManager_Get());
    }
    else
    {
        RunCloseCallback(this);
    }
    Finish(this);
}

// 0x82569F38. A and B run their callback, which stays set, and close the box.
int32_t MultiPlayerMenu_MatchStarting_c::OnPress(void*, int32_t key, uint8_t user)
{
    if (isAnswered)
        return 1;
    if (key == kAKey)
    {
        if (callbacks[0].callback)
            callbacks[0].callback(callbacks[0].context, CallbackProfile(user));
    }
    else if (key == kBKey)
    {
        if (callbacks[1].callback)
            callbacks[1].callback(callbacks[1].context, CallbackProfile(user));
    }
    else
    {
        return 0;
    }
    Finish(this);
    return 1;
}

// 0x8256A058
void MultiPlayerMenu_MatchStarting_c::OnWorldReturned(uintptr_t)
{
    RunCloseCallback(this);
    Finish(this);
}
