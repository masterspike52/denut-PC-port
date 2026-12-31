#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <list>
#include <map>
#include <new>
#include <vector>

#include "core/memory.h"
#include "core/system_clock.h"
#include "game/game_mode.h"
#include "game/level_elements.h"
#include "game/live_session.h"
#include "game/mp_prompts.h"
#include "game/multiplayer.h"
#include "game/net_game_fields.h"
#include "game/profiles.h"
#include "game/session.h"
#include "game/ui.h"
#include "game/worlds.h"

namespace
{
constexpr int32_t kStateCount = 6;            // the lobby's states, 0 to 5
constexpr int32_t kLocalMode = 3;             // the party's mode for a local game
constexpr int32_t kLiveSession = 1;           // a session's mode on Live
constexpr int32_t kNoPlayerReason = 25;       // the leave reasons: no first player in the session
constexpr int32_t kPlayersChangedReason = 26; // the session's playersChanged set while Multiplayer_IsCoopGame holds
constexpr int32_t kLobbyReason = 27;          // the lobby reached state 2 with g_tookOverLobby set
constexpr float kJoinSlotSeconds = 7.5f;

constexpr uint32_t kPlayerFields = 8; // the lobby's player fields
constexpr int32_t kLobbyLeaveReason = 24;

// Inlined in both constructors: the lobby watches its player fields.
void WatchPlayerFields(LobbyNetObject* lobby)
{
    MultiplayerObject* const watcher = lobby;
    for (LobbyUserIdField& field : LobbyFields(lobby)->userIds)
        field.watcher = watcher;
}

NetField* LobbyPlayerField(uint32_t index)
{
    return &LobbyFields(g_lobby)->userIds[index];
}

bool IsAI(const MultiplayerObject* player)
{
    return static_cast<uint8_t>(PlayerFields(player)->isAi()->GetLocalValue()) != 0;
}

// MSVC's random_shuffle: each draw takes 15 bits of rand at a time until it covers the range.
template <class It>
void Shuffle(It first, It last)
{
    if (first == last)
        return;
    uint32_t count = 2;
    for (It next = first; ++next != last; ++count)
    {
        uint32_t range = 0x7FFF;
        uint32_t draw = static_cast<uint32_t>(std::rand()) & 0x7FFF;
        while (range < count && range != 0xFFFFFFFFu)
        {
            draw = draw << 15 | (static_cast<uint32_t>(std::rand()) & 0x7FFF);
            range = range << 15 | 0x7FFF;
        }
        std::iter_swap(next, first + static_cast<std::ptrdiff_t>(draw % count));
    }
}
} // namespace

LobbyNetObject::LobbyNetObject(MultiplayerSession* party, uint16_t classId) : MultiplayerObject(party, classId)
{
    hasDealtPlayers = 0;
    lastState = 0;
    WatchPlayerFields(this);
}

LobbyNetObject::LobbyNetObject(const RemoteObjectParams* params) : MultiplayerObject(params)
{
    hasDealtPlayers = 0;
    lastState = 0;
    WatchPlayerFields(this);
}

// 0x82356FF8 without the free
LobbyNetObject::~LobbyNetObject()
{
    g_lobby = nullptr;
    g_isLeavePending = 1;
    g_leaveReason = kLobbyLeaveReason;
}

// 0x82356FF8
void LobbyNetObject::Destroy(int32_t flags)
{
    this->~LobbyNetObject();
    if (flags & 1)
        Mem_Free(this);
}

// 0x824B11A0
Object* LobbyNetObject::GetConstFields()
{
    return reinterpret_cast<Object*>(fields);
}

// 0x824B11A0
uint8_t* LobbyNetObject::GetFields()
{
    return reinterpret_cast<uint8_t*>(fields);
}

// 0x826B9BD0
bool LobbyNetObject::TryFinishSetup()
{
    return true;
}

// 0x8267EE90
std::string LobbyNetObject::FormatDebugString(bool html)
{
    return NetObj_FormatDebugString(this, html);
}

// 0x826B9BD0
bool LobbyNetObject::CanPassToHost()
{
    return true;
}

