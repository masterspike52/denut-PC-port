#include "game/start_lobby.h"

#include <algorithm>
#include <cstddef>
#include <iterator>
#include <string>

#include "core/array.h"
#include "core/string_util.h"
#include "core/system_clock.h"
#include "game/engine.h"
#include "game/live_challenges.h"
#include "game/loading_tips.h"
#include "game/live_session.h"
#include "game/localization.h"
#include "game/mp_options.h"
#include "game/mp_prompts.h"
#include "game/mp_results.h"
#include "game/multiplayer.h"
#include "game/named_assets.h"
#include "game/party_slave.h"
#include "game/profiles.h"
#include "game/session.h"
#include "game/speech_bubble.h"
#include "game/ui.h"
#include "game/worlds.h"
#include "libraries/xam.h"
#include "libraries/xui.h"

namespace
{
constexpr size_t kMaxStatusLines = 20;
constexpr int32_t kTextSize = 256;
constexpr int32_t kLoadingSeries = 3; // the match type that loads a series
constexpr int32_t kConnected = 5;
constexpr int32_t kSessionStarted = 2; // LiveSession::startState
constexpr int32_t kModeOnline = 2;
constexpr int32_t kCueOk = 0;
constexpr int32_t kCueFail = 5;
constexpr uint8_t kAnyUser = 255;
constexpr int32_t kNoColour = 8;
constexpr uint32_t kBlack = 0x000000FF;
constexpr size_t kSearchRows = 8;
constexpr uint64_t kDotMs = 300;
constexpr uint64_t kPickingWait = 5000; // milliseconds
constexpr int32_t kLeaveCancelled = 47;
constexpr int32_t kNameSize = 17;
constexpr int32_t kGamesSize = 16;
constexpr uint32_t kPadX = 0x4000;

// The lobby's keys.
constexpr int32_t kCancelKey = 0x5801;
constexpr int32_t kTeamKey = 0x5802;
constexpr int32_t kGamercardKey = 0x5803;
constexpr int32_t kActionKey = 0x5840;

constexpr uint8_t kPrivateSeries = 3; // the party's match type, as kMatchTypeNames names them

// The voice icons; Profile_GetMuteStateForPad's answers.
constexpr int32_t kVoiceQuiet = 1;
constexpr int32_t kVoiceSpeaking = 2;
constexpr int32_t kVoiceMuted = 3;
constexpr int32_t kInMuteSet = 1;
constexpr int32_t kNotMuted = 2;

// The status group's states, in groupState.
constexpr int32_t kGroupComingIn = 0;
constexpr int32_t kGroupShown = 1;
constexpr int32_t kGroupGoingOut = 2;
constexpr int32_t kGroupHidden = 3;

// off_82D8B8CC: the status group's named frames, found into frames.
constexpr const char16_t* kFrames[] = {u"DoNothing",
                                       u"StartLobbyGroupTransInStart",
                                       u"StartLobbyGroupTransInEnd",
                                       u"StartLobbyGroupTransInDone",
                                       u"StartLobbyGroupTransOutStart",
                                       u"StartLobbyGroupTransOutEnd",
                                       u"StartLobbyGroupTransOutDone"};
constexpr int32_t kTransInStart = 1;
constexpr int32_t kTransInEnd = 2;
constexpr int32_t kTransInDone = 3;
constexpr int32_t kTransOutStart = 4;
constexpr int32_t kTransOutEnd = 5;
constexpr int32_t kTransOutDone = 6;

// The match types' key suffixes, by MultiPlayerMenu_MatchTypeMenu_c::matchType.
constexpr const char* kMatchTypeNames[] = {"RankedMatch", "SocialMatch", "PrivateMatch", "PrivateSeries", "Coop"};

uint8_t g_searchingHasEllipsis = 0; // 0x82E29644, set while "photos_searching" ends in its own "..."

// As _wcsupr_s in the C locale, done only for the first two languages.
void UppercaseIfLatin(char16_t* text)
{
    if (static_cast<uint32_t>(g_languageIndex) >= 2)
        return;
    for (int32_t i = 0; i < kTextSize && text[i]; ++i)
    {
        if (text[i] >= u'a' && text[i] <= u'z')
            text[i] = static_cast<char16_t>(text[i] - (u'a' - u'A'));
    }
}

bool IsHost(const MultiplayerSession* party)
{
    return party->localMachine && party->localMachine->isHost;
}

uint64_t NowMs()
{
    return SystemClock_GetInstance()->GetMilliseconds();
}

// The team's lobby icon; the Xbox indexes the three as an array, reading past them for team 3.
const AssetId* TeamIcon(uint32_t team)
{
    switch (team)
    {
    case 0: return &g_lobbyTeamZeroIcon;
    case 1: return &g_lobbyTeamOneIcon;
    case 2: return &g_lobbyAnyTeamIcon;
    default: return nullptr;
    }
}

// Whether a player of UIManager's party has the XUID, while that party is connected.
bool InManagerParty(uint64_t xuid)
{
    MultiplayerSession* const party = UIManager_Get()->party;
    if (party->state != kConnected)
        return false;
    for (const auto& entry : party->netObjects->objectsByClass.at(1))
    {
        if (NetPlayer_GetXuid(entry.second) == xuid)
            return true;
    }
    return false;
}

// The items the list control holds.
int32_t ItemCount(const XuiClassList* list)
{
    const Array* const items = list->listItems;
    return static_cast<int32_t>((items->end - items->begin) / items->elementSize);
}
} // namespace

