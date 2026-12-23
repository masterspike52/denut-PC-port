#include "game/mp_series.h"

#include <ios>
#include <sstream>

#include "core/bit_stream.h"
#include "core/caff.h"
#include "core/memory.h"
#include "game/engine.h"
#include "game/mp_menu.h"
#include "game/mp_prompts.h"
#include "game/mp_results.h"
#include "game/party_party.h"
#include "game/session.h"
#include "game/transitions.h"
#include "game/ui.h"
#include "game/worlds.h"

namespace
{
constexpr int32_t kConnected = 5;
constexpr uint32_t kSeriesMenu = 3;   // the menu's matchTypeMenu's matchType for a series
constexpr int32_t kAllSeries = 0;     // "SeriesType_All"
constexpr int32_t kRaceSeries = 1;    // "SeriesType_AllRaces"
constexpr int32_t kTaskSeries = 2;    // "SeriesType_AllTasks"
constexpr int32_t kCustomSeries = 3;  // "SeriesType_Custom"
constexpr int32_t kNoSeries = 4;
constexpr int32_t kAllCategory = 6;
constexpr int32_t kRaceCategory = 3;
constexpr int32_t kTaskCategory = 2;
constexpr int32_t kCountBits = 6;
constexpr int32_t kRunningSlot = 1; // a world slot's sceneId while its game runs

// off_82D8CEF4
constexpr const char* kSeriesTypeNames[5] = {"SeriesType_All", "SeriesType_AllRaces", "SeriesType_AllTasks",
                                             "SeriesType_Custom", "STATE_NONE"};

uint8_t Round(const MultiplayerSession* party)
{
    return static_cast<uint8_t>(PartyFields(party)->seriesIndex.vf14());
}

// StdVector16_NotEqual (0x824E5E18) compares the ids only.
bool SameIds(const std::vector<MultiPlayerMenu_SpecificChallengeMenu_c_24>& a,
             const std::vector<MultiPlayerMenu_SpecificChallengeMenu_c_24>& b)
{
    if (a.size() != b.size())
        return false;
    for (size_t i = 0; i < a.size(); ++i)
    {
        if (a[i].challengeId != b[i].challengeId)
            return false;
    }
    return true;
}

void DropHold(MultiplayerInfo* info)
{
    if (g_transitionHolds-- == 1)
        Transitions_RestoreAfterHold();
    info->holdsTransitions = 0;
}

// Inlined on the Xbox: the host checks the menu's series against what it last sent and sends a new one on a change,
// then marks the series running and moves the round on.
void UpdateHost(MultiplayerInfo* info, MultiplayerSession* party, bool several, uint32_t round)
{
    UIManager_B4* const menu = info->menu;
    bool changed = false;
    const auto type = static_cast<uint32_t>(menu->seriesTypeMenu->seriesType);
    const bool series = menu->matchTypeMenu->matchType == static_cast<int32_t>(kSeriesMenu);
    if (series != (info->isSeries != 0))
    {
        info->isSeries = series;
        changed = true;
    }
    if (info->isSeries)
    {
        int32_t kind = kNoSeries;
        if (type == 0)
            kind = kAllSeries;
        else if (type == 1)
            kind = kRaceSeries;
        else if (type < 3)
            kind = kTaskSeries;
        else if (type == 3)
            kind = kCustomSeries;
        if (kind != info->seriesType)
        {
            round = 0;
            NetField_SetByteInRange(&PartyFields(party)->seriesIndex, 0);
            info->seriesType = kind;
            changed = true;
        }
        if (info->seriesType == kCustomSeries)
        {
            const std::vector<MultiPlayerMenu_SpecificChallengeMenu_c_24>& challenges = menu->customSeriesMenu->challenges;
            if (!SameIds(challenges, info->seriesChallenges))
            {
                info->seriesChallenges = challenges;
                changed = true;
            }
        }
        const auto* const sent = reinterpret_cast<const GameLiveSeriesVDT*>(
            Caff_Pointer(static_cast<uint32_t>(PartyFields(party)->currentSeries.vf14())));
        if (!sent || (!info->isSeriesRunning && !MultiplayerPrompts_util_824D1CA8(UIManager_Get()->matchmaking) &&
                      sent->seriesType != kCustomSeries && sent->includesDlc != static_cast<uint8_t>(g_loadedDlcCount > 0)))
            changed = true;
    }

    if (changed)
    {
        auto* const rules = new GameLiveSeriesVDT();
        rules->isSeries = info->isSeries;
        if (info->isSeries)
        {
            rules->seriesType = info->seriesType;
            if (info->seriesType == kCustomSeries)
                rules->challenges = info->seriesChallenges;
            else
                rules->challenges.clear();
        }
        rules->includesDlc = g_loadedDlcCount > 0;
        NetField_SetRefPtr(&PartyFields(party)->currentSeries, rules);
        NetField_SetByteInRange(&PartyFields(party)->seriesIndex, 0);
    }

    NetField_SetBool(&PartyFields(party)->isSeriesRunning, info->isSeriesRunning != 0);
    if (!info->isSeriesRunning || several)
        return;
    const uint32_t started = info->gamesStarted;
    if (started >= static_cast<uint32_t>(info->seriesGames))
        return;
    if (round < started)
    {
        ++round;
        NetField_SetByteInRange(&PartyFields(party)->seriesIndex, static_cast<uint8_t>(round));
        if (info->isSeries && info->isSeriesRunning)
        {
            LiveChallengeChoice challenge;
            MultiplayerPrompts_util_824E45C8(&challenge, info);
            MultiplayerPrompts_util_824C1690(&PartyFields(party)->gameType, &challenge);
        }
    }
    const bool sent = info->isSeries && info->isSeriesRunning && Common_util_82679718(&PartyFields(party)->currentSeries) &&
                      Common_util_82679718(&PartyFields(party)->seriesIndex) &&
                      Common_util_82679718(&PartyFields(party)->gameType);
    if (!sent || !g_isOnline || !UIManager_Get()->isInLobby)
        return;
    if (UsesStr_MM_STARTING(UIManager_Get()->matchmaking, g_session.players[0]))
        info->hasStartedNextGame = 1;
    else
        NetField_SetBool(&PartyFields(party)->isSeriesRunning, false);
}
} // namespace