// 0x82356FE8
float LobbyNetObject::GetDestroyDelay()
{
    return 5.0f;
}

// 0x826B9BD0
bool LobbyNetObject::CanRequestOwnership()
{
    return true;
}

// 0x82357AB8
NetObjOwnershipPermission LobbyNetObject::GetOwnershipPermission()
{
    return {0, 1};
}

// 0x82357070
void LobbyNetObject::OnOwnerChanged(NetMachine*)
{
    if (NetObj_IsLocal(this))
        NetField_SetUIntInRange(&LobbyFields(this)->targetLoadState, static_cast<uint32_t>(lastState));
    g_tookOverLobby = fields->owner->IsLocalMachine();
}

// 0x824E3AD0
void LobbyNetObject::FillPriorityOrigin(NetPriorityOrigin*) {}

// 0x82357AA8
NetObjHandoverPriority LobbyNetObject::GetHandoverPriority()
{
    return {0.0f};
}

// 0x826B9BC8
bool LobbyNetObject::TakesNearbyObjects()
{
    return false;
}

// 0x826B9BD0
bool LobbyNetObject::ShouldSendUpdateTo(NetMachine*)
{
    return true;
}

// 0x826BAC58
uint16_t LobbyNetObject::GetClassId()
{
    return 7;
}

// 0x826B9BC8
bool LobbyNetObject::CarriesVoice()
{
    return false;
}

// 0x823570F8
void LobbyNetObject::DealPlayers()
{
    Lobby_DealPlayers();
    hasDealtPlayers = 1;
}

// 0x82357130
bool LobbyNetObject::IsReady()
{
    if (!NetObj_IsLocal(this))
        return true;
    return NetObj_IsCreatedOnAllLinks(this) && LobbyNetObject_AreLinksAtState(this, 0);
}

// 0x823571B0
bool LobbyNetObject::HavePlayerFieldsReachedAll()
{
    bool all = true;
    for (NetField& field : LobbyFields(this)->userIds)
        all = all && NetField_HasReachedAll(&field);
    return all;
}

// 0x824E3AD0
void LobbyNetObject::AddAiPlayers() {}

// 0x824E3AD0
void LobbyNetObject::LoadMatchLevel() {}

// 0x826B9BD0
bool LobbyNetObject::CanJoin()
{
    return true;
}

// 0x826B9BC8
int32_t LobbyNetObject::GetJoinResponse()
{
    return 0;
}

// 0x826B9BC8
uint32_t LobbyNetObject::GetMaxPlayers()
{
    return 0;
}

// 0x826B9BD0
bool LobbyNetObject::DefersLevelElements()
{
    return true;
}

// 0x8235F928
void LobbyNetObject_Create(RemoteObjectParams* params)
{
    if (void* const block = Mem_Alloc(sizeof(LobbyNetObject)))
        g_lobby = new (block) LobbyNetObject(params);
}

// 0x82357390
bool LobbyNetObject_AreLinksAtState(LobbyNetObject* lobby, int32_t state)
{
    bool all = true;
    for (const auto& [key, machine] : g_slaveParty->links)
    {
        switch (machine->linkState)
        {
        case 1:
            all = all && LobbyFields(lobby)->currentLoadState.GetValueForMachine(machine) == state;
            break;
        case 2:
            break;
        default:
            all = false;
            break;
        }
    }
    return all;
}

// 0x82354290. With teams, side 0 takes the even fields and side 1 the odd ones, a side that runs out skipping its turn.
void Lobby_DealPlayers()
{
    for (uint32_t i = 0; i < kPlayerFields; ++i)
        NetField_WriteObjKey(LobbyPlayerField(i), &kNoNetObjKey);
    if (Multiplayer_IsTeamGame())
    {
        std::deque<MultiplayerObject*> sides[3];
        Lobby_DealPlayersToSides(sides);
        for (uint32_t turn = 0; !sides[0].empty() || !sides[1].empty(); ++turn)
        {
            std::deque<MultiplayerObject*>& side = sides[turn & 1];
            if (side.empty())
                continue;
            MultiplayerObject* const player = side.front();
            side.pop_front();
            if (player)
                NetField_WriteObjKey(LobbyPlayerField(turn), &player->key);
        }
        return;
    }
    std::vector<MultiplayerObject*> players;
    MultiplayerObjectCursor cursor;
    for (NetPlayers_Begin(&cursor); !NetPlayers_IsAtEnd(&cursor); ++cursor.current)
    {
        if (!IsAI(cursor.current->second))
            players.push_back(cursor.current->second);
    }
    Shuffle(players.begin(), players.end());
    for (uint32_t i = 0; i < players.size(); ++i)
        NetField_WriteObjKey(LobbyPlayerField(i), &players[i]->key);
}