uint32_t g_lobbyCancelBox = kNoScene; // 0x82D8B8FC

// 0x8256A288
int32_t MultiPlayerMenu_StartLobby_c_CreateInstance(void* object, void** instance)
{
    *instance = nullptr;
    auto* const lobby = new MultiPlayerMenu_StartLobby_c();
    if (!lobby)
        return static_cast<int32_t>(0x8007000Eu);
    lobby->object = object;
    *instance = lobby;
    return 0;
}

// 0x82580DE8
MultiPlayerMenu_StartLobby_c::MultiPlayerMenu_StartLobby_c()
{
    NamedAssets_Find("multiplayer_voiceicon", &voiceIcon);
    NamedAssets_Find("multiplayer_voicespeakingicon", &voiceSpeakingIcon);
    NamedAssets_Find("multiplayer_muteicon", &muteIcon);
    NamedAssets_Find("challengestatusicon_completed", &completedIcon);
}

// 0x82580F10 is the deleting form: the lines, the rows, the base's destructor and Mem_Free.
MultiPlayerMenu_StartLobby_c::~MultiPlayerMenu_StartLobby_c() = default;

// The vtable holds XuiClassList_HandleMessageAndCount itself here.
int32_t MultiPlayerMenu_StartLobby_c::HandleMessage(XuiMessage* message)
{
    return XuiClassList_HandleMessageAndCount(this, message);
}

// 0x825810C8. A level whose game is in state 2 to 10 makes it a challenge's lobby.
void MultiPlayerMenu_StartLobby_c::OnInit()
{
    teamChoiceMode = 0;
    isInGame = 0;
    GameWorld* const world = g_currentWorldSlot ? g_currentWorldSlot->world : nullptr;
    if (!world)
        return;
    const WorldLevel* const level = world->level;
    if (level->gameId && level->gameState >= 2 && level->gameState <= 10)
        isInGame = 1;
}

// 0x82581130. A player's row takes its XUID and colour; a colourless one shows its team while ranked teams are picked.
int32_t MultiPlayerMenu_StartLobby_c::FillItem(int32_t index, GameListItem* item)
{
    StartLobbyEntry& entry = rows.at(static_cast<size_t>(index));
    ListItem_SetText(item, 0, entry.name.c_str());
    void* control = nullptr;
    if (MultiplayerObject* const player = PartyNetObjects_Find(g_slaveParty->netObjects, &entry.playerKey))
    {
        entry.xuid = NetPlayer_GetXuid(player);
        StartLobby_UpdateVoiceIcon(this, index);
        entry.hasColour = player->colour != kNoColour;
        control = XuiList_GetItemControl(object, index);
        if (player->colour == kNoColour)
        {
            ListItem_SetBackgroundColour(&control, kBlack, 1.0f);
            const AssetId* const icon = Multiplayer_IsTeamGame() && MultiplayerPrompts_IsPickingTeams(UIManager_Get()->matchmaking)
                                            ? TeamIcon(SlavePlayerObject_GetTeam(player))
                                            : nullptr;
            if (icon && *icon)
                ListItem_SetImageAsset(item, 0, icon);
            else
                ListItem_ClearImage(XuiList_GetItemControl(object, index), item, 0);
        }
        else
        {
            uint32_t colour = 0;
            ListItem_SetBackgroundColour(&control, *NetPlayer_GetColour(&colour, player), 1.0f);
        }
    }
    else
    {
        StartLobby_UpdateVoiceIcon(this, index);
        ListItem_ClearImage(XuiList_GetItemControl(object, index), item, 0);
        control = XuiList_GetItemControl(object, index);
        ListItem_SetBackgroundColour(&control, kBlack, 1.0f);
    }
    void* visual = nullptr;
    XuiControlGetVisual(control, &visual);
    void* skillIcon = nullptr;
    XuiElementGetChildById(visual, u"trueSkillIcon", &skillIcon);
    char16_t games[kGamesSize] = {};
    if (entry.showsSkill)
        WString_Printf(games, kGamesSize, u"%d", entry.skillGames);
    ListItem_SetText(item, 1, games);
    XuiElementSetShow(skillIcon, 0);
    if (entry.hasCompleted)
        ListItem_SetImageAsset(item, 1, &completedIcon);
    return 1;
}

