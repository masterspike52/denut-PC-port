#include "game/mp_prompts.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <iterator>
#include <map>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

#include "core/bit_stream.h"
#include "core/caff.h"
#include "core/string_util.h"
#include "core/system_clock.h"
#include "game/achievements.h"
#include "game/anim_events.h"
#include "game/audio.h"
#include "game/blueprint_save.h"
#include "game/challenges.h"
#include "game/engine.h"
#include "game/entity.h"
#include "game/entity_math.h"
#include "game/entity_sight.h"
#include "game/entity_states.h"
#include "game/frontend.h"
#include "game/ingame_view.h"
#include "game/level_elements.h"
#include "game/live_challenges.h"
#include "game/live_search.h"
#include "game/live_session.h"
#include "game/loading_screen.h"
#include "game/mp_game_info.h"
#include "game/mp_menu.h"
#include "game/mp_menu_stack.h"
#include "game/mp_options.h"
#include "game/mp_results.h"
#include "game/mp_series.h"
#include "game/multiplayer.h"
#include "game/net_game_fields.h"
#include "game/network.h"
#include "game/party_party.h"
#include "game/party_slave.h"
#include "game/profiles.h"
#include "game/replay_download.h"
#include "game/session.h"
#include "game/start_lobby.h"
#include "game/transitions.h"
#include "game/ui.h"
#include "game/worlds.h"
#include "libraries/xui.h"

uint8_t g_mainMenuItemsEnabled[8]; // 0x82E10368
int32_t g_mainMenuItemKinds[8];    // 0x82E10370

namespace
{
constexpr int32_t kConnected = 5;
constexpr int32_t kLeaveForMenu = 35;   // the menu asked to leave
constexpr int32_t kLeaveForGuest = 25;  // the guest prompt stopped the step
constexpr int32_t kMessageWaitingAlone = 62;
constexpr int32_t kMessageLeft = 39;
constexpr int32_t kSeriesListBusy = 3;
constexpr uint32_t kStartItem = 2;      // the main menu item that needs the party's local machine to host
constexpr int32_t kLocalPlayers = 4;
constexpr uint32_t kSkillRefresh = 10000; // milliseconds after a game before the skill is read again
constexpr float kDefaultMu = 3.0f;
constexpr float kDefaultSigma = 1.0f;
constexpr uint8_t kInt64Data = 2;  // XUSER_DATA_TYPE_INT64
constexpr uint8_t kDoubleData = 3; // XUSER_DATA_TYPE_DOUBLE

// The party's match state, 4 bits.
constexpr uint32_t kPickingTeams = 11;
constexpr uint32_t kWaitingForOthers = 10;
constexpr uint32_t kStopped = 14;

// Start blockers in UIManager_B4::startBlockers.
constexpr uint32_t kBlockNotHost = 1;
constexpr uint32_t kBlockMatchmaking = 2;
constexpr uint32_t kBlockTooFew = 4;
constexpr uint32_t kBlockStepping = 8;
constexpr uint32_t kBlockUnsent = 0x10;
constexpr uint32_t kBlockClassOne = 0x20;
constexpr uint32_t kBlockTooMany = 0x40;

// dword_82144690 and dword_82144654.
constexpr uint32_t kSearchOffsets[15] = {0, 2, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10};
constexpr int32_t kSearchWidths[15] = {2, 8};
// dword_82144744 and dword_82122040.
constexpr uint32_t kSeedOffsets[15] = {0, 1, 17, 17, 17, 17, 17, 17, 17, 17, 17, 17, 17, 17, 17};
constexpr int32_t kSeedWidths[15] = {1, 16};
// dword_821160DC and dword_821160A0.
constexpr uint32_t kSlaveOffsets[15] = {0, 1, 2, 3, 19, 19, 19, 19, 19, 19, 19, 19, 19, 19, 19};
constexpr int32_t kSlaveWidths[15] = {1, 1, 1, 16};
// dword_821161F8: has a skill, games, mu and sigma.
constexpr int32_t kSkillWidths[4] = {1, 6, 16, 16};
constexpr float kSkillScale = 0.0001f;
constexpr int32_t kSearchCriteria = 10;
constexpr int32_t kFirstTeamFlag = 1610;
constexpr int32_t kLastTeamFlag = 1615;
constexpr float kBigTeamProgress = 0.48f;
constexpr int32_t kSmallTeam = 3;
constexpr int32_t kBigTeam = 7;
constexpr const char* kGameModeContext = "Game Mode";
constexpr uint32_t kNoticeDelay = 4000; // milliseconds
constexpr size_t kMaxNoticeNames = 4;
constexpr int32_t kMessageLeftGame = 48;    // plus the names: USER_HAS_LEFT_GAME_1 to 4
constexpr int32_t kMessageLeftParty = 52;   // USER_HAS_LEFT_PARTY to 4
constexpr int32_t kMessageJoinedParty = 56; // USER_HAS_JOINED_PARTY to 4
constexpr int32_t kMessageCount = 65;
constexpr uint32_t kNoColour = 255;
constexpr int32_t kSharedUser = 255; // a menu's player for no one pad: the first player
constexpr uint32_t kGreyColour = 0x808080FF;
// The party's match type, as kMatchTypeSuffixes names them.
constexpr uint8_t kRankedMatch = 0;
constexpr uint8_t kSocialMatch = 1;
constexpr uint8_t kPrivateSeries = 3;
constexpr uint8_t kCoopMatch = 4;
constexpr int32_t kSearchCount = 4;
constexpr int32_t kFallbackCategory = 2;
constexpr int32_t kModeSystemLink = 1;
constexpr int32_t kModeOnline = 2;
constexpr int32_t kModeLocal = 3;
constexpr uint32_t kMatchSlots = 8;
constexpr uint32_t kForcedSlots = 2;
constexpr uint32_t kVersionProperty = 0x10000002;
constexpr uint32_t kPartyProperty = 0x10000003;
constexpr uint32_t kValueProperty = 0x10000009;
constexpr float kMicroseconds = 1e-6f;
// dword_82144708 and dword_821446CC: a machine's match field, by the indices below.
constexpr uint32_t kMatchOffsets[6] = {0, 1, 65, 193, 481, 486};
constexpr int32_t kMatchWidths[6] = {1, 64, 128, 288, 5, 5};
constexpr uint32_t kMatchHas = 0;
constexpr uint32_t kMatchId = 1;
constexpr uint32_t kMatchKey = 2;
constexpr uint32_t kMatchHost = 3;
constexpr uint32_t kMatchPublic = 4;
constexpr uint32_t kMatchPrivate = 5;
constexpr uint32_t kMatchBytes = 62;
constexpr uint32_t kMatchBuffer = 112; // what the Xbox copies the field's bytes into
constexpr uint64_t kJoinWait = 2500;   // milliseconds between tries at joining a match found
constexpr uint64_t kHostWait = 1000;   // and at hosting one
constexpr int32_t kLeaveBlocked = 0x1C;
constexpr int32_t kLeaveForMatch = 0x1D; // a "Party" machine is in a match that isn't ours
constexpr uint16_t kElementType4 = 4;    // where 824CFF48 puts a pad's avatar
constexpr uint32_t kPlayerClass = 1;
// dword_821447BC and dword_82144780: the "Party" party's session vars, the match its host takes it to. 3 is set
// while the move is pending.
constexpr uint32_t kMoveOffsets[13] = {0, 288, 352, 480, 481, 482, 486, 487, 497, 505, 506, 509, 510};
constexpr int32_t kMoveWidths[13] = {288, 64, 128, 1, 1, 4, 1, 10, 8, 1, 3, 1, 1};
constexpr uint32_t kMoveHost = 0;
constexpr uint32_t kMoveId = 1;
constexpr uint32_t kMoveKey = 2;
constexpr uint32_t kMovePending = 3;
constexpr uint32_t kMoveBytes = 64;
// What UsesStr_wouldyouliketotakeyourpartywithyou is told of a match: 3 to join it; the rest are refusals, with 6
// and 7 saying nothing.
constexpr int32_t kJoinMatch = 3;
constexpr int32_t kTakeAsk = 0;   // the host asks whether to take the party along
constexpr int32_t kTakeParty = 1; // the host takes it, through the session vars
constexpr int32_t kGoAlone = 2;
constexpr int32_t kMessageNoSlots = 9;
constexpr int32_t kMessageTooFewSlots = 14;
constexpr int32_t kMessageTooFewForParty = 15;
constexpr int32_t kMessageOtherFlags = 16;   // the match's Common_util_824CB450 bit isn't ours
constexpr int32_t kMessageOtherVersion = 17; // nor its protocol version
constexpr uint64_t kMoveWait = 15000;    // milliseconds after the results that a party move may still start
constexpr uint64_t kMoveTimeout = 17000; // and after which it's tried or given up

bool IsHost(const MultiplayerSession* party)
{
    return party->localMachine && party->localMachine->isHost;
}

// Matchmaking's status lines go to the start lobby.
void PushStatus(UIManager_168* ui, const std::u16string& line)
{
    StartLobby_PushStatusLine(ui->manager->menu->startLobby, line);
}

// The Xbox's std::random_shuffle, drawing rand's 15 bits at a time until they cover the range.
template <typename T>
void Shuffle(std::vector<T>& items)
{
    if (items.size() < 2)
        return;
    uint32_t count = 2;
    for (auto it = items.begin() + 1; it != items.end(); ++it, ++count)
    {
        uint32_t range = 0x7FFF;
        uint32_t pick = static_cast<uint32_t>(std::rand()) & 0x7FFF;
        while (range < count && range != 0xFFFFFFFF)
        {
            pick = (pick << 15) | (static_cast<uint32_t>(std::rand()) & 0x7FFF);
            range = (range << 15) | 0x7FFF;
        }
        const auto other = items.begin() + pick % count;
        if (it != other)
            std::swap(*it, *other);
    }
}

// A session's search counts as done at 2 or 3, or at 1 when its vf2 says so.
bool SearchDone(MatchSearch* session)
{
    const auto search = static_cast<uint32_t>(session->searchState);
    return search == 1 ? session->vf2() : search == 2 || search == 3;
}

// A match's QoS score; anything that isn't 0 to 1 counts as 0.
float MatchScore(const FoundMatch& match)
{
    if (match.unkAC + match.probeScore < 0.3f)
        return 0.0f;
    const float score = ((match.roomScore + match.unkAC) * 0.5f + match.probeScore) * 0.5f;
    if (!(score >= 0.0f))
        return 0.0f;
    return score <= 1.0f ? score : 1.0f;
}

// The "Slave" party's search field, while that party is connected and hosted here.
void WriteSlaveSearch(UIManager_168* ui, uint32_t state, uint32_t value)
{
    MultiplayerSession* const slave = ui->manager->slaveParty;
    if (slave->state != kConnected || !IsHost(slave))
        return;
    NetField2_WriteField(&SlaveFields(slave)->matchmakingInfo, state, 0);
    NetField2_WriteField(&SlaveFields(slave)->matchmakingInfo, value, 1);
}

// Inlined on the Xbox: the packed value at its bit offset, or 0 past the field's size.
template <uint32_t Size>
uint32_t ReadPacked(NetField* field, uint32_t offset, int32_t width)
{
    uint8_t bytes[16];
    field->vf15(bytes);
    uint8_t* const start = bytes + (offset >> 3);
    BitStream stream{0, 0, start, Size, start, Size};
    if (const uint32_t skip = offset & 7)
        BitStream_ReadBits(&stream, static_cast<int32_t>(skip));
    return BitStream_ReadBitsOrZero(&stream, width);
}

template <uint32_t Size>
void WritePacked(NetField* field, uint32_t value, uint32_t offset, int32_t width)
{
    uint8_t bytes[16];
    field->vf15(bytes);
    uint8_t* const start = bytes + (offset >> 3);
    BitStream stream{0, 0, start, Size, start, Size};
    if (const uint32_t skip = offset & 7)
        BitStream_ReadBits(&stream, static_cast<int32_t>(skip));
    BitStream_WriteBits(&stream, value, width);
    NetField_SetBytes3(field, bytes);
}

// The first world slot with a clear sceneId, or none.
GameWorld* FirstWorld()
{
    for (const WorldSlot& slot : g_worldSlots)
    {
        if (!slot.sceneId)
            return slot.world;
    }
    return nullptr;
}

int32_t CountWorlds()
{
    int32_t count = 0;
    for (const WorldSlot& slot : g_worldSlots)
    {
        if (slot.world)
            ++count;
    }
    return count;
}

bool OneWorld()
{
    return CountWorlds() == 1;
}

// Inlined on the Xbox: a stream of size bytes over a packed field's bytes from the bit on.
BitStream StreamAt(uint8_t* bytes, uint32_t offset, uint32_t size)
{
    uint8_t* const start = bytes + (offset >> 3);
    BitStream stream{0, 0, start, size, start, size};
    if (const uint32_t skip = offset & 7)
        BitStream_ReadBits(&stream, static_cast<int32_t>(skip));
    return stream;
}

BitStream MatchStream(uint8_t* bytes, uint32_t index)
{
    return StreamAt(bytes, kMatchOffsets[index], kMatchBytes);
}

BitStream MoveStream(uint8_t* bytes, uint32_t index)
{
    return StreamAt(bytes, kMoveOffsets[index], kMoveBytes);
}

// The party is creating a session or connecting, or is connected.
bool InMatch(const MultiplayerSession* party)
{
    const int32_t state = party->state;
    return state == 2 || state == 3 || state == 1 || state == 4 || state == kConnected;
}

void SetLobbyMode(UIManager* manager, int32_t mode, uint32_t count)
{
    if (MultiPlayerMenu_StartLobby_c* const lobby = manager->menu->startLobby)
        UsesStr_mpmenus_StartLobbyChoosingTeams(lobby, mode, count);
}

// The challenge waits for players: the lobby shows it, the game info takes its page from the challenge size, and
// the lobby's mode follows the search.
void ShowWaiting(UIManager* manager, uint32_t size)
{
    manager->menu->startLobby->vf23();
    UIManager_B4* menu = manager->menu;
    if (!menu->showsLobby)
    {
        if (MultiPlayerMenu_StartLobby_c* const lobby = menu->startLobby)
        {
            UsesStr_mpmenus_ChallengeWaitingForPlayers(lobby, 1);
            menu->showsLobby = 1;
            MultiPlayerMenu_c_SetPartyListMode(menu, 2);
        }
        if (size <= 1)
            UI_ShowMessageId(manager, kMessageWaitingAlone);
    }

    menu = manager->menu;
    if (!menu->infoPageSet && menu->startLobby->groupState == 1 && menu->gameInfo)
    {
        const auto challengeSize = static_cast<uint32_t>(menu->matchTypeMenu->matchType);
        if (challengeSize < 2)
            menu->gameInfo->wantedPage = 1;
        else if (challengeSize <= 4)
            menu->gameInfo->wantedPage = static_cast<int32_t>(challengeSize);
        menu->infoPageSet = 1;
    }
    manager->menu->startLobby->areMachinesReady = 0;

    MultiplayerSession* const slave = manager->slaveParty;
    if (slave->state != kConnected)
    {
        SetLobbyMode(manager, 2, 0);
        return;
    }
    if (IsHost(slave) && Common_util_8268CDE8(slave) == MultiplayerPrompts_util_8268D060(slave))
        manager->menu->startLobby->areMachinesReady = 1;
    if (Class82153AD0_util_824D2AC0(manager->matchmaking))
    {
        SetLobbyMode(manager, 1, 0);
        return;
    }
    const UIManager_B4* const current = manager->menu;
    if (current && (current->matchTypeMenu->matchType == 2 || current->matchTypeMenu->matchType == 3))
    {
        SetLobbyMode(manager, 7, 0);
        return;
    }
    NetField* const search = &SlaveFields(slave)->matchmakingInfo;
    switch (MultiplayerPrompts_Update_helper_824CCAC0(search, 0))
    {
    case 0:
        SetLobbyMode(manager, 2, 0);
        break;
    case 1:
        SetLobbyMode(manager, 4, 0);
        break;
    case 2:
        SetLobbyMode(manager, 3, MultiplayerPrompts_Update_helper_824CCAC0(search, 1));
        break;
    case 3:
        SetLobbyMode(manager, 5, MultiplayerPrompts_Update_helper_824CCAC0(search, 1));
        break;
    default:
        break;
    }
}

// Not waiting: the game info lets its images go, and once the lobby stops waiting each local player's front dialog
// is messaged and a left party says so.
void StopWaiting(UIManager* manager)
{
    UIManager_B4* menu = manager->menu;
    if (menu->infoPageSet && menu->gameInfo)
    {
        menu->gameInfo->wantedPage = 0;
        MultiPlayerMenu_GameInfo_c_ReleaseImages(menu->gameInfo);
        menu->infoPageSet = 0;
    }
    menu = manager->menu;
    if (!menu->showsLobby)
        return;
    if (MultiPlayerMenu_StartLobby_c* const lobby = menu->startLobby)
    {
        UsesStr_mpmenus_StartLobbyChoosingTeams(lobby, 0, 0);
        lobby->wantsGroup = 0;
        menu->showsLobby = 0;
        MultiPlayerMenu_c_SetPartyListMode(menu, 1);
    }

    const GameWorld* const world = FirstWorld();
    if (world && world->level)
    {
        if (DialogManager* const dialogs = world->level->dialogQueue)
        {
            for (uint32_t slot = 0; slot < static_cast<uint32_t>(g_session.playerCount); ++slot)
            {
                if (Profile* const player = Session_GetLocalPlayerInSlot(slot, false))
                    Common_util_823F0CC0(dialogs, player);
            }
        }
    }

    const MultiplayerSession* const slave = manager->slaveParty;
    const int32_t state = slave->state;
    if (state != 7 && state != 6 && state != 0)
        return;
    const int32_t reason = slave->leaveReason;
    if (reason != 11 && reason != 8 && reason != 10 && reason != 37)
        return;
    const MultiplayerSession* const party = manager->party;
    if (party->state == kConnected && IsHost(party))
        MultiplayerPrompts_util_824D2C80(UIManager_Get()->matchmaking, kMessageLeft);
    else
        UI_ShowMessageId(manager, kMessageLeft);
}

// What keeps the host from starting, in UIManager_B4::startBlockers; the start item follows it.
void UpdateStartBlockers(UIManager* manager, uint32_t size)
{
    uint32_t flags = manager->canStart ? 0 : kBlockStepping;
    MultiplayerSession* const party = manager->party;
    if (party->state == kConnected && !IsHost(party))
        flags |= kBlockNotHost;
    bool sent = true;
    if (party->state == kConnected && IsHost(party))
    {
        sent = Common_util_82679718(&PartyFields(party)->currentSeries) &&
               Common_util_82679718(&PartyFields(manager->party)->seriesIndex) &&
               Common_util_82679718(&PartyFields(manager->party)->gameType);
    }
    if (!sent)
        flags |= kBlockUnsent;
    if (Multiplayer_GetInfo()->isSeries && !Multiplayer_GetInfo()->seriesGames)
        flags |= kBlockMatchmaking;
    if (manager->isCoop)
    {
        const uint32_t count = manager->menu ? manager->menu->party->vf12() : 0;
        if (count < 2)
            flags |= kBlockTooFew;
    }
    if (size == 0)
    {
        if (MultiplayerPrompts_util_824CBC80(manager))
            flags |= kBlockClassOne;
        const uint32_t count = manager->menu ? manager->menu->party->vf12() : 0;
        if (count > 4)
            flags |= kBlockTooMany;
    }

    UIManager_B4* const menu = manager->menu;
    const uint8_t allowed = flags == 0;
    menu->startBlockers = flags;
    XuiSend_XM_CONTROL_SET_ENABLE(menu->startButton, allowed);
    if (g_mainMenuItemsEnabled[kStartItem] != allowed)
    {
        g_mainMenuItemsEnabled[kStartItem] = allowed;
        menu->mainMenu->vf28();
    }
}

// The menu takes the focus while isBusy holds it and gives it back after; the Xbox reads menu without checking it.
void UpdateFocus(UIManager* manager)
{
    if (manager->isBusy == 1)
    {
        if (manager->showsBusy)
            return;
        if (UIManager_B4_338* const panel = manager->menu->busyScreen)
        {
            panel->isWanted = 1;
            j_XuiElementSetUserFocus(panel->busyScreen, panel->menu->userIndex);
        }
        manager->showsBusy = 1;
        if (g_uiWorld)
            Class82150178_util(g_uiWorld->level->dialogQueue, 4);
    }
    else if (manager->showsBusy == 1)
    {
        if (UIManager_B4_338* const panel = manager->menu->busyScreen)
            panel->isWanted = 0;
        manager->showsBusy = 0;
    }
}
} // namespace

// 0x824C5678
void MultiplayerPrompts_Update_helper_824C5678(UIManager* manager)
{
    manager->isBusy = 0;
    manager->blocksMatch = 0;
    const UIManager_B4* const asked = manager->menu;
    if (manager->leavesMultiplayer || (asked && (asked->isLeaving || asked->hasLeft)))
    {
        if (manager->party->state)
            Class82150178_util_82691D98(manager->party, kLeaveForMenu);
        if (manager->slaveParty->state)
            Class82150178_util_82691D98(manager->slaveParty, kLeaveForMenu);
        manager->isBusy = 1;
    }
    MultiplayerPrompts_Update_helper_824E3C78(Multiplayer_GetInfo());
    if (manager->isBusy)
    {
        UpdateFocus(manager);
        return;
    }
    if (!manager->menu || !manager->menu->mainMenu || !manager->isMenuOpen)
        return;

    MultiplayerPrompts_Update_helper_824CA598(manager);
    MultiplayerPrompts_Update_helper_824CBFD8(manager);
    MultiplayerPrompts_Update_helper_824C9F08(manager);
    manager->canStart = 1;
    if (UsesStr_playertwoareyousureguest(manager))
    {
        manager->wasBooted = 1;
        manager->wasLive = manager->party->mode == 2;
        MultiplayerPrompts_Update_helper_82285D20();
        manager->isBusy = 0;
        manager->blocksMatch = 1;
        UIManager_util(&manager->friendSessions);
        Class82150178_util_82691D98(manager->party, kLeaveForGuest);
        Class82150178_util_82691D98(manager->slaveParty, kLeaveForGuest);
        if (manager->isMenuOpen)
            manager->leavesMultiplayer = 1;
        return;
    }

    MultiplayerPrompts_Update_helper_824D1820(manager->matchmaking);
    MultiplayerPrompts_Update_helper_824D8DD8(manager->partyMove);
    MultiplayerPrompts_util_824CFF48(manager);
    MultiplayerPrompts_Update_helper_824CB730(manager);

    const auto size = static_cast<uint32_t>(manager->menu->matchTypeMenu->matchType);
    const MultiplayerSession* const slave = manager->slaveParty;
    const bool slaveReady = slave->state == kConnected && !slave->isLeaveWanted && !slave->mustLeave &&
                            !(g_isOnline && manager->isInLobby);
    MultiplayerSession* const party = manager->party;
    const bool ready = (party->state == kConnected && MultiplayerPrompts_util_824D1D18(manager->matchmaking) &&
                        !MultiplayerPrompts_util_82695848(party)) ||
                       slaveReady;
    const bool waiting = ready && OneWorld() && Transitions_IsIdle();
    if (waiting)
        ShowWaiting(manager, size);
    else
        StopWaiting(manager);

    if (manager->isBusy || waiting)
        manager->canStart = 0;
    MultiplayerPrompts_Update_helper_82575BA0(manager->menu->mainMenu, manager->canStart != 0);
    MultiplayerPrompts_Update_helper_824B5270(Common_util_824B4CE0());
    UpdateStartBlockers(manager, size);

    if (!manager->isBusy)
    {
        const MultiplayerInfo* const info = Multiplayer_GetInfo();
        manager->isBusy = info->isSeries && info->isSeriesRunning;
        if (!manager->isBusy)
        {
            const UIManager_B4_350* const series = manager->menu->loadSave;
            const bool busy = series->state == kSeriesListBusy || (series->isFilled && !series->slotList->isSaving);
            manager->isBusy = !busy;
        }
    }
    else
    {
        manager->isBusy = 1;
    }
    UpdateFocus(manager);
}

// 0x82575BA0
void MultiplayerPrompts_Update_helper_82575BA0(MultiPlayerMenu_MainMenu_c* menu, bool enabled)
{
    const bool host = IsHost(g_partyParty);
    if (enabled == (menu->itemsEnabled != 0) && !menu->needsEnableRefresh && (menu->wasHost != 0) == host)
        return;
    const uint8_t value = enabled;
    g_mainMenuItemsEnabled[0] = value;
    g_mainMenuItemsEnabled[kStartItem] = enabled && host;
    g_mainMenuItemsEnabled[3] = value;
    g_mainMenuItemsEnabled[6] = value;
    g_mainMenuItemsEnabled[4] = value;
    g_mainMenuItemsEnabled[5] = value;
    g_mainMenuItemsEnabled[7] = value;
    menu->vf28();
    menu->itemsEnabled = value;
    menu->wasHost = host;
    menu->needsEnableRefresh = 0;
}