// 0x823538C8. In a party up session a machine's group stays together, the biggest dealt first, each to the side
// with fewer players until it holds half.
void Lobby_DealPlayersToSides(std::deque<MultiplayerObject*> (&sides)[3])
{
    const auto* const session = g_slaveParty->session;
    MultiplayerObjectCursor cursor;
    if (session->isRankedMatch || session->isSocialMatch)
    {
        std::map<uint32_t, std::vector<MultiplayerObject*>> groups; // by the group in "Party Info", -1 for none
        uint32_t humans = 0;
        for (NetPlayers_Begin(&cursor); !NetPlayers_IsAtEnd(&cursor); ++cursor.current)
        {
            MultiplayerObject* const player = cursor.current->second;
            if (IsAI(player))
                continue;
            ++humans;
            NetField* const info = player->fields->owner->fields->stateOrInfo();
            uint32_t group = 0xFFFFFFFFu;
            if (PartyInfo_ReadField(info, 2))
                group = PartyInfo_ReadField(info, 3);
            groups[group].push_back(player);
        }
        std::vector<std::vector<MultiplayerObject*>> bySize;
        for (const auto& [group, members] : groups)
            bySize.push_back(members);
        std::stable_sort(bySize.begin(), bySize.end(),
                         [](const auto& a, const auto& b) { return a.size() < b.size(); });
        const uint32_t half = (humans + 1) / 2;
        while (!bySize.empty())
        {
            const std::vector<MultiplayerObject*> members = bySize.back();
            bySize.pop_back();
            uint32_t side = sides[0].size() > sides[1].size() ? 1 : 0;
            for (MultiplayerObject* const player : members)
            {
                sides[side].push_back(player);
                if (sides[side].size() >= half)
                    side = side == 1 ? 0 : 1;
            }
        }
    }
    else
    {
        for (NetPlayers_Begin(&cursor); !NetPlayers_IsAtEnd(&cursor); ++cursor.current)
        {
            MultiplayerObject* const player = cursor.current->second;
            if (!IsAI(player))
                sides[SlavePlayerObject_GetTeam(player)].push_back(player);
        }
    }
    for (std::deque<MultiplayerObject*>& side : sides)
        Shuffle(side.begin(), side.end());
    while (sides[0].size() > 4)
    {
        sides[1].push_back(sides[0].back());
        sides[0].pop_back();
    }
    while (sides[1].size() > 4)
    {
        sides[0].push_back(sides[1].back());
        sides[1].pop_back();
    }
    while (!sides[2].empty())
    {
        bool toSide1 = sides[1].size() < sides[0].size();
        if (sides[1].size() == sides[0].size())
        {
            std::srand(static_cast<uint32_t>(SystemClock_GetInstance()->GetMicroseconds()));
            toSide1 = ((std::rand() >> 2) & 1) == 0;
        }
        sides[toSide1 ? 1 : 0].push_back(sides[2].back());
        sides[2].pop_back();
    }
    for (NetPlayers_Begin(&cursor); !NetPlayers_IsAtEnd(&cursor); ++cursor.current)
    {
        MultiplayerObject* const player = cursor.current->second;
        if (IsAI(player))
            sides[sides[0].size() <= sides[1].size() ? 0 : 1].push_back(player);
    }
}

// 0x82356E58
NetObjKey* NetField_ReadObjKey(NetObjKey* key, NetField* field)
{
    uint32_t packed;
    std::memcpy(&packed, NetField_GetBytesForLocalMachine(field), sizeof(packed));
    *key = kNoNetObjKey;
    NetObjID_FromPacked(key, packed);
    return key;
}