// 0x82A550F8, shared
int32_t MultiPlayerMenu_StartLobby_c::GetItemCount()
{
    return rowCount;
}

// 0x82581510. The local players come first, then the others; an unknown one is known once its session started or it
// is in UIManager's party. A connected social or ranked match fills up to 8 rows with searching ones.
bool MultiPlayerMenu_StartLobby_c::RefreshRows()
{
    MultiplayerSession* const party = g_slaveParty;
    std::vector<StartLobbyEntry> entries;
    entries.reserve(MultiplayerObjectMaps_Get(party->netObjects->objectsByClass, 1).size());
    int32_t counter = 1;
    MultiplayerObjectCursor cursor;
    for (LocalNetPlayers_Begin(&cursor); !LocalNetPlayers_IsAtEnd(&cursor); ++cursor.current)
        StartLobby_AddPlayerEntry(this, &entries, cursor.current->second, true, &counter);

    const int32_t lobbyState = g_lobby ? LobbyNetObject_GetLoadState(g_lobby) : 0;
    const bool started = lobbyState >= 3 && party->session && party->session->startState == kSessionStarted;
    for (NetPlayers_Begin(&cursor); !NetPlayers_IsAtEnd(&cursor); ++cursor.current)
    {
        MultiplayerObject* const player = cursor.current->second;
        if (NetObj_IsLocal(player))
            continue;
        const bool known = started || InManagerParty(NetPlayer_GetXuid(player));
        StartLobby_AddPlayerEntry(this, &entries, player, known, &counter);
    }

    const MultiplayerSession* const other = g_partyParty;
    if (other->state == kConnected && (g_lobby ? LobbyNetObject_GetLoadState(g_lobby) : 0) == 0 &&
        static_cast<uint8_t>(PartyFields(other)->matchType.GetLocalValue()) <= 1)
    {
        while (entries.size() < kSearchRows)
            StartLobby_AddSearchingEntry(&entries);
    }

    const bool same = entries.size() == rows.size() &&
                      StartLobbyEntryRange_Equal(entries.data(), entries.data() + entries.size(), rows.data());
    if (same && !needsRefill)
    {
        for (int32_t i = 0; i < rowCount; ++i)
        {
            StartLobbyEntry& row = rows.at(static_cast<size_t>(i));
            const StartLobbyEntry& fresh = entries.at(static_cast<size_t>(i));
            if (row.voiceIcon != fresh.voiceIcon)
            {
                row.voiceIcon = fresh.voiceIcon;
                StartLobby_UpdateVoiceIcon(this, i);
            }
            if (row.name != fresh.name)
            {
                row.name = fresh.name;
                ListItem_SetText(Item(i), 0, row.name.c_str());
            }
        }
        return false;
    }

    const int32_t current = XuiList_GetCurrentItem(object);
    if (rowCount)
    {
        const int32_t items = ItemCount(this);
        if (items > 0)
            XuiList_DeleteItems(object, 0, items);
    }
    rows.swap(entries);
    rowCount = static_cast<int32_t>(rows.size());
    if (rowCount)
        XuiClassList_InsertItemsAtTop(this, rowCount);
    XuiList_SetCurrentItemInView(object, std::min(std::max(current, 0), rowCount - 1));
    needsRefill = 0;
    return true;
}

// 0x82581B30. Y shows the row's gamercard; while loading A mutes or unmutes it, else the host may start, count down,
// change team and back out.
void MultiPlayerMenu_StartLobby_c::FillButtonBarLabels(ButtonBarLabels* labels)
{
    MultiplayerSession* const party = g_partyParty;
    if (!g_session.hasFirstPlayer)
        return;
    Profile* const me = g_session.players[0];
    if (!g_isSignOutPending && !me->profileViewingPrivilege)
    {
        const int32_t current = XuiList_GetCurrentItem(object);
        if (current >= 0 && rows.at(static_cast<size_t>(current)).hasGamercard)
            labels->y = "mpfrontend_gamercard";
    }
    if (isLoading)
    {
        const int32_t current = XuiList_GetCurrentItem(object);
        if (current < 0)
            return;
        const StartLobbyEntry& entry = rows.at(static_cast<size_t>(current));
        MultiplayerObject* const player = PartyNetObjects_Find(g_slaveParty->netObjects, &entry.playerKey);
        if (!player || NetObj_IsLocal(player))
            return;
        const int32_t status = Profile_GetMuteStateForPad(me->padIndex, &entry.xuid);
        if (status == kInMuteSet)
            labels->a = "mpfrontend_unmute";
        else if (status == kNotMuted)
            labels->a = "mpfrontend_mute";
        return;
    }
    if (party->state != kConnected)
        return;
    const auto type = static_cast<uint8_t>(PartyFields(party)->matchType.GetLocalValue());
    if (Multiplayer_IsTeamGame() && (type == 2 || type == 3))
    {
        if (MultiplayerPrompts_IsPickingTeams(UIManager_Get()->matchmaking))
        {
            if (StartLobby_CanStart(this))
            {
                labels->a = "mpfrontend_start";
            }
            else if (IsHost(party))
            {
                char16_t format[kTextSize] = {};
                GameText_GetButtonMenu("mpresults_continuein", format, kTextSize, 0);
                const uint64_t elapsed = NowMs() - UIManager_Get()->matchmaking->stateTime;
                const uint64_t left = elapsed <= kPickingWait ? kPickingWait - elapsed : 0;
                char16_t text[kTextSize] = {};
                WString_Printf(text, kTextSize, format, static_cast<uint32_t>((left + 1000) / 1000));
                UppercaseIfLatin(text);
                labels->aText = text;
            }
        }
        labels->x = "mpfrontend_changeteam";
    }
    if (IsHost(party))
        labels->b = "mpfrontend_backout";
}