void* GameLiveSeriesVDT::operator new(size_t size) noexcept
{
    return Mem_Alloc(static_cast<uint32_t>(size));
}

void GameLiveSeriesVDT::operator delete(void* block)
{
    if (block)
        Mem_Free(block);
}

GameLiveSeriesVDT::GameLiveSeriesVDT()
{
    referenceCount = 1;
}

// 0x824B7188
GameLiveSeriesVDT* GameLiveSeriesVDT_Create()
{
    return new GameLiveSeriesVDT;
}

// 0x824E4D00
void GameLiveSeriesVDT::vf0(void*, BitStream* stream)
{
    BitStream_WriteBits(stream, isSeries != 0, 1);
    if (!isSeries)
        return;
    BitStream_WriteBits(stream, static_cast<uint32_t>(seriesType), 2);
    BitStream_WriteBits(stream, includesDlc != 0, 1);
    if (seriesType != kCustomSeries)
        return;
    BitStream_WriteBits(stream, static_cast<uint32_t>(challenges.size()), kCountBits);
    for (const MultiPlayerMenu_SpecificChallengeMenu_c_24& challenge : challenges)
    {
        BitStream_WriteBits(stream, challenge.isRandom != 0, 1);
        BitStream_WriteBits(stream, challenge.challengeId, static_cast<int32_t>(g_liveChallengeIdBits));
    }
}

// 0x824E4E48
void GameLiveSeriesVDT::vf1(void*, BitStream* stream)
{
    isSeries = BitStream_ReadBool(stream);
    if (!isSeries)
        return;
    seriesType = static_cast<int32_t>(BitStream_ReadBitsOrZero(stream, 2));
    includesDlc = BitStream_ReadBool(stream);
    if (seriesType != kCustomSeries)
        return;
    uint32_t count = BitStream_ReadBitsOrZero(stream, kCountBits);
    challenges.reserve(count);
    for (; count; --count)
    {
        const bool random = BitStream_ReadBool(stream);
        const uint32_t id = BitStream_ReadBitsOrZero(stream, static_cast<int32_t>(g_liveChallengeIdBits));
        LiveChallenge* const challenge = MultiPlayerMenu_util(id);
        MultiPlayerMenu_SpecificChallengeMenu_c_24 entry = {};
        entry.challengeId = id;
        entry.category = static_cast<uint32_t>(challenge->category);
        entry.isRandom = random;
        entry.challenge = challenge;
        challenges.push_back(entry);
    }
}

// 0x82A6AA10, shared with other classes.
int32_t GameLiveSeriesVDT::vf2()
{
    return 8;
}

// 0x824E4FA8. The game count's brace is left open, as on the Xbox.
std::string GameLiveSeriesVDT::vf3(int32_t)
{
    std::ostringstream text;
    text << "gameLiveSeriesVDT_c - active {" << std::boolalpha << (isSeries != 0) << "} type {"
         << kSeriesTypeNames[seriesType] << "}";
    if (seriesType == kCustomSeries)
        text << ", num games {" << static_cast<unsigned long>(challenges.size());
    return text.str();
}

// 0x824E4C98
void GameLiveSeriesVDT::vf4(int32_t flags)
{
    if (flags & 1)
        delete this;
    else
        this->~GameLiveSeriesVDT();
}