// 0x824D1D18
bool MultiplayerPrompts_util_824D1D18(const UIManager_168* ui)
{
    const MultiplayerSession* const party = ui->manager->party;
    if (party->state != kConnected)
        return false;
    const auto state = static_cast<uint8_t>(party->localMachine->fields->stateOrInfo()->vf14());
    return state != 0 && state < 3;
}

// 0x824D1C08
uint32_t MultiplayerPrompts_util_824D1C08(const UIManager_168* ui)
{
    MultiplayerSession* const party = ui->manager->party;
    if (party->state != kConnected)
        return 0;
    uint8_t bytes[16];
    PartyFields(party)->autoMatchState.vf15(bytes);
    BitStream stream{0, 0, bytes, 1, bytes, 1};
    return static_cast<uint8_t>(BitStream_ReadBits(&stream, 4));
}

// 0x824D1CA8
bool MultiplayerPrompts_util_824D1CA8(const UIManager_168* ui)
{
    const MultiplayerSession* const party = ui->manager->party;
    return party->state == kConnected && IsHost(party) && MultiplayerPrompts_util_824D1C08(ui) != 0;
}

// 0x824D29E0
bool NeedsToPickTeams(const UIManager_168* ui)
{
    if (!Multiplayer_IsTeamGame())
        return false;
    const auto teams = static_cast<uint8_t>(PartyFields(ui->manager->party)->matchType.vf14());
    if (teams == 2)
        return true;
    if (teams != 3)
        return false;
    MultiplayerInfo* const info = Multiplayer_GetInfo();
    if (!info->isSeries || !info->isSeriesRunning)
        return true;
    return Multiplayer_GetRound(Multiplayer_GetInfo()) == 0;
}

// 0x824D2AC0. The Xbox asks MultiplayerPrompts_util_824D1CA8 first, then reads the same match state either way.
bool Class82153AD0_util_824D2AC0(UIManager_168* ui)
{
    if (ui->manager->party->state != kConnected || !NeedsToPickTeams(ui))
        return false;
    return MultiplayerPrompts_util_824D1C08(ui) == kPickingTeams;
}

// 0x824D2940. The host may end team picking once the state is 5 seconds old.
bool Class82153AD0_util(UIManager_168* ui)
{
    constexpr uint32_t kPickingWait = 5000; // milliseconds
    if (!Class82153AD0_util_824D2AC0(ui) || !IsHost(ui->manager->party))
        return false;
    return static_cast<uint32_t>(SystemClock_GetInstance()->GetMilliseconds() - ui->stateTime) >= kPickingWait;
}

// 0x824D2868. The Xbox checks the picking state and its age again after Class82153AD0_util.
void UsesStr_Party_owner_pressed_A_on_lobby_screen_so(UIManager_168* ui)
{
    constexpr uint32_t kPickingWait = 5000;
    constexpr uint32_t kStarting = 12;
    if (!Class82153AD0_util(ui) || !Class82153AD0_util_824D2AC0(ui) ||
        static_cast<uint32_t>(SystemClock_GetInstance()->GetMilliseconds() - ui->stateTime) < kPickingWait)
    {
        Audio_PlayCueFromTable(g_frontendSounds, 5);
        return;
    }
    Audio_PlayCueFromTable(g_frontendSounds, 0);
    PushStatus(ui, u"Party owner pressed 'A' on lobby screen so finished picking teams and starting game");
    MultiplayerPrompts_util_824D1A78(ui, kStarting);
}

// 0x824D1E18. The host machine's state byte, through its link when it has one; the Xbox doesn't check for a host.
uint8_t Common_util_824D1E18(const UIManager_168* ui)
{
    MultiplayerSession* const party = ui->manager->party;
    NetMachine* const host = Common_util_8268C6B8(party);
    NetMachineFields* const block = host->vf5() ? host->vf3()->fields : party->localMachine->fields;
    return static_cast<uint8_t>(block->stateOrInfo()->vf14());
}

// 0x824D0BC0. Whether the first world's menu stack has its top menu hidden; the Xbox reads the world unchecked.
bool Common_util_824D0BC0()
{
    const WorldLevel* const level = FirstWorld()->level;
    if (!level)
        return false;
    const MultiplayerSceneStack& menus = level->menuStack;
    if (!menus.sceneCount)
        return false;
    return !XuiElementIsShown(menus.scenes[menus.sceneCount - 1]->object);
}

// 0x824D2C80. Matchmaking turns the message into 40 and stops; the match state goes to 14 either way.
void MultiplayerPrompts_util_824D2C80(UIManager_168* ui, int32_t message)
{
    const MultiplayerInfo* const info = Multiplayer_GetInfo();
    if (info->isSeries && info->isSeriesRunning)
    {
        Common_util_824E4558(Multiplayer_GetInfo());
        message = 40;
    }
    UI_ShowMessageId(ui->manager, message);
    MultiplayerPrompts_util_824D1A78(ui, 14);
}

// 0x824D1820
void MultiplayerPrompts_Update_helper_824D1820(UIManager_168* ui)
{
    if (ui->manager->party->state == kConnected && MultiplayerPrompts_util_824D1D18(ui))
    {
        ui->manager->isBusy = !Class82153AD0_util_824D2AC0(ui);
        ui->manager->blocksMatch = 1;
    }
    const UIManager* const manager = ui->manager;
    const int32_t mode = manager->slaveParty->mode;
    const MultiplayerSession* const party = manager->party;
    const bool hosting = mode && mode == party->mode && party->state == kConnected && IsHost(party) &&
                         g_session.hasFirstPlayer;
    if (!hosting && MultiplayerPrompts_util_824D1CA8(ui))
        MultiplayerPrompts_util_824D2C80(ui, kMessageLeft);
    MultiplayerPrompts_UpdateMatchmaking(ui);
    MultiplayerPrompts_Update_helper_824D1FF8(ui);
}

// 0x824D1FF8. A client's state byte follows the host's: 0 without one, 2 or 3 while waiting to start, and at 2 the
// host's 1 pulls it out of the garage or its menus.
void MultiplayerPrompts_Update_helper_824D1FF8(UIManager_168* ui)
{
    MultiplayerSession* party = ui->manager->party;
    if (party->state != kConnected)
        return;
    if (!Common_util_824D1E18(ui))
    {
        NetField_SetByteInRange(party->localMachine->fields->stateOrInfo(), 0);
        return;
    }
    if (IsHost(party))
        return;
    NetField* const state = party->localMachine->fields->stateOrInfo();
    const auto current = static_cast<uint8_t>(state->vf14());
    if (!current)
    {
        if (!g_isOnline || !ui->manager->isInLobby)
            return;
        party = ui->manager->party;
        if (static_cast<uint8_t>(PartyFields(party)->isSeriesRunning.vf14()))
        {
            const MultiplayerInfo* const info = Multiplayer_GetInfo();
            if (!info->isSeries || !info->isSeriesRunning)
            {
                NetField_SetByteInRange(ui->manager->party->localMachine->fields->stateOrInfo(), 3);
                return;
            }
        }
        if (MultiplayerPrompts_util_82695848(ui->manager->party))
            return;
        const MultiplayerInfo* const info = Common_util_824D0BC0() ? Multiplayer_GetInfo() : nullptr;
        if (!info || (info->isSeries && info->isSeriesRunning) || !OneWorld())
        {
            NetField_SetByteInRange(ui->manager->party->localMachine->fields->stateOrInfo(), 2);
            return;
        }
        if (!ui->startDialogShown)
            MultiplayerPrompts_ShowHostStartingMatchDialog(ui);
        return;
    }
    if (current != 2)
        return;
    if (Common_util_824D1E18(ui) != 1)
    {
        NetField_SetByteInRange(ui->manager->party->localMachine->fields->stateOrInfo(), 0);
        return;
    }
    Profile* player;
    Challenges* garage;
    if (Common_util_824D0E80(&player, &garage))
    {
        Class8215E940_util(player, 1);
        EntityAvatarPitStop_ExitGarage(garage, player);
        return;
    }
    GameWorld* const world = g_currentWorldSlot ? g_currentWorldSlot->world : nullptr;
    MultiplayerSceneStack* const menus = &world->level->menuStack;
    if (menus->sceneCount)
        Common_util_824FC460(menus);
}

// 0x824D1A78
void MultiplayerPrompts_util_824D1A78(UIManager_168* ui, uint32_t state)
{
    MultiplayerSession* const party = ui->manager->party;
    if (party->state != kConnected || !IsHost(party))
        return;
    NetField* const field = &PartyFields(party)->autoMatchState;
    uint8_t bytes[16];
    field->vf15(bytes);
    BitStream stream{0, 0, bytes, 1, bytes, 1};
    BitStream_WriteBits(&stream, static_cast<uint8_t>(state), 4);
    EntityAvatarTerroriumMudMonster_util_822B5270(field, bytes);
    ui->stateTime = SystemClock_GetInstance()->GetMilliseconds();
    if (state == kWaitingForOthers)
    {
        ui->playersWanted = 8;
        ui->waitDuration = 55000;
    }
    else if (state == 9 && g_session.hasFirstPlayer)
    {
        const Profile* const player = g_session.players[0];
        SharedVf0_util_826A2DA8(ui->manager->slaveParty, player->isGuest ? player->sponsorPad : player->padIndex, "Merging Mode",
                                "No");
    }
}

// 0x824D3518. The Xbox's bad state check can't fail: MultiplayerPrompts_util_824D1CA8 already needs a host.
void MultiplayerPrompts_UpdateMatchmaking(UIManager_168* ui)
{
    if (!MultiplayerPrompts_util_824D1CA8(ui))
    {
        MultiplayerSession* const party = ui->manager->party;
        if (party->state == kConnected && IsHost(party))
            NetField_SetByteInRange(party->localMachine->fields->stateOrInfo(), 0);
        return;
    }
    const uint32_t current = MultiplayerPrompts_util_824D1C08(ui);
    if (current != 0 && current != kStopped && !IsHost(ui->manager->party))
    {
        PushStatus(ui, u"INTERNAL Failed MM as we're in a bad state");
        MultiplayerPrompts_util_824D2C80(ui, kMessageLeft);
    }
    switch (MultiplayerPrompts_util_824D1C08(ui))
    {
    case 1: MultiplayerPrompts_MMBeginSearch(ui); break;
    case 2: UsesStr_INTERNAL_Failed_MM_as_someThingFailed_tr(ui, true); break;
    case 3: UsesStr_INTERNAL_Failed_MM_as_QOS_state_invalid(ui, true); break;
    case 4: UsesStr_INTERNAL_Failed_MM_as_party_join_system(ui); break;
    case 5: UsesStr_INTERNAL_Failed_MM_as_party_join_system_824D4768(ui); break;
    case 6: UsesStr_INTERNAL_Failed_MM_as_someThingFailed_tr(ui, false); break;
    case 7: UsesStr_INTERNAL_Failed_MM_as_QOS_state_invalid(ui, false); break;
    case 8: UsesStr_INTERNAL_Failed_MM_as_we_re_in_a_bad_sta_helper(ui); break;
    case 9: UsesStr_INTERNAL_Failed_MM_as_party_join_system_824D4B50(ui); break;
    case kWaitingForOthers: MultiplayerPrompts_MMUpdateWaitingForOthers(ui); break;
    case kPickingTeams: UsesStr_Timed_out_NeedsToPickTeams_so_auto_start(ui); break;
    case 12: UsesStr_Failed_MM_as_we_re_no_longer_in_a_sessio(ui); break;
    case 13: UsesStr_Failed_MM_as_we_re_no_longer_in_a_sessio_824D5590(ui); break;
    case kStopped: Group824D1940(ui, true); break;
    default: break;
    }
}

// 0x824D3728
void MultiplayerPrompts_MMBeginSearch(UIManager_168* ui)
{
    NetField_SetByteInRange(ui->manager->party->localMachine->fields->stateOrInfo(), 1);
    MultiplayerSession* const slave = ui->manager->slaveParty;
    if (slave->state)
        return;
    if (!ui->searchesLeft)
    {
        PushStatus(ui, u"We've tried too many MM searches, giving up now");
        MultiplayerPrompts_util_824D2C80(ui, 38);
        return;
    }
    if (Group824D1D80(ui))
    {
        PushStatus(ui, u"We're in a private match, syslink mode or we're playing co-op, ignoring search phase and "
                       u"jumping to create");
        Group824AD130_824C4A60(ui->manager);
        MultiplayerPrompts_util_824D1A78(ui, 5);
        return;
    }
    Class82150178_util_824D57B8(&slave->searches);
    if (Profile* const player = g_session.players[0])
    {
        uint8_t isWidened = 0;
        if (MultiplayerPrompts_CreateMMSearch(ui, player, &isWidened))
        {
            MultiplayerPrompts_util_824D1A78(ui, 2);
            return;
        }
        PushStatus(ui, u"INTERNAL Failed MM as we couldn't create a valid search handle");
    }
    else
    {
        PushStatus(ui, u"Failing MM as we have no main profile");
    }
    MultiplayerPrompts_util_824D2C80(ui, kMessageLeft);
}

// 0x824D1D80
bool Group824D1D80(const UIManager_168* ui)
{
    const UIManager* const manager = ui->manager;
    const int32_t mode = manager->party->mode;
    const int32_t type = manager->menu->matchTypeMenu->matchType;
    return mode == 1 || mode == 3 || manager->isCoop || type == 2 || type == 3;
}

// 0x824D1940
void Group824D1940(UIManager_168* ui, bool leave)
{
    MultiplayerSession* const slave = g_slaveParty;
    if (leave)
        Class82150178_util_82691D98(g_slaveParty, 37);
    Class82150178_util_824D57B8(&slave->searches);
    Group824D1940_8269BF48(ui->manager->party->vf12());
    PartyMover* const block = ui->manager->party->vf10();
    if (block->state)
    {
        SharedVf0_util_826C0AB0(block, 0);
        block->state = 0;
    }
    MultiplayerSession* const party = ui->manager->party;
    if (party->state == kConnected)
        NetField_SetByteInRange(party->localMachine->fields->stateOrInfo(), 0);
    ui->wasStopped = leave;
    ui->joinedMatches.clear();
    MultiplayerPrompts_util_824D1A78(ui, 0);
}

// 0x824AE998
int32_t Group824AD130_824AE998(const Profile* player)
{
    const uint8_t* const bits = player->flags->data;
    int32_t flag = kFirstTeamFlag;
    while (flag <= kLastTeamFlag && (bits[flag >> 3] & (1 << (flag & 7))))
        ++flag;
    const float progress =
        std::clamp((static_cast<float>(flag - 1) - (kFirstTeamFlag - 1)) * (1.0f / 6.0f), 0.0f, 1.0f);
    if (progress < kBigTeamProgress)
        return kSmallTeam;
    return kBigTeam + (g_loadedDlcCount > 0);
}

// 0x824CA6A0. The Xbox's XSessionCalculateSkill (0x82A05900) is done in place.
void Group824AD130_824CA6A0(MatchmakingCriteria* out, UIManager* manager, Profile* player, int32_t spread)
{
    *out = MatchmakingCriteria{};
    MultiplayerSession* const party = manager->party;
    out->userCount = Group824AD130_8268CF78(party);

    std::vector<double> mus;
    std::vector<double> sigmas;
    for (const auto& [key, object] : party->netObjects->objectsByClass.at(1))
    {
        bool has = false;
        uint32_t games = 0;
        float mu = 0.0f;
        float sigma = 0.0f;
        Class82152810_util(&PartyPlayerFields(object)->trueSkill, &has, &games, &mu, &sigma);
        if (!has)
            continue;
        mus.push_back(mu);
        sigmas.push_back(sigma);
    }
    if (!mus.empty())
    {
        out->hasSkill = 1;
        double sum = 0.0;
        double squares = 0.0;
        for (size_t i = 0; i < mus.size(); ++i)
        {
            sum += mus[i];
            squares += sigmas[i] * sigmas[i];
        }
        const double scale = 1.0 / static_cast<double>(mus.size());
        out->skillMu = sum * scale;
        out->skillSigma = std::sqrt(scale * squares);
    }

    out->isRanked = static_cast<uint8_t>(PartyFields(party)->matchType.vf14()) == 0;
    const int32_t wanted = static_cast<uint8_t>(PartyFields(party)->buckets.vf14());
    const int32_t most = Group824AD130_824AE998(player);
    const bool flagged = Common_util_824CB450();
    if (flagged && wanted >= 1 && wanted <= kSmallTeam)
    {
        out->rangeLow = wanted;
        out->rangeHigh = wanted;
    }
    else if (flagged)
    {
        out->rangeLow = 1;
        out->rangeHigh = kSmallTeam;
        if (most < 1)
            out->rangeLow = most;
        if (most < kSmallTeam)
            out->rangeHigh = most;
    }
    else if (wanted == 0)
    {
        out->rangeLow = 1;
        out->rangeHigh = most;
    }
    else
    {
        int32_t lo = wanted - spread;
        int32_t hi = wanted + spread;
        if (spread)
            out->isRangeWidened = 1;
        if (lo <= 0)
            lo = 1;
        const int32_t limit = kBigTeam + 1 + (g_loadedDlcCount > 0);
        if (hi >= limit)
            hi = limit - 1;
        out->rangeLow = lo;
        out->rangeHigh = hi;
    }
    out->procedure = kSearchCriteria;
}

// 0x824D2D10. Starts a Live query for the "Slave" party with the criteria, the range widening with each search
// made; widened says whether it was. False outside Live.
bool MultiplayerPrompts_CreateMMSearch(UIManager_168* ui, Profile* player, uint8_t* widened)
{
    constexpr uint32_t kPropertyVersion = 0x10000002; // g_currentNetworkSettings's protocol version
    constexpr uint32_t kPropertyParty = 0x10000003;   // the party's partyId
    constexpr uint32_t kPropertyMu = 0x30000005;      // the skill's aggregate mu
    constexpr uint32_t kPropertySigma = 0x30000006;   // and sigma
    constexpr uint32_t kPropertyRangeLow = 0x10000007;
    constexpr uint32_t kPropertyRangeHigh = 0x10000008;
    constexpr int32_t kSearches = 4;

    MatchmakingCriteria criteria;
    Group824AD130_824CA6A0(&criteria, ui->manager, player, kSearches - static_cast<int32_t>(ui->searchesLeft));
    if (widened)
        *widened = criteria.isRangeWidened;
    const int32_t user = player->isGuest ? player->sponsorPad : player->padIndex;
    MultiplayerSession* const slave = ui->manager->slaveParty;
    MatchSearchRef search;
    UsesStr_Ranked_helper(&search, slave, user, static_cast<uint32_t>(criteria.procedure),
                          static_cast<uint32_t>(criteria.userCount));
    MatchSearch* const session = search.search;
    if (!session)
        return false;
    session->vf4(kPropertyVersion, static_cast<int32_t>(g_currentNetworkSettings->protocolVersion));
    session->vf4(kPropertyParty, slave->partyId);
    ui->wasRanked = criteria.isRanked;
    session->vf3("Game Type", criteria.isRanked ? "Ranked" : "Standard");
    if (criteria.hasSkill)
    {
        session->vf6(kPropertyMu, criteria.skillMu);
        session->vf6(kPropertySigma, criteria.skillSigma);
    }
    session->vf4(kPropertyRangeLow, criteria.rangeLow);
    session->vf4(kPropertyRangeHigh, criteria.rangeHigh);
    session->vf3("Game Mode", "Multiplayer");
    if (session->searchState)
        session->searchState = 3;
    else
        session->vf9();
    Group824D5700(&slave->searches, &search);
    return true;
}

// 0x824C66A8
uint8_t MultiplayerPrompts_util_824C66A8(const UIManager* manager)
{
    MultiplayerSession* const party = manager->party;
    uint8_t bits = 0;
    if (party->state == kConnected && static_cast<uint8_t>(PartyFields(party)->isPartyLocked.vf14()))
        bits = 1;
    if (Common_util_824CB450())
        bits |= 2;
    return bits;
}

// 0x824D0AC8
void PartyPartyMover_util()
{
    for (uint32_t slot = 0; slot < 2; ++slot)
    {
        Profile* const player = Session_GetLocalPlayerInSlot(slot, false);
        if (!player)
            continue;
        GameWorld* const world = FirstWorld();
        if (player->isAI)
            continue;
        const uint32_t pad = static_cast<uint32_t>(player->padIndex);
        Entity* const entity = pad < 4 ? world->players[pad].entity : nullptr;
        if (entity)
            Common_util_82384340(entity, 0);
    }
    Common_util_825424C8(FirstWorld(), nullptr, nullptr);
}

// 0x824CCB88
uint32_t SharedVf4_util_helper_824CCB88(NetField* field, uint32_t index)
{
    uint8_t bytes[kMatchBuffer];
    field->vf15(bytes);
    BitStream stream = MatchStream(bytes, index);
    return BitStream_ReadBitsOrZero(&stream, kMatchWidths[index]);
}

// 0x824CCC50
void SharedVf4_util_helper_824CCC50(NetField* field, uint32_t index, void* out, int32_t count)
{
    uint8_t bytes[kMatchBuffer];
    field->vf15(bytes);
    BitStream stream = MatchStream(bytes, index);
    BitStream_ReadBytes(&stream, out, count);
}

// 0x824D0F58
void NetField62_WriteField(NetField* field, uint32_t value, uint32_t index)
{
    uint8_t bytes[kMatchBuffer];
    field->vf15(bytes);
    BitStream stream = MatchStream(bytes, index);
    BitStream_WriteBits(&stream, value, kMatchWidths[index]);
    NetField_SetBytes62(field, bytes);
}

// 0x824D1008
void NetField62_WriteBytes(NetField* field, uint32_t index, const void* data, int32_t count)
{
    uint8_t bytes[kMatchBuffer];
    field->vf15(bytes);
    BitStream stream = MatchStream(bytes, index);
    BitStream_WriteBytes(&stream, data, count);
    NetField_SetBytes62(field, bytes);
}

// 0x824C43E8
bool SharedVf4_util_824C43E8(NetField* field, XSessionInfo* info, MatchSlots* slots)
{
    const bool has = SharedVf4_util_helper_824CCB88(field, kMatchHas) != 0;
    if (!has)
    {
        std::memset(info, 0, sizeof(*info));
        slots->hasSlots = 0;
        slots->publicSlotsTaken = 0;
        slots->privateSlotsTaken = 0;
        slots->publicSlots = 0;
        slots->privateSlots = 0;
        return false;
    }
    SharedVf4_util_helper_824CCC50(field, kMatchId, &info->sessionId, sizeof(info->sessionId));
    SharedVf4_util_helper_824CCC50(field, kMatchKey, &info->sessionKey, sizeof(info->sessionKey));
    SharedVf4_util_helper_824CCC50(field, kMatchHost, &info->hostAddress, sizeof(info->hostAddress));
    const uint32_t publicSlots = SharedVf4_util_helper_824CCB88(field, kMatchPublic);
    const uint32_t privateSlots = SharedVf4_util_helper_824CCB88(field, kMatchPrivate);
    slots->publicSlots = publicSlots;
    slots->privateSlots = privateSlots;
    slots->publicSlotsTaken = 0;
    slots->privateSlotsTaken = 0;
    slots->hasSlots = publicSlots + privateSlots != 0;
    return true;
}

// 0x824CC6D8
std::set<NetMachine*> SharedVf4_helper_824CC6D8(const UIManager* manager, NetMachine* machine)
{
    std::set<NetMachine*> group{machine};
    NetField* const own = machine->fields->stateOrInfo();
    const bool grouped = Common_util_823550B0(own, 2) != 0;
    const uint32_t id = Common_util_823550B0(own, 3);
    if (!grouped)
        return group;
    for (const auto& entry : manager->slaveParty->activeMachines)
    {
        NetField* const field = entry.second->fields->stateOrInfo();
        const bool same = Common_util_823550B0(field, 2) != 0;
        if (same && Common_util_823550B0(field, 3) == id)
            group.insert(entry.second);
    }
    return group;
}

// 0x824CC8A8
bool SharedVf4_helper(const UIManager* manager, NetMachine* machine)
{
    for (NetMachine* const member : SharedVf4_helper_824CC6D8(manager, machine))
    {
        XSessionInfo info{};
        MatchSlots slots{};
        if (SharedVf4_util_824C43E8(member->fields->session(), &info, &slots))
            return true;
    }
    return false;
}

// 0x824CFB18
void MultiplayerPrompts_util_824CFB18(NetField* field, const XSessionInfo* info, const MatchSlots* slots,
                                      bool has)
{
    NetField62_WriteField(field, has, kMatchHas);
    NetField62_WriteBytes(field, kMatchId, &info->sessionId, sizeof(info->sessionId));
    NetField62_WriteBytes(field, kMatchKey, &info->sessionKey, sizeof(info->sessionKey));
    NetField62_WriteBytes(field, kMatchHost, &info->hostAddress, sizeof(info->hostAddress));
    NetField62_WriteField(field, has ? slots->publicSlots : 0, kMatchPublic);
    NetField62_WriteField(field, has ? slots->privateSlots : 0, kMatchPrivate);
}

