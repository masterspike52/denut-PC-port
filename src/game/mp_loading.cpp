#include "game/mp_loading.h"

#include <algorithm>
#include <string>
#include <vector>

#include "core/caff.h"
#include "core/string_util.h"
#include "core/system_clock.h"
#include "game/live_challenges.h"
#include "game/loading_screen.h"
#include "game/loading_tips.h"
#include "game/localization.h"
#include "game/mp_game_info.h"
#include "game/mp_results.h"
#include "game/multiplayer.h"
#include "game/party_party.h"
#include "game/profiles.h"
#include "game/session.h"
#include "game/speech_bubble.h"
#include "game/start_lobby.h"
#include "game/transitions.h"
#include "game/ui.h"
#include "game/worlds.h"
#include "libraries/xui.h"

namespace
{
constexpr int32_t kLoadingScene = 96;
constexpr int32_t kGameInfoScene = 98;
constexpr int32_t kResultsScene = 97;
constexpr int32_t kConnected = 5;
constexpr int32_t kTextSize = 256;
constexpr int32_t kBarAY = 2;           // the bar Common_util_825553C8 opens with A and Y
constexpr int32_t kShowScoresKey = 0x5804; // Y
constexpr int32_t kModeWaitingForHost = 6;
constexpr int32_t kModeLoading = 8;
constexpr int32_t kLastPage = 4;
constexpr uint32_t kPauseMs = 500;
constexpr uint32_t kWordMs = 500;
constexpr uint32_t kMinTipMs = 5000;

Profile* Owner(const UIScene* scene)
{
    return scene->userIndex == kSharedSceneSlot ? g_session.players[0] : Profile_FindLocal(scene->userIndex);
}

uint64_t NowMs()
{
    return SystemClock_GetInstance()->GetMilliseconds();
}

// A series is on and has rounds behind it.
bool SeriesStarted()
{
    const MultiplayerResultsState* const results = Common_util_824DCC38();
    return results->isSeries && results->seriesResults->finishedRounds;
}

// The lobby waits for the host: a running series with games left, one world, and a client of a connected party.
bool WaitingForHost()
{
    const MultiplayerInfo* const info = Multiplayer_GetInfo();
    if (!info->isSeries || !info->isSeriesRunning)
        return false;
    const MultiplayerResultsState* const results = Common_util_824DCC38();
    if (!results->isSeries || static_cast<uint32_t>(results->seriesResults->finishedRounds) >= static_cast<uint32_t>(info->seriesGames))
        return false;
    const auto worlds = std::count_if(std::begin(g_worldSlots), std::end(g_worldSlots),
                                      [](const WorldSlot& slot) { return slot.world != nullptr; });
    if (worlds != 1 || g_partyParty->state != kConnected)
        return false;
    const NetMachine* const local = g_partyParty->localMachine;
    return !(local && local->isHost);
}

// The option the party's options give the kind, by its text key; empty unconnected or without options.
std::u16string OptionText(uint32_t kind)
{
    MultiplayerSession* const party = g_partyParty;
    if (party->state != kConnected)
        return u"";
    const auto* const options = reinterpret_cast<const ComponentOptionsVDT*>(
        Caff_Pointer(static_cast<uint32_t>(PartyFields(party)->componentOptions.vf14())));
    if (!options)
        return u"";
    char16_t text[kTextSize] = {};
    LocTextReader_Get(&g_multiplayerText, kComponentOptions[kind].textKeys[options->options[kind]], text, kTextSize, 1);
    return text;
}
} // namespace

void* g_startLobbyClass;             // 0x82E1040C
void* g_startLobbyBaseClass;         // 0x82E10408
void* g_multiplayerResultsClass;     // 0x82E10454
void* g_multiplayerResultsBaseClass; // 0x82E10450

// 0x82568370
int32_t MultiPlayerLoading_c_CreateInstance(void* object, void** instance)
{
    *instance = nullptr;
    auto* const scene = new MultiPlayerLoading_c();
    if (!scene)
        return static_cast<int32_t>(0x8007000Eu);
    scene->object = object;
    *instance = scene;
    return 0;
}

MultiPlayerLoading_c::MultiPlayerLoading_c() : UIScene(kLoadingScene) {}

// 0x82568480
// 0x82568430 is the deleting form: the destructor and Mem_Free.
MultiPlayerLoading_c::~MultiPlayerLoading_c() = default;