// 0x82356EC0
void NetField_WriteObjKey(NetField* field, const NetObjKey* key)
{
    const uint32_t packed = PackedKey(*key);
    uint8_t bytes[sizeof(packed)];
    std::memcpy(bytes, &packed, sizeof(packed));
    NetField_SetBytes4(field, bytes);
}

// 0x82354870
void Lobby_AssignPlayerSlot(MultiplayerObject* player)
{
    if (!g_lobby)
        return;
    for (uint32_t i = 0; i < kPlayerFields; ++i)
    {
        NetObjKey key;
        NetField_ReadObjKey(&key, LobbyPlayerField(i));
        if (key.isValid && NetObjID_Equals(&player->key, &key))
        {
            player->playerValue = static_cast<int32_t>(i);
            Session_InsertPlayer(player->profile, i);
            static_cast<PlayerNetObject*>(player)->UpdateColourAndSide();
            return;
        }
    }
}

// 0x82353820
void SlaveParty_Leave(int32_t reason)
{
    const int32_t state = g_slaveParty->state;
    if (state >= 1 && state <= 5)
        MultiplayerSession_RequestLeave(g_slaveParty, reason);
}

// 0x82693FD0
MultiplayerObject* MultiplayerSession_FindPlayerByUserIndex(MultiplayerSession* party, uint32_t user)
{
    for (const auto& [key, object] : party->netObjects->localObjectsByClass.at(1))
    {
        if (static_cast<uint8_t>(PlayerFields(object)->userIndex()->GetLocalValue()) == user)
            return object;
    }
    return nullptr;
}

// 0x82357EE8. The second UIManager_Get is the Xbox's, its result unused.
MultiplayerObject* MultiplayerSession_CreatePlayer(MultiplayerSession* party, Profile* player)
{
    const UIManager* const ui = UIManager_Get();
    bool flag;
    if (g_isOnline && ui->isInLobby)
        flag = true;
    else if (party->session->isSocialMatch || party->session->isRankedMatch)
        flag = false;
    else
    {
        UIManager_Get();
        flag = true;
    }
    MultiplayerObject* const object = party->CreatePlayer(player, party->mode != kLocalMode && flag);
    NetObj_SendCreateToAll(object);
    return object;
}

// 0x82354F38
void MultiplayerSession_SyncLocalPlayers(MultiplayerSession* party, bool create)
{
    MultiplayerSession* const players = g_partyParty;
    for (uint32_t user = 0; user < 4; ++user)
    {
        if (!MultiplayerSession_FindPlayerByUserIndex(players, user))
            continue;
        Profile* const profile = Profile_FindLocal(static_cast<int32_t>(user));
        Profile* sponsor = nullptr;
        bool guest = false;
        bool keep = false;
        if (profile)
        {
            MultiplayerObject* sponsorPlayer = nullptr;
            if (profile->isGuest)
            {
                guest = true;
                sponsor = Profile_FindLocal(profile->sponsorPad);
                sponsorPlayer = MultiplayerSession_FindPlayerByUserIndex(players, static_cast<uint32_t>(profile->sponsorPad));
            }
            keep = !guest || (sponsor && sponsorPlayer);
        }
        if (keep)
        {
            if (guest && !NetPlayer_FindByProfile(sponsor) && create)
                MultiplayerSession_CreatePlayer(party, sponsor);
            if (!NetPlayer_FindByProfile(profile) && create)
                MultiplayerSession_CreatePlayer(party, profile);
            continue;
        }
        MultiplayerObjectCursor cursor;
        for (LocalNetPlayers_Begin(&cursor); !LocalNetPlayers_IsAtEnd(&cursor); ++cursor.current)
        {
            MultiplayerObject* const object = cursor.current->second;
            if (object->profile->padIndex == static_cast<int32_t>(user))
            {
                object->Destroy(1);
                break;
            }
        }
    }
}