// 0x824CB970
bool Class82152810_util_824CB970(UIManager* manager, NetMachine* link)
{
    if (manager->party->state != kConnected)
        return true;
    while (!link->vf4())
    {
        NetMachine* const remote = link->vf3();
        if (remote->party->partyId != manager->slaveParty->partyId)
            return static_cast<uint8_t>(link->fields->isInCarpark()->vf14()) != 0;
        NetMachine* const next = Class82152810_util_helper(g_partyParty, remote->address);
        if (!next || manager->party->state != kConnected)
            return true;
        link = next;
    }
    return g_isOnline && manager->isInLobby;
}

// 0x824CFBC8
void MultiplayerPrompts_util_824CFBC8(std::vector<Vec4>* out)
{
    const LevelElementLists* const lists = FirstWorld()->elementLists;
    for (uint16_t id = LevelElements_FindIdByType(lists, kElementType4, true, 0, false); id;
         id = LevelElements_FindNextIdByType(lists, id, kElementType4, true, 0))
    {
        Vec4 position{};
        Common_util_823936E0(lists, id, &position);
        out->push_back(position);
    }
}

// 0x824CFF48. The Xbox picks a spawn point without checking the level has any, and hands the player an avatar
// without checking FrontendHook0 made one.
void MultiplayerPrompts_util_824CFF48(UIManager* manager)
{
    const uint64_t now = SystemClock_GetInstance()->GetMilliseconds();
    if (manager->party->state == kConnected)
        NetField_SetBool(manager->party->localMachine->fields->isInCarpark(), g_isOnline && manager->isInLobby);

    // A "Party" machine in a "Slave" match we aren't in, and not one listed in kickedMatches, is one to join.
    bool found = false;
    bool waiting = false;
    XSessionInfo match{};
    MatchSlots matchSlots;
    if (manager->party->state == kConnected)
    {
        for (const auto& [key, machine] : manager->party->activeMachines)
        {
            if (machine->vf4())
                break;
            NetMachine* const link = machine->vf3();
            XSessionInfo candidate;
            MatchSlots slots;
            if (SharedVf4_util_824C43E8(link->fields->session(), &candidate, &slots))
            {
                const MultiplayerSession* const slave = manager->slaveParty;
                if (InMatch(slave) &&
                    std::memcmp(&slave->session->sessionInfo.sessionId, &candidate.sessionId, sizeof(candidate.sessionId)) == 0)
                {
                    break;
                }
                std::array<uint8_t, 8> id;
                std::memcpy(id.data(), &candidate.sessionId, id.size());
                if (manager->kickedMatches.find(id) == manager->kickedMatches.end())
                {
                    found = true;
                    match = candidate;
                    matchSlots = slots;
                    break;
                }
            }
            else if (Class82152810_util_824CB970(manager, link))
            {
                waiting = true;
                break;
            }
        }
    }

    MultiplayerSession* const party = manager->party;
    bool blocked = manager->blocksMatch || party->mode != manager->slaveParty->mode || party->state != kConnected ||
                   MultiplayerPrompts_util_824D1D18(manager->matchmaking) ||
                   MultiplayerPrompts_util_824D1CA8(manager->matchmaking) || party->vf10()->step;
    if (!blocked)
    {
        const MultiplayerInfo* const info = Multiplayer_GetInfo();
        blocked = (info->isSeries && info->isSeriesRunning) || CountWorlds() > 1 || party->links.empty();
    }
    bool inSession = g_isOnline && manager->isInLobby && InMatch(manager->slaveParty);
    const bool idle = !blocked && !inSession && !manager->slaveParty->state && party->state == kConnected &&
                      !manager->createFailed;
    bool join = idle && found && !Common_util_824CB450();
    bool host = idle && !join && !waiting;
    const bool leave = inSession && found;

    if (!join)
        manager->joinWaitStart = now;
    else if (now - manager->joinWaitStart < kJoinWait)
        join = false;
    if (!host)
        manager->hostWaitStart = now;
    else if (now - manager->hostWaitStart < kHostWait)
        host = false;

    if (blocked || leave)
    {
        if (inSession)
        {
            Class82150178_util_82691D98(manager->slaveParty, blocked ? kLeaveBlocked : kLeaveForMatch);
            inSession = false;
        }
    }
    else if (join || host)
    {
        const Profile* const first = g_session.players[0];
        const int32_t user = first->isGuest ? first->sponsorPad : first->padIndex;
        const int32_t localPlayers = manager->party->localMachine->playerCount;
        if (!manager->isInLobby)
            manager->isInLobby = 1;
        MultiplayerSession* const slave = manager->slaveParty;
        const bool forced = manager->isCoop != 0;
        if (join)
        {
            SharedVf0_util_82692860(slave, user, localPlayers, localPlayers, 0, &match.sessionId, &match.sessionKey,
                                    &match.hostAddress, false, false, slave->mode == kModeOnline, false, false, true,
                                    false, false, false, false, &matchSlots, forced,
                                    MultiplayerPrompts_util_824C66A8(manager), false);
        }
        else
        {
            const uint32_t slots = forced ? kForcedSlots : kMatchSlots;
            switch (slave->mode)
            {
            case kModeSystemLink:
                SyslinkCreateMatch(slave, user, localPlayers, 0, slots, forced,
                                   MultiplayerPrompts_util_824C66A8(manager));
                break;
            case kModeOnline:
                LiveCreateMatch(slave, user, localPlayers, false, false, false, false, true, false, true, false, false,
                                0, slots, forced, MultiplayerPrompts_util_824C66A8(manager));
                break;
            case kModeLocal:
                LocalCreateMatch(slave, localPlayers, slots, forced, MultiplayerPrompts_util_824C66A8(manager));
                break;
            default:
                break;
            }
        }
    }

    // Tell the party which "Slave" match this machine is in.
    MultiplayerSession* const slave = manager->slaveParty;
    if (!slave->state && !manager->isInLobby)
        manager->isInLobby = 1;
    if (inSession && slave->state == kConnected)
    {
        MultiplayerPrompts_util_824CFB18(manager->party->localMachine->fields->session(), &slave->session->sessionInfo,
                                         &slave->slots, true);
    }
    else if (manager->party->state == kConnected)
    {
        const XSessionInfo none{};
        const MatchSlots noSlots{};
        MultiplayerPrompts_util_824CFB18(manager->party->localMachine->fields->session(), &none, &noSlots, false);
    }

    // A pad's avatar goes with the party's player object of its user index.
    if (manager->party->state != kConnected)
        return;
    for (int32_t pad = 0; pad < kLocalPlayers; ++pad)
    {
        MultiplayerObject* object = nullptr;
        for (const auto& [key, player] : manager->party->netObjects->localObjectsByClass.at(kPlayerClass))
        {
            if (MultiplayerPrompts_util_helper_82692D20(player) == pad)
            {
                object = player;
                break;
            }
        }
        Entity* const entity = FirstWorld()->players[pad].entity;
        if (!object)
        {
            if (entity)
            {
                if (entity->player && entity->world)
                    Common_util_825424C8(entity->world, nullptr, entity->player);
                Common_util_82384340(entity, 0);
            }
            continue;
        }
        if (entity)
            continue;
        Profile* const player = Profile_FindLocal(pad);
        if (!player)
            continue;
        const UIManager* const current = UIManager_Get();
        if (!g_isOnline || !current->isInLobby || !OneWorld())
            continue;
        if (manager->party->state == kConnected && MultiplayerPrompts_util_824D1D18(manager->matchmaking))
            continue;
        std::vector<Vec4> points;
        MultiplayerPrompts_util_824CFBC8(&points);
        std::srand(static_cast<unsigned>(SystemClock_GetInstance()->GetMicroseconds()));
        const auto pick = static_cast<uint32_t>(std::rand());
        if (points.empty())
            continue;
        static constexpr float kNoAngles[3] = {0.0f, 0.0f, 0.0f}; // flt_82105ED0
        Object* const avatar = FrontendHook0(FirstWorld(), &points[pick % points.size()], kNoAngles);
        if (avatar)
            Common_util_8227D818(reinterpret_cast<Entity*>(avatar), player);
    }
}

// 0x824CF860
uint32_t NetField64_ReadField(NetField* field, uint32_t index)
{
    uint8_t bytes[kMatchBuffer];
    field->vf15(bytes);
    BitStream stream = MoveStream(bytes, index);
    return BitStream_ReadBitsOrZero(&stream, kMoveWidths[index]);
}

// 0x824CF638
void NetField64_WriteField(NetField* field, uint32_t value, uint32_t index)
{
    uint8_t bytes[kMatchBuffer];
    field->vf15(bytes);
    BitStream stream = MoveStream(bytes, index);
    BitStream_WriteBits(&stream, value, kMoveWidths[index]);
    NetField_SetBytes64(field, bytes);
}

// 0x824CF238
void NetField64_WriteBytes(NetField* field, uint32_t index, const void* data, int32_t count)
{
    uint8_t bytes[kMatchBuffer];
    field->vf15(bytes);
    BitStream stream = MoveStream(bytes, index);
    BitStream_WriteBytes(&stream, data, count);
    NetField_SetBytes64(field, bytes);
}

// 0x824CEEF8
void NetField64_ReadBytes(NetField* field, uint32_t index, void* data, int32_t count)
{
    uint8_t bytes[kMatchBuffer];
    field->vf15(bytes);
    BitStream stream = MoveStream(bytes, index);
    BitStream_ReadBytes(&stream, data, count);
}

// 0x824CED30
void NetField64_ClearAll(NetField* field)
{
    const XnAddr host{};
    NetField64_WriteBytes(field, kMoveHost, &host, sizeof(host));
    const XnKid id{};
    NetField64_WriteBytes(field, kMoveId, &id, sizeof(id));
    const XnKey key{};
    NetField64_WriteBytes(field, kMoveKey, &key, sizeof(key));
    for (uint32_t index = kMovePending; index < std::size(kMoveOffsets); ++index)
        NetField64_WriteField(field, 0, index);
}

// 0x824CEF98. Reads back what SharedVf0_util_824CF6E8 wrote; the slots come back with none taken.
void SharedVf0_util_824CEF98(NetField* field, XnAddr* host, XnKid* id, XnKey* key, uint32_t* heldSlotId, bool* live,
                             MatchSlots* slots, uint8_t* constantFlags, bool* force, uint32_t* gameMode, bool* rankedMatch,
                             bool* socialMatch)
{
    NetField64_ReadBytes(field, kMoveHost, host, sizeof(*host));
    NetField64_ReadBytes(field, kMoveId, id, sizeof(*id));
    NetField64_ReadBytes(field, kMoveKey, key, sizeof(*key));
    *heldSlotId = NetField64_ReadField(field, 5);
    *live = NetField64_ReadField(field, 6) != 0;
    uint8_t packed[2] = {};
    BitStream stream{0, 0, packed, sizeof(packed), packed, sizeof(packed)};
    BitStream_WriteBits(&stream, NetField64_ReadField(field, 7), 10);
    stream.bitOffset = 0;
    stream.byteOffset = 0;
    const uint32_t publicSlots = BitStream_ReadBitsOrZero(&stream, 5);
    const uint32_t privateSlots = BitStream_ReadBitsOrZero(&stream, 5);
    slots->publicSlotsTaken = 0;
    slots->privateSlotsTaken = 0;
    slots->publicSlots = publicSlots;
    slots->privateSlots = privateSlots;
    slots->hasSlots = publicSlots + privateSlots != 0;
    *constantFlags = static_cast<uint8_t>(NetField64_ReadField(field, 8));
    *force = NetField64_ReadField(field, 9) != 0;
    *gameMode = NetField64_ReadField(field, 10);
    *rankedMatch = NetField64_ReadField(field, 11) != 0;
    *socialMatch = NetField64_ReadField(field, 12) != 0;
}

// 0x824CF6E8. The slots go as one 10-bit value, the public 5 bits first.
void SharedVf0_util_824CF6E8(NetField* field, const XnAddr* host, const XnKid* id, const XnKey* key, uint32_t heldSlotId,
                             bool live, const MatchSlots* slots, uint8_t constantFlags, bool force, uint32_t gameMode,
                             bool rankedMatch, bool socialMatch)
{
    NetField64_WriteBytes(field, kMoveHost, host, sizeof(*host));
    NetField64_WriteBytes(field, kMoveId, id, sizeof(*id));
    NetField64_WriteBytes(field, kMoveKey, key, sizeof(*key));
    NetField64_WriteField(field, 1, kMovePending);
    NetField64_WriteField(field, 0, 4);
    NetField64_WriteField(field, heldSlotId, 5);
    NetField64_WriteField(field, live, 6);
    uint8_t packed[2] = {};
    BitStream stream{0, 0, packed, sizeof(packed), packed, sizeof(packed)};
    BitStream_WriteBits(&stream, slots->publicSlots, 5);
    BitStream_WriteBits(&stream, slots->privateSlots, 5);
    stream.bitOffset = 0;
    stream.byteOffset = 0;
    NetField64_WriteField(field, static_cast<uint32_t>(BitStream_ReadBitsChecked(&stream, 10)), 7);
    NetField64_WriteField(field, constantFlags, 8);
    NetField64_WriteField(field, force, 9);
    NetField64_WriteField(field, gameMode, 10);
    NetField64_WriteField(field, rankedMatch, 11);
    NetField64_WriteField(field, socialMatch, 12);
}

// 0x824CB660
void Group824AD130_824CB660(UIManager* manager, int32_t take, const MatchSlots* slots, bool* fits,
                            uint32_t* free, uint32_t* localPlayers, uint32_t* players)
{
    MultiplayerSession* const party = manager->party;
    *localPlayers = static_cast<uint32_t>(party->localMachine->playerCount);
    *players = static_cast<uint32_t>(Group824AD130_8268CF78(party));
    *free = slots->publicSlots - slots->publicSlotsTaken;
    const bool whole = IsHost(party) && party->machines.size() > 1 && take == kTakeParty;
    *fits = whole ? *free >= *players : *free >= *localPlayers;
}

// 0x824C70B8
void UsesStr_wouldyouliketotakeyourpartywithyou(UIManager* manager, const XnKid* id, const XnAddr* host,
                                                const XnKey* key, const MatchSlots* slots, bool live,
                                                uint8_t constantFlags, uint8_t bits, uint16_t version, bool force,
                                                int32_t kind, int32_t take, const std::string& name)
{
    MultiplayerSession* const party = manager->party;
    const int32_t state = party->state;
    if (state != kConnected || !IsHost(party) || kind != kJoinMatch)
    {
        take = kTakeAsk;
    }
    else if (take == kTakeAsk && party->machines.size() > 1 && g_session.hasFirstPlayer && manager->menu)
    {
        // The host of a party of several asks first; the box's answer comes back through Group824CBA68.
        if (manager->takePartyBoxOpen)
            return;
        manager->takePartyBoxOpen = 1;
        std::memcpy(manager->askedSession, id, sizeof(manager->askedSession));
        std::memcpy(manager->askedHost, host, sizeof(manager->askedHost));
        std::memcpy(manager->askedKey, key, sizeof(manager->askedKey));
        if (&manager->askedSlots != slots)
            manager->askedSlots = *slots;
        manager->askedIsLive = live;
        manager->askedGameFlags = constantFlags;
        manager->askedPartyBits = bits;
        manager->askedVersion = version;
        manager->askedIsForced = force;
        GameWorld* const world = FirstWorld();
        const char16_t* const text =
            MultiPlayerMenu_c_GetMenuText(manager->menu, u"wouldyouliketotakeyourpartywithyou", 1);
        MessageBox_ShowYesNo(g_session.players[0], world, text, "yestakepartywithme",
                             UsesStr_wouldyouliketotakeyourpartywithyou_callback, manager, "nodonttakepartywithme",
                             UsesStr_wouldyouliketotakeyourpartywithyou_callback_824CBC50, manager,
                             UsesStr_wouldyouliketotakeyourpartywithyou_callback_824CBC20, manager, 0);
        return;
    }

    if (kind == kJoinMatch)
    {
        if (static_cast<uint32_t>(version) != g_currentNetworkSettings->protocolVersion)
        {
            UI_ShowMessageId(manager, kMessageOtherVersion);
            return;
        }
        if (static_cast<uint32_t>(Common_util_824CB450()) != ((bits >> 1) & 1u))
        {
            UI_ShowMessageId(manager, kMessageOtherFlags);
            return;
        }
        if (bits & 1)
            kind = 2;
    }
    switch (kind)
    {
    case 0:
        UI_ShowMessageId(manager, kMessageOtherVersion);
        return;
    case 1:
        UI_ShowMessageId(manager, kMessageOtherFlags);
        return;
    case 2:
        UI_ShowMessageId(manager, 13);
        return;
    case 4:
        UI_ShowMessageId(manager, 34);
        return;
    case 5:
        if (!name.empty())
            UI_ShowMessageWithArg(manager, 33, std::u16string(name.begin(), name.end()));
        else
            UI_ShowMessageId(manager, 32);
        return;
    case 6:
    case 7:
        return;
    default:
        break;
    }

    if (!slots->hasSlots)
    {
        UI_ShowMessageId(manager, kMessageNoSlots);
        return;
    }
    bool fits = true;
    uint32_t free = 0;
    uint32_t localPlayers = 0;
    uint32_t players = 0;
    if (state == kConnected)
        Group824AD130_824CB660(manager, take, slots, &fits, &free, &localPlayers, &players);
    if (!fits)
    {
        const bool whole = free && take == kTakeParty && players > 1;
        UI_ShowMessageId(manager, whole ? kMessageTooFewForParty : kMessageTooFewSlots);
        return;
    }
    if (take == kTakeParty)
    {
        if (!NetField64_ReadField(&PartyFields(manager->party)->sessionVars, kMovePending))
        {
            SharedVf0_util_824CF6E8(&PartyFields(manager->party)->sessionVars, host, id, key, 0, live, slots, constantFlags,
                                    force, 0, false, false);
        }
    }
    else
    {
        XSessionInfo info;
        info.sessionId = *id;
        info.hostAddress = *host;
        info.sessionKey = *key;
        Class8214E268_util_824CAED8(&manager->join, live, &info, 0, slots, constantFlags, force);
    }
    if (!manager->menu->showsLobby)
        MultiPlayerMenu_c_SetPartyListMode(manager->menu, 1);
}

namespace
{
// Whether every session player may play on Live.
bool AllMayPlayLive()
{
    for (int32_t i = 0; i < g_session.humanPlayerCount; ++i)
    {
        if (g_session.players[i]->multiplayerPrivilege != 2)
            return false;
    }
    return true;
}

void StopStep(UIManager* manager)
{
    manager->isBusy = 1;
    manager->blocksMatch = 1;
}

bool SameSession(const XnKid& a, const XnKid& b)
{
    return std::memcmp(&a, &b, sizeof(XnKid)) == 0;
}

// Drops the first match of the party's first Live session.
void DropFirstMatch(MultiplayerSession* party)
{
    MatchSearchRef ref;
    MatchSearch_util_826A6970(&ref, party);
    ref.search->matches.erase(ref.search->matches.begin());
}
} // namespace

// 0x824CBBC8. The leave box's no; 824C60D0 calls it too when it closes the box.
bool UsesStr_playertwoareyousureguest_helper_824CBBC8(void* data, Profile* owner)
{
    auto* const manager = static_cast<UIManager*>(data);
    manager->leaveDeclineTime = SystemClock_GetInstance()->GetMilliseconds();
    manager->leaveBoxOpen = 0;
    manager->leaveBoxScene = 0xFFFFFFFF;
    return true;
}

// 0x824CBB60. The leave box's yes: the pad that answered is dropped from the session.
bool UsesStr_playertwoareyousureguest_callback(void* data, Profile* owner)
{
    auto* const manager = static_cast<UIManager*>(data);
    manager->leaveBoxOpen = 0;
    manager->leaveBoxScene = 0xFFFFFFFF;
    g_session.leavingPad = owner->padIndex;
    manager->leaveAcceptTime = SystemClock_GetInstance()->GetMilliseconds();
    return true;
}

// 0x824C8B10. False, with the step stopped, unless the session has its first player and, for a Live party, every
// player may play on Live.
bool UsesStr_playertwoareyousureguest_helper_824C8B10(UIManager* manager)
{
    if (g_session.hasFirstPlayer && (manager->party->mode != kModeOnline || AllMayPlayLive()))
        return true;
    StopStep(manager);
    return false;
}

// 0x824CBD70. Under g_isOnline and isInLobby, whether the first world's top menu is shown, or there is none; the Xbox
// reads the world's level unchecked.
bool UsesStr_playertwoareyousureguest_helper_824CBD70(const UIManager* manager)
{
    if (!g_isOnline || !manager->isInLobby)
        return false;
    const MultiplayerSceneStack& menus = FirstWorld()->level->menuStack;
    return !menus.sceneCount || XuiElementIsShown(menus.scenes[menus.sceneCount - 1]->object);
}

// 0x824CB370. Has the voice set up again when this changes: the "Slave" party connected away from the local game while
// the "Party" party isn't connected, is busy, or has no match state to host with.
void UsesStr_playertwoareyousureguest_helper_824CB370(UIManager* manager)
{
    bool now = false;
    if (manager->slaveParty->state == kConnected && !(g_isOnline && manager->isInLobby))
    {
        const MultiplayerSession* const party = manager->party;
        now = party->state != kConnected || party->isLeaving || !MultiplayerPrompts_util_824D1CA8(manager->matchmaking);
    }
    const bool changed = now != (manager->wasPlayingAway != 0);
    manager->wasPlayingAway = now;
    if (changed)
        Common_util_8268E510(Common_util_8226C170());
}

// 0x824CC9B0. Once the Live match made from a join is connected its session is started; losing it ends the wait.
void UsesStr_playertwoareyousureguest_helper_824CC9B0(UIManager* manager)
{
    if (manager->isJoiningLive != 1)
        return;
    MultiplayerSession* const party = manager->party;
    const int32_t state = party->state;
    const bool lost = party->mode != kModeOnline || state == 0 || state == 7 || state == 6;
    if (!lost)
    {
        if (state != kConnected)
            return;
        if (party->session->mode == 1)
            party->session->shouldBeStarted = 1;
    }
    manager->isJoiningLive = 0;
}

// 0x824C6738. The Xbox reads the lobby's state twice and stops the step when the first read is above 0 and the second
// below 1.
void UsesStr_playertwoareyousureguest_helper(UIManager* manager)
{
    if (!g_slaveParty->state)
        return;
    if ((g_lobby ? Common_util_82357230(g_lobby) : 0) <= 0)
        return;
    if ((g_lobby ? Common_util_82357230(g_lobby) : 0) < 1)
        StopStep(manager);
}

namespace
{
// Leaves the party (reason 33) when it's in the mode; one that's still connected stops the step.
void LeaveMode(UIManager* manager, MultiplayerSession* party, int32_t mode)
{
    if (party->mode != mode)
        return;
    Class82150178_util_82691D98(party, 33);
    if (party->state)
        StopStep(manager);
    else
        Class82150178_util_82696D78(party);
}

// The party leaves (reason 33) when it's connected with a co-op setting that isn't the match type menu's.
void LeaveOtherCoop(UIManager* manager, MultiplayerSession* party, bool coop)
{
    if (party->state == kConnected && coop != (party->session->constantFlags != 0))
    {
        Class82150178_util_82691D98(party, 33);
        StopStep(manager);
    }
}
} // namespace

// 0x824C8958. Both parties leave a mode the network menu doesn't pick, and a session whose co-op setting differs.
void UsesStr_playertwoareyousureguest_helper_824C8958(UIManager* manager)
{
    const int32_t network = manager->menu->networkMenu->choice;
    if (network != 0)
    {
        LeaveMode(manager, manager->slaveParty, kModeOnline);
        LeaveMode(manager, manager->party, kModeOnline);
    }
    if (network != 1)
    {
        LeaveMode(manager, manager->slaveParty, kModeLocal);
        LeaveMode(manager, manager->party, kModeLocal);
    }
    if (manager->isBusy)
        return;
    const bool coop = manager->menu->matchTypeMenu->matchType == kCoopMatch;
    LeaveOtherCoop(manager, manager->party, coop);
    LeaveOtherCoop(manager, manager->slaveParty, coop);
}