// 0x825684D0. Sets the lobby list up as loading, opens the game info, and with a series begun the series scores,
// shown faded out.
int32_t MultiPlayerLoading_c::OnInit(const void*)
{
    XuiElementGetChildById(this->object, u"startLobby", &startLobby);
    XuiElementGetChildById(this->object, u"tipsBox", &tipsBox);
    XuiElementGetChildById(startLobby, u"startLobbyList", &startLobbyListElement);
    if (!g_startLobbyClass)
    {
        g_startLobbyClass = XuiFindClass(u"MultiPlayerMenu_StartLobby_c");
        g_startLobbyBaseClass = XuiFindClass(u"XuiList");
    }
    void* instance = nullptr;
    XuiCpp_InstanceFromHandle(startLobbyListElement, &instance);
    lobbyList = static_cast<MultiPlayerMenu_StartLobby_c*>(instance);
    lobbyList->isLoading = 1;
    UsesStr_mpmenus_StartLobbyChoosingTeams(lobbyList, kModeLoading, 0);
    UsesStr_statusTextGroup(lobbyList, startLobby);
    UsesStr_mpmenus_ChallengeWaitingForPlayers(lobbyList, 1);

    const uint8_t infoParams[3] = {1, 1, 1};
    UIScene_LoadChildScene(this, u"gameInfoScene", kGameInfoScene, &gameInfoScene, userIndex, ownerWorld, 0, 0, infoParams, 0);
    gameInfo = MultiPlayerMenu_GameInfo_c_FromHandle(App_FindScene(app, gameInfoScene));
    gameInfo->wantedPage = Common_util_8226D180() ? 4 : 2;
    XuiElementSetShow(gameInfo->object, 0);

    void* bubble = nullptr;
    XuiElementGetChildById(tipsBox, u"tipsText", &bubble);
    tipsText = SpeechBubble_FromObject(bubble);
    const SpeechBubbleText text{0, 0, u"", 3};
    const SpeechBubbleTyping typing{1.0f, 2.0f, 2.0f, 0};
    SpeechBubble_SetTyping(tipsText, &text, &typing);

    if (g_session.hasFirstPlayer)
        buttonBarScene = Common_util_825553C8(Owner(this), kBarAY, 1);

    if (SeriesStarted())
    {
        const MultiplayerResultsState* const results = Common_util_824DCC38();
        const SeriesResults* const series = results->seriesResults;
        const ResultsSceneParams params{1, results->gameResults, series, 1};
        const uint32_t count = static_cast<uint32_t>(series->players.size()) + (series->hasSides ? 0 : 8);
        UIScene_LoadChildScene(this, u"seriesResultsScene", kResultsScene, &seriesResultsScene, userIndex, ownerWorld, count, count, &params,
                               0);
        void* const object = App_FindScene(app, seriesResultsScene);
        if (!g_multiplayerResultsClass)
        {
            g_multiplayerResultsClass = XuiFindClass(u"MultiPlayerResults");
            g_multiplayerResultsBaseClass = XuiFindClass(u"XuiScene");
        }
        instance = nullptr;
        XuiCpp_InstanceFromHandle(object, &instance);
        seriesResults = static_cast<MultiPlayerResults*>(instance);
        XuiElementSetShow(seriesResults->object, 1);
        Common_util_821E81A0(seriesResults->object, 0.0f);
    }
    else
    {
        seriesResults = nullptr;
        seriesResultsScene = kNoScene;
    }
    openTime = NowMs();
    return 1;
}

// 0x82568810. The button bar and game info go; the series results stay with the scene.
void MultiPlayerLoading_c::vf5()
{
    tipsText = nullptr;
    if (buttonBarScene != kNoScene)
    {
        const uint32_t bar = buttonBarScene;
        App_CloseScene(g_app, &bar, 1);
        buttonBarScene = kNoScene;
    }
    lobbyList = nullptr;
    App_CloseScene(app, &gameInfoScene, 1);
    gameInfoScene = kNoScene;
    gameInfo = nullptr;
}

// 0x82568880. Steps the lobby and the bar's labels, then the game info and, while the game loads, the tips.
void MultiPlayerLoading_c::vf6(float frameTime)
{
    if (lobbyList)
    {
        if (!showsSeriesResults)
        {
            StartLobby_EnsureListFocus(lobbyList);
            MultiPlayerLoading_util_82582870(lobbyList, frameTime);
            lobbyList->vf23();
            UsesStr_mpmenus_StartLobbyChoosingTeams(lobbyList, WaitingForHost() ? kModeWaitingForHost : kModeLoading, 0);
        }
        ButtonBarLabels labels;
        Common_util_82568308(&labels);
        if (buttonBarScene != kNoScene)
        {
            const char* key = "";
            if (SeriesStarted())
            {
                if (showsSeriesResults)
                {
                    if (seriesResults->shownList)
                        MultiPlayerResults_AddGamercardButtonLabels(seriesResults, &labels);
                    key = "mpfrontend_loading_showgameinfo";
                }
                else
                {
                    lobbyList->vf24(&labels);
                    key = "mpfrontend_loading_showseriesscores";
                }
            }
            else
            {
                lobbyList->vf24(&labels);
            }
            Common_util_82555650(buttonBarScene, labels.a.c_str(), "", "", labels.y.c_str(), key, "", "");
        }
    }

    if (gameInfo)
    {
        gameInfo->isVisible = !showsSeriesResults;
        if (LoadingScreen_ShouldPump())
            gameInfo->vf6(frameTime);
        if (Game_IsLoading())
        {
            bool next = true;
            if (tip.wasShown)
            {
                if (!MultiPlayerLoading_IsMinTimeElapsed(&tip))
                {
                    next = false;
                }
                else if (tip.text.empty() && ++tipPage == kLastPage + 1)
                {
                    tipPage = kLastPage;
                }
            }
            if (next)
            {
                tip.text = tip.text.empty() ? UsesStr_mpmenus_ComponentOptionsSummary(this) : u"";
                tip.shownTime = NowMs();
                tip.wasShown = 1;
            }
            if (tipsText)
                SpeechBubble_SetText(tipsText, tip.text.c_str(), 0, 0);
        }
    }

    if (tipsText)
        SpeechBubble_Update(tipsText, frameTime);
}