// 0x825831A0
bool StartLobby_CanStart(MultiPlayerMenu_StartLobby_c* lobby)
{
    if (!lobby->areMachinesReady || lobby->groupState != kGroupShown)
        return false;
    if (MultiplayerObjectMaps_Get(g_slaveParty->netObjects->localObjectsByClass, 1).empty())
        return false;
    if (!g_matchSettings || !g_matchSettings->IsReady())
        return false;
    return !MultiplayerPrompts_IsPickingTeams(UIManager_Get()->matchmaking) || MultiplayerPrompts_CanEndTeamPicking(UIManager_Get()->matchmaking);
}

// 0x82581418
void StartLobby_UpdateVoiceIcon(MultiPlayerMenu_StartLobby_c* lobby, int32_t index)
{
    const StartLobbyEntry& entry = lobby->rows.at(static_cast<size_t>(index));
    void* visual = nullptr;
    XuiControlGetVisual(XuiList_GetItemControl(lobby->object, index), &visual);
    void* speaking = nullptr;
    XuiElementGetChildById(visual, u"voiceIconSpeaking", &speaking);
    void* quiet = nullptr;
    XuiElementGetChildById(visual, u"voiceIconNotSpeaking", &quiet);
    void* muted = nullptr;
    XuiElementGetChildById(visual, u"voiceIconMuted", &muted);
    XuiElementSetShow(speaking, 0);
    XuiElementSetShow(quiet, 0);
    XuiElementSetShow(muted, 0);
    if (!entry.isKnown)
        return;
    switch (entry.voiceIcon)
    {
    case kVoiceQuiet: XuiElementSetShow(quiet, 1); break;
    case kVoiceSpeaking: XuiElementSetShow(speaking, 1); break;
    case kVoiceMuted: XuiElementSetShow(muted, 1); break;
    default: break;
    }
}

// 0x82582098. A known player's gamertag; an unknown one's games only show on the Xbox while the session holds
// isRankedMatch.
void StartLobby_AddPlayerEntry(MultiPlayerMenu_StartLobby_c* lobby, std::vector<StartLobbyEntry>* entries,
                               MultiplayerObject* player, bool known, int32_t* counter)
{
    StartLobbyEntry entry;
    SlavePlayerFieldBlock* const fields = SlavePlayerFields(player);
    char16_t name[kNameSize] = {};
    String_AsciiToWide(name, NetPlayer_GetName(player).c_str(), kNameSize);
    if (known)
    {
        entry.name = name;
        entry.hasGamercard = static_cast<uint8_t>(fields->hasGamercard()->GetLocalValue());
        entry.showsSkill = 1;
        entry.isKnown = 1;
    }
    else
    {
        char16_t pattern[kTextSize] = {};
        LocTextReader_Get(&g_multiplayerText, "mpmenus_StartLobbyUnknownOpponent", pattern, kTextSize, 0);
        char16_t text[kTextSize] = {};
        WString_Printf(text, kTextSize, pattern, *counter);
        entry.name = text;
        ++*counter;
    }
    entry.playerKey = player->key;
    bool has = false;
    uint32_t games = 0;
    float mu = 0.0f;
    float sigma = 0.0f;
    TrueSkillField_Read(&fields->trueSkill, &has, &games, &mu, &sigma);
    entry.skillGames = has ? static_cast<int32_t>(games) : 0;
    entry.showsSkill = entry.showsSkill && g_slaveParty->state == kConnected && g_slaveParty->session->isRankedMatch;
    entry.team = MultiplayerPrompts_IsPickingTeams(UIManager_Get()->matchmaking)
                      ? static_cast<int32_t>(SlavePlayerObject_GetTeam(player))
                      : 3;
    entry.hasColour = player->colour != kNoColour;
    entry.hasCompleted = static_cast<uint8_t>(lobby->isInGame && fields->loadState.GetLocalValue() != 0);
    if (!NetObj_IsLocal(player) && NetPlayer_IsMuted(player, nullptr))
        entry.voiceIcon = kVoiceMuted;
    else if (fields->hasHeadset()->GetLocalValue())
        entry.voiceIcon = NetPlayer_IsHeardTalking(player) ? kVoiceSpeaking : kVoiceQuiet;
    else
        entry.voiceIcon = 0;
    entry.isPlayer = 1;
    entries->push_back(entry);
}