// 0x824C7508. When the join asks, points the network menu at Live or not, captions it, and has the match type menu
// follow the session's co-op bit.
void UsesStr_FriendsCaption(UIManager* manager)
{
    UIManager_D0& join = manager->join;
    if (!join.isWanted || !join.updatesMenus)
        return;
    UIManager_B4_2FC* const network = manager->menu->networkMenu;
    UIManager_B4* const owner = network->menu;
    network->choice = join.isLive ? 0 : 1;
    const char16_t* const key = join.isLive ? u"FriendsCaption" : u"SyslinkPartiesCaption";
    Common_util_82A25780(owner->friendsCaption, MultiPlayerMenu_c_GetMenuText(owner, key, 1));
    UIManager_B4_300* const type = manager->menu->matchTypeMenu;
    if (join.gameFlags & 1)
    {
        type->matchType = kCoopMatch;
        if (type->menu)
            Class82152468_util(type, kCoopMatch);
    }
    else if (type->matchType == kCoopMatch)
    {
        type->matchType = 1;
        if (type->menu)
            Class82152468_util(type, 1);
    }
    manager->menu->matchTypeMenu->vf28();
    manager->menu->mainMenu->vf28();
    join.updatesMenus = 0;
}

namespace
{
// The join the "Party" party was told of (its isJoinPending): as a host it takes the party along through the move
// field, otherwise it joins alone; the party's join state is reset after.
void JoinAsked(UIManager* manager)
{
    MultiplayerSession* party = manager->party;
    if (party->state == kConnected && SameSession(party->session->sessionInfo.sessionId, party->joinSession.sessionId))
    {
        Class8214D970_util_826ABB00(manager->party);
        return;
    }
    if (!AllMayPlayLive())
    {
        UI_ShowMessageId(manager, 37);
        Class8214D970_util_826ABB00(manager->party);
        return;
    }
    if (!party->joinSlots.hasSlots)
    {
        // A system link match's slots aren't known until its host answers a probe.
        UsesStr_playertwoareyousureguest_helper_826ABB90(party);
        manager->isBusy = 1;
        return;
    }
    int32_t take = kTakeAsk;
    bool fits = true;
    uint32_t free = 0;
    uint32_t localPlayers = 0;
    uint32_t players = 0;
    if (party->state == kConnected)
    {
        if (IsHost(party))
            take = kTakeParty;
        Group824AD130_824CB660(manager, take, &party->joinSlots, &fits, &free, &localPlayers, &players);
    }
    party = manager->party;
    const bool force = party->forcesJoin != 0;
    if (!fits)
    {
        if (take == kTakeParty)
            UI_ShowMessageId(manager, force ? 21 : 22);
        else
            UI_ShowMessageId(manager, force ? 23 : 24);
        Class8214D970_util_826ABB00(manager->party);
        return;
    }
    if (force)
    {
        std::array<uint8_t, 8> id;
        std::memcpy(id.data(), &party->joinSession.sessionId, id.size());
        manager->kickedSessions.erase(id);
    }
    party = manager->party;
    const bool sameVersion = static_cast<uint16_t>(party->joinVersion) == g_currentNetworkSettings->protocolVersion;
    if (take == kTakeParty)
    {
        if (!NetField64_ReadField(&PartyFields(party)->sessionVars, kMovePending) && sameVersion)
        {
            SharedVf0_util_824CF6E8(&PartyFields(party)->sessionVars, &party->joinSession.hostAddress, &party->joinSession.sessionId,
                                    &party->joinSession.sessionKey, 0, true, &party->joinSlots, party->joinConstantFlags, force, 0, false,
                                    false);
        }
    }
    else if (sameVersion)
    {
        Class8214E268_util_824CAED8(&manager->join, true, &party->joinSession, 0, &party->joinSlots, party->joinConstantFlags, force);
    }
    Class8214D970_util_826ABB00(manager->party);
}
} // namespace

// 0x824C67E0. Takes the "Party" party's Live search results in turn, then the join or the move it was told of.
void UsesStr_playertwoareyousureguest_helper_824C67E0(UIManager* manager)
{
    if (manager->join.isWanted)
        return;
    const int32_t state = manager->party->state;
    if (state >= 1 && state <= 4)
        return;
    if (manager->party->mode == kModeOnline && MatchSearch_util_826A69E8(manager->party))
    {
        MatchSearchRef ref;
        MatchSearch_util_826A6970(&ref, manager->party);
        if (SearchDone(ref.search))
        {
            std::vector<std::shared_ptr<FoundMatch>>& matches = ref.search->matches;
            const XnKid& own = manager->party->session->sessionInfo.sessionId;
            for (auto it = matches.begin(); it != matches.end();)
            {
                if (SameSession(*reinterpret_cast<const XnKid*>((*it)->sessionId.data()), own))
                    it = matches.erase(it);
                else
                    ++it;
            }
            // The first match whose QoS answered is asked about; one that answered badly is dropped first.
            while (!ref.search->matches.empty())
            {
                const std::shared_ptr<FoundMatch> match = ref.search->matches.front();
                if (match->isProbed && !match->isWorthTrying)
                {
                    DropFirstMatch(manager->party);
                    continue;
                }
                if (match->isProbed)
                {
                    UsesStr_wouldyouliketotakeyourpartywithyou(
                        manager, reinterpret_cast<const XnKid*>(match->sessionId.data()), &match->host, &match->sessionKey,
                        &match->slots, true, match->constantFlags, match->variableFlags, static_cast<uint16_t>(match->protocolVersion), false,
                        kJoinMatch, kTakeAsk, std::string());
                    DropFirstMatch(manager->party);
                }
                manager->isBusy = 1;
                break;
            }
            if (ref.search->matches.empty())
            {
                if (UIManager_Get()->isCoop)
                    UI_ShowMessageId(manager, 47);
                Class82150178_util_824D57B8(&manager->party->searches);
            }
        }
        else
        {
            manager->isBusy = 1;
        }
    }

    MultiplayerSession* party = manager->party;
    const bool lost = party->isJoinLost != 0;
    party->isJoinLost = 0;
    if (lost)
        UI_ShowMessageId(manager, 41);
    party = manager->party;
    if (party->isJoinPending)
    {
        JoinAsked(manager);
        return;
    }
    if (party->state != kConnected || !NetField64_ReadField(&PartyFields(party)->sessionVars, kMovePending))
        return;
    if (IsHost(party) && party->machines.size() > 1)
        return;
    // The host moved the party: its members follow, and the host clears the field once it's read.
    XSessionInfo info;
    uint32_t heldSlotId = 0;
    bool live = false;
    MatchSlots slots;
    uint8_t constantFlags = 0;
    bool force = false;
    uint32_t gameMode = 0;
    bool rankedMatch = false;
    bool socialMatch = false;
    SharedVf0_util_824CEF98(&PartyFields(party)->sessionVars, &info.hostAddress, &info.sessionId, &info.sessionKey, &heldSlotId, &live, &slots,
                            &constantFlags, &force, &gameMode, &rankedMatch, &socialMatch);
    party = manager->party;
    if (IsHost(party))
        NetField64_ClearAll(&PartyFields(party)->sessionVars);
    else
        Class82150178_util_82691D98(party, 32);
    Class8214E268_util_824CAED8(&manager->join, live, &info, static_cast<int32_t>(heldSlotId), &slots, constantFlags, force);
}

namespace
{
// The friend's session is still in the friends list.
bool FriendListed(const UIManager_B4_330* friends, const UIManager_18& entry)
{
    for (const UIManager_B4_330_F8& item : friends->rows)
    {
        if (item.isFriend && std::memcmp(item.sessionId.data(), &entry.session.sessionId, item.sessionId.size()) == 0)
            return true;
    }
    return false;
}
} // namespace

// 0x824C8D38. With a Live party, one world and the friends list shown, looks up each friend's session the list holds
// and keeps a QoS probe of it fresh; otherwise friendSessions is emptied.
void UsesStr_playertwoareyousureguest_helper_824C8D38(UIManager* manager)
{
    const bool shown = manager->party->mode == kModeOnline && OneWorld() && g_session.hasFirstPlayer && manager->menu &&
                       manager->menu->partyListMode == 0;
    if (!shown)
    {
        UIManager_util(&manager->friendSessions);
        return;
    }
    const Profile* const first = g_session.players[0];
    const uint64_t now = SystemClock_GetInstance()->GetMilliseconds();
    const UIManager_B4_330* const friends = manager->menu->friends;
    for (auto it = manager->friendSessions.begin(); it != manager->friendSessions.end();)
    {
        if (!FriendListed(friends, *it))
        {
            it = manager->friendSessions.erase(it);
            continue;
        }
        UIManager_18& entry = *it++;
        if (entry.lookupState == 0)
        {
            const int32_t user = first->isGuest ? first->sponsorPad : first->padIndex;
            MultiplayerSession* const party = manager->party;
            MatchSearch* const search =
                party->mode == kModeOnline ? new LiveSearch(party, user, &entry.session.sessionId) : nullptr;
            MatchSearch_util_826A6BB8(&entry.lookup, search);
            if (MatchSearch* const lookup = entry.lookup.search)
            {
                if (lookup->searchState)
                    lookup->searchState = 3;
                else
                    lookup->vf9();
                entry.lookupState = 1;
            }
            else
            {
                entry.lookupState = 3;
            }
        }
        else if (entry.lookupState == 1 && SearchDone(entry.lookup.search))
        {
            if (!entry.lookup.search->matches.empty())
            {
                const std::shared_ptr<FoundMatch> match =
                    UsesStr_playertwoareyousureguest_helper_826A7F70(entry.lookup.search);
                entry.session.hostAddress = match->host;
                entry.session.sessionKey = match->sessionKey;
                entry.lookupState = 2;
            }
            else
            {
                entry.lookupState = 3;
            }
            MatchSearch_util_826A6BB8(&entry.lookup, nullptr);
        }

        switch (entry.probeState)
        {
        case 0:
            if (entry.lookupState == 2)
            {
                entry.probe = QosProbeManager_FindOrCreatePeerProbe(SharedVf0_util_82252B38(), false, &entry.session.hostAddress,
                                                                  &entry.session.sessionId, &entry.session.sessionKey);
                if (entry.probe)
                {
                    entry.probeState = 1;
                    break;
                }
            }
            else if (entry.lookupState != 3)
            {
                break;
            }
            entry.probeTime = now;
            entry.probeState = 3;
            entry.lastProbeResult = 3;
            break;
        case 1:
        {
            const LiveQosProbe* const probe = entry.probe.get();
            if (probe->state < 4 || probe->state > 5)
                break;
            bool answered = false;
            if (probe->state == 4 && probe->result == 1)
            {
                if (probe->hasHostData == 1)
                {
                    entry.gameFlags = probe->constantFlags;
                    entry.partyBits = probe->variableFlags;
                    entry.version = probe->protocolVersion;
                    entry.slots = probe->slots;
                }
                answered = probe->hasHostData != 0;
            }
            entry.probeTime = now;
            entry.probeState = answered ? 2 : 3;
            entry.lastProbeResult = entry.probeState;
            entry.probe.reset();
            break;
        }
        case 2:
        case 3:
        {
            // Answers are probed again after 10 seconds, silences after 45.
            const uint64_t wait = entry.probeState == 3 ? 45000 : 10000;
            if (entry.lookupState == 2 && now >= entry.probeTime && now - entry.probeTime >= wait)
                entry.probeState = 0;
            break;
        }
        default:
            break;
        }
    }
}

namespace
{
// The XONLINE_FRIENDSTATE_FLAG values the friends list reads.
constexpr uint32_t kFriendOnline = 0x1;
constexpr uint32_t kFriendJoinable = 0x10;
constexpr uint32_t kFriendSentInvite = 0x04000000;
constexpr uint32_t kFriendSentRequest = 0x40000000;
constexpr uint32_t kFriendReceivedRequest = 0x80000000;
constexpr int32_t kRowFound = 1;       // UIManager_B4_330_F8::sessionState
constexpr int32_t kRowUnreachable = 2;
constexpr int32_t kRowNoSession = 3;
constexpr int32_t kRowQuerying = 0;
constexpr int32_t kRowMatch = 1;       // UIManager_B4_330_F8::rowType
constexpr int32_t kRowLoneFriend = 2;
// UIManager_B4_330_F8::icon's icons.
constexpr int32_t kIconOtherVersion = 0;
constexpr int32_t kIconOtherContent = 1;
constexpr int32_t kIconLocked = 2;
constexpr int32_t kIconJoinable = 3;
constexpr int32_t kIconQuerying = 4;
constexpr int32_t kIconUnreachable = 5;
constexpr int32_t kIconInviteable = 6;
constexpr int32_t kIconSentInvite = 7;
constexpr int32_t kProbeAnswered = 2; // UIManager_18::probeState and lastProbeResult
constexpr int32_t kProbeSilent = 3;
constexpr int32_t kMessageInviteSent = 64;

// The party's players aren't listed.
void RemovePartyPlayers(FriendList* friends, MultiplayerSession* party)
{
    for (const auto& [key, object] : party->netObjects->objectsByClass.at(1))
    {
        const uint64_t xuid = Common_util_826933A0(object);
        FriendList_RemoveByXuid(friends, &xuid);
    }
}

// The row's session was found with our version and our Common_util_824CB450 flag.
bool SameContentFlag(const UIManager_B4_330_F8& row)
{
    return ((row.variableFlags >> 1) & 1) == (Common_util_824CB450() ? 1 : 0);
}

bool SameVersion(uint16_t version)
{
    return static_cast<uint32_t>(version) == g_currentNetworkSettings->protocolVersion;
}

bool RowJoinable(const UIManager_B4_330_F8& row)
{
    return SameVersion(row.protocolVersion) && SameContentFlag(row) && row.sessionState == kRowFound;
}
} // namespace

// 0x824D5E50. The Live friends list's look-ups of the sessions are added to friendSessions, or read into the groups.
void MatchSearch_vf23_helper_824D5E50(UIManager* manager, FriendSessionList* sessions, FriendList* others)
{
    MultiplayerSession* const party = manager->party;
    FriendList playing(party);
    FriendList friends(manager->friends);
    FriendList_FilterByState(&friends, kFriendOnline, true);
    FriendList_RemoveOtherTitles(&friends);
    FriendList_FilterByState(&friends, kFriendSentRequest, false);
    FriendList_FilterByState(&friends, kFriendReceivedRequest, false);
    const XnKid none{};
    FriendList_RemoveBySessionId(&friends, &none);
    FriendList_RemoveBySessionId(&friends, &party->session->sessionInfo.sessionId);
    RemovePartyPlayers(&friends, party);
    playing.friends = friends.friends;
    MatchSearch_vf23_helper_826A5110(sessions, &friends);

    const bool shown =
        party->mode == kModeOnline && OneWorld() && g_session.hasFirstPlayer && manager->menu && manager->menu->partyListMode == 0;
    if (shown)
    {
        for (uint32_t i = 0; i < sessions->groups.size(); ++i)
        {
            FriendSessionGroup& group = sessions->groups.at(i);
            const XnKid& session = group.friends.at(0).session;
            const auto found =
                std::find_if(manager->friendSessions.begin(), manager->friendSessions.end(),
                             [&](const UIManager_18& entry) { return SameSession(entry.session.sessionId, session); });
            if (found == manager->friendSessions.end())
            {
                UIManager_18 entry{};
                entry.session.sessionId = session;
                manager->friendSessions.push_back(entry);
                continue;
            }
            const UIManager_18& entry = *found;
            if (entry.lastProbeResult == kProbeAnswered && entry.slots.hasSlots)
            {
                const auto version = static_cast<uint16_t>(entry.version);
                group.hasVersion = 1;
                group.version = version;
                if (SameVersion(version))
                {
                    group.isJoinable = 1;
                    group.slots = entry.slots;
                    group.gameFlags = entry.gameFlags;
                    group.partyBits = entry.partyBits;
                    group.host = entry.session.hostAddress;
                    group.key = entry.session.sessionKey;
                }
            }
            else if (entry.probeState == kProbeSilent || entry.probeState == kProbeAnswered || entry.lastProbeResult == kProbeSilent)
            {
                group.isUnreachable = 1;
            }
        }
    }

    // The rest online, with the sessions and titles kept.
    FriendList rest(manager->friends);
    FriendList_FilterByState(&rest, kFriendOnline, true);
    FriendList_FilterByState(&rest, kFriendSentRequest, false);
    FriendList_FilterByState(&rest, kFriendReceivedRequest, false);
    RemovePartyPlayers(&rest, party);
    others->friends = rest.friends;
    MatchSearch_vf23_helper_826A4D70(others, &playing);
}

// 0x824D6658. None with more than one world or while Common_util_824D0BC0 holds in an online game.
std::vector<UIManager_B4_330_F8> MatchSearch_vf23_helper(UIManager* manager)
{
    std::vector<UIManager_B4_330_F8> rows;
    if (CountWorlds() > 1 || (g_isOnline && manager->isInLobby && Common_util_824D0BC0()))
        return rows;
    MultiplayerSession* const party = manager->party;
    if (party->mode == kModeOnline)
    {
        FriendSessionList sessions;
        FriendList others(party);
        MatchSearch_vf23_helper_824D5E50(manager, &sessions, &others);
        rows.reserve(others.friends.size() + sessions.groups.size());
        for (uint32_t i = 0; i < sessions.groups.size(); ++i)
        {
            const FriendSessionGroup& group = MatchSearch_vf23_helper_826A5448(&sessions, i);
            for (uint32_t j = 0; j < group.friends.size(); ++j)
            {
                const XOnlineFriend& item = group.friends.at(j);
                UIManager_B4_330_F8 row;
                std::memcpy(row.sessionId.data(), &group.friends.at(0).session, row.sessionId.size());
                row.isFriend = 1;
                row.isFirstOfSession = j == 0;
                row.wasInvited = (item.state & kFriendSentInvite) != 0;
                row.names.push_back(item.gamertag);
                if (group.hasVersion)
                {
                    row.protocolVersion = group.version;
                    row.hasVersion = 1;
                }
                if (group.isUnreachable)
                {
                    row.sessionState = kRowUnreachable;
                }
                else if (group.isJoinable)
                {
                    row.slots = group.slots;
                    row.constantFlags = group.gameFlags;
                    row.variableFlags = group.partyBits;
                    row.host = group.host;
                    row.sessionKey = group.key;
                    row.friendState = group.friends.front().state;
                    row.sessionState = kRowFound;
                }
                row.hasXuid = 1;
                row.xuid = item.xuid;
                MatchSearch_vf23_helper_824D7210(&row);
                rows.push_back(row);
            }
        }
        for (const XOnlineFriend& item : others.friends)
        {
            UIManager_B4_330_F8 row;
            row.sessionState = kRowNoSession;
            row.isFriend = 1;
            row.isJoinable = 0;
            row.rowType = kRowLoneFriend;
            row.names.push_back(item.gamertag);
            row.hasXuid = 1;
            row.xuid = item.xuid;
            row.wasInvited = (item.state & kFriendSentInvite) != 0;
            MatchSearch_vf23_helper_824D7210(&row);
            rows.push_back(row);
        }
        return rows;
    }

    // Elsewhere the matches the party's first session found, without the party's own.
    MatchSearchRef ref;
    MatchSearch_util_826A6970(&ref, party);
    if (MatchSearch* const session = ref.search)
    {
        for (const std::shared_ptr<FoundMatch>& match : session->matches)
        {
            const auto* const id = reinterpret_cast<const XnKid*>(match->sessionId.data());
            if (party->state && SameSession(*id, party->session->sessionInfo.sessionId))
                continue;
            UIManager_B4_330_F8 row = MatchSearch_vf23_helper_824D7150(match->matchNumber, &match->sessionId);
            row.names.push_back(match->name);
            if (match->slots.hasSlots)
            {
                row.slots = match->slots;
                row.sessionState = kRowFound;
            }
            MatchSearch_vf23_helper_824D7210(&row);
            rows.push_back(row);
        }
    }
    MatchSearch_util_826A6BB8(&ref, nullptr);
    return rows;
}

// 0x824D6E88. The rows show the same.
bool MatchSearch_vf23_helper_824D6E88(const UIManager_B4_330_F8& a, const UIManager_B4_330_F8& b)
{
    if (a.rowType != b.rowType || a.sessionState != b.sessionState || a.isFriend != b.isFriend || a.sessionId != b.sessionId || a.wasInvited != b.wasInvited)
        return false;
    if (a.sessionState == kRowFound)
    {
        if (MatchSearch_util_826A45E0(&a.slots, &b.slots) || a.constantFlags != b.constantFlags || a.variableFlags != b.variableFlags ||
            a.friendState != b.friendState)
            return false;
        if (a.isFriend)
        {
            if (std::memcmp(&a.sessionKey, &b.sessionKey, sizeof(XnKey)) != 0 ||
                std::memcmp(&a.host, &b.host, sizeof(XnAddr)) != 0)
                return false;
        }
        else if (a.matchNumber != b.matchNumber)
        {
            return false;
        }
    }
    if (a.hasXuid != b.hasXuid || (a.hasXuid && a.xuid != b.xuid) || a.names != b.names)
        return false;
    return a.icon == b.icon;
}

// 0x824D7058. The Xbox prints it into 256 bytes, which keeps 255 characters.
std::string MatchSearch_shared(const UIManager_B4_330_F8* row)
{
    std::ostringstream text;
    for (size_t i = 0; i < row->names.size(); ++i)
    {
        if (i)
            text << ", ";
        text << row->names.at(i);
    }
    return text.str().substr(0, 255);
}

// 0x824D7150. A match's row.
UIManager_B4_330_F8 MatchSearch_vf23_helper_824D7150(uint32_t id, const std::array<uint8_t, 8>* session)
{
    UIManager_B4_330_F8 row;
    row.sessionId = *session;
    row.matchNumber = static_cast<int32_t>(id);
    row.rowType = kRowMatch;
    return row;
}

// 0x824D7210
void MatchSearch_vf23_helper_824D7210(UIManager_B4_330_F8* row)
{
    row->icon = row->wasInvited ? kIconSentInvite : kIconInviteable;
    if (row->rowType >= kRowLoneFriend)
        return;
    if (RowJoinable(*row))
    {
        const bool locked = (row->friendState & kFriendOnline) && !(row->friendState & kFriendJoinable);
        row->icon = locked ? kIconLocked : kIconJoinable;
    }
    else if (!row->hasVersion || SameVersion(row->protocolVersion))
    {
        if (!SameContentFlag(*row))
            row->icon = kIconOtherContent;
        else if (row->sessionState == kRowQuerying)
            row->icon = kIconQuerying;
        else if (row->sessionState == kRowUnreachable)
            row->icon = kIconUnreachable;
    }
    else
    {
        row->icon = kIconOtherVersion;
    }
}

// 0x824C65F8. Only to a connected Live party, with the menu up.
void UsesStr_invitesend(UIManager* manager, const uint64_t* xuid)
{
    const Profile* const first = g_session.players[0];
    const MultiplayerSession* const party = manager->party;
    if (party->mode != kModeOnline || party->state != kConnected || !manager->menu)
        return;
    const std::u16string text = MultiPlayerMenu_c_GetMenuText(manager->menu, u"invitesend", 0);
    const int32_t user = first->isGuest ? first->sponsorPad : first->padIndex;
    UsesStr_invitesend_helper(manager->party, user, xuid, text);
    UI_ShowMessageId(manager, kMessageInviteSent);
}

// 0x824C4958. On system link, asks about joining the match the row stands for once its QoS answered with slots.
void MatchSearch_vf24_helper(UIManager* manager, uint32_t id)
{
    if (manager->party->mode != kModeSystemLink || !MatchSearch_util_826A69E8(manager->party))
        return;
    MatchSearchRef ref;
    MatchSearch_util_826A6970(&ref, manager->party);
    const std::shared_ptr<FoundMatch> match = MatchSearch_vf24_helper_826A7EC0(ref.search, id);
    if (match && match->slots.hasSlots && match->isProbed)
    {
        UsesStr_wouldyouliketotakeyourpartywithyou(
            manager, reinterpret_cast<const XnKid*>(match->sessionId.data()), &match->host, &match->sessionKey, &match->slots,
            false, match->constantFlags, match->variableFlags, static_cast<uint16_t>(match->protocolVersion), false, kJoinMatch, kTakeAsk,
            std::string());
    }
    MatchSearch_util_826A6BB8(&ref, nullptr);
}

// 0x8256E1B0. With one world in the local game, outside an online match, the match options follow
// Common_util_824CB450's restrictions; the menu is marked either way.
void UsesStr_playertwoareyousureguest_helper_8256E1B0(UIManager_B4* menu)
{
    if (!g_session.hasFirstPlayer)
        return;
    const MultiplayerInfo* const info = Multiplayer_GetInfo();
    if (OneWorld() && g_isOnline && UIManager_Get()->isInLobby && !(info->isSeries && info->isSeriesRunning))
    {
        UIManager_B4_30C* const options = menu->matchmakingMenu;
        if (Common_util_824CB450() && options->choice > 3)
            options->choice = 0;
        menu->matchmakingMenu->vf28();
        UIManager_B4_310* const vehicles = menu->vehicleTypeMenu;
        if (Common_util_824CB450())
            vehicles->choice = 2;
        menu->vehicleTypeMenu->vf28();
        menu->mainMenu->vf28();
    }
    menu->needsRebuild = 1;
}