// 0x82568D68. Y swaps the lobby for the series scores and back; otherwise the lobby may offer to cancel.
int32_t MultiPlayerLoading_c::vf13(void*, int32_t key, uint8_t user)
{
    if (key == kShowScoresKey && seriesResults)
    {
        showsSeriesResults = !showsSeriesResults;
        if (showsSeriesResults)
        {
            Common_util_821E81A0(seriesResults->object, 1.0f);
            Common_util_821E81A0(startLobby, 0.0f);
            XuiElementSetShow(gameInfo->object, 0);
            j_XuiElementSetUserFocus(seriesResults->object, seriesResults->userIndex);
        }
        else
        {
            Common_util_821E81A0(seriesResults->object, 0.0f);
            Common_util_821E81A0(startLobby, 1.0f);
            XuiElementSetShow(gameInfo->object, 1);
            StartLobby_EnsureListFocus(lobbyList);
        }
        XuiElementSetShow(tipsBox, 1);
        return 1;
    }
    if (showsSeriesResults || !lobbyList->wantsGroup)
        return 0;
    return UsesStr_mpmenus_wouldyouliketocancelthisgame(lobbyList, key, user) ? 1 : 0;
}

// 0x82568E80. Compared in 32 bits, as the Xbox does.
bool MultiPlayerLoading_IsMinTimeElapsed(const MultiPlayerLoading_Tip* tip)
{
    const auto now = static_cast<uint32_t>(NowMs());
    const auto shown = static_cast<uint32_t>(tip->shownTime);
    if (tip->text.empty())
        return now > shown + kPauseMs;
    const auto words = static_cast<uint32_t>(WString_Split(tip->text, u" ").size());
    return now > shown + std::max(kWordMs * words, kMinTipMs);
}

// 0x82568F78. Page 1 fills the "%S"s of its count's summary with each kind and its option; the Xbox drops what
// follows the last one, and traps when the values run out.
std::u16string UsesStr_mpmenus_ComponentOptionsSummary(MultiPlayerLoading_c* scene)
{
    if (!scene->tipPage)
        scene->tipPage = (UsesStr_mpmenus_ComponentOptionsSummary_helper_824CB1C0(UIManager_Get()) == 0) + 1;
    switch (scene->tipPage)
    {
    case 1:
    {
        const std::vector<uint32_t>& kinds = scene->gameInfo->componentOptionsList->componentKinds;
        const std::string key = "mpmenus_ComponentOptionsSummary" + std::to_string(kinds.size());
        char16_t text[kTextSize] = {};
        LocTextReader_Get(&g_multiplayerText, key.c_str(), text, kTextSize, 1);
        std::vector<std::u16string> values;
        for (const uint32_t kind : kinds)
        {
            values.push_back(MultiPlayerMenu_GetLocStringByIndex(kind));
            values.push_back(OptionText(kind));
        }
        const std::u16string format = text;
        std::u16string out;
        size_t start = 0;
        for (const std::u16string& value : values)
        {
            const size_t found = format.find(u"%S", start);
            if (found == std::u16string::npos)
                break;
            out += format.substr(start, found - start);
            out += value;
            start = found + 2;
        }
        return out;
    }
    case 2:
    {
        const LiveChallenge* const challenge = Class82151840_util();
        return challenge ? challenge->description : u"";
    }
    case 3:
    {
        const LiveChallenge* const challenge = Class82151840_util();
        if (!challenge)
            return u"";
        if (Common_util_8226D180())
            return challenge->coopLoadingText;
        return Multiplayer_IsTeamGame() ? challenge->teamLoadingText : challenge->noTeamsLoadingText;
    }
    case kLastPage:
        return UsesStr_mpmenus_ComponentOptionsSummary_helper();
    default:
        return u"";
    }
}
