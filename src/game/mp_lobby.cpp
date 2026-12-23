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
constexpr int32_t kPlayersChangedReason = 26; // the session's playersChanged set while Common_util_8226D180 holds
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
    return static_cast<uint8_t>(PlayerFields(player)->isAi()->vf14()) != 0;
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

LobbyNetObject::LobbyNetObject(MultiplayerSession* party, uint16_t classId) : MultiplayerByteSourceOwner(party, classId)
{
    unk68 = 0;
    lastState = 0;
    WatchPlayerFields(this);
}

LobbyNetObject::LobbyNetObject(const RemoteObjectParams* params) : MultiplayerByteSourceOwner(params)
{
    unk68 = 0;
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
void LobbyNetObject::vf0(int32_t flags)
{
    this->~LobbyNetObject();
    if (flags & 1)
        Mem_Free(this);
}

// 0x824B11A0
Object* LobbyNetObject::vf1()
{
    return reinterpret_cast<Object*>(fields);
}

// 0x824B11A0
uint8_t* LobbyNetObject::vf2()
{
    return reinterpret_cast<uint8_t*>(fields);
}

// 0x826B9BD0
bool LobbyNetObject::vf3()
{
    return true;
}

// 0x8267EE90
std::string LobbyNetObject::vf4(bool html)
{
    return NetObj_FormatDebugString(this, html);
}

// 0x826B9BD0
bool LobbyNetObject::vf5()
{
    return true;
}

// 0x82356FE8
float LobbyNetObject::vf6()
{
    return 5.0f;
}

// 0x826B9BD0
bool LobbyNetObject::vf7()
{
    return true;
}

// 0x82357AB8
MultiplayerObject_vf8 LobbyNetObject::vf8()
{
    return {0, 1};
}

// 0x82357070
void LobbyNetObject::vf9(NetMachine*)
{
    if (NetObj_IsLocal(this))
        NetField_SetUIntInRange(&LobbyFields(this)->targetLoadState, static_cast<uint32_t>(lastState));
    g_tookOverLobby = fields->owner->vf4();
}

// 0x824E3AD0
void LobbyNetObject::vf10(NetPriorityOrigin*) {}

// 0x82357AA8
MultiplayerObject_vf11 LobbyNetObject::vf11()
{
    return {0.0f};
}

// 0x826B9BC8
bool LobbyNetObject::vf12()
{
    return false;
}

// 0x826B9BD0
bool LobbyNetObject::vf13(NetMachine*)
{
    return true;
}

// 0x826BAC58
uint16_t LobbyNetObject::vf14()
{
    return 7;
}

// 0x826B9BC8
bool LobbyNetObject::vf15()
{
    return false;
}

// 0x826B9BD0
bool LobbyNetObject::vf16()
{
    return true;
}

// 0x823570F8. Its result is SharedVf17_helper's leftover r3, which nothing reads.
bool LobbyNetObject::vf17()
{
    SharedVf17_helper();
    unk68 = 1;
    return false;
}

// 0x82357130
intptr_t LobbyNetObject::vf18()
{
    if (!NetObj_IsLocal(this))
        return 1;
    return Common_util_8267BBF0(this) && LobbyNetObject_vf18_helper(this, 0);
}

// 0x823571B0
bool LobbyNetObject::vf19()
{
    bool all = true;
    for (NetField& field : LobbyFields(this)->userIds)
        all = all && Common_util_82679718(&field);
    return all;
}

// 0x824E3AD0
void LobbyNetObject::vf20() {}

// 0x824E3AD0
void LobbyNetObject::vf21() {}

// 0x824E3AD0
void LobbyNetObject::vf22() {}

// 0x826B9BD0
bool LobbyNetObject::vf23(int32_t)
{
    return true;
}

// 0x826B9BC8
int32_t LobbyNetObject::vf24()
{
    return 0;
}

// 0x826B9BC8
uint32_t LobbyNetObject::vf25()
{
    return 0;
}

// 0x826B9BD0
bool LobbyNetObject::vf26()
{
    return true;
}

// 0x8235F928
void UsesStr_objNetObj_c_callback_8235F928(RemoteObjectParams* params)
{
    if (void* const block = Mem_Alloc(sizeof(LobbyNetObject)))
        g_lobby = new (block) LobbyNetObject(params);
}

// 0x82357390
bool LobbyNetObject_vf18_helper(LobbyNetObject* lobby, int32_t state)
{
    bool all = true;
    for (const auto& [key, machine] : g_slaveParty->links)
    {
        switch (machine->linkState)
        {
        case 1:
            all = all && LobbyFields(lobby)->currentLoadState.vf13(machine) == state;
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
void SharedVf17_helper()
{
    for (uint32_t i = 0; i < kPlayerFields; ++i)
        Common_util_82356EC0(LobbyPlayerField(i), &kNoNetObjKey);
    if (Multiplayer_IsTeamGame())
    {
        std::deque<MultiplayerObject*> sides[3];
        SharedVf17_helper_823538C8(sides);
        for (uint32_t turn = 0; !sides[0].empty() || !sides[1].empty(); ++turn)
        {
            std::deque<MultiplayerObject*>& side = sides[turn & 1];
            if (side.empty())
                continue;
            MultiplayerObject* const player = side.front();
            side.pop_front();
            if (player)
                Common_util_82356EC0(LobbyPlayerField(turn), &player->key);
        }
        return;
    }
    std::vector<MultiplayerObject*> players;
    MultiplayerObjectCursor cursor;
    for (Common_util_823D7F58(&cursor); !Common_util_82267030(&cursor); ++cursor.current)
    {
        if (!IsAI(cursor.current->second))
            players.push_back(cursor.current->second);
    }
    Shuffle(players.begin(), players.end());
    for (uint32_t i = 0; i < players.size(); ++i)
        Common_util_82356EC0(LobbyPlayerField(i), &players[i]->key);
}

// 0x823538C8. In a party up session a machine's group stays together, the biggest dealt first, each to the side
// with fewer players until it holds half.
void SharedVf17_helper_823538C8(std::deque<MultiplayerObject*> (&sides)[3])
{
    const auto* const session = g_slaveParty->session;
    MultiplayerObjectCursor cursor;
    if (session->isRankedMatch || session->isSocialMatch)
    {
        std::map<uint32_t, std::vector<MultiplayerObject*>> groups; // by the group in "Party Info", -1 for none
        uint32_t humans = 0;
        for (Common_util_823D7F58(&cursor); !Common_util_82267030(&cursor); ++cursor.current)
        {
            MultiplayerObject* const player = cursor.current->second;
            if (IsAI(player))
                continue;
            ++humans;
            NetField* const info = player->fields->owner->fields->stateOrInfo();
            uint32_t group = 0xFFFFFFFFu;
            if (Common_util_823550B0(info, 2))
                group = Common_util_823550B0(info, 3);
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
        for (Common_util_823D7F58(&cursor); !Common_util_82267030(&cursor); ++cursor.current)
        {
            MultiplayerObject* const player = cursor.current->second;
            if (!IsAI(player))
                sides[SharedVf17_util_824B2ED0(player)].push_back(player);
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
    for (Common_util_823D7F58(&cursor); !Common_util_82267030(&cursor); ++cursor.current)
    {
        MultiplayerObject* const player = cursor.current->second;
        if (IsAI(player))
            sides[sides[0].size() <= sides[1].size() ? 0 : 1].push_back(player);
    }
}

// 0x82356E58
NetObjKey* Common_util_82356E58(NetObjKey* key, NetField* field)
{
    uint32_t packed;
    std::memcpy(&packed, SharedVf16_util(field), sizeof(packed));
    *key = kNoNetObjKey;
    NetObjID_FromPacked(key, packed);
    return key;
}

// 0x82356EC0
void Common_util_82356EC0(NetField* field, const NetObjKey* key)
{
    const uint32_t packed = PackedKey(*key);
    uint8_t bytes[sizeof(packed)];
    std::memcpy(bytes, &packed, sizeof(packed));
    NetField_SetBytes4(field, bytes);
}

// 0x82354870
void SlaveNetParty_vf20_callback_helper_82354870(MultiplayerObject* player)
{
    if (!g_lobby)
        return;
    for (uint32_t i = 0; i < kPlayerFields; ++i)
    {
        NetObjKey key;
        Common_util_82356E58(&key, LobbyPlayerField(i));
        if (key.isValid && NetObjID_Equals(&player->key, &key))
        {
            player->playerValue = static_cast<int32_t>(i);
            Session_InsertPlayer(player->profile, i);
            player->vf19();
            return;
        }
    }
}

// 0x82353820
void Common_util_82353820(int32_t reason)
{
    const int32_t state = g_slaveParty->state;
    if (state >= 1 && state <= 5)
        Class82150178_util_82691D98(g_slaveParty, reason);
}

// 0x82693FD0
MultiplayerObject* MultiplayerPrompts_util_82693FD0(MultiplayerSession* party, uint32_t user)
{
    for (const auto& [key, object] : party->netObjects->localObjectsByClass.at(1))
    {
        if (static_cast<uint8_t>(PlayerFields(object)->userIndex()->vf14()) == user)
            return object;
    }
    return nullptr;
}

// 0x82357EE8. The second UIManager_Get is the Xbox's, its result unused.
MultiplayerObject* SlaveLobby_util(MultiplayerSession* party, Profile* player)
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
    MultiplayerObject* const object = party->vf2(player, party->mode != kLocalMode && flag);
    Common_util_8267BB18(object);
    return object;
}

// 0x82354F38
void MultiplayerPrompts_util_82354F38(MultiplayerSession* party, bool create)
{
    MultiplayerSession* const players = g_partyParty;
    for (uint32_t user = 0; user < 4; ++user)
    {
        if (!MultiplayerPrompts_util_82693FD0(players, user))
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
                sponsorPlayer = MultiplayerPrompts_util_82693FD0(players, static_cast<uint32_t>(profile->sponsorPad));
            }
            keep = !guest || (sponsor && sponsorPlayer);
        }
        if (keep)
        {
            if (guest && !NetPlayer_FindByProfile(sponsor) && create)
                SlaveLobby_util(party, sponsor);
            if (!NetPlayer_FindByProfile(profile) && create)
                SlaveLobby_util(party, profile);
            continue;
        }
        MultiplayerObjectCursor cursor;
        for (Common_util_822B5100(&cursor); !Common_util_822B5180(&cursor); ++cursor.current)
        {
            MultiplayerObject* const object = cursor.current->second;
            if (object->profile->padIndex == static_cast<int32_t>(user))
            {
                object->vf0(1);
                break;
            }
        }
    }
}

// 0x82357600
bool MultiplayerPrompts_Update_helper_82357600(LobbyNetObject* lobby, int32_t state)
{
    bool any = false;
    for (const auto& [key, machine] : g_slaveParty->links)
    {
        const int32_t value = LobbyFields(lobby)->currentLoadState.vf13(machine);
        any = any || value >= state;
    }
    return any;
}

// 0x823574C8
bool MultiplayerPrompts_Update_helper_823574C8(LobbyNetObject* lobby)
{
    bool all = true;
    for (const auto& [key, machine] : g_slaveParty->links)
    {
        switch (machine->linkState)
        {
        case 1: {
            const int32_t value = LobbyFields(lobby)->currentLoadState.vf13(machine);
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
void MultiplayerPrompts_util_helper_82354B10(int32_t state)
{
    switch (state)
    {
    case 1:
        g_lobby->vf21();
        break;
    case 2:
        if (WorldHook4_util_82353878() && g_slaveParty->session->isRankedMatch)
            MultiplayerPrompts_util_helper_82695780(g_slaveParty);
        break;
    case 3: {
        if (WorldHook4_util_82353878())
            g_lobby->vf17();
        LiveSession* const session = g_slaveParty->session;
        if (session->mode == kLiveSession)
            session->shouldBeStarted = 1;
        break;
    }
    case 4:
        g_lobby->vf22();
        break;
    default:
        break;
    }
}

// 0x82357298
void MultiplayerPrompts_util_82357298(LobbyNetObject* lobby, bool catchUp)
{
    const int32_t next = (Common_util_82357230(lobby) + 1) % kStateCount;
    const bool local = NetObj_IsLocal(lobby);
    LobbyNetFields* const fields = LobbyFields(lobby);
    bool step = local;
    if (!local)
    {
        const int32_t remote = fields->currentLoadState.vf14();
        const int32_t own = fields->targetLoadState.vf14();
        step = !catchUp || own > remote;
    }
    if (!step)
        return;
    NetField_SetUIntInRange(local ? &fields->targetLoadState : &fields->currentLoadState, static_cast<uint32_t>(next));
    MultiplayerPrompts_util_helper_82354B10(next);
}

// 0x82695660
void JoinMsg_util_82695660(MultiplayerSession* party)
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
bool MultiplayerPrompts_util_82354988()
{
    MultiplayerSession* const party = g_slaveParty;
    bool ready = party->state == 5 && party->machines.size() == party->activeMachines.size();
    if (ready)
    {
        JoinMsg_util_82695660(party);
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
    return (lobby ? Common_util_82357230(lobby) : 0) == 0;
}

// 0x82354C10
void MultiplayerPrompts_Update_helper_82354C10()
{
    LobbyNetObject* const lobby = g_lobby;
    const int32_t state = Common_util_82357230(lobby);
    const bool reached = Common_util_8267BBF0(lobby);
    const bool fields = MultiplayerPrompts_util_8267BCE8(lobby);
    const bool busy = MultiplayerPrompts_util_82695848(lobby->party);
    if (!reached || !fields || busy)
        return;
    switch (state)
    {
    case 0:
        if (MultiplayerPrompts_Update_helper_82357600(lobby, 1))
            MultiplayerPrompts_util_82357298(lobby, true);
        break;
    case 2:
        Class82150178_util_82691D98(g_slaveParty, kLobbyReason);
        break;
    case 3:
        if (MultiplayerPrompts_Update_helper_82357600(lobby, 4))
            MultiplayerPrompts_util_82357298(lobby, true);
        else
            lobby->vf17();
        break;
    default:
        break;
    }
    g_tookOverLobby = 0;
}

// 0x82354D00
void MultiplayerPrompts_Update_helper_82354D00()
{
    LobbyNetObject* const lobby = g_lobby;
    if (NetObj_IsLocal(lobby) && Common_util_82357230(lobby) >= 1)
    {
        NetByteField* const ready = &LobbyFields(lobby)->allRemotesStarted;
        if (static_cast<uint8_t>(ready->vf14()) == 0 && MultiplayerPrompts_Update_helper_823574C8(lobby))
            NetField_SetBool(ready, true);
    }
    bool step = false;
    bool catchUp = true;
    switch (Common_util_82357230(lobby))
    {
    case 0: {
        lobby->vf20();
        if (WorldHook4_util_82353878())
            break;
        int32_t worlds = 0;
        for (const WorldSlot& slot : g_worldSlots)
        {
            if (slot.world)
                ++worlds;
        }
        step = worlds == 1 && MultiplayerPrompts_util_82354988();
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
        step = !WorldHook4_util_82353878() || !busy;
        break;
    }
    case 3:
        step = !WorldHook4_util_82353878() || lobby->vf19();
        break;
    default:
        break;
    }
    if (step)
        MultiplayerPrompts_util_82357298(lobby, catchUp);
    g_lobby->lastState = Common_util_82357230(g_lobby);
}

// 0x826B6548. The first clock reading is the Xbox's, its result unused.
void Arbitration_util(SessionArbitration* arbitration, int32_t state)
{
    SystemClock_GetInstance()->GetMilliseconds();
    arbitration->state = state;
    arbitration->stateTime = SystemClock_GetInstance()->GetMilliseconds();
}

// 0x82695780
bool MultiplayerPrompts_util_helper_82695780(MultiplayerSession* party)
{
    SessionArbitration* const arbitration = party->arbitration;
    if (!arbitration)
        return false;
    const MultiplayerSession* const owner = arbitration->party;
    const bool start = arbitration->state == 0 && owner->state == 5 && owner->localMachine && owner->localMachine->isHost;
    if (start)
        Arbitration_util(arbitration, 3);
    return start;
}

// 0x8226BED8
void MultiplayerPrompts_Update_helper_8226BED8()
{
    if (g_isLeavePending)
    {
        Common_util_82353820(g_leaveReason);
        g_isLeavePending = 0;
        g_leaveReason = 0;
    }
    MultiplayerSession* party = g_slaveParty;
    if (party->state == 5 && !party->isLeaveWanted && !party->mustLeave)
    {
        MultiplayerPrompts_util_82354F38(party, false);
        if (!g_session.hasFirstPlayer)
        {
            party->vf27();
            Common_util_82353820(kNoPlayerReason);
        }
        else
        {
            bool leave = false;
            if (g_session.playersChanged)
            {
                const UIManager* const ui = UIManager_Get();
                leave = !(g_isOnline && ui->isInLobby) && Common_util_8226D180();
            }
            if (leave)
            {
                party->vf27();
                Common_util_82353820(kPlayersChangedReason);
            }
            else if (g_lobby)
            {
                if (g_tookOverLobby)
                    MultiplayerPrompts_Update_helper_82354C10();
                else
                    MultiplayerPrompts_Update_helper_82354D00();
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