namespace
{
constexpr int32_t kMessageSetting = 25; // a setting the host changed: its label, then its value

// The menus' option keys by value (off_82D8B9E0, off_82D8B900, off_82D8B858, off_82D8B8A0 and off_82D8BA44).
constexpr const char16_t* kMatchTypeKeys[] = {u"RankedMatch", u"SocialMatch", u"PrivateMatch", u"PrivateSeries",
                                              u"Coop"};
constexpr const char16_t* kSeriesTypeKeys[] = {u"All", u"AllRaces", u"AllTasks", u"CustomSeries"};
constexpr const char16_t* kVehicleTypeKeys[] = {u"AllVehicles", u"CustomVehicles", u"PresetVehicles"};
constexpr const char16_t* kTeamPlayKeys[] = {u"Either", u"NoTeams", u"Teams"};
constexpr const char16_t* kMatchMakingKeys[] = {
    u"MatchMakingOptionsAnyMatch", u"MatchMakingOptionsNewbs",    u"MatchMakingOptionsMovinOn",
    u"MatchMakingOptionsBuddyUp",  u"MatchMakingOptionsSportHead", u"MatchMakingOptionsAthletes",
    u"MatchMakingOptionsFightin",  u"MatchMakingOptionsSpeedDemons"};

// The Xbox indexes past a table with a value it doesn't list; here that gives no key.
template <size_t N>
const char16_t* KeyFor(const char16_t* const (&keys)[N], uint32_t value)
{
    return value < N ? keys[value] : u"";
}

std::u16string MenuText(UIManager_B4* menu, const char16_t* key)
{
    return MultiPlayerMenu_c_GetMenuText(menu, key, 1);
}

int32_t PlayerUser(const Profile* player)
{
    return player->isGuest ? player->sponsorPad : player->padIndex;
}

// The co-op Live contexts a host or joiner sets before making the match.
void SetCoopContexts(MultiplayerSession* party, int32_t user)
{
    const bool restricted = Common_util_824CB450();
    SharedVf0_util_826A2DA8(party, static_cast<uint32_t>(user), "Game Type", "Standard");
    SharedVf0_util_826A2DA8(party, static_cast<uint32_t>(user), "Game Mode", "Co op");
    SharedVf0_util_826A2DA8(party, static_cast<uint32_t>(user), "User Content Disabled", restricted ? "Yes" : "No");
}

void SetMatchProperties(MultiplayerSession* party, int32_t user)
{
    Group824AD130_8268DA30(party, static_cast<uint32_t>(user), kVersionProperty,
                           static_cast<int32_t>(g_currentNetworkSettings->protocolVersion));
    Group824AD130_8268DA30(party, static_cast<uint32_t>(user), kPartyProperty, party->partyId);
}
} // namespace

// 0x824C8030. The connected "Party" party: makes the session players' objects that are missing, then a host
// publishes the menus' match settings and the others take them, with a message per change outside co-op.
void UsesStr_MatchType(UIManager* manager)
{
    const Profile* const first = g_session.players[0];
    PartyMover* const block = manager->party->vf10();
    block->joinUser = PlayerUser(first);
    if (block->state == 3)
        manager->isBusy = 1;
    for (uint32_t i = 0; i < static_cast<uint32_t>(g_session.humanPlayerCount); ++i)
    {
        Profile* const player = g_session.players[i];
        bool made = false;
        if (player->isGuest)
        {
            const int32_t sponsor = player->sponsorPad;
            Profile* const local = Profile_FindLocal(sponsor);
            if (!MultiplayerPrompts_util_82693FD0(manager->party, static_cast<uint32_t>(sponsor)))
            {
                Common_util_8267BB18(manager->party->vf2(local, false));
                made = true;
            }
        }
        // A player who just took the leave box's yes gets a second before their object is made again.
        if (!MultiplayerPrompts_util_82693FD0(manager->party, static_cast<uint32_t>(player->padIndex)) &&
            static_cast<uint32_t>(SystemClock_GetInstance()->GetMilliseconds() - manager->leaveAcceptTime) > 1000)
        {
            made = true;
            Common_util_8267BB18(manager->party->vf2(player, false));
        }
        if (made && manager->party->netObjects->localObjectsByClass.at(kPlayerClass).size() == 2)
            UI_ShowMessageId(manager, player->isSignedOut ? 44 : 43);
    }

    MultiplayerSession* const party = manager->party;
    UIManager_B4* const menu = manager->menu;
    PartyGlobalFields* const fields = PartyFields(party);
    if (IsHost(party))
    {
        NetField_SetByteInRange(&fields->matchType, static_cast<uint8_t>(menu->matchTypeMenu->matchType));
        NetField_SetByteInRange(&fields->privateMatchType, static_cast<uint8_t>(menu->seriesTypeMenu->seriesType));
        LiveChallengeChoice challenge;
        if (MultiplayerInfo* const info = Multiplayer_GetInfo(); info->isSeries)
        {
            MultiplayerPrompts_util_824E45C8(&challenge, info);
        }
        else
        {
            const MultiPlayerMenu_SpecificChallengeMenu_c_24& shown = menu->challengeMenu->chosenChallenge;
            challenge.id = shown.challengeId;
            challenge.category = static_cast<int32_t>(shown.category);
            challenge.isRandom = shown.isRandom != 0;
            challenge.challenge = static_cast<LiveChallenge*>(shown.challenge);
        }
        MultiplayerPrompts_util_824C1690(&fields->gameType, &challenge);
        NetField_SetByteInRange(&fields->vehicleMode, static_cast<uint8_t>(menu->vehicleTypeMenu->choice));
        NetField_SetByteInRange(&fields->teamMode, static_cast<uint8_t>(menu->teamPlayMenu->choice));
        NetField_SetByteInRange(&fields->buckets, static_cast<uint8_t>(menu->matchmakingMenu->choice));
        return;
    }

    const uint32_t type = static_cast<uint8_t>(fields->matchType.vf14());
    const uint32_t series = static_cast<uint8_t>(fields->privateMatchType.vf14());
    LiveChallengeChoice sent;
    Group824AD130_824C1728(&sent, &fields->gameType);
    const uint32_t vehicles = static_cast<uint8_t>(fields->vehicleMode.vf14());
    const uint32_t teams = static_cast<uint8_t>(fields->teamMode.vf14());
    const uint32_t matchmaking = static_cast<uint8_t>(fields->buckets.vf14());
    const bool quiet = manager->isCoop != 0;
    bool changed = false;
    auto show = [manager](const std::u16string& label, const std::u16string& value) {
        UI_ShowMessage(manager, kMessageSetting, label, value);
    };

    UIManager_B4_300* const types = menu->matchTypeMenu;
    if (type != static_cast<uint32_t>(types->matchType))
    {
        types->matchType = static_cast<int32_t>(type);
        if (types->menu)
            Class82152468_util(types, static_cast<int32_t>(type));
        changed = true;
        if (!quiet)
        {
            const std::u16string label = MenuText(menu->mainMenu->menu, u"MatchType");
            show(label, MenuText(menu->matchTypeMenu->menu, KeyFor(kMatchTypeKeys, type)));
        }
    }
    UIManager_B4_304* const seriesMenu = menu->seriesTypeMenu;
    if (static_cast<int32_t>(series) != seriesMenu->seriesType)
    {
        seriesMenu->seriesType = static_cast<int32_t>(series);
        changed = true;
        if (!quiet)
        {
            const std::u16string label = MenuText(menu->mainMenu->menu, u"MatchType");
            show(label, MenuText(menu->seriesTypeMenu->menu, KeyFor(kSeriesTypeKeys, series)));
        }
    }
    const MultiPlayerMenu_SpecificChallengeMenu_c_24 old = menu->challengeMenu->chosenChallenge;
    if (sent.id != old.challengeId)
    {
        const MultiPlayerMenu_SpecificChallengeMenu_c_24 shown{sent.id, static_cast<uint32_t>(sent.category),
                                                               static_cast<uint8_t>(sent.isRandom), {}, sent.challenge};
        Class82152BF0_util_82580A90(menu->challengeMenu, &shown);
        changed = true;
        // A series shows its own challenges; otherwise a change of category or of randomness is told.
        if (type != kPrivateSeries && ((old.isRandom != 0) != sent.isRandom || old.category != static_cast<uint32_t>(sent.category)))
        {
            const std::u16string label = MenuText(menu->mainMenu->menu, u"SingleChallenge");
            std::u16string value;
            if (sent.isRandom)
                value = MenuText(menu, sent.category == 3 ? u"RandomRaceGame" : u"RandomTaskGame");
            else
                value = sent.challenge->gameName;
            show(label, value);
        }
    }
    UIManager_B4_310* const vehicleMenu = menu->vehicleTypeMenu;
    if (vehicles != static_cast<uint32_t>(vehicleMenu->choice))
    {
        vehicleMenu->choice = static_cast<int32_t>(vehicles);
        changed = true;
        if (!quiet)
        {
            const std::u16string label = menu->vehicleTypeMenu->vf37();
            show(label, MenuText(menu->vehicleTypeMenu->menu, KeyFor(kVehicleTypeKeys, vehicles)));
        }
    }
    UIManager_B4_314* const teamMenu = menu->teamPlayMenu;
    if (teams != static_cast<uint32_t>(teamMenu->choice))
    {
        teamMenu->choice = static_cast<int32_t>(teams);
        changed = true;
        if (!quiet)
        {
            const std::u16string label = menu->teamPlayMenu->vf37();
            show(label, MenuText(menu->teamPlayMenu->menu, KeyFor(kTeamPlayKeys, teams)));
        }
    }
    UIManager_B4_30C* const matchmakingMenu = menu->matchmakingMenu;
    if (matchmaking != static_cast<uint32_t>(matchmakingMenu->choice))
    {
        matchmakingMenu->choice = static_cast<int32_t>(matchmaking);
        changed = true;
        if (!quiet)
        {
            const std::u16string label = MenuText(menu->mainMenu->menu, u"MatchMakingOptions");
            show(label, MenuText(menu->matchmakingMenu->menu, KeyFor(kMatchMakingKeys, matchmaking)));
        }
    }
    if (changed)
        menu->mainMenu->vf28();
}

// 0x824C7618. Drops the "Slave" party's Live sessions unless both parties share a mode with the "Party" party
// connected and hosted here, and the system link "Party" party's unless the "Slave" party is idle or local.
void UsesStr_User_Content_Disabled_helper(UIManager* manager)
{
    MultiplayerSession* const slave = manager->slaveParty;
    const MultiplayerSession* const party = manager->party;
    const bool keep = slave->mode && slave->mode == party->mode && party->state == kConnected &&
                      IsHost(party) && g_session.hasFirstPlayer;
    if (!keep)
        Class82150178_util_824D57B8(&slave->searches);
    bool keepParty = false;
    if (manager->slaveParty->mode == kModeSystemLink && manager->party->mode == kModeSystemLink)
        keepParty = !manager->slaveParty->state || (g_isOnline && UIManager_Get()->isInLobby);
    if (!keepParty && manager->party->mode == kModeSystemLink)
        Class82150178_util_824D57B8(&manager->party->searches);
}

// 0x824C7758. While the "Party" party is connected and voice isn't being set up again, routes each local player's
// voice through the party's kind 0 entry.
void UsesStr_User_Content_Disabled_helper_824C7758(UIManager* manager)
{
    MultiplayerSession* const party = manager->party;
    if (party->state != kConnected || manager->wasPlayingAway)
        return;
    for (const auto& [key, object] : party->netObjects->localObjectsByClass.at(kPlayerClass))
    {
        if (!FnTable8211623C_util_826932E0(object) || !NetObj_IsLocal(object))
            continue;
        NetVoiceRoute* const route = FnTable8211623C_util_82696B98(object->party, 0);
        if (route && !FnTable8211623C_util_826C9448())
            FnTable8211623C_util_8268E430(Common_util_8226C170(), route, object);
    }
}

// 0x824C8BA8. Keeps the first player's friends list fresh: every 2.5 seconds after one ends, a new enumeration
// starts, and the friends it finds go to friends. The Xbox checks the first player's list but reads the enumerated one.
void UsesStr_User_Content_Disabled_helper_824C8BA8(UIManager* manager)
{
    const int32_t user = PlayerUser(g_session.players[0]);
    MultiplayerSession* const party = manager->party;
    if (manager->isEnumeratingFriends)
    {
        const int32_t enumerated = manager->friendsUser;
        if (party->friendsEnumerators[enumerated])
            return;
        manager->isEnumeratingFriends = 0;
        if (party->friendLists[user])
        {
            const FriendList* const found = party->friendLists[enumerated];
            if (&manager->friends != found)
                manager->friends.friends = found->friends;
            UIManager_B4* const menu = manager->menu;
            menu->partyListChanged = menu->partyListChanged || menu->friends->vf23();
        }
        manager->friendsTime = SystemClock_GetInstance()->GetMilliseconds();
        return;
    }
    if (SystemClock_GetInstance()->GetMilliseconds() - manager->friendsTime <= 2500)
        return;
    delete party->friendsEnumerators[user];
    party->friendsEnumerators[user] = new FriendsEnumerator(party, static_cast<uint32_t>(user));
    manager->friendsUser = user;
    manager->isEnumeratingFriends = 1;
}

// 0x824C7860. Drops stale Live sessions and routes voice, then with the "Party" party idle makes the match the join
// asked for or the one the menus say, connected runs UsesStr_MatchType, and keeps the friends list fresh.
void UsesStr_User_Content_Disabled(UIManager* manager)
{
    UsesStr_User_Content_Disabled_helper_824C7758(manager);
    UsesStr_User_Content_Disabled_helper(manager);
    Profile* const first = g_session.players[0];
    UIManager_D0& join = manager->join;
    const bool online = manager->party->mode == kModeOnline;
    if (join.isWanted && ((!join.isLive && online) || (join.isLive == 1 && !online)))
    {
        // The join wants the other kind of session than the party's.
        join.isWanted = 0;
        manager->isBusy = 1;
        return;
    }

    MultiplayerSession* const party = manager->party;
    const int32_t state = party->state;
    if (state == kConnected)
    {
        if (join.isWanted)
        {
            Class82150178_util_82691D98(party, 32);
            StopStep(manager);
        }
        else
        {
            UsesStr_MatchType(manager);
        }
    }
    else if (state != 0)
    {
        StopStep(manager);
    }
    else if (join.isWanted)
    {
        const bool live = join.isLive != 0;
        XSessionInfo info;
        std::memcpy(&info, join.session, sizeof(join.session));
        MatchSlots slots;
        slots.hasSlots = join.slots.hasSlots;
        slots.publicSlotsTaken = join.slots.publicSlotsTaken;
        slots.privateSlotsTaken = join.slots.privateSlotsTaken;
        slots.publicSlots = join.slots.publicSlots;
        slots.privateSlots = join.slots.privateSlots;
        const int32_t heldSlotId = join.slotId;
        const bool coop = (join.gameFlags & 1) != 0;
        const bool force = join.isForced != 0;
        join.isWanted = 0;
        StopStep(manager);
        if (slots.hasSlots)
        {
            const int32_t players = g_session.humanPlayerCount;
            const int32_t user = PlayerUser(first);
            SetMatchProperties(manager->party, user);
            if (coop)
                SetCoopContexts(manager->party, user);
            manager->isCoop = coop;
            if (live)
                manager->isJoiningLive = 1;
            SharedVf0_util_82692860(manager->party, user, players, players, heldSlotId, &info.sessionId, &info.sessionKey,
                                    &info.hostAddress, false, coop, live, true, false, coop, false, false, false, false,
                                    &slots, coop, MultiplayerPrompts_util_824C66A8(manager), force);
        }
    }
    else
    {
        if (!manager->createFailed)
        {
            int32_t players = g_session.humanPlayerCount;
            if (first->isGuest && static_cast<uint32_t>(players) < 2)
            {
                // A guest playing alone brings their sponsor in as the second player.
                g_session.players[1] = Profile_FindLocal(first->sponsorPad);
                players = 2;
                g_session.playerCount = 2;
                g_session.humanPlayerCount = 2;
            }
            const bool coop = manager->menu->matchTypeMenu->matchType == kCoopMatch;
            manager->isCoop = coop;
            const uint32_t publicSlots = coop ? 2 : 8;
            switch (manager->party->mode)
            {
            case kModeSystemLink:
                SyslinkCreateMatch(manager->party, PlayerUser(first), players, publicSlots, 0, coop,
                                   MultiplayerPrompts_util_824C66A8(manager));
                break;
            case kModeOnline:
            {
                const int32_t user = PlayerUser(first);
                if (coop)
                {
                    SetMatchProperties(manager->party, user);
                    SetCoopContexts(manager->party, user);
                }
                const bool restricted = (MultiplayerPrompts_util_824C66A8(manager) & 1) != 0;
                manager->isJoiningLive = 1;
                const bool coopMatch = manager->isCoop != 0;
                LiveCreateMatch(manager->party, user, players, false, coopMatch, true, false, coopMatch, false, true,
                                restricted, false, coopMatch ? 2 : 8, 0, coopMatch,
                                MultiplayerPrompts_util_824C66A8(manager));
                break;
            }
            case kModeLocal:
                LocalCreateMatch(manager->party, players, publicSlots, coop, MultiplayerPrompts_util_824C66A8(manager));
                break;
            default:
                break;
            }
        }
        StopStep(manager);
    }

    if (manager->party->mode == kModeOnline)
        UsesStr_User_Content_Disabled_helper_824C8BA8(manager);
    UIManager_B4* const menu = manager->menu;
    const bool parties = menu->party->vf23();
    if (parties && menu->matchTypeMenu->matchType == kCoopMatch)
        menu->mainMenu->vf28();
    const bool friends = menu->friends->vf23();
    menu->partyListChanged = menu->partyListChanged || parties || friends;
}

// 0x824C60D0. Each frame of the multiplayer frontend: true once the session has lost its first player. It offers player
// two the way out, and runs the checks that stop the step until one does.
bool UsesStr_playertwoareyousureguest(UIManager* manager)
{
    if (!UsesStr_playertwoareyousureguest_helper_824C8B10(manager))
        return true;
    if (manager->isBusy)
        return false;
    if (g_session.playersChanged && manager->menu)
        UsesStr_playertwoareyousureguest_helper_8256E1B0(manager->menu);
    if (g_session.playersChanged || !g_session.hasFirstPlayer)
    {
        if (manager->leaveBoxOpen)
        {
            App_CloseScene(g_app, &manager->leaveBoxScene, 0);
            UsesStr_playertwoareyousureguest_helper_824CBBC8(manager, nullptr);
        }
        MultiplayerSession* const party = manager->party;
        if (party->state == kConnected && !IsHost(party))
            Class8214E268_util(manager);
        else
            Class82150178_util_82691D98(party, 31);
        Common_util_82353820(31);
        StopStep(manager);
    }
    if (g_session.hasFirstPlayer && g_session.humanPlayerCount == 2 && UsesStr_playertwoareyousureguest_helper_824CBD70(manager) &&
        SystemClock_GetInstance()->GetMilliseconds() - manager->leaveDeclineTime > 500 && !manager->leaveBoxOpen)
    {
        // Player two pressing B is asked whether to leave.
        Profile* const second = g_session.players[1];
        const ControllerPad* const pad = second ? g_controllerPads[second->padIndex] : nullptr;
        if (second && !Live_HasPendingInvite() && manager->menu && !manager->menu->isConfirmingLeave &&
            g_startMatchMessageBoxId == -1 && pad && (pad->padState.samples[pad->padState.latestIndex].pressed & 0x2000))
        {
            const char16_t* key = u"playertwoareyousureleave";
            if (g_session.players[0]->isGuest)
                key = u"playertwoareyousureguest";
            else if (g_partyParty->state != kConnected || Common_util_8268CDE8(g_partyParty) <= 2)
                key = u"playertwoareyousureleavenoparty";
            GameWorld* const world = FirstWorld();
            const char16_t* const text = MultiPlayerMenu_c_GetMenuText(manager->menu, key, 1);
            manager->leaveBoxScene = static_cast<uint32_t>(MessageBox_ShowYesNo(
                second, world, text, "leavemultiplayer", UsesStr_playertwoareyousureguest_callback, manager,
                "dontleavemultiplayer", UsesStr_playertwoareyousureguest_helper_824CBBC8, manager,
                UsesStr_playertwoareyousureguest_helper_824CBBC8, manager, 0));
            manager->leaveBoxOpen = 1;
        }
    }
    UsesStr_playertwoareyousureguest_helper_824CB370(manager);
    UsesStr_playertwoareyousureguest_helper_824CC9B0(manager);
    UsesStr_playertwoareyousureguest_helper_824C8D38(manager);
    UsesStr_playertwoareyousureguest_helper(manager);
    UsesStr_playertwoareyousureguest_helper_824C67E0(manager);

    if (manager->party->mode == kModeOnline && MatchSearch_util_826A69E8(manager->party))
    {
        MatchSearchRef ref;
        MatchSearch_util_826A6970(&ref, manager->party);
        if (SearchDone(ref.search))
            StopStep(manager);
    }
    if (manager->isBusy == 1)
        return false;
    UsesStr_FriendsCaption(manager);
    if (manager->isBusy == 1)
        return false;
    UsesStr_playertwoareyousureguest_helper_824C8958(manager);
    if (manager->isBusy)
        return false;
    // The network menu's choice has its parties made: Live sessions at 0, the other kind at 1.
    const int32_t network = manager->menu->networkMenu->choice;
    if (network == 0)
    {
        if (!manager->party->mode)
            MultiplayerPrompts_util_8268D740(manager->party);
        if (!manager->slaveParty->mode)
            MultiplayerPrompts_util_8268D740(manager->slaveParty);
    }
    else if (network == 1)
    {
        if (!manager->party->mode)
            UsesStr_playertwoareyousureguest_helper_8269E888(manager->party);
        if (!manager->slaveParty->mode)
            UsesStr_playertwoareyousureguest_helper_8269E888(manager->slaveParty);
    }
    if (manager->isBusy)
        return false;
    if (!UsesStr_playertwoareyousureguest_helper_824C8B10(manager))
        return true;
    if (manager->isBusy)
        return false;
    if (Common_util_824CB450())
    {
        UIManager_B4_310* const vehicles = manager->menu->vehicleTypeMenu;
        if (vehicles->choice != 2)
        {
            vehicles->choice = 2;
            vehicles->vf28();
        }
    }
    if (manager->isBusy)
        return false;
    UsesStr_User_Content_Disabled(manager);
    if (!manager->isBusy && manager->slaveParty->state && !(g_isOnline && manager->isInLobby))
        manager->isBusy = 1;
    return false;
}

// 0x824CBA68
void Group824CBA68(UIManager* manager, bool cancelled, bool take)
{
    if (!manager->takePartyBoxOpen)
        return;
    manager->takePartyBoxOpen = 0;
    if (cancelled)
        return;
    const std::string none;
    UsesStr_wouldyouliketotakeyourpartywithyou(
        manager, reinterpret_cast<const XnKid*>(manager->askedSession), reinterpret_cast<const XnAddr*>(manager->askedHost),
        reinterpret_cast<const XnKey*>(manager->askedKey), &manager->askedSlots, manager->askedIsLive, manager->askedGameFlags,
        manager->askedPartyBits, manager->askedVersion, manager->askedIsForced, kJoinMatch, take ? kTakeParty : kGoAlone, none);
}

// 0x824CBB30
bool UsesStr_wouldyouliketotakeyourpartywithyou_callback(void* manager, Profile* owner)
{
    Group824CBA68(static_cast<UIManager*>(manager), false, true);
    return true;
}

// 0x824CBC50
bool UsesStr_wouldyouliketotakeyourpartywithyou_callback_824CBC50(void* manager, Profile* owner)
{
    Group824CBA68(static_cast<UIManager*>(manager), false, false);
    return true;
}

// 0x824CBC20
bool UsesStr_wouldyouliketotakeyourpartywithyou_callback_824CBC20(void* manager, Profile* owner)
{
    Group824CBA68(static_cast<UIManager*>(manager), true, false);
    return true;
}

namespace
{
// A "Slave" machine's match, by the machine's key in MultiplayerPrompts_Update_helper_824D8FA0's map.
struct SlaveMatch
{
    NetMachine* machine;
    XSessionInfo info;
    MatchSlots slots;
};
} // namespace