// 0x82581E38. The text is looked up once; without one it's "...".
void StartLobby_AddSearchingEntry(std::vector<StartLobbyEntry>* entries)
{
    static std::u16string searching; // dword_82E2DF70
    StartLobbyEntry entry;
    if (searching.empty())
    {
        char16_t text[kTextSize] = {};
        GameText_GetFrontEnd("photos_searching", text, kTextSize, 0);
        searching = text;
        const size_t length = searching.size();
        if (!length)
            searching = u"...";
        else
            g_searchingHasEllipsis = length > 3 && WString_IsEllipsis(searching.substr(length - 3));
    }
    if (g_searchingHasEllipsis)
    {
        const size_t hidden = 3 - static_cast<size_t>((NowMs() / kDotMs) & 3);
        entry.name = searching.substr(0, searching.size() - hidden);
    }
    else
    {
        entry.name = searching;
    }
    entries->push_back(entry);
}

// 0x82584330
bool WString_IsEllipsis(const std::u16string& text)
{
    return text == u"...";
}

// 0x825844E0
bool StartLobbyEntryRange_Equal(const StartLobbyEntry* first, const StartLobbyEntry* last,
                                const StartLobbyEntry* other)
{
    for (; first != last; ++first, ++other)
    {
        if (!NetObjID_Equals(&first->playerKey, &other->playerKey))
            return false;
        if (first->isPlayer && first->name != other->name)
            return false;
        if (first->team != other->team || first->hasColour != other->hasColour || first->isKnown != other->isKnown ||
            first->showsSkill != other->showsSkill || first->skillGames != other->skillGames || first->hasCompleted != other->hasCompleted)
            return false;
    }
    return true;
}

// 0x82582870. The status group's frames are looked up once it's set up, outside loading.
void StartLobby_Update(MultiPlayerMenu_StartLobby_c* lobby, float frameTime)
{
    XuiElementSetShow(lobby->statusGroup, lobby->groupState == kGroupShown);
    if (lobby->statusBubble)
        SpeechBubble_Update(lobby->statusBubble, frameTime);
    if (!lobby->hasFrames && lobby->isGroupSetUp && !lobby->isLoading)
    {
        lobby->hasFrames = 1;
        for (size_t i = 0; i < std::size(kFrames); ++i)
        {
            const int32_t result = XuiElementFindNamedFrame(lobby->groupParent, kFrames[i], &lobby->frames[i]);
            if (result < 0 || (result == 0 && lobby->frames[i] == -1))
            {
                lobby->hasFrames = 0;
                break;
            }
        }
    }
    if (lobby->hasFrames)
    {
        XuiTimeline* timeline = nullptr;
        if (XuiElementGetTimeline(lobby->groupParent, &timeline) >= 0 && timeline->reachedFrame >= 0)
            StartLobby_UpdateGroupTransition(lobby, timeline->namedFrames[timeline->reachedFrame].name);
    }
    if (lobby->wasStatusPushed)
    {
        StartLobby_BuildStatusText(lobby);
        lobby->wasStatusPushed = 0;
    }
    if (!g_session.hasFirstPlayer || lobby->groupState != kGroupShown)
        return;
    for (uint32_t slot = 0; slot < 2; ++slot)
    {
        Profile* const player = Session_GetLocalPlayerInSlot(slot, false);
        if (!player || player == g_session.players[0])
            continue;
        const PadState& pad = g_controllerPads[player->padIndex]->padState;
        if ((pad.samples[pad.latestIndex].pressed & kPadX) && lobby->wantsGroup)
            StartLobby_HandleKey(lobby, kTeamKey, static_cast<uint8_t>(player->padIndex));
    }
}