// 0x82357600
bool LobbyNetObject_HasLinkReachedState(LobbyNetObject* lobby, int32_t state)
{
    bool any = false;
    for (const auto& [key, machine] : g_slaveParty->links)
    {
        const int32_t value = LobbyFields(lobby)->currentLoadState.GetValueForMachine(machine);
        any = any || value >= state;
    }
    return any;
}

// 0x823574C8
bool LobbyNetObject_HaveLinksStarted(LobbyNetObject* lobby)
{
    bool all = true;
    for (const auto& [key, machine] : g_slaveParty->links)
    {
        switch (machine->linkState)
        {
        case 1: {
            const int32_t value = LobbyFields(lobby)->currentLoadState.GetValueForMachine(machine);
            all = all && value >= 1;
            break;
        }
        case 2:
            break;
        default:
            all = false;
            break;
        }
    }
    return all;
}

// 0x82354B10
void Lobby_OnEnterState(int32_t state)
{
    switch (state)
    {
    case 1:
        g_lobby->LoadMatchLevel();
        break;
    case 2:
        if (SlaveParty_IsHosting() && g_slaveParty->session->isRankedMatch)
            MultiplayerSession_StartArbitration(g_slaveParty);
        break;
    case 3: {
        if (SlaveParty_IsHosting())
            g_lobby->DealPlayers();
        LiveSession* const session = g_slaveParty->session;
        if (session->mode == kLiveSession)
            session->shouldBeStarted = 1;
        break;
    }
    default:
        break;
    }
}

// 0x82357298
void LobbyNetObject_AdvanceState(LobbyNetObject* lobby, bool catchUp)
{
    const int32_t next = (LobbyNetObject_GetLoadState(lobby) + 1) % kStateCount;
    const bool local = NetObj_IsLocal(lobby);
    LobbyNetFields* const fields = LobbyFields(lobby);
    bool step = local;
    if (!local)
    {
        const int32_t remote = fields->currentLoadState.GetLocalValue();
        const int32_t own = fields->targetLoadState.GetLocalValue();
        step = !catchUp || own > remote;
    }
    if (!step)
        return;
    NetField_SetUIntInRange(local ? &fields->targetLoadState : &fields->currentLoadState, static_cast<uint32_t>(next));
    Lobby_OnEnterState(next);
}

// 0x82695660
void MultiplayerSession_DropExpiredHeldSlots(MultiplayerSession* party)
{
    const float now = SystemClock_GetInstance()->GetSeconds();
    for (auto it = party->heldSlots.begin(); it != party->heldSlots.end();)
    {
        if (it->takenTime + kJoinSlotSeconds >= now)
            ++it;
        else
            it = party->heldSlots.erase(it);
    }
}

// 0x82354988
bool Lobby_IsReadyToStart()
{
    MultiplayerSession* const party = g_slaveParty;
    bool ready = party->state == 5 && party->machines.size() == party->activeMachines.size();
    if (ready)
    {
        MultiplayerSession_DropExpiredHeldSlots(party);
        ready = party->heldSlots.empty();
    }
    LobbyNetObject* const lobby = g_lobby;
    ready = ready && lobby;
    if (ready)
    {
        for (const auto& [key, machine] : party->activeMachines)
            ready = ready && static_cast<int32_t>(machine->players.size()) == machine->playerCount;
    }
    if (!ready)
        return false;
    return (lobby ? LobbyNetObject_GetLoadState(lobby) : 0) == 0;
}

// 0x82354C10
void Lobby_UpdateAfterTakeover()
{
    LobbyNetObject* const lobby = g_lobby;
    const int32_t state = LobbyNetObject_GetLoadState(lobby);
    const bool reached = NetObj_IsCreatedOnAllLinks(lobby);
    const bool fields = NetObj_HaveFieldsReachedAll(lobby);
    const bool busy = MultiplayerSession_IsMigratingHost(lobby->party);
    if (!reached || !fields || busy)
        return;
    switch (state)
    {
    case 0:
        if (LobbyNetObject_HasLinkReachedState(lobby, 1))
            LobbyNetObject_AdvanceState(lobby, true);
        break;
    case 2:
        MultiplayerSession_RequestLeave(g_slaveParty, kLobbyReason);
        break;
    case 3:
        if (LobbyNetObject_HasLinkReachedState(lobby, 4))
            LobbyNetObject_AdvanceState(lobby, true);
        else
            lobby->DealPlayers();
        break;
    default:
        break;
    }
    g_tookOverLobby = 0;
}