// 0x824D8FA0
bool MultiplayerPrompts_Update_helper_824D8FA0(UIManager_16C* ui)
{
    std::map<int32_t, SlaveMatch> matches;
    NetMachine* const local = ui->slaveParty->localMachine;
    SlaveMatch own{local, {}, {}};
    if (!SharedVf4_util_824C43E8(local->fields->session(), &own.info, &own.slots))
        return false;
    matches.insert({local->key, own});
    for (const auto& [key, machine] : ui->slaveParty->activeLinks)
    {
        SlaveMatch theirs{machine, {}, {}};
        if (SharedVf4_util_824C43E8(machine->fields->session(), &theirs.info, &theirs.slots))
            matches.insert({machine->key, theirs});
    }

    // A machine that isn't with every other one leaves the list.
    for (auto it = matches.begin(); it != matches.end();)
    {
        bool drop = false;
        for (const auto& [key, other] : matches)
        {
            if (!it->second.machine->vf9(other.machine))
            {
                drop = true;
                break;
            }
        }
        it = drop ? matches.erase(it) : std::next(it);
    }
    if (matches.size() < 2)
        return false;

    const SlaveMatch first = matches.begin()->second;
    if (first.machine->vf4())
    {
        ui->isMoving = 1;
        std::memcpy(ui->targetSession, &ui->party->session->sessionInfo.sessionId, sizeof(ui->targetSession));
        return true;
    }
    UsesStr_wouldyouliketotakeyourpartywithyou(ui->manager, &first.info.sessionId, &first.info.hostAddress, &first.info.sessionKey,
                                               &first.slots, true, ui->manager->isCoop != 0, 0,
                                               static_cast<uint16_t>(g_currentNetworkSettings->protocolVersion), true, kJoinMatch,
                                               kTakeParty, std::string());
    ui->isMoving = 1;
    std::memcpy(ui->targetSession, &first.info.sessionId, sizeof(ui->targetSession));
    return true;
}

// 0x824D8DD8. After a Live game the "Slave" machines in one match take their parties to the first one's.
void MultiplayerPrompts_Update_helper_824D8DD8(UIManager_16C* ui)
{
    constexpr int32_t kMessageMoveFailed = 48;
    if (ui->isMoving)
    {
        MultiplayerSession* const party = ui->party;
        if (party->state == kConnected && !ui->manager->join.isWanted &&
            !NetField64_ReadField(&PartyFields(party)->sessionVars, kMovePending))
        {
            ui->moveEnded = 1;
            const bool same =
                std::memcmp(&ui->party->session->sessionInfo.sessionId, ui->targetSession, sizeof(ui->targetSession)) == 0;
            ui->isMoving = 0;
            ui->moveSucceeded = same;
        }
    }
    if (!ui->offersPartyUp)
        return;

    const bool waiting = WorldHook4_util_824D8C00(ui) &&
                         (SystemClock_GetInstance()->GetMilliseconds() - ui->offerTime < kMoveWait || ui->wantsPartyUp);
    if (!waiting)
    {
        ui->isMoving = 0;
        ui->moveSucceeded = 0;
        ui->moveEnded = 0;
    }
    else
    {
        if (SystemClock_GetInstance()->GetMilliseconds() - ui->offerTime < kMoveTimeout)
            return;
        bool moved = false;
        if (IsHost(ui->party) && ui->slaveParty->state == kConnected)
        {
            moved = MultiplayerPrompts_Update_helper_824D8FA0(ui);
            if (!moved)
            {
                ui->moveEnded = 1;
                ui->moveSucceeded = 0;
            }
        }
        if (!moved)
            UI_ShowMessageId(ui->manager, kMessageMoveFailed);
    }
    ui->wantsPartyUp = 0;
    ui->offersPartyUp = 0;
    ui->offerTime = 0;
}

// 0x824CC498
bool MultiplayerPrompts_util_824CC498(const UIManager* manager, const UIManager_00* notice)
{
    if (manager->party->state != kConnected || notice->isLocal)
        return true;
    if (!notice->isInGame)
        return false;
    const MultiplayerSession* const game = manager->slaveParty;
    if (game->state != kConnected || game->isLeaving || game->isMatchOver || !notice->hasLeft)
        return true;
    return manager->matchmaking->manager->party->state == kConnected && Common_util_824D1E18(manager->matchmaking);
}

// 0x824CC550
std::u16string UIString_WrapFontColor(const std::u16string& name, uint32_t colour)
{
    if (colour == kNoColour)
        colour = kGreyColour;
    char16_t hex[256];
    WString_Printf(hex, 256, u"#%.2x%.2x%.2x", colour >> 24, (colour >> 16) & 0xFF, (colour >> 8) & 0xFF);
    return u"<font color=\"" + std::u16string(hex) + u"\">" + name + u"</font>";
}

// 0x824CBFD8. UIString_FromName (0x82688B10) is std::wstring's range constructor.
void MultiplayerPrompts_Update_helper_824CBFD8(UIManager* manager)
{
    std::vector<UIManager_00>& notices = manager->partyNotices;
    if (!notices.empty())
    {
        const auto now = static_cast<uint32_t>(SystemClock_GetInstance()->GetMilliseconds());
        for (UIManager_00& notice : notices)
        {
            if (notice.isDone)
                continue;
            if (MultiplayerPrompts_util_824CC498(manager, &notice))
            {
                notice.isDone = 1;
                continue;
            }
            if (now - static_cast<uint32_t>(notice.addTime) < kNoticeDelay)
                continue;
            notice.isDone = 1;
            std::vector<std::u16string> names;
            names.push_back(
                UIString_WrapFontColor(std::u16string(notice.name.begin(), notice.name.end()), notice.colour));
            for (UIManager_00& other : notices)
            {
                if (other.isDone || MultiplayerPrompts_util_824CC498(manager, &other) || other.hasLeft != notice.hasLeft ||
                    other.isInGame != notice.isInGame)
                    continue;
                names.push_back(
                    UIString_WrapFontColor(std::u16string(other.name.begin(), other.name.end()), other.colour));
                other.isDone = 1;
                if (names.size() >= kMaxNoticeNames)
                    break;
            }
            int32_t id = notice.isInGame ? kMessageLeftGame : notice.hasLeft ? kMessageLeftParty : kMessageJoinedParty;
            id += static_cast<int32_t>(names.size());
            if (id != kMessageCount)
                UI_QueueMessage(manager, UIMessage{id, {}, std::move(names)});
        }
    }
    std::erase_if(notices, [](const UIManager_00& notice) { return notice.isDone != 0; });
}

// 0x824C5430
void Group824AD130_824C5430(UIManager* manager, std::shared_ptr<FoundMatch> match)
{
    MultiplayerSession* const party = manager->party;
    MultiplayerSession* const slave = manager->slaveParty;
    if (party->state != kConnected || slave->state || !IsHost(party) || slave->mode != party->mode ||
        !match->slots.hasSlots)
        return;
    PartyPartyMover_util();
    if (manager->isInLobby == 1)
    {
        manager->isInLobby = 0;
        std::fill(std::begin(g_session.releasedPlayers), std::end(g_session.releasedPlayers), nullptr);
        g_session.retiredPlayerIndices.clear();
    }
    const Profile* const first = g_session.players[0];
    const int32_t user = first->isGuest ? first->sponsorPad : first->padIndex;
    const std::string mode = FoundMatch_GetContextValueStringByName(match.get(), kGameModeContext);
    if (!manager->isCoop)
        SharedVf0_util_826A2DA8(slave, user, kGameModeContext, mode);
    const bool forced = manager->isCoop != 0;
    uint32_t gameType = 1;
    FoundMatch_FindGameTypeContext(match.get(), &gameType);
    const auto localPlayers = static_cast<uint32_t>(party->localMachine->playerCount);
    const uint8_t bits = MultiplayerPrompts_util_824C66A8(manager);
    Group824AD130_826924D8(slave, &match, user, localPlayers,
                           static_cast<uint32_t>(MultiplayerPrompts_util_8268D060(party)), gameType == 0,
                           &match->slots, forced, bits);
    LiveContext* const context = SlaveNetParty_FindLiveContextByName(slave, kGameModeContext);
    Group824AD130_8269A758(party->vf10(), LiveSearch_FindValueByName(context, mode)->id);
}

// 0x824C4A60. Ranked and social matches pick a challenge by the skill criteria, the rest take the party's. Past co-op
// the Xbox reads through a null challenge; so does it when category 2 has none.
void Group824AD130_824C4A60(UIManager* manager)
{
    MultiplayerSession* const party = manager->party;
    MultiplayerSession* const slave = manager->slaveParty;
    if (slave->state || party->state != kConnected || !IsHost(party) || slave->mode != party->mode)
        return;
    Profile* const first = g_session.players[0];
    std::srand(static_cast<unsigned>(SystemClock_GetInstance()->GetMicroseconds()));
    const auto type = static_cast<uint8_t>(PartyFields(party)->matchType.vf14());

    bool rankedMatch = false;
    bool socialMatch = false;
    bool privateMatch = false;
    bool coop = false;
    bool picked = false;
    int32_t value = 0;
    uint8_t teamGame = 0;
    uint32_t mode = 0;
    LiveChallenge* challenge = nullptr;
    if (type <= kSocialMatch)
    {
        rankedMatch = type == kRankedMatch;
        socialMatch = !rankedMatch;
        MatchmakingCriteria criteria;
        Group824AD130_824CA6A0(&criteria, manager, first, kSearchCount - static_cast<int32_t>(manager->matchmaking->searchesLeft));
        value = std::rand() % (criteria.rangeHigh - criteria.rangeLow + 1) + criteria.rangeLow;
        bool pickTeamGame = false;
        bool pickMode = false;
        challenge = Group824AD130_824AE630(value, &pickTeamGame, &pickMode, g_loadedDlcCount > 0);
        if (!challenge)
            challenge = Group824AD130(kFallbackCategory, false);
        picked = true;
        teamGame = pickTeamGame;
        mode = pickMode;
    }
    else if (type <= kCoopMatch)
    {
        privateMatch = type < kCoopMatch;
        coop = type == kCoopMatch;
        LiveChallengeChoice sent;
        Group824AD130_824C1728(&sent, &PartyFields(party)->gameType);
        challenge = sent.challenge;
    }

    g_isCoop = coop;
    if (g_matchSettings)
        NetField_SetBool(&MatchLobbyFields(g_matchSettings)->isCoopGame, coop);
    g_liveChallenge = challenge;
    if (!challenge)
        return;
    if (g_matchSettings)
        NetField_SetUIntInRange(&MatchLobbyFields(g_matchSettings)->gameEntryUid, challenge->id);

    if (!picked)
    {
        MultiplayerInfo* const info = Multiplayer_GetInfo();
        if (coop)
            teamGame = 1;
        else if (info->isSeries && info->isSeriesRunning && Multiplayer_GetRound(info))
            teamGame = Common_util_824DCC38()->seriesResults->hasSides;
        else
        {
            const auto choice = static_cast<uint8_t>(PartyFields(party)->teamMode.vf14());
            if (choice == 0) // 1 is without teams, 2 is with them
            {
                std::srand(static_cast<unsigned>(SystemClock_GetInstance()->GetMicroseconds()));
                teamGame = (std::rand() >> 2) % 2 == 0;
            }
            else if (choice == 1)
                teamGame = 0;
            else if (choice == 2)
                teamGame = 1;
        }
    }
    g_isTeamGame = teamGame;
    if (g_matchSettings)
        NetField_SetBool(&MatchLobbyFields(g_matchSettings)->isTeamGame, teamGame != 0);

    if (!picked)
    {
        if (Common_util_824CB450())
            mode = 0;
        else if (coop)
            mode = 1;
        else
        {
            const auto choice = static_cast<uint8_t>(PartyFields(party)->vehicleMode.vf14());
            if (choice == 0)
            {
                std::srand(static_cast<unsigned>(SystemClock_GetInstance()->GetMicroseconds()));
                mode = static_cast<uint32_t>((std::rand() >> 2) % 2);
            }
            else if (choice == 1)
                mode = 1;
            else if (choice == 2)
                mode = 0;
        }
    }
    g_vehicleType = mode;
    if (g_matchSettings)
        NetField_SetByteInRange(&MatchLobbyFields(g_matchSettings)->vehicleType, static_cast<uint8_t>(mode));

    if (challenge->maxPlayers < static_cast<uint32_t>(Common_util_8268CDE8(party)))
        return;
    const auto* const options = reinterpret_cast<const ComponentOptionsVDT*>(
        Caff_Pointer(static_cast<uint32_t>(PartyFields(party)->componentOptions.vf14())));
    if (options && privateMatch)
    {
        auto* const copy = new ComponentOptionsVDT;
        std::copy(std::begin(options->options), std::end(options->options), copy->options);
        SlaveNetParty_util_824B20C8(copy);
    }
    else
    {
        if (g_componentOptions)
            g_componentOptions->vf4(1);
        g_componentOptions = nullptr;
    }

    PartyPartyMover_util();
    if (manager->isInLobby == 1)
    {
        manager->isInLobby = 0;
        std::fill(std::begin(g_session.releasedPlayers), std::end(g_session.releasedPlayers), nullptr);
        g_session.retiredPlayerIndices.clear();
    }
    const int32_t user = first->isGuest ? first->sponsorPad : first->padIndex;
    const bool forced = manager->isCoop != 0;
    const uint32_t slots = forced ? kForcedSlots : kMatchSlots;
    const int32_t localPlayers = party->localMachine->playerCount;
    uint32_t gameMode = 0;
    switch (slave->mode)
    {
    case kModeSystemLink:
        SyslinkCreateMatch(slave, user, localPlayers, 0, slots, forced, MultiplayerPrompts_util_824C66A8(manager));
        break;
    case kModeOnline:
    {
        if (!forced)
        {
            Group824AD130_8268DA30(slave, user, kVersionProperty, static_cast<int32_t>(g_currentNetworkSettings->protocolVersion));
            Group824AD130_8268DA30(slave, user, kPartyProperty, slave->partyId);
            LiveContext* const context = SlaveNetParty_FindLiveContextByName(slave, kGameModeContext);
            SharedVf0_util_826A2DA8(slave, user, kGameModeContext, "Multiplayer");
            gameMode = LiveSearch_FindValueByName(context, "Multiplayer")->id;
            SharedVf0_util_826A2DA8(slave, user, "Merging Mode", "Yes");
            Group824AD130_8268DA30(slave, user, kValueProperty, value);
        }
        const bool publicMatch = !forced && (rankedMatch || socialMatch);
        LiveCreateMatch(slave, user, localPlayers, rankedMatch, socialMatch, false, true, true, rankedMatch, true, false,
                        publicMatch, publicMatch ? slots : 0, publicMatch ? 0 : slots, forced,
                        MultiplayerPrompts_util_824C66A8(manager));
        break;
    }
    case kModeLocal:
        LocalCreateMatch(slave, localPlayers, slots, forced, MultiplayerPrompts_util_824C66A8(manager));
        break;
    default:
        break;
    }
    Group824AD130_8269A758(party->vf10(), gameMode);

    MultiplayerInfo* const info = Multiplayer_GetInfo();
    if (type == kPrivateSeries && info->isSeries && info->isSeriesRunning)
        return;
    const float seconds =
        static_cast<float>(static_cast<double>(WorldHook4_util_8269EFA0(&party->clock))) * kMicroseconds;
    NetField_SetUIntInRange(&PartyFields(party)->lastGameStartTime, static_cast<uint32_t>(static_cast<int64_t>(seconds)));
}

// 0x824D1EB8
bool UsesStr_MM_STARTING(UIManager_168* ui, Profile* player)
{
    if (MultiplayerPrompts_util_824D1CA8(ui))
        return false;
    if (!g_isOnline || !ui->manager->isInLobby)
        return false;
    if (ui->manager->party->state != kConnected)
        return false;
    MatchmakingCriteria params;
    Group824AD130_824CA6A0(&params, ui->manager, player, 0);
    const size_t capacity = ui->manager->party->netObjects->objectsByClass.at(1).size();
    const bool full = static_cast<size_t>(Group824AD130_8268CF78(ui->manager->party)) == capacity;
    const bool classOneReady = MultiplayerPrompts_util_824CBC80(ui->manager);
    if (!full)
        return false;
    if (params.isRanked && classOneReady)
    {
        UI_ShowMessageId(ui->manager, 31);
        return false;
    }
    PushStatus(ui, u"---------- MM STARTING ----------");
    ui->searchesLeft = 4;
    ui->wasStopped = 0;
    MultiplayerPrompts_util_824D1A78(ui, 1);
    return true;
}

// 0x824D4DF8
void MultiplayerPrompts_MMUpdateWaitingForOthers(UIManager_168* ui)
{
    constexpr uint64_t kGiveUpAfter = 15000; // past the wait
    MultiplayerSession* slave = ui->manager->slaveParty;
    if (!slave->state)
    {
        PushStatus(ui, u"We're in no state whilst waiting for others, retrying!");
        --ui->searchesLeft;
        MultiplayerPrompts_util_824D1A78(ui, 1);
        return;
    }
    if (!IsHost(slave))
    {
        if (g_lobby && Common_util_82357230(g_lobby))
        {
            PushStatus(ui, u"Non game owner detected that the game has started");
            MultiplayerPrompts_util_824D1A78(ui, 13);
            return;
        }
        slave = ui->manager->slaveParty;
        if (slave->state == kConnected && !IsHost(slave))
            NetField_SetUIntInRange(&SlaveFields(slave)->matchmakingRetryInfo, 4 - ui->searchesLeft);
        return;
    }
    if (Group824D1D80(ui))
    {
        PushStatus(ui, u"In syslink or coop mode, so starting straight away");
        MultiplayerPrompts_util_824D1A78(ui, kPickingTeams);
        return;
    }

    const uint64_t now = SystemClock_GetInstance()->GetMilliseconds();
    const uint64_t elapsed = now - ui->stateTime;
    const bool searchedTwice = UsesStr_We_re_in_no_state_whilst_waiting_for_oth_helper_824D3348(ui) >= 2;
    const bool timedOut = elapsed > ui->waitDuration;
    bool givingUp = false;
    uint32_t allowed = 0; // how many open slots still count as full
    if (timedOut)
    {
        allowed = searchedTwice ? 6 : 4;
        givingUp = elapsed > ui->waitDuration + kGiveUpAfter;
    }
    bool allReady = true;
    for (const auto& [key, machine] : ui->manager->slaveParty->activeMachines)
        allReady = allReady && Common_util_823550B0(machine->fields->stateOrInfo(), 1) != 0;

    slave = ui->manager->slaveParty;
    const uint32_t filled = slave->slots.publicSlotsTaken;
    const uint32_t open = slave->slots.publicSlots - filled;
    const bool enough = allowed >= open;
    bool uneven = false;
    if (Multiplayer_IsTeamGame())
        uneven = givingUp ? open == 3 || open == 5 : (open & 1) != 0;
    if (enough && !uneven && allReady)
    {
        PushStatus(ui, u"Game is full, MM success!");
        MultiplayerPrompts_util_824D1A78(ui, kPickingTeams);
        return;
    }
    if (givingUp)
    {
        PushStatus(ui, u"We've timed out waiting for others so we're killing the game session");
        Class82150178_util_82691D98(ui->manager->slaveParty, 38);
        return;
    }
    slave = ui->manager->slaveParty;
    if (slave->state == kConnected && IsHost(slave))
    {
        if (enough)
        {
            if (!uneven)
                UsesStr_We_re_in_no_state_whilst_waiting_for_oth_helper(ui);
            else
                UsesStr_We_re_in_no_state_whilst_waiting_for_oth_helper_824D31D8(ui, 1);
        }
        else if (timedOut)
        {
            const uint32_t counted = std::min(filled, 8 - allowed);
            UsesStr_We_re_in_no_state_whilst_waiting_for_oth_helper_824D31D8(ui, 8 - counted - allowed);
        }
        else if (!uneven && filled >= (searchedTwice ? 2u : 4u))
        {
            const auto seconds = static_cast<uint32_t>((ui->waitDuration - elapsed + 1000) / 1000);
            UsesStr_We_re_in_no_state_whilst_waiting_for_oth_helper_824D3290(ui, seconds);
        }
        else
        {
            UsesStr_We_re_in_no_state_whilst_waiting_for_oth_helper_824D31D8(ui, 8 - std::min(filled, 8u));
        }
    }

    const std::string count = std::to_string(static_cast<int32_t>(open));
    std::u16string line = u"Still waiting for ";
    line.append(count.begin(), count.end());
    line += u" more players";
    StartLobby_PushStatusLineUnique(ui->manager->menu->startLobby, line);
    if (open == ui->playersWanted)
        return;
    // Fewer open slots after the wait ran out pull the start 10 seconds on, keeping at least 55 seconds gone.
    if (open < ui->playersWanted && timedOut)
    {
        ui->stateTime += 10000;
        if (ui->stateTime > now)
            ui->stateTime = now;
        else if (ui->stateTime > now - 55000)
            ui->stateTime = now - 55000;
    }
    ui->playersWanted = open;
}

// 0x824D38D0. Match states 2 (the first search) and 6 wait on the "Slave" party's searches. Then one session's matches
// stay, less those seen before, the party's own, and in the second search merging ones with a higher id.
void UsesStr_INTERNAL_Failed_MM_as_someThingFailed_tr(UIManager_168* ui, bool first)
{
    if (!first && !ui->manager->slaveParty->state)
    {
        Class82150178_util_824D57B8(&ui->manager->slaveParty->searches);
        MultiplayerPrompts_util_824D1A78(ui, kWaitingForOthers);
        return;
    }
    bool done = true;
    bool missing = false;
    const size_t count = ui->manager->slaveParty->searches.size();
    if (!count)
        missing = true;
    for (size_t i = 0; i < count; ++i)
    {
        MatchSearchRef ref;
        MatchSearch_util_826A6BB8(&ref, ui->manager->slaveParty->searches.at(i).search);
        if (!ref.search)
        {
            missing = true;
        }
        else if (!SearchDone(ref.search))
        {
            done = false;
        }
        MatchSearch_util_826A6BB8(&ref, nullptr);
    }
    if (missing)
    {
        PushStatus(ui, u"INTERNAL Failed MM as 'someThingFailed == true part 2'");
        MultiplayerPrompts_util_824D2C80(ui, kMessageLeft);
        return;
    }
    if (!done)
        return;

    std::vector<MatchSearchRef> sessions;
    for (size_t i = 0; i < count; ++i)
        Group824D5700(&sessions, &ui->manager->slaveParty->searches.at(i));
    Shuffle(sessions);
    while (sessions.size() > 1)
    {
        MatchSearch* const last = sessions[sessions.size() - 1].search;
        MatchSearch* const previous = sessions[sessions.size() - 2].search;
        if (previous && last)
            UsesStr_INTERNAL_Failed_MM_as_someThingFailed_tr_helper_826A84F0(previous, last);
        sessions.pop_back();
    }
    MatchSearchRef kept;
    MatchSearch_util_826A6BB8(&kept, sessions[0].search);
    Class82150178_util_824D57B8(&sessions);
    Class82150178_util_824D57B8(&ui->manager->slaveParty->searches);
    Group824D5700(&ui->manager->slaveParty->searches, &kept);
    if (kept.search)
        UsesStr_INTERNAL_Failed_MM_as_someThingFailed_tr_helper_826A87D8(kept.search);

    // The Xbox reads the kept session unchecked.
    std::vector<std::shared_ptr<FoundMatch>>& matches = kept.search->matches;
    for (auto it = matches.begin(); it != matches.end();)
    {
        const FoundMatch& match = **it;
        const bool seen = ui->joinedMatches.count(match.sessionId) != 0;
        bool merging = false;
        bool own = false;
        MultiplayerSession* const slave = ui->manager->slaveParty;
        if (slave->state == kConnected)
        {
            const uint8_t* const id = slave->session->sessionInfo.sessionId.bytes;
            if (!first && FoundMatch_GetContextValueStringByName(&match, "Merging Mode") == "Yes")
                merging = std::memcmp(id, match.sessionId.data(), match.sessionId.size()) < 0;
            own = std::memcmp(id, match.sessionId.data(), match.sessionId.size()) == 0;
        }
        if (merging || own || seen)
        {
            it = matches.erase(it);
            continue;
        }
        ui->joinedMatches.insert(match.sessionId);
        ++it;
    }

    if (const size_t found = matches.size())
    {
        const std::string number = std::to_string(static_cast<int32_t>(found));
        std::u16string line = u"Found ";
        line.append(number.begin(), number.end());
        line += u" matches, starting off a qos to them";
        PushStatus(ui, line);
        StartLobby_PushStatusLineUnique(ui->manager->menu->startLobby, u"AutoQOSState = None part 2");
        UsesStr_INTERNAL_Failed_MM_as_someThingFailed_tr_helper(ui->manager->party->vf12());
        MultiplayerPrompts_util_824D1A78(ui, first ? 3 : 7);
    }
    else
    {
        PushStatus(ui, u"Found no matches to join");
        MultiplayerPrompts_util_824D1A78(ui, first ? 4 : 9);
    }
    MatchSearch_util_826A6BB8(&kept, nullptr);
    Group824D5688(&sessions);
}