// 0x825830A0. While wanted, a hidden group comes in; once not, a shown one goes out.
void StartLobby_UpdateGroupTransition(MultiPlayerMenu_StartLobby_c* lobby, const char16_t* frame)
{
    switch (lobby->groupState)
    {
    case kGroupComingIn:
        if (WString_Compare(kFrames[kTransInDone], frame) == 0)
            lobby->groupState = kGroupShown;
        break;
    case kGroupShown:
        if (lobby->wantsGroup)
            break;
        if (lobby->hasFrames)
            XuiElementPlayTimeline(lobby->groupParent, lobby->frames[kTransOutStart], lobby->frames[kTransOutStart],
                                   lobby->frames[kTransOutEnd], 0, 0);
        lobby->groupState = kGroupGoingOut;
        break;
    case kGroupGoingOut:
        if (WString_Compare(kFrames[kTransOutDone], frame) == 0)
            lobby->groupState = kGroupHidden;
        break;
    case kGroupHidden:
        if (!lobby->wantsGroup)
            break;
        if (lobby->hasFrames)
            XuiElementPlayTimeline(lobby->groupParent, lobby->frames[kTransInStart], lobby->frames[kTransInStart],
                                   lobby->frames[kTransInEnd], 0, 0);
        lobby->groupState = kGroupComingIn;
        break;
    default:
        break;
    }
}

// 0x82583418
void StartLobby_BuildStatusText(MultiPlayerMenu_StartLobby_c* lobby)
{
    std::u16string text;
    for (size_t i = 0; i < lobby->statusLines.size(); ++i)
    {
        if (i)
            text += u'\n';
        text += lobby->statusLines[i];
    }
    WString_CopyS(lobby->statusText, std::size(lobby->statusText), text.c_str());
}

// 0x82583298
void StartLobby_PushStatusLine(MultiPlayerMenu_StartLobby_c* lobby, const std::u16string& line)
{
    lobby->statusLines.push_back(line);
    if (lobby->statusLines.size() > kMaxStatusLines)
        lobby->statusLines.pop_front();
    lobby->wasStatusPushed = 1;
}

// 0x825833B0
void StartLobby_PushStatusLineUnique(MultiPlayerMenu_StartLobby_c* lobby, const std::u16string& line)
{
    if (lobby->statusLines.empty() || lobby->statusLines.back() != line)
        StartLobby_PushStatusLine(lobby, line);
}

// 0x825826A8. Modes 2 to 5 come from the live challenges' texts; the counted ones are formats.
void StartLobby_SetStatusMode(MultiPlayerMenu_StartLobby_c* lobby, int32_t mode, uint32_t count)
{
    lobby->teamChoiceMode = mode;
    char16_t text[kTextSize] = {};
    const char* format = nullptr;
    switch (mode)
    {
    case 1:
        LocTextReader_Get(&g_multiplayerText, "mpmenus_StartLobbyChoosingTeams", text, kTextSize, 1);
        break;
    case 2:
        LocTextReader_Get(&g_liveChallengeText, "frontend__mpmenus_StartLobbyMode_Searching", text, kTextSize, 1);
        break;
    case 3:
        if (count == 1)
            LocTextReader_Get(&g_liveChallengeText, "frontend__mpmenus_StartLobbyMode_WaitingForOne", text, kTextSize, 1);
        else
            format = "frontend__mpmenus_StartLobbyMode_WaitingForMore";
        break;
    case 4:
        LocTextReader_Get(&g_liveChallengeText, "frontend__mpmenus_StartLobbyMode_WaitingForFinalise", text, kTextSize, 1);
        break;
    case 5:
        if (count == 1)
            LocTextReader_Get(&g_liveChallengeText, "frontend__mpmenus_StartLobbyMode_WaitingForCountdownAlmostDone", text,
                              kTextSize, 1);
        else
            format = "frontend__mpmenus_StartLobbyMode_WaitingForCountdown";
        break;
    case 6:
        LocTextReader_Get(&g_multiplayerText, "mpmenus_StartLobbyWaitingForHost", text, kTextSize, 1);
        break;
    case 7:
        LocTextReader_Get(&g_multiplayerText, "mpmenus_StartLobbyWaitingForPartyMembers", text, kTextSize, 1);
        break;
    case 8:
        LocTextReader_Get(&g_multiplayerText, "mpmenus_StartLobbyGameLoading", text, kTextSize, 1);
        break;
    default:
        break;
    }
    if (format)
    {
        char16_t pattern[kTextSize] = {};
        LocTextReader_Get(&g_liveChallengeText, format, pattern, kTextSize, 0);
        WString_Printf(text, kTextSize, pattern, count);
        UppercaseIfLatin(text);
    }
    if (lobby->statusBubble)
        SpeechBubble_SetText(lobby->statusBubble, text, 0, 0);
}