// 0x824E3C78
void MultiplayerPrompts_Update_helper_824E3C78(MultiplayerInfo* info)
{
    const UIManager_B4* const menu = info->menu;
    MultiplayerSession* const party = info->party;
    const bool active = menu && menu->mainMenu && party->state == kConnected && !party->isLeaveWanted && !party->mustLeave &&
                        g_session.hasFirstPlayer && !UIManager_Get()->leavesMultiplayer && UIManager_Get()->isMenuOpen;
    if (!active)
    {
        if (info->isSeriesRunning)
            Common_util_824E4558(info);
        if (info->holdsTransitions)
            DropHold(info);
        return;
    }

    ++info->promptUpdates;
    uint32_t worlds = 0;
    for (const WorldSlot& slot : g_worldSlots)
    {
        if (slot.world)
            ++worlds;
    }
    const bool several = worlds > 1;
    const uint32_t round = Round(party);
    if (party->localMachine && party->localMachine->isHost)
        UpdateHost(info, party, several, round);
    else
        info->isSeries = static_cast<uint8_t>(PartyFields(party)->matchType.vf14()) == kSeriesMenu;

    if (info->isSeries)
    {
        if (!info->hadTwoWorlds && several)
        {
            if (!info->isSeriesRunning && !round)
            {
                info->isSeriesRunning = 1;
                info->gamesStarted = 0;
                const auto games = static_cast<uint32_t>(info->seriesGames);
                const bool teamGame = Multiplayer_IsTeamGame();
                MultiplayerResultsState* const results = Common_util_824DCC38();
                if (results->seriesResults)
                    MultiplayerPrompts_util_824DCCB0(results->seriesResults);
                results->seriesResults = new SeriesResults(games, teamGame);
                results->isSeries = 1;
            }
            if (info->isSeriesRunning)
                info->gamesStarted = Round(party) + 1u;
        }
        if (info->hasStartedNextGame && !MultiplayerPrompts_util_824D1CA8(UIManager_Get()->matchmaking))
        {
            if (UIManager_Get()->matchmaking->wasStopped)
                NetField_SetBool(&PartyFields(info->party)->isSeriesRunning, false);
            info->hasStartedNextGame = 0;
        }
        if (info->isSeriesRunning && !several && info->gamesStarted == static_cast<uint32_t>(info->seriesGames))
        {
            ++info->seriesEndedCount;
            Common_util_824E4558(info);
        }
    }
    info->hadTwoWorlds = several;

    if (info->showsSeriesResults)
    {
        WorldLevel* level = nullptr;
        for (const WorldSlot& slot : g_worldSlots)
        {
            if (slot.sceneId == kRunningSlot)
            {
                if (slot.world)
                    level = slot.world->level;
                break;
            }
        }
        UsesStr_dialog_results_teamserieswin(Common_util_824DCC38(), level);
        info->showsSeriesResults = 0;
    }
    if (!(info->isSeries && info->isSeriesRunning) && info->holdsTransitions)
        DropHold(info);
}

// 0x824E4558
void Common_util_824E4558(MultiplayerInfo* info)
{
    if (!info->isSeriesRunning)
        return;
    if (info->seriesType == kCustomSeries && info->menu)
        Group8257B1D8(info->menu->customSeriesMenu);
    info->isSeriesRunning = 0;
    Common_util_824DCC38()->isSeries = 0;
    info->promptUpdates = 0;
}

// 0x824E4A70. Back at the menu in a running series: one that didn't finish its rounds ends, and the transition is held.
void Class82150178_vf18_helper(MultiplayerInfo* info)
{
    if (info->isSeries && info->isSeriesRunning)
    {
        ++info->menuReturnCount;
        if (static_cast<int32_t>(info->gamesStarted) != Common_util_824DCC38()->seriesResults->finishedRounds)
            Common_util_824E4558(info);
    }
    if (info->isSeries && info->isSeriesRunning && !info->holdsTransitions)
    {
        Transitions_Begin(0, 0);
        info->holdsTransitions = 1;
    }
}

// 0x824E45C8
LiveChallengeChoice* MultiplayerPrompts_util_824E45C8(LiveChallengeChoice* out, MultiplayerInfo* info)
{
    return MultiplayerPrompts_util_824E4B48(out, info, Round(info->party));
}

// 0x824E4B48
LiveChallengeChoice* MultiplayerPrompts_util_824E4B48(LiveChallengeChoice* out, const MultiplayerInfo* info, uint32_t game)
{
    const bool first = info->includesDlc != 0;
    uint32_t id = 0;
    switch (info->seriesType)
    {
    case kAllSeries:
        // Inlined on the Xbox.
        id = MultiplayerPrompts_util_824AD210(kAllCategory, game, first)->id;
        out->isRandom = false;
        break;
    case kRaceSeries:
        id = MultiplayerPrompts_util_824AD210(kRaceCategory, game, first)->id;
        out->isRandom = false;
        break;
    case kTaskSeries:
        id = MultiplayerPrompts_util_824AD210(kTaskCategory, game, first)->id;
        out->isRandom = false;
        break;
    default:
        if (info->seriesType == kCustomSeries && !info->seriesChallenges.empty())
        {
            const MultiPlayerMenu_SpecificChallengeMenu_c_24& challenge = info->seriesChallenges.at(game);
            out->id = challenge.challengeId;
            out->category = static_cast<int32_t>(challenge.category);
            out->isRandom = challenge.isRandom != 0;
            out->challenge = static_cast<LiveChallenge*>(challenge.challenge);
            return out;
        }
        out->isRandom = true;
        break;
    }
    out->id = id;
    out->challenge = MultiPlayerMenu_util(id);
    out->category = out->challenge->category;
    return out;
}