// 0x824D4060. Match states 3 (the first search) and 7 wait on the QoS probes, then keep the matches that scored,
// best first, and join them in turn (state 4 or 8).
void UsesStr_INTERNAL_Failed_MM_as_QOS_state_invalid(UIManager_168* ui, bool first)
{
    if (!first && !ui->manager->slaveParty->state)
    {
        Group824D1940_8269BF48(ui->manager->party->vf12());
        Class82150178_util_824D57B8(&ui->manager->slaveParty->searches);
        MultiplayerPrompts_util_824D1A78(ui, kWaitingForOthers);
        return;
    }
    MultiPlayerMenu_StartLobby_c* const lobby = ui->manager->menu->startLobby;
    const auto qos = static_cast<uint32_t>(ui->manager->party->vf12()->state);
    if (qos == 0)
    {
        Group824D1940_8269BF48(ui->manager->party->vf12());
        MultiplayerPrompts_util_824D2C80(ui, kMessageLeft);
        return;
    }
    if (qos == 1)
    {
        StartLobby_PushStatusLineUnique(lobby, u"AutoQOSState = Owner qossing");
        return;
    }
    if (qos == 2)
    {
        StartLobby_PushStatusLineUnique(lobby, u"AutoQOSState = Others qossing");
        return;
    }
    if (qos != 3)
    {
        PushStatus(ui, u"INTERNAL Failed MM as QOS state invalid");
        MultiplayerPrompts_util_824D2C80(ui, kMessageLeft);
        return;
    }
    StartLobby_PushStatusLineUnique(ui->manager->menu->startLobby, u"AutoQOSState = Done");
    PartyMatchProbes* const block = ui->manager->party->vf12();
    if (block->state == 3)
    {
        block->state = 0;
        block->stateTime = SystemClock_GetInstance()->GetSeconds();
    }
    if (!MatchSearch_util_826A69E8(ui->manager->slaveParty))
    {
        PushStatus(ui, u"INTERNAL Failed MM as search handle no longer valid");
        MultiplayerPrompts_util_824D2C80(ui, kMessageLeft);
        return;
    }
    MatchSearchRef ref;
    MatchSearch_util_826A6970(&ref, ui->manager->slaveParty);
    if (SearchDone(ref.search))
    {
        if (const size_t found = ref.search->matches.size())
        {
            const std::string number = std::to_string(static_cast<int32_t>(found));
            std::u16string line = u"Found ";
            line.append(number.begin(), number.end());
            line += u" matches, joining them in turn";
            PushStatus(ui, line);
        }
        else
        {
            PushStatus(ui, u"There are no valid QOS matches");
        }
        UsesStr_INTERNAL_Failed_MM_as_QOS_state_invalid_helper(&ref);
        if (ref.search)
        {
            UsesStr_INTERNAL_Failed_MM_as_QOS_state_invalid_helper_826A8660(ref.search);
            if (ref.search)
            {
                std::vector<std::shared_ptr<FoundMatch>>& matches = ref.search->matches;
                std::stable_sort(matches.begin(), matches.end(),
                                 [](const std::shared_ptr<FoundMatch>& a, const std::shared_ptr<FoundMatch>& b) {
                                     return MatchScore(*a) > MatchScore(*b);
                                 });
            }
        }
        MultiplayerPrompts_util_824D1A78(ui, first ? 4 : 8);
    }
    else
    {
        PushStatus(ui, u"INTERNAL Failed MM as searches not done when QOS is");
        MultiplayerPrompts_util_824D2C80(ui, kMessageLeft);
    }
    MatchSearch_util_826A6BB8(&ref, nullptr);
}

// 0x824D2BC0. Sets every match's unkAC back to 1; the Xbox reads the session unchecked.
void UsesStr_INTERNAL_Failed_MM_as_QOS_state_invalid_helper(MatchSearchRef* ref)
{
    for (const std::shared_ptr<FoundMatch>& match : ref->search->matches)
        match->unkAC = 1.0f;
}

// 0x826A8660. Drops the matches whose QoS score isn't above 0.
void UsesStr_INTERNAL_Failed_MM_as_QOS_state_invalid_helper_826A8660(MatchSearch* session)
{
    std::vector<std::shared_ptr<FoundMatch>>& matches = session->matches;
    for (auto it = matches.begin(); it != matches.end();)
    {
        const FoundMatch& match = **it;
        const float score = ((match.roomScore + match.unkAC) * 0.5f + match.probeScore) * 0.5f;
        if (match.unkAC + match.probeScore < 0.3f || score < 0.0f || (score <= 1.0f && score <= 0.0f))
            it = matches.erase(it);
        else
            ++it;
    }
}

// 0x826A84F0. Adds the second session's matches to the first's once both searches are done.
void UsesStr_INTERNAL_Failed_MM_as_someThingFailed_tr_helper_826A84F0(MatchSearch* into, MatchSearch* from)
{
    if (!into->vf1() || !from->vf1() || !SearchDone(into) || !SearchDone(from))
        return;
    for (size_t i = 0; i < from->matches.size(); ++i)
        into->matches.push_back(from->matches.at(i));
}

// 0x826A87D8. Drops each match whose sessionId an earlier match already has.
void UsesStr_INTERNAL_Failed_MM_as_someThingFailed_tr_helper_826A87D8(MatchSearch* session)
{
    std::vector<std::shared_ptr<FoundMatch>>& matches = session->matches;
    for (auto it = matches.begin(); it != matches.end();)
    {
        const auto same = [&](const std::shared_ptr<FoundMatch>& earlier) {
            return earlier->sessionId == (*it)->sessionId;
        };
        if (std::any_of(matches.begin(), it, same))
            it = matches.erase(it);
        else
            ++it;
    }
}

// 0x824D5700
void Group824D5700(std::vector<MatchSearchRef>* refs, const MatchSearchRef* ref)
{
    refs->push_back(*ref);
}

// 0x824D5688. The list's destructor on the Xbox: clears every reference, then frees the block.
void Group824D5688(std::vector<MatchSearchRef>* refs)
{
    std::vector<MatchSearchRef>().swap(*refs);
}

// 0x824D4448. Match state 4 joins the first usable match the search found, or makes one to join (state 5) when none
// is left; once the join block is done it waits for others.
void UsesStr_INTERNAL_Failed_MM_as_party_join_system(UIManager_168* ui)
{
    PartyMover* const block = ui->manager->party->vf10();
    const int32_t join = block->state;
    if (join != 0)
    {
        if (join == 1)
            return;
        if (static_cast<uint32_t>(join) >= 3)
        {
            PushStatus(ui, u"INTERNAL Failed MM as party join system handle invalid during join");
            MultiplayerPrompts_util_824D2C80(ui, kMessageLeft);
            return;
        }
        PushStatus(ui, u"All party members joined ok, now waiting for others");
        PartyMover* const done = ui->manager->party->vf10();
        if (done->state)
        {
            SharedVf0_util_826C0AB0(done, 0);
            done->state = 0;
        }
        MultiplayerPrompts_util_824D1A78(ui, kWaitingForOthers);
        return;
    }
    if (!MatchSearch_util_826A69E8(ui->manager->slaveParty))
    {
        PushStatus(ui, u"INTERNAL Failed MM as search handle invalid during join");
        MultiplayerPrompts_util_824D2C80(ui, kMessageLeft);
        return;
    }
    MatchSearchRef ref;
    MatchSearch_util_826A6970(&ref, ui->manager->slaveParty);
    std::vector<std::shared_ptr<FoundMatch>>& matches = ref.search->matches;
    if (matches.empty())
    {
        PushStatus(ui, u"No more matches in list to join, creating a match to join");
        Group824AD130_824C4A60(ui->manager);
        MultiplayerPrompts_util_824D1A78(ui, 5);
        MatchSearch_util_826A6BB8(&ref, nullptr);
        return;
    }
    // The Xbox spins here for as long as the first match has isProbed clear.
    while (!matches.empty())
    {
        const FoundMatch& match = *matches.front();
        if (!match.isProbed)
            continue;
        if (!match.isWorthTrying)
        {
            matches.erase(matches.begin());
            continue;
        }
        ui->joinedMatches.insert(match.sessionId);
        PushStatus(ui, u"Trying to join next match in list");
        Group824AD130_824C5430(ui->manager, matches.front());
        matches.erase(matches.begin());
        break;
    }
    MatchSearch_util_826A6BB8(&ref, nullptr);
}

// 0x824D4768. Match state 5 waits on the join block of the match it made, then searches again (state 6), or waits
// for others when there's no search phase.
void UsesStr_INTERNAL_Failed_MM_as_party_join_system_824D4768(UIManager_168* ui)
{
    const int32_t join = ui->manager->party->vf10()->state;
    if (join == 1)
        return;
    if (join != 2)
    {
        PushStatus(ui, u"INTERNAL Failed MM as party join system handle invalid during create");
        MultiplayerPrompts_util_824D2C80(ui, kMessageLeft);
        return;
    }
    PushStatus(ui, u"All party members joined ok");
    Class82150178_util_824D57B8(&ui->manager->slaveParty->searches);
    Profile* const player = g_session.players[0];
    if (!player)
    {
        PushStatus(ui, u"Failing MM as we have no main profile");
        MultiplayerPrompts_util_824D2C80(ui, kMessageLeft);
        return;
    }
    if (Group824D1D80(ui))
    {
        PushStatus(ui, u"Moving into state 'waiting for others'");
        MultiplayerPrompts_util_824D1A78(ui, kWaitingForOthers);
        return;
    }
    if (!MultiplayerPrompts_CreateMMSearch(ui, player, nullptr))
    {
        PushStatus(ui, u"INTERNAL Failed MM as we couldn't create a valid search handle");
        MultiplayerPrompts_util_824D2C80(ui, kMessageLeft);
        return;
    }
    PartyMover* const block = ui->manager->party->vf10();
    if (block->state)
    {
        SharedVf0_util_826C0AB0(block, 0);
        block->state = 0;
    }
    PushStatus(ui, u"Doing the second search");
    MultiplayerPrompts_util_824D1A78(ui, 6);
}

// 0x824D4990. Match state 8 drops the matches found unusable and moves to 9 once every match was looked at; without
// the "Slave" party it goes straight to waiting for others.
void UsesStr_INTERNAL_Failed_MM_as_we_re_in_a_bad_sta_helper(UIManager_168* ui)
{
    MultiplayerSession* const slave = ui->manager->slaveParty;
    if (slave->state != kConnected)
    {
        Group824D1940_8269BF48(ui->manager->party->vf12());
        Class82150178_util_824D57B8(&ui->manager->slaveParty->searches);
        MultiplayerPrompts_util_824D1A78(ui, kWaitingForOthers);
        return;
    }
    bool allLooked = true;
    MatchSearchRef ref;
    MatchSearch_util_826A6970(&ref, slave);
    if (ref.search)
    {
        std::vector<std::shared_ptr<FoundMatch>>& matches = ref.search->matches;
        for (auto it = matches.begin(); it != matches.end();)
        {
            const FoundMatch& match = **it;
            if (match.isProbed && !match.isWorthTrying)
            {
                it = matches.erase(it);
                continue;
            }
            if (!match.isProbed)
                allLooked = false;
            ++it;
        }
    }
    if (allLooked)
        MultiplayerPrompts_util_824D1A78(ui, 9);
    MatchSearch_util_826A6BB8(&ref, nullptr);
}

// 0x824D4B50. Match state 9 joins the matches in turn through the "Party" party's join block, then waits for others.
void UsesStr_INTERNAL_Failed_MM_as_party_join_system_824D4B50(UIManager_168* ui)
{
    constexpr int32_t kNoMatchReason = 44;
    const int32_t join = ui->manager->party->vf10()->state;
    if (join == 0)
    {
        MatchSearchRef ref;
        MatchSearch_util_826A6970(&ref, ui->manager->slaveParty);
        if (!ref.search || ref.search->matches.empty())
        {
            PushStatus(ui, u"No valid search handle or no results in created-but-joining so going into "
                           u"waiting-for-others");
            MultiplayerPrompts_util_824D1A78(ui, kWaitingForOthers);
        }
        else if (ui->manager->slaveParty->state == kConnected && IsHost(ui->manager->slaveParty) &&
                 UsesStr_INTERNAL_Failed_MM_as_party_join_system_helper(ui))
        {
            PushStatus(ui, u"We have some non party members in our match, moving to STATE_WAITING_FOR_OTHERS");
            MultiplayerPrompts_util_824D1A78(ui, kWaitingForOthers);
        }
        else if (MultiplayerSession* const slave = ui->manager->slaveParty; slave->state)
        {
            Class82150178_util_82691D98(slave, kNoMatchReason);
        }
        else
        {
            PushStatus(ui, u"Trying to join next match in list");
            std::vector<std::shared_ptr<FoundMatch>>& matches = ref.search->matches;
            Group824AD130_824C5430(ui->manager, matches.front());
            matches.erase(matches.begin());
        }
        MatchSearch_util_826A6BB8(&ref, nullptr);
        return;
    }
    if (join == 1)
        return;
    if (static_cast<uint32_t>(join) < 3)
    {
        PushStatus(ui, u"All party members joined ok, now waiting for others");
        MultiplayerPrompts_util_824D1A78(ui, kWaitingForOthers);
    }
    else
    {
        PushStatus(ui, u"INTERNAL Failed MM as party join system handle invalid during join");
        MultiplayerPrompts_util_824D2C80(ui, kMessageLeft);
    }
}

// 0x824D2FA0. A "Slave" party link without a "Party" party machine of the same 36 bytes, with both connected.
bool UsesStr_INTERNAL_Failed_MM_as_party_join_system_helper(const UIManager_168* ui)
{
    const UIManager* const manager = ui->manager;
    if (manager->slaveParty->state != kConnected || manager->party->state != kConnected)
        return false;
    for (const auto& [linkKey, link] : manager->slaveParty->links)
    {
        bool found = false;
        for (const auto& [machineKey, machine] : manager->party->activeLinks)
        {
            if (std::memcmp(link->address, machine->address, sizeof(link->address)) == 0)
            {
                found = true;
                break;
            }
        }
        if (!found)
            return true;
    }
    return false;
}

// 0x824D5380. Match state 11 (picking teams) moves on to 12, STATE_READY_TO_START_GAME in the status lines, once
// the teams needn't be picked or after 30 seconds.
void UsesStr_Timed_out_NeedsToPickTeams_so_auto_start(UIManager_168* ui)
{
    if (NeedsToPickTeams(ui))
    {
        const uint64_t now = SystemClock_GetInstance()->GetMilliseconds();
        if (static_cast<uint32_t>(now - ui->stateTime) < 30000)
            return;
        PushStatus(ui, u"Timed out NeedsToPickTeams() so auto starting STATE_READY_TO_START_GAME");
    }
    else
    {
        PushStatus(ui, u"NeedsToPickTeams() == false so moving onto STATE_READY_TO_START_GAME");
    }
    MultiplayerPrompts_util_824D1A78(ui, 12);
}

// 0x824D5448. Match state 12 fails after 10 seconds, or goes to 13 once the lobby can step on.
void UsesStr_Failed_MM_as_we_re_no_longer_in_a_sessio(UIManager_168* ui)
{
    const uint64_t now = SystemClock_GetInstance()->GetMilliseconds();
    const auto elapsed = static_cast<uint32_t>(now - ui->stateTime);
    if (ui->manager->slaveParty->state != kConnected)
    {
        PushStatus(ui, u"Failed MM as we're no longer in a session which we'd like to start");
        MultiplayerPrompts_util_824D2C80(ui, kMessageLeft);
        return;
    }
    if (elapsed > 10000)
    {
        PushStatus(ui, u"Failed MM as we timed out during ready to start game");
        MultiplayerPrompts_util_824D2C80(ui, kMessageLeft);
        return;
    }
    if (WorldHook4_util_82353878() && MultiplayerPrompts_util_82354988() && g_lobby &&
        static_cast<uint8_t>(g_lobby->vf18()))
    {
        MultiplayerPrompts_util_82357298(g_lobby, true);
        MultiplayerPrompts_util_824D1A78(ui, 13);
    }
}

// 0x824D5590. Match state 13 ends the search once every machine has the game loading; the Xbox reads the lobby
// unchecked.
void UsesStr_Failed_MM_as_we_re_no_longer_in_a_sessio_824D5590(UIManager_168* ui)
{
    if (ui->manager->slaveParty->state != kConnected)
    {
        PushStatus(ui, u"Failed MM as we're no longer in a session when we're 'in game'");
        MultiplayerPrompts_util_824D2C80(ui, kMessageLeft);
        return;
    }
    if (static_cast<uint8_t>(LobbyFields(g_lobby)->allRemotesStarted.vf14()))
    {
        PushStatus(ui, u"Everybody has started to load the game, resetting auto-mm");
        Group824D1940(ui, false);
    }
}

// 0x824D3348
uint32_t UsesStr_We_re_in_no_state_whilst_waiting_for_oth_helper_824D3348(const UIManager_168* ui)
{
    MultiplayerSession* const slave = ui->manager->slaveParty;
    if (slave->state != kConnected || !IsHost(slave))
        return 0;
    uint32_t most = 4 - ui->searchesLeft;
    for (const auto& [key, machine] : slave->activeLinks)
    {
        const auto searches = static_cast<uint32_t>(SlaveFields(slave)->matchmakingRetryInfo.vf13(machine));
        if (most <= searches)
            most = searches;
    }
    return most;
}

// 0x824D3130
void UsesStr_We_re_in_no_state_whilst_waiting_for_oth_helper(UIManager_168* ui)
{
    WriteSlaveSearch(ui, 1, 0);
}

// 0x824D31D8
void UsesStr_We_re_in_no_state_whilst_waiting_for_oth_helper_824D31D8(UIManager_168* ui, uint32_t players)
{
    WriteSlaveSearch(ui, 2, players);
}

// 0x824D3290
void UsesStr_We_re_in_no_state_whilst_waiting_for_oth_helper_824D3290(UIManager_168* ui, uint32_t seconds)
{
    WriteSlaveSearch(ui, 3, seconds);
}

// 0x824D3468
void NetField2_WriteField(NetField* field, uint32_t value, uint32_t index)
{
    uint8_t bytes[16];
    field->vf15(bytes);
    uint8_t* const start = bytes + (kSearchOffsets[index] >> 3);
    BitStream stream{0, 0, start, 2, start, 2};
    if (const uint32_t skip = kSearchOffsets[index] & 7)
        BitStream_ReadBits(&stream, static_cast<int32_t>(skip));
    BitStream_WriteBits(&stream, value, kSearchWidths[index]);
    NetField_SetBytes2(field, bytes);
}

// 0x824CBC80
bool MultiplayerPrompts_util_824CBC80(const UIManager* manager)
{
    const MultiplayerObjectMap& objects = manager->party->netObjects->objectsByClass.at(1);
    for (const auto& [key, object] : objects)
    {
        if (static_cast<uint8_t>(PlayerFields(object)->isGuest()->vf14()))
            return true;
    }
    return false;
}

// 0x824CB730. The host draws a seed from the clock; the others copy the host's once it has one.
void MultiplayerPrompts_Update_helper_824CB730(UIManager* manager)
{
    MultiplayerSession* const party = manager->party;
    if (party->state != kConnected)
        return;
    NetField* const mine = party->localMachine->fields->seedOrTime();
    if (!MultiplayerPrompts_Update_helper_824CCCF0(mine, 0))
    {
        if (IsHost(manager->party))
        {
            std::srand(static_cast<unsigned>(SystemClock_GetInstance()->GetMicroseconds()));
            const auto seed = static_cast<uint32_t>(std::rand() % 0x10000);
            MultiplayerPrompts_Update_helper_824CCDB8(mine, 1, 0);
            MultiplayerPrompts_Update_helper_824CCDB8(mine, seed, 1);
        }
        else if (Common_util_8268C768(manager->party))
        {
            NetField* const host = Common_util_8268C6B8(manager->party)->fields->seedOrTime();
            if (MultiplayerPrompts_Update_helper_824CCCF0(host, 0))
            {
                MultiplayerPrompts_Update_helper_824CCCF0(host, 0);
                const uint32_t seed = MultiplayerPrompts_Update_helper_824CCCF0(host, 1);
                MultiplayerPrompts_Update_helper_824CCDB8(mine, 1, 0);
                MultiplayerPrompts_Update_helper_824CCDB8(mine, seed, 1);
            }
        }
    }

    MultiplayerSession* const slave = manager->slaveParty;
    if (slave->state != kConnected)
        return;
    NetField* const shared = slave->localMachine->fields->stateOrInfo();
    const bool seeded = MultiplayerPrompts_Update_helper_824CCCF0(mine, 0) != 0;
    const uint32_t seed = MultiplayerPrompts_Update_helper_824CCCF0(mine, 1);
    if (!seeded)
    {
        MultiplayerPrompts_Update_helper_824CCE68(shared, 0, 2);
        MultiplayerPrompts_Update_helper_824CCE68(shared, 0, 3);
    }
    else if (!Common_util_823550B0(shared, 2))
    {
        MultiplayerPrompts_Update_helper_824CCE68(shared, 1, 2);
        MultiplayerPrompts_Update_helper_824CCE68(shared, seed, 3);
    }
    // The Xbox writes flag 1 twice; the second value stands.
    MultiplayerPrompts_Update_helper_824CCE68(shared, IsHost(manager->party), 1);
    const bool listed = !manager->party->vf10()->state || manager->party->vf10()->state == 2;
    MultiplayerPrompts_Update_helper_824CCE68(shared, listed, 1);
}

// 0x824CD140. UIManager_18 is kept as bytes here, so its members' destructors aren't run as the Xbox's are.
void UIManager_util(std::list<UIManager_18>* list)
{
    list->clear();
}

// 0x824CCAC0
uint32_t MultiplayerPrompts_Update_helper_824CCAC0(NetField* field, uint32_t index)
{
    return ReadPacked<2>(field, kSearchOffsets[index], kSearchWidths[index]);
}

// 0x824CCCF0
uint32_t MultiplayerPrompts_Update_helper_824CCCF0(NetField* field, uint32_t index)
{
    return ReadPacked<3>(field, kSeedOffsets[index], kSeedWidths[index]);
}

// 0x824CCDB8
void MultiplayerPrompts_Update_helper_824CCDB8(NetField* field, uint32_t value, uint32_t index)
{
    WritePacked<3>(field, value, kSeedOffsets[index], kSeedWidths[index]);
}

// 0x823550B0
uint32_t Common_util_823550B0(NetField* field, uint32_t index)
{
    return ReadPacked<3>(field, kSlaveOffsets[index], kSlaveWidths[index]);
}

// 0x82357BF0
void Class82152810_util(NetField* field, bool* has, uint32_t* games, float* mu, float* sigma)
{
    uint8_t bytes[16];
    field->vf15(bytes);
    BitStream stream{0, 0, bytes, 5, bytes, 5};
    uint32_t values[4] = {};
    for (int32_t i = 0; i < 4; ++i)
        values[i] = BitStream_ReadBitsOrZero(&stream, kSkillWidths[i]);
    *games = values[1];
    *has = values[0] != 0;
    *mu = static_cast<float>(values[2]) * kSkillScale;
    *sigma = static_cast<float>(values[3]) * kSkillScale;
}

// 0x824CCE68
void MultiplayerPrompts_Update_helper_824CCE68(NetField* field, uint32_t value, uint32_t index)
{
    WritePacked<3>(field, value, kSlaveOffsets[index], kSlaveWidths[index]);
}

// 0x824CA598. While the party is up, each local player gets a skill read, again 10 seconds after a game ended.
void MultiplayerPrompts_Update_helper_824CA598(UIManager* manager)
{
    if (!manager->party->state)
        return;
    for (int32_t i = 0; i < kLocalPlayers; ++i)
    {
        Profile* const player = Profile_FindLocal(i);
        if (!player || player->isSignedOut)
            continue;
        const auto now = static_cast<uint32_t>(SystemClock_GetInstance()->GetMilliseconds());
        if (player->gameEndTime && now - static_cast<uint32_t>(player->gameEndTime) > kSkillRefresh && player->isLocal)
        {
            for (int32_t j = 0; j < 5; ++j)
            {
                player->skillMu[j] = 0.0f;
                player->skillGames[j] = 0;
                player->skillSigma[j] = 0.0f;
            }
            player->hasRequestedSkill = 0;
            player->gameEndTime = 0;
        }
        if (!player->hasRequestedSkill)
        {
            player->skillRequest = MultiplayerPrompts_Update_helper_824E6218(Common_util_8226C0B8(), player->xuid);
            player->hasRequestedSkill = 1;
        }
    }
}