// 0x82354D00
void Lobby_Update()
{
    LobbyNetObject* const lobby = g_lobby;
    if (NetObj_IsLocal(lobby) && LobbyNetObject_GetLoadState(lobby) >= 1)
    {
        NetByteField* const ready = &LobbyFields(lobby)->allRemotesStarted;
        if (static_cast<uint8_t>(ready->GetLocalValue()) == 0 && LobbyNetObject_HaveLinksStarted(lobby))
            NetField_SetBool(ready, true);
    }
    bool step = false;
    bool catchUp = true;
    switch (LobbyNetObject_GetLoadState(lobby))
    {
    case 0: {
        lobby->AddAiPlayers();
        if (SlaveParty_IsHosting())
            break;
        int32_t worlds = 0;
        for (const WorldSlot& slot : g_worldSlots)
        {
            if (slot.world)
                ++worlds;
        }
        step = worlds == 1 && Lobby_IsReadyToStart();
        break;
    }
    case 1:
        step = true;
        catchUp = false;
        break;
    case 2: {
        const SessionArbitration* const arbitration = g_slaveParty->arbitration;
        const bool busy = arbitration && arbitration->state >= 1 && arbitration->state <= 10 &&
                          arbitration->state != 9;
        step = !SlaveParty_IsHosting() || !busy;
        break;
    }
    case 3:
        step = !SlaveParty_IsHosting() || lobby->HavePlayerFieldsReachedAll();
        break;
    default:
        break;
    }
    if (step)
        LobbyNetObject_AdvanceState(lobby, catchUp);
    g_lobby->lastState = LobbyNetObject_GetLoadState(g_lobby);
}

// 0x826B6548. The first clock reading is the Xbox's, its result unused.
void SessionArbitration_SetState(SessionArbitration* arbitration, int32_t state)
{
    SystemClock_GetInstance()->GetMilliseconds();
    arbitration->state = state;
    arbitration->stateTime = SystemClock_GetInstance()->GetMilliseconds();
}

// 0x82695780
bool MultiplayerSession_StartArbitration(MultiplayerSession* party)
{
    SessionArbitration* const arbitration = party->arbitration;
    if (!arbitration)
        return false;
    const MultiplayerSession* const owner = arbitration->party;
    const bool start = arbitration->state == 0 && owner->state == 5 && owner->localMachine && owner->localMachine->isHost;
    if (start)
        SessionArbitration_SetState(arbitration, 3);
    return start;
}

// 0x8226BED8
void SlaveParty_Update()
{
    if (g_isLeavePending)
    {
        SlaveParty_Leave(g_leaveReason);
        g_isLeavePending = 0;
        g_leaveReason = 0;
    }
    MultiplayerSession* party = g_slaveParty;
    if (party->state == 5 && !party->isLeaveWanted && !party->mustLeave)
    {
        MultiplayerSession_SyncLocalPlayers(party, false);
        if (!g_session.hasFirstPlayer)
        {
            party->OnPlayersForceLeave();
            SlaveParty_Leave(kNoPlayerReason);
        }
        else
        {
            bool leave = false;
            if (g_session.playersChanged)
            {
                const UIManager* const ui = UIManager_Get();
                leave = !(g_isOnline && ui->isInLobby) && Multiplayer_IsCoopGame();
            }
            if (leave)
            {
                party->OnPlayersForceLeave();
                SlaveParty_Leave(kPlayersChangedReason);
            }
            else if (g_lobby)
            {
                if (g_tookOverLobby)
                    Lobby_UpdateAfterTakeover();
                else
                    Lobby_Update();
            }
        }
        party = g_slaveParty;
    }
    const bool linked = g_isOnline && party->state == 5 && !party->activeLinks.empty();
    if (linked == (g_partyBlocksPause != 0))
        return;
    g_partyBlocksPause = linked;
    g_pauseBlockCount += linked ? 1 : -1;
}