// 0x82582410. A series being loaded shows its game number in the title.
void StartLobby_SetGroupWanted(MultiPlayerMenu_StartLobby_c* lobby, int32_t waiting)
{
    if (!waiting)
    {
        StartLobby_SetStatusMode(lobby, 0, 0);
        lobby->wantsGroup = waiting;
        return;
    }
    const int32_t type = UIManager_Get()->menu->matchTypeMenu->matchType;
    char16_t text[kTextSize] = {};
    if (lobby->isInGame)
    {
        LocTextReader_Get(&g_multiplayerText, "mpmenus_ChallengeWaitingForPlayers", text, kTextSize, 1);
    }
    else
    {
        std::string key = lobby->isLoading ? "mpmenus_LoadingTitle" : "mpmenus_StartLobbyTitle";
        key += kMatchTypeNames[type];
        LocTextReader_Get(&g_multiplayerText, key.c_str(), text, kTextSize, 0);
        if (lobby->isLoading && type == kLoadingSeries)
        {
            const int32_t games = Multiplayer_GetInfo()->seriesGames;
            const MultiplayerResultsState* const results = MultiplayerResults_Get();
            const int32_t finished = results->isSeries ? results->seriesResults->finishedRounds : 0;
            char16_t formatted[kTextSize] = {};
            WString_Printf(formatted, kTextSize, text, finished + 1, games);
            std::char_traits<char16_t>::copy(text, formatted, kTextSize);
        }
        UppercaseIfLatin(text);
    }
    XuiTextElement_SetText(lobby->titleText, text);
    lobby->needsRefill = 1;
    lobby->RefreshRows();
    XuiElement_FocusForUser(lobby->object, lobby->focusScene->userIndex);
    lobby->wantsGroup = waiting;
}

// 0x82580F90. The scene is the first parent that isn't an XuiGroup.
void StartLobby_SetUpGroup(MultiPlayerMenu_StartLobby_c* lobby, void* group)
{
    lobby->groupParent = group;
    XuiElementGetChildById(group, u"title", &lobby->titleText);
    XuiElementGetChildById(lobby->groupParent, u"statusTextGroup", &lobby->statusGroup);
    void* object = nullptr;
    XuiElementGetChildById(lobby->statusGroup, u"statusText", &object);
    lobby->statusBubble = SpeechBubble_FromObject(object);
    const SpeechBubbleText text{0, 0, u"", 3};
    const SpeechBubbleTyping typing{1.0f, 2.0f, 2.0f, 0};
    SpeechBubble_SetTyping(lobby->statusBubble, &text, &typing);
    XuiElementSetShow(lobby->statusGroup, 0);
    SpeechBubble_SetText(lobby->statusBubble, u"", 0, 0);

    void* parent = nullptr;
    XuiElementGetParent(lobby->groupParent, &parent);
    while (XuiGetObjectClass(parent) == XuiFindClass(u"XuiGroup"))
        XuiElementGetParent(parent, &parent);
    lobby->focusScene = UIScene_FromObject(parent);
    lobby->isGroupSetUp = 1;
}

// 0x82583018
int32_t StartLobby_EnsureListFocus(MultiPlayerMenu_StartLobby_c* lobby)
{
    const int32_t index = XuiList_GetCurrentItem(lobby->object);
    if (index >= 0 && XuiElementHasFocus(XuiList_GetItemControl(lobby->object, index)))
        return 1;
    void* target = lobby->object;
    if (XuiList_GetItemCount(lobby->object) > 0)
    {
        XuiList_SetCurrentItemInView(lobby->object, 0);
        target = XuiList_GetItemControl(lobby->object, 0);
    }
    XuiElement_FocusForUser(target, lobby->focusScene->userIndex);
    return 1;
}

// 0x82582A48. The host stops matchmaking and resets the challenge choice; a member leaves, or in a private series
// only asks to; with neither party up both leave.
bool StartLobby_OnCancelConfirmed(void*, Profile*)
{
    MultiplayerSession* const party = g_partyParty;
    const bool host = party->state == kConnected && MultiplayerSession_HasHost(party) && IsHost(party);
    const bool active = party->state == kConnected && MultiplayerSession_HasHost(party);
    if (host)
    {
        MatchmakingState* const ui = UIManager_Get()->matchmaking;
        if (MultiplayerPrompts_IsHostingMM(ui))
            MultiplayerPrompts_ResetMM(ui, true);
        if (MultiPlayerMenu_c* const menu = UIManager_Get()->menu)
        {
            MultiPlayerMenu_SpecificChallengeMenu_c* const challenges = menu->challengeMenu;
            SpecificChallengeMenu_FillRandomEntries(challenges);
            if (challenges->chosenChallenge.isRandom)
                challenges->chosenChallenge = challenges->shownChallenges->at(0);
        }
    }
    else if (active)
    {
        MultiplayerSession_RequestLeave(g_slaveParty, kLeaveCancelled);
        if (static_cast<uint8_t>(PartyFields(party)->matchType.GetLocalValue()) != kPrivateSeries)
            NetField_SetByteInRange(UIManager_Get()->matchmaking->manager->party->localMachine->fields->stateOrInfo(), 3);
        else if (party->mode == kModeOnline)
            UIManager_RejoinParty(UIManager_Get());
        else
            MultiplayerSession_RequestLeave(g_partyParty, kLeaveCancelled);
    }
    else
    {
        MultiplayerSession_RequestLeave(g_slaveParty, kLeaveCancelled);
        MultiplayerSession_RequestLeave(g_partyParty, kLeaveCancelled);
    }
    g_lobbyCancelBox = kNoScene;
    return true;
}