namespace
{
// unk_82101A78: per UI message, when it may show and the LivePartyParams name of its dialog; 20 bytes on the Xbox.
struct UIMessageInfo
{
    int32_t id;                   // 0x00, the message id
    uint8_t waitsForLobby;        // 0x04, waits while not alone online; elsewhere keptOutsideLobby or this keeps it
    uint8_t keptOutsideLobby;     // 0x05
    uint8_t keptInLobby;          // 0x06, kept while alone online
    uint8_t keptWhileHosting;     // 0x07, kept while the party is up and hosted here
    uint8_t skipIfQueued;         // 0x08, what the dialog queue takes as its skipIfQueued
    uint8_t dropsWhileMenuHidden; // 0x09, dropped online while the first world's top menu is hidden
    const char* name;             // 0x0C, its name
    const char* dialog;           // 0x10, its dialog
};

constexpr UIMessageInfo kUIMessages[] = {
    {0, 1, 0, 1, 0, 1, 0, "WELCOME_TO_CONTEST", "dialog_multiplayer_welcome_contest"},
    {1, 1, 0, 1, 0, 1, 0, "WELCOME_TO_COOP", "dialog_multiplayer_welcome_coop"},
    {2, 1, 0, 1, 0, 1, 0, "LEAVE_GAME_DUE_TO_INTERNAL_FAILURE", "leavegamedialogduetointernalfailure"},
    {3, 1, 0, 1, 0, 1, 0, "LEAVE_GAME_DUE_TO_MIGRATION_FAILURE", "leavegamedialogduetomigrationfailure"},
    {4, 1, 0, 1, 0, 1, 0, "LEAVE_GAME_DUE_TO_ARBITRATION_FAILURE", "leavegamedialogduetoarbitrationfailure"},
    {5, 0, 0, 1, 1, 1, 0, "JOIN_PARTY_NON_OWNER", "joinpartydialog"},
    {6, 0, 1, 0, 1, 1, 0, "JOIN_PARTY_NON_OWNER_FROM_GAME", "joinpartyingamedialog"},
    {7, 1, 0, 1, 1, 1, 0, "JOIN_PARTY_SERIES_IN_PROGRESS", "joinpartyseriesinprogressdialog"},
    {8, 0, 1, 1, 1, 1, 0, "LEAVE_PARTY", "leavepartydialog"},
    {9, 0, 1, 1, 1, 1, 0, "FAILED_TO_JOIN_PARTY", "failedtojoinpartydialog"},
    {10, 0, 1, 0, 0, 1, 0, "GAME_MIGRATION_IS_BEGINNING", "gamemigrationisbeginning"},
    {11, 0, 1, 0, 0, 1, 0, "GAME_MIGRATION_FINISHED_SUCCESSFULLY", "gamemigrationfinishedsuccessfully"},
    {12, 1, 0, 1, 0, 0, 1, "MAIN_MENU_TIPS_TEXT", "menutipstext"},
    {13, 0, 0, 1, 0, 1, 0, "PARTY_IS_LOCKED", "partyislocked"},
    {14, 0, 0, 1, 0, 1, 0, "PARTY_IS_FULL", "partyisfull"},
    {15, 0, 0, 1, 0, 1, 0, "PARTY_IS_NOT_FULL_BUT_NOT_ENOUGH_SPACE", "partyisnotfullbutnotenoughspace"},
    {16, 0, 1, 1, 0, 1, 0, "PARTY_IS_DIFFERENT_USER_CONTENT", "partyisdifferentusercontent"},
    {17, 0, 0, 1, 0, 1, 0, "GAME_VERSION_IS_DIFFERENT", "gameversionisdifferent"},
    {18, 0, 0, 1, 1, 1, 0, "CANT_JOIN_GAME_AS_NO_LONGER_IN_PARTY", "cantjoingameasnolongerinparty"},
    {19, 0, 1, 1, 1, 1, 0, "BOOTED_FROM_PARTY", "youvebeenbootedfromparty"},
    {20, 0, 0, 1, 0, 1, 0, "CANT_JOIN_PARTY_AS_WEVE_BEEN_KICKED", "cantrejoinpartyaswevebeenbooted"},
    {21, 0, 1, 1, 0, 1, 0, "CANT_ACCEPT_INVITE_AS_NOT_ENOUGH_ROOM_FOR_PARTY", "cantacceptinviteasnotenoughroomforparty"},
    {22, 0, 1, 1, 0, 1, 0, "CANT_JOIN_FRIEND_AS_NOT_ENOUGH_ROOM_FOR_PARTY", "cantjoinfriendasnotenoughroomforparty"},
    {23, 0, 1, 1, 0, 1, 0, "CANT_ACCEPT_INVITE_AS_NOT_ENOUGH_ROOM", "cantacceptinviteasnotenoughroom"},
    {24, 0, 1, 1, 0, 1, 0, "CANT_JOIN_FRIEND_AS_NOT_ENOUGH_ROOM", "cantjoinfriendasnotenoughroom"},
    {25, 1, 0, 1, 0, 0, 0, "HOST_CHANGED_GENERAL_OPTION", "hosthaschangedgeneraloption"},
    {26, 1, 0, 1, 0, 1, 0, "HOST_CHANGED_COMPONENTOPTIONS", "hosthaschangedcomponentoptions"},
    {27, 1, 0, 1, 0, 1, 0, "HOST_CHANGED_CUSTOMSERIES", "hosthaschangedcustomseries"},
    {28, 0, 0, 1, 1, 1, 0, "CANT_ENTER_RANKED_MATCHMAKING_WITH_OVER_HALF_PLAYERS", "cantenterrankedmatchmakingoverhalffull"},
    {29, 0, 0, 1, 1, 1, 0, "CAN_ONLY_ENTER_RANKED_MATCHMAKING_IN_TEAM_MODE", "cantenterrankedmatchmakinginteammode"},
    {30, 0, 0, 1, 0, 1, 0, "CANT_SET_MUTE_STATE_IN_GAME_AS_SET_IN_GUIDE", "cantsetmutestateingameassetinguide"},
    {31, 0, 0, 1, 0, 1, 0, "CANT_ENTER_RANKED_MATCHMAKING_WITH_A_GUEST", "cantenterrankedmatchmakingwithaguest"},
    {32, 0, 0, 1, 0, 1, 0, "CANT_CONTACT_TARGET_PARTY_MACHINE", "cantcontacttargetpartymachine"},
    {33, 0, 0, 1, 0, 1, 0, "CANT_CONTACT_TARGET_PARTY_MACHINE_GAMERTAG", "cantcontacttargetpartymachinegamertag"},
    {34, 0, 0, 1, 0, 1, 0, "PLEASE_WAIT_RESOLVING_CONNECTION", "pleasewaitresolvingconnection"},
    {35, 1, 0, 1, 0, 1, 0, "CUSTOM_SERIES_SAVE_COMPLETED_OK", "customseriessavecompletedok"},
    {36, 1, 0, 1, 0, 1, 0, "CUSTOM_SERIES_SAVE_FAILED", "customseriessavefailed"},
    {37, 0, 1, 1, 0, 1, 0, "CANT_ACCEPT_JOIN_AS_SOME_PLAYERS_ARE_NOT_LIVE_ENABLED",
     "cantacceptjoinassomeplayersnotliveenabled"},
    {38, 0, 0, 1, 1, 1, 0, "MATCHMAKING_FAILED_WITH_NOTHING_FOUND", "matchmakingfailedwithnothingfound"},
    {39, 0, 0, 1, 1, 1, 0, "MATCHMAKING_GENERIC_EPICFAIL", "matchmakinginternalfail"},
    {40, 1, 0, 1, 1, 1, 0, "MATCHMAKING_GENERIC_EPICFAIL_PRIVATE", "matchmakinginternalfailprivate"},
    {41, 0, 1, 1, 1, 1, 0, "CANT_ACCEPT_JOIN_AS_NETWORK_ERROR", "cantacceptjoinasnetworkerror"},
    {42, 1, 0, 1, 0, 1, 0, "CUSTOM_SERIES_NO_MORE_OF_GAMETYPE", "customseriesnomoreofgametype"},
    {43, 1, 0, 1, 0, 1, 0, "PLAYER_TWO_CANT_USE_MENUS", "playertwocantusemenus"},
    {44, 1, 0, 1, 0, 1, 0, "PLAYER_TWO_CANT_USE_MENUS_AND_IS_TEMP", "playertwocantusemenusandistemp"},
    {45, 1, 0, 1, 0, 1, 0, "CANNOT_PRESS_START_MATCH", "dialog_multiplayer_cannotstartmatch"},
    {46, 1, 0, 1, 0, 1, 0, "NO_LONGER_ENOUGH_PLAYERS_FOR_COOP", "dialog_multiplayer_nolongerenoughplayersforcoop"},
    {47, 0, 0, 1, 0, 1, 0, "NO_GOOD_COOP_BUDDIES_FOUND", "nogoodcoopbuddiesfound"},
    {48, 1, 0, 1, 0, 1, 0, "FAILED_TO_PARTY_UP", "failedtopartyup"},
    {49, 0, 1, 0, 0, 0, 0, "USER_HAS_LEFT_GAME_1", "userhasleftthegame"},
    {50, 0, 1, 0, 0, 0, 0, "USER_HAS_LEFT_GAME_2", "userhasleftthegame2"},
    {51, 0, 1, 0, 0, 0, 0, "USER_HAS_LEFT_GAME_3", "userhasleftthegame3"},
    {52, 0, 1, 0, 0, 0, 0, "USER_HAS_LEFT_GAME_4", "userhasleftthegame4"},
    {53, 0, 1, 1, 1, 0, 0, "USER_HAS_LEFT_PARTY", "userhaslefttheparty"},
    {54, 0, 1, 1, 1, 0, 0, "USER_HAS_LEFT_PARTY_2", "userhaslefttheparty2"},
    {55, 0, 1, 1, 1, 0, 0, "USER_HAS_LEFT_PARTY_3", "userhaslefttheparty3"},
    {56, 0, 1, 1, 1, 0, 0, "USER_HAS_LEFT_PARTY_4", "userhaslefttheparty4"},
    {57, 0, 1, 1, 1, 0, 0, "USER_HAS_JOINED_PARTY", "userhasjoinedtheparty"},
    {58, 0, 1, 1, 1, 0, 0, "USER_HAS_JOINED_PARTY_2", "userhasjoinedtheparty2"},
    {59, 0, 1, 1, 1, 0, 0, "USER_HAS_JOINED_PARTY_3", "userhasjoinedtheparty3"},
    {60, 0, 1, 1, 1, 0, 0, "USER_HAS_JOINED_PARTY_4", "userhasjoinedtheparty4"},
    {61, 1, 0, 1, 1, 1, 1, "RANKED_TEAM_ONLY", "dialog_rankedteamonly"},
    {62, 1, 0, 1, 1, 1, 1, "MATCHMAKING_STARTED", "dialog_matchmakingstarted"},
    {63, 0, 0, 1, 0, 1, 0, "GUEST_NOT_OF_PARTY_OWNER", "guestnotofpartyowner"},
    {64, 0, 0, 1, 0, 1, 0, "INVITE_SENT", "invitesent"},
};

constexpr uint32_t kContestWelcomeFlag = 1445; // Player_SetFlag set 0
constexpr uint32_t kCoopWelcomeFlag = 1446;

// Inlined on the Xbox: the level of the type's first world slot, unless a slot with isUnloading set holds its world.
WorldLevel* SlotLevel(uint32_t type)
{
    GameWorld* world = nullptr;
    for (const WorldSlot& slot : g_worldSlots)
    {
        if (slot.sceneId == type)
        {
            world = slot.world;
            break;
        }
    }
    if (!world)
        return nullptr;
    for (const WorldSlot& slot : g_worldSlots)
    {
        if (slot.world == world && slot.isUnloading)
            return nullptr;
    }
    return world->level;
}
} // namespace

// 0x824C9F08
void MultiplayerPrompts_Update_helper_824C9F08(UIManager* manager)
{
    const UIManager_B4* const menu = manager->menu;
    if (!manager->isMenuOpen || !g_session.hasFirstPlayer || (menu && (menu->hasLeft || menu->isLeaving)))
    {
        manager->partyNotices.clear();
        manager->messages.clear();
        return;
    }
    if (Game_IsLoading() || manager->messages.empty())
        return;
    const bool alone = g_isOnline && manager->isInLobby && OneWorld();
    const bool hosting =
        manager->party->state == kConnected && MultiplayerPrompts_util_824D1D18(UIManager_Get()->matchmaking);
    for (auto it = manager->messages.begin(); it != manager->messages.end();)
    {
        const UIMessageInfo& info = kUIMessages[it->id];
        const bool wait = !alone && info.waitsForLobby;
        bool drop = hosting && !info.keptWhileHosting;
        if (alone)
        {
            if (!info.keptInLobby)
                drop = true;
        }
        else if (!info.keptOutsideLobby)
        {
            drop = !info.waitsForLobby;
        }
        if (g_isOnline && manager->isInLobby && Common_util_824D0BC0() && info.dropsWhileMenuHidden)
            drop = true;
        if (drop)
        {
            it = manager->messages.erase(it);
            continue;
        }
        if (wait)
        {
            ++it;
            continue;
        }
        uint32_t dialog = LivePartyParams_Get(info.dialog);
        if (dialog)
        {
            std::u16string text;
            for (size_t i = 0; i < it->args.size(); ++i)
            {
                text += it->args[i];
                if (i + 1 != it->args.size())
                    text += u"|";
            }
            const bool welcome = info.id == 0 || info.id == 1;
            WorldLevel* level = SlotLevel(1);
            if (!level)
                level = SlotLevel(0);
            if (level)
            {
                const int32_t id = Common_util_823F0890(level->dialogQueue, &dialog, nullptr, g_session.players[0],
                                                        it->suffix.c_str(), 1,
                                                        welcome ? MultiplayerPrompts_Update_callback : nullptr, 1,
                                                        text.empty() ? nullptr : text.c_str(), 0, info.skipIfQueued,
                                                        0, 0);
                if (welcome && id != -1)
                    manager->welcomeDialog = id;
            }
        }
        manager->messages.erase(it);
        return;
    }
}

// 0x824CA508
void MultiplayerPrompts_Update_callback(void* dialog)
{
    UIManager* const manager = UIManager_Get();
    if (static_cast<const Dialog*>(dialog)->id != manager->welcomeDialog)
        return;
    UIManager_B4* const menu = manager->menu;
    menu->welcomeDone = 1;
    if (menu->welcomeKind == 0)
        Player_SetFlag(g_session.players[0], 0, kContestWelcomeFlag, true);
    else if (menu->welcomeKind == 1)
        Player_SetFlag(g_session.players[0], 0, kCoopWelcomeFlag, true);
    manager->welcomeDialog = -1;
}

namespace
{
constexpr int32_t kMatchStartingScene = 94;
constexpr int32_t kMatchStartingType = 5;
constexpr int32_t kTitleSize = 256;
constexpr int32_t kMessageNoLongerInParty = 18;
constexpr int32_t kMessageKicked = 20;
constexpr uint8_t kStartAccepted = 2;
constexpr uint8_t kStartDeclined = 3;
constexpr int32_t kLiveMode = 2; // a party's mode on Live

// off_82D8CF40: the match types' key suffixes, by UIManager_B4_300::matchType.
constexpr const char* kMatchTypeSuffixes[] = {"RankedMatch", "SocialMatch", "PrivateMatch", "PrivateSeries", "Coop"};

// As _wcsupr_s in the C locale.
void UppercaseText(char16_t* text, int32_t capacity)
{
    for (int32_t i = 0; i < capacity && text[i]; ++i)
    {
        if (text[i] >= u'a' && text[i] <= u'z')
            text[i] = static_cast<char16_t>(text[i] - (u'a' - u'A'));
    }
}
} // namespace

// 0x824D2300. The host's name keeps its case; the Xbox reads the host and the current world unchecked.
void MultiplayerPrompts_ShowHostStartingMatchDialog(UIManager_168* ui)
{
    std::string name;
    const NetMachine* const host = Common_util_8268C6B8(ui->manager->party);
    if (!host->players.empty())
        name = Common_util_82693270(*host->players.begin());
    const int32_t type = UIManager_Get()->menu->matchTypeMenu->matchType;
    const std::string key = std::string("mpmenus_StartLobbyTitle") + kMatchTypeSuffixes[type];
    char16_t title[kTitleSize] = {};
    LocTextReader_Get(&g_multiplayerText, key.c_str(), title, kTitleSize, 1);
    char16_t format[kTitleSize] = {};
    char16_t text[kTitleSize] = {};
    int32_t kept = 0;
    if (!name.empty())
    {
        LocTextReader_Get(&g_multiplayerText, "mpmenus_HostStartingMatchTitlePlayerKnown", format, kTitleSize, 0);
        WString_Printf(text, kTitleSize, format, name.c_str(), title);
        kept = static_cast<int32_t>(name.size());
    }
    else
    {
        LocTextReader_Get(&g_multiplayerText, "mpmenus_HostStartingMatchTitlePlayerUnknown", format, kTitleSize, 0);
        WString_Printf(text, kTitleSize, format, title);
    }
    if (static_cast<uint32_t>(g_languageIndex) < 2)
        UppercaseText(text + kept, kTitleSize - kept);
    if (g_pauseScene != kNoScene && g_pauseMenuClosing == 0)
        PauseMenu_Close(WorldHook4_util_8255B7E8(), 1);
    GameWorld* const world = g_currentWorldSlot ? g_currentWorldSlot->world : nullptr;
    Dialog_ClearAll(world->level->dialogQueue);

    MatchStartingParams params;
    params.kind = kMatchStartingType;
    params.title = text;
    char16_t choice[kTitleSize] = {};
    LocTextReader_Get(&g_multiplayerText, "mpmenus_HostStartingMatchConfirmText", choice, kTitleSize, 1);
    params.firstChoice = choice;
    LocTextReader_Get(&g_multiplayerText, "mpmenus_HostStartingMatchRejectText", choice, kTitleSize, 1);
    params.secondChoice = choice;
    params.buttons[0].callback = MultiplayerPrompts_OnHostStartingMatchConfirm;
    params.buttons[1].callback = MultiplayerPrompts_OnHostStartingMatchReject;
    params.buttons[2].callback = MultiplayerPrompts_OnHostStartingMatchReject;
    App_OpenScene(g_app, kMatchStartingScene, &params, kSharedSceneSlot, reinterpret_cast<uintptr_t>(world),
                  1, 1, 0, 0);

    BlueprintSaveState* const save = entityStateSaveBlueprint_GetState();
    for (uint32_t slot = 0; slot < 2; ++slot)
    {
        Profile* const player = Session_GetLocalPlayerInSlot(slot, false);
        if (static_cast<uint32_t>(save->overwriteSceneIds[slot]) != kNoScene)
        {
            const uint32_t scene = static_cast<uint32_t>(save->overwriteSceneIds[slot]);
            App_CloseScene(g_app, &scene, 1);
            save->overwriteSceneIds[slot] = -1;
        }
        if (player && IngameView_GetLoadVehicleScene(g_app->layoutStack, player))
            IngameView_CloseLoadVehicle(player);
    }
    ui->startDialogShown = 1;
}

// 0x824D22A0
bool MultiplayerPrompts_OnHostStartingMatchConfirm(void*, Profile*)
{
    Group824D2768(UIManager_Get()->matchmaking, true);
    return true;
}

// 0x824D22D0
bool MultiplayerPrompts_OnHostStartingMatchReject(void*, Profile*)
{
    Group824D2768(UIManager_Get()->matchmaking, false);
    return true;
}

// 0x824D2768. A declined Live start of a ranked team match first asks to rejoin the party's session.
void Group824D2768(UIManager_168* ui, bool confirm)
{
    if (ui->startDialogShown)
    {
        UIManager* const manager = ui->manager;
        MultiplayerSession* party = manager->party;
        if (party->state != kConnected || IsHost(party))
        {
            if (confirm)
                UI_ShowMessageId(manager, kMessageNoLongerInParty);
        }
        else
        {
            uint8_t answer = kStartAccepted;
            if (!confirm)
            {
                if (party->mode == kLiveMode && static_cast<uint8_t>(PartyFields(party)->matchType.vf14()) == 3)
                    Class8214E268_util(UIManager_Get());
                answer = kStartDeclined;
                party = ui->manager->party;
            }
            NetField_SetByteInRange(party->localMachine->fields->stateOrInfo(), answer);
        }
    }
    ui->startDialogShown = 0;
}

// 0x824C9C70
void Class8214E268_util(UIManager* manager)
{
    const XSessionInfo info = manager->party->session->sessionInfo;
    manager->rejoinTime = SystemClock_GetInstance()->GetMilliseconds();
    MultiplayerSession* const party = manager->party;
    Class8214E268_util_824CAED8(&manager->join, party->mode == kLiveMode, &info, 0, &party->slots,
                                party->session->constantFlags, true);
}

// 0x824CAED8
void Class8214E268_util_824CAED8(UIManager_D0* join, bool live, const XSessionInfo* info, int32_t heldSlotId,
                                 const MatchSlots* slots, uint8_t constantFlags, bool force)
{
    static_assert(sizeof(XSessionInfo) == sizeof(join->session));
    if (!live)
        return;
    UIManager* const manager = join->manager;
    std::array<uint8_t, 8> id;
    std::memcpy(id.data(), &info->sessionId, id.size());
    if (!force && manager->kickedSessions.find(id) != manager->kickedSessions.end())
    {
        UI_ShowMessageId(manager, kMessageKicked);
        return;
    }
    join->isLive = live;
    join->isWanted = 1;
    join->updatesMenus = 1;
    std::memcpy(join->session, info, sizeof(join->session));
    join->slotId = heldSlotId;
    if (&join->slots != slots)
    {
        join->slots.hasSlots = slots->hasSlots;
        join->slots.publicSlotsTaken = slots->publicSlotsTaken;
        join->slots.privateSlotsTaken = slots->privateSlotsTaken;
        join->slots.publicSlots = slots->publicSlots;
        join->slots.privateSlots = slots->privateSlots;
    }
    join->gameFlags = constantFlags;
    join->isForced = force;
}

// 0x824CAD58. Only the host of the connected party asks, of a remote player; the box carries the player's machine key.
void UsesStr_doyouwanttobootplayer(UIManager* manager, int32_t user, const uint64_t* xuid)
{
    MultiplayerSession* const party = manager->party;
    if (party->state != kConnected || !IsHost(party))
        return;
    Profile* const profile = user == kSharedUser ? g_session.players[0] : Profile_FindLocal(user);
    if (!profile)
        return;
    MultiplayerObject* const player = Class82152810_util_826941B0(party, xuid);
    if (!player || NetObj_IsLocal(player))
        return;
    const auto key = static_cast<uint32_t>(player->fields->owner->key);
    const char16_t* const format = MultiPlayerMenu_c_GetMenuText(manager->menu, u"doyouwanttobootplayer", 1);
    if (!format)
        return;
    char16_t text[280] = {};
    WString_Printf(text, 280, format, Common_util_82693270(player).c_str());
    MessageBox_ShowYesNo(profile, FirstWorld(), text, "bootplayer", UsesStr_doyouwanttobootplayer_callback,
                         reinterpret_cast<void*>(static_cast<uintptr_t>(key)), "dontbootplayer", nullptr, nullptr,
                         nullptr, nullptr, 0);
}

// 0x824CAC50. The boot box's yes: the host drops the machine's link and tells the others.
bool UsesStr_doyouwanttobootplayer_callback(void* key, Profile*)
{
    MultiplayerSession* const party = UIManager_Get()->party;
    if (party->state == kConnected && IsHost(party)) // the Xbox checks this twice
    {
        const auto id = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(key));
        NetMachine* const machine = Common_util_8268C3F0(party, id);
        if (machine)
        {
            NetMachine* const link = machine->vf3();
            if (link)
                UsesStr_doyouwanttobootplayer_callback_helper(party, link);
        }
    }
    return true;
}

// 0x824CAFC8. The host locks the party or unlocks it.
void Class82152810_vf24_helper(UIManager* manager)
{
    MultiplayerSession* const party = manager->party;
    if (party->state != kConnected || !IsHost(party))
        return;
    const auto locked = static_cast<uint8_t>(PartyFields(party)->isPartyLocked.vf14());
    NetField_SetBool(&PartyFields(manager->party)->isPartyLocked, locked == 0);
    PartyNetParty_util_824CB2B0(manager);
}

// 0x824CB4B8. Stops at the first player whose read succeeded.
void MultiplayerPrompts_Update_callback_824CB4B8(StatsReadTask* task, int32_t context, bool success)
{
    for (int32_t i = 0; i < kLocalPlayers; ++i)
    {
        Profile* const player = Profile_FindLocal(i);
        if (!player || !player->hasRequestedSkill || static_cast<int32_t>(player->skillRequest) != context)
            continue;
        if (!success)
        {
            player->skillMu[0] = kDefaultMu;
            player->skillSigma[0] = kDefaultSigma;
            player->skillGames[0] = 0;
            continue;
        }
        const XUserData* const skill = MultiplayerPrompts_util_826C4EB0(task, kSkillView, 0, kSkillColumn);
        const bool found = skill && skill->type == kInt64Data;
        double mu = 0.0;
        double sigma = 0.0;
        if (found)
        {
            const XUserData* const muData = MultiplayerPrompts_util_826C4EB0(task, kSkillView, 0, kMuColumn);
            if (muData && muData->type == kDoubleData)
                mu = muData->payload.asDouble;
            const XUserData* const sigmaData = MultiplayerPrompts_util_826C4EB0(task, kSkillView, 0, kSigmaColumn);
            if (sigmaData && sigmaData->type == kDoubleData)
                sigma = sigmaData->payload.asDouble;
        }
        player->skillMu[0] = found ? static_cast<float>(mu) : kDefaultMu;
        player->skillSigma[0] = found ? static_cast<float>(sigma) : kDefaultSigma;
        player->skillGames[0] = found ? static_cast<uint32_t>(skill->payload.asInt64) : 0;
        return;
    }
}