// 0x82582C10
bool StartLobby_OnCancelBoxClosed(void*, Profile*)
{
    g_lobbyCancelBox = kNoScene;
    return true;
}

// 0x82582C28. Only the cancel and team keys are refused while loading; the gamercard key finds no profile for user
// 255 on the Xbox, unlike the others.
bool StartLobby_HandleKey(MultiPlayerMenu_StartLobby_c* lobby, int32_t key, uint8_t user)
{
    if (!g_session.hasFirstPlayer)
        return false;
    Profile* const me = g_session.players[0];
    switch (key)
    {
    case kCancelKey:
    {
        if (lobby->isLoading)
            return false;
        MultiplayerSession* const party = g_partyParty;
        if (party->state == kConnected)
        {
            Audio_PlayCueFromTable(g_frontendSounds, kCueFail);
            char16_t text[kTextSize] = {};
            LocTextReader_Get(&g_multiplayerText,
                              IsHost(party) ? "mpmenus_wouldyouliketocancelthisgame"
                                            : "mpmenus_wouldyouliketocancelthisgameclient",
                              text, kTextSize, 1);
            void* const world = reinterpret_cast<void*>(lobby->focusScene->ownerWorld);
            Profile* const owner = user == kAnyUser ? me : Profile_FindLocal(user);
            g_lobbyCancelBox = static_cast<uint32_t>(MessageBox_ShowYesNo(
                owner, world, text, "yescancelgame", StartLobby_OnCancelConfirmed, nullptr,
                "nodontcancelgame", StartLobby_OnCancelBoxClosed, nullptr,
                StartLobby_OnCancelBoxClosed, nullptr, 0));
        }
        return true;
    }
    case kTeamKey:
    {
        if (lobby->isLoading)
            return false;
        Audio_PlayCueFromTable(g_frontendSounds, kCueOk);
        if (!MultiplayerPrompts_IsPickingTeams(UIManager_Get()->matchmaking))
            return true;
        Profile* const profile = user == kAnyUser ? me : Profile_FindLocal(user);
        if (!profile)
            return true;
        if (MultiplayerObject* const player = NetPlayer_FindByProfile(profile))
        {
            const uint32_t team = SlavePlayerObject_GetTeam(player);
            NetField_SetByteInRange(&SlavePlayerFields(player)->wantedTeam, static_cast<uint8_t>(team == 2 ? 0 : team + 1));
        }
        return true;
    }
    case kGamercardKey:
    {
        const int32_t current = XuiList_GetCurrentItem(lobby->object);
        if (current < 0)
            return false;
        const StartLobbyEntry& entry = lobby->rows.at(static_cast<size_t>(current));
        const Profile* const profile = entry.hasGamercard ? Profile_FindLocal(user) : nullptr;
        if (profile && !g_isSignOutPending && !profile->profileViewingPrivilege)
        {
            Audio_PlayCueFromTable(g_frontendSounds, kCueOk);
            XamShowGamerCardUIForXUID(user, entry.xuid);
        }
        else
        {
            Audio_PlayCueFromTable(g_frontendSounds, kCueFail);
        }
        return true;
    }
    case kActionKey:
    {
        if (!lobby->isLoading)
        {
            MultiplayerPrompts_EndTeamPicking(UIManager_Get()->matchmaking);
            return true;
        }
        const int32_t current = XuiList_GetCurrentItem(lobby->object);
        if (current < 0)
            return true;
        MultiplayerObject* const player =
            MultiplayerSession_FindPlayerByXuid(g_slaveParty, &lobby->rows.at(static_cast<size_t>(current)).xuid);
        if (!player)
            return true;
        Audio_PlayCueFromTable(g_frontendSounds, kCueOk);
        if (NetObj_IsLocal(player))
            return true;
        uint64_t xuid = NetPlayer_GetXuid(player);
        const int32_t status = Profile_GetMuteStateForPad(me->padIndex, &xuid);
        if (status != kInMuteSet && status != kNotMuted)
            return true;
        xuid = NetPlayer_GetXuid(player);
        Profile* const profile = Profile_FindLocal(me->padIndex);
        if (profile && Profile_SetMuted(profile, &xuid, status == kNotMuted))
            g_haveVoiceRightsChanged = 1;
        return true;
    }
    default:
        return false;
    }
}
