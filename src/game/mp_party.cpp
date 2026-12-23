#include <cstring>
#include <sstream>
#include <string>
#include <vector>

#include "core/bit_stream.h"
#include "core/system_clock.h"
#include "game/live_session.h"
#include "game/multiplayer.h"
#include "game/net_message.h"
#include "libraries/xam.h"
#include "libraries/xnet.h"
#include "physics/objects.h"

namespace
{
constexpr uint32_t kUserCount = 4;
constexpr uint32_t kGameContext = 0x800A;
constexpr int32_t kHostLeftContext = 11; // what a host that hands nobody the party tells the others
constexpr int32_t kStateCreating = 1;     // CONNECTION_STATE_FULL_CREATING_SESSION_OBJECT
constexpr int32_t kStateRemoving = 6;     // CONNECTION_STATE_FULL_REMOVING_REMOTES
constexpr int32_t kStateDeleting = 7;     // CONNECTION_STATE_FULL_DELETING_SESSION_OBJECT
constexpr int32_t kHostLeftAlert = 8;     // the party's pendingLeaveReason once the host left with no heir taking over
constexpr int32_t kModeLive = 2;
constexpr int32_t kModeSystemLink = 1;
constexpr int32_t kModeLocal = 3;
constexpr int32_t kSessionSystemLink = 2; // LiveSession::mode's coding
constexpr uint32_t kSystemLinkSlots = 16;
// Host migration states, field 0 of the local machine's migrationState.
constexpr uint32_t kMigrationIdle = 0;
constexpr uint32_t kMigrationPicked = 1;      // an heir was picked
constexpr uint32_t kMigrationHostDropped = 2; // the old host is gone
constexpr uint32_t kMigrationMigrating = 3;   // the heir's XSessionMigrateHost runs
constexpr uint32_t kMigrationHeirReady = 4;   // waiting for the heir's new session
constexpr uint32_t kMigrationJoining = 5;     // a non-heir's XSessionMigrateHost runs
constexpr uint32_t kMigrationMoved = 6;       // on the new session, waiting for the others
constexpr uint32_t kMigrationFailed = 7;
constexpr uint32_t kHeirWaitMs = 7500;
constexpr uint32_t kSessionWaitMs = 10000;
constexpr uint32_t kStragglerWaitMs = 5500;
constexpr int32_t kMigrationLeaveContext = 15; // what the new host tells the others of a machine that didn't follow
constexpr int32_t kNoHostAlert = 10; // the party's pendingLeaveReason when the heir is ready but no migration started
constexpr uint32_t kErrorIoPending = 997;
constexpr int32_t kLinkLeft = 2;
constexpr int32_t kNoUser = 254;     // XUSER_INDEX_NONE
constexpr int32_t kBootContext = 39; // what the host tells the others of a machine it booted

// LeaveGameMsg_c's types.
constexpr int32_t kOwnerLeaving = 0;
constexpr int32_t kRequestLeaving = 1;
constexpr int32_t kReplyAck = 2;
constexpr int32_t kTellOfLeave = 3;

const char* const kModeTypes[4] = {"MODETYPE_NONE", "MODETYPE_SYSLINK", "MODETYPE_LIVE",
                                   "MODETYPE_LOCAL"}; // off_82D89514
const char* const kConnectionStates[8] = {
    "CONNECTION_STATE_FULL_NONE",
    "CONNECTION_STATE_FULL_CREATING_SESSION_OBJECT",
    "CONNECTION_STATE_FULL_CONNECTING_TO_OWNER",
    "CONNECTION_STATE_FULL_CONNECTING_TO_OTHERS",
    "CONNECTION_STATE_FULL_WAITING_FOR_GLOBAL_NET_OBJ",
    "CONNECTION_STATE_FULL_CONNECTED",
    "CONNECTION_STATE_FULL_REMOVING_REMOTES",
    "CONNECTION_STATE_FULL_DELETING_SESSION_OBJECT",
}; // off_82D89554

// Inlined on the Xbox: marks the link left, through its vf8 while it's connected.
void DropLink(NetMachine* link)
{
    if (link->linkState == 1)
        link->vf8();
    else
        Common_util_82677560(link->party, link);
    link->linkState = 2;
    link->linkStateTime = SystemClock_GetInstance()->GetSeconds();
}

// Inlined on the Xbox: sends a LeaveGameMsg_c to the machine.
void SendLeave(MultiplayerSession* party, int32_t context, int32_t type, int32_t uid, NetMachine* to)
{
    auto* const message = new LeaveGameMsg_c(context, type, uid);
    Common_util_823DF0A0(message, -1);
    Common_util_8269B890(party, message, Common_util_8268C608(to));
}

// Inlined on the Xbox: moves a Live session to the info through XSessionMigrateHost. False when no call started.
bool MigrateSession(LiveSession* session, int32_t user, const XSessionInfo& info, bool hosting)
{
    if (LiveSession_util_826C6A98(session) || !session->mode)
        return false;
    session->migrateOverlapped = {};
    session->newSessionInfo = info;
    const uint32_t result = SharedVf0_shared_82C522C0(session->handle, user, &session->newSessionInfo, &session->migrateOverlapped);
    session->hasMigrated = 0;
    if (hosting)
        session->state = 2;
    const bool started = result == 0 || result == kErrorIoPending;
    session->isMigrating = started;
    return started;
}

// The migration's local field 0.
uint32_t MigrationState(const HostMigration* migration)
{
    return NetField1_ReadField(migration->machine->fields->migrationState(), 0);
}
} // namespace

// 0x82681000
void Common_util_helper_82681000(PartyNetObjects* objects)
{
    objects->freeIds.resize(objects->classes.size());
    for (size_t i = 0; i < objects->freeIds.size(); ++i)
    {
        std::deque<uint16_t>& ids = objects->freeIds.at(i);
        ids.clear();
        const uint16_t count = objects->classes.at(i).maxObjects;
        for (uint32_t id = 0; id < count; ++id)
            ids.push_back(static_cast<uint16_t>(id));
    }
}

// 0x82677560
void Common_util_82677560(MultiplayerSession* party, NetMachine* machine)
{
    party->machineCodec->vf7(party, machine);
    party->objectCodec->vf7(party, machine);
}

// 0x8268BC50
int32_t Class82150178_util_8268BC50(const MultiplayerSession* party)
{
    const int32_t state = party->state;
    if (!state)
        return 0;
    if (state == 2 || state == 3 || state == 1 || state == 4)
        return 1;
    if (state == 5)
        return 2;
    return state == 7 || state == 6 ? 3 : 4;
}

// 0x8268C098
void Common_util_8268C098(MultiplayerSession* party, int32_t state)
{
    const int32_t from = Class82150178_util_8268BC50(party);
    party->state = state;
    party->stateTime = SystemClock_GetInstance()->GetSeconds();
    const int32_t to = Class82150178_util_8268BC50(party);
    if (from != to)
        party->vf7(from, to);
}

// 0x8268C6B8
NetMachine* Common_util_8268C6B8(MultiplayerSession* party)
{
    for (const auto& [key, machine] : party->machines)
    {
        if (machine->isHost)
            return machine;
    }
    return nullptr;
}

// 0x82691280
void UsesStr_doyouwanttobootplayer_callback_helper(MultiplayerSession* party, NetMachine* link)
{
    if (link->linkState == kLinkLeft)
        return;
    for (const auto& [key, other] : party->links)
        SendLeave(party, kBootContext, kTellOfLeave, link->key, other);
    DropLink(link);
}

// 0x82691518
NetMachine* Class82152810_util_helper(MultiplayerSession* party, const uint8_t* address)
{
    for (const auto& [key, machine] : party->activeLinks)
    {
        if (std::memcmp(machine->address, address, sizeof(machine->address)) == 0)
            return machine;
    }
    return nullptr;
}

// 0x82691D98
void Class82150178_util_82691D98(MultiplayerSession* party, int32_t reason)
{
    const int32_t phase = Class82150178_util_8268BC50(party);
    if (phase == 1)
    {
        if (!party->isLeaveWanted)
        {
            party->wantedLeaveReason = reason;
            party->isLeaveWanted = 1;
        }
    }
    else if (phase == 2)
    {
        SharedVf0_util_82691E00(party, reason);
    }
}

// 0x82691E00. A host hands the party to its heir when it may, else tells every link it's gone; anyone else asks
// the host to let it go. Every link ends dropped.
bool SharedVf0_util_82691E00(MultiplayerSession* party, int32_t reason)
{
    const int32_t mode = party->mode;
    const bool active = party->state == 5 && party->session && (mode == 1 || mode == 2 || mode == 3) &&
                        party->localMachine && !party->machines.empty();
    party->isLeaving = 1;
    if (active)
    {
        party->leaveReason = reason;
        NetMachine* const local = party->localMachine;
        NetMachine* const host = Common_util_8268C6B8(party);
        if (local->isHost)
        {
            const bool migrate = party->vf5() && SharedVf0_util_82695D20(party);
            NetMachine* const heir = migrate ? RemoteNetMachine_util_82695C68(local->hostMigration) : nullptr;
            if (migrate && heir && !heir->vf4())
            {
                for (auto it = party->links.begin(); it != party->links.end();)
                {
                    NetMachine* const link = it->second;
                    const bool release = link != heir;
                    if (!release)
                        SendLeave(party, reason, kOwnerLeaving, local->key, heir);
                    if (link->linkState != 2)
                        DropLink(link);
                    ++it;
                    if (release)
                        delete link;
                }
            }
            else
            {
                for (const auto& [key, link] : party->links)
                {
                    if (link->linkState == 2)
                        continue;
                    SendLeave(party, kHostLeftContext, kOwnerLeaving, local->key, link);
                    DropLink(link);
                }
            }
        }
        else
        {
            SendLeave(party, reason, kRequestLeaving, local->key, host);
            for (auto it = party->machines.begin(); it != party->machines.end();)
            {
                NetMachine* const machine = it->second;
                if (machine == local)
                {
                    ++it;
                    continue;
                }
                DropLink(machine->vf3());
                ++it;
                if (machine != host)
                    delete machine;
            }
        }
        local->vf8();
        Common_util_8268C098(party, kStateRemoving);
    }
    party->isLeaving = 0;
    return active;
}

// 0x82691AB0
bool SharedVf0_shared_82691AB0(MultiplayerSession* party, int32_t reason)
{
    if (party->state == kStateDeleting)
        return false;
    party->leaveReason = reason;
    party->isLeaving = 1;
    const int32_t mode = party->mode;
    if (party->session && (mode == kModeSystemLink || mode == kModeLive || mode == kModeLocal))
    {
        for (auto it = party->links.begin(); it != party->links.end();)
        {
            NetMachine* const link = it->second;
            ++it;
            if (link->linkState != 2)
                DropLink(link);
            delete link;
        }
        delete party->localMachine;
        party->localMachine = nullptr;
        party->knownKeys.clear();
        party->keysToActivate.clear();
        party->deletedObjects.clear();
        party->session->vf8();
        Common_util_8268C098(party, kStateDeleting);
    }
    party->isLeaving = 0;
    return true;
}

// 0x82691C80
void Common_util_82691C80(MultiplayerSession* party, bool rankedMatch, bool socialMatch, bool isHosting, int32_t localPlayers, int32_t totalPlayers,
                          const MatchSlots* slots, bool isForced)
{
    party->localPlayers = localPlayers;
    party->totalPlayers = totalPlayers;
    Common_util_helper_82681000(party->netObjects);
    party->session->isRankedMatch = rankedMatch;
    for (uint32_t user = 0; user < kUserCount; ++user)
    {
        if (j_XamUserGetSigninState(user))
            SharedVf0_util_826EFDE0(user, kGameContext, !rankedMatch);
    }
    party->session->isSocialMatch = socialMatch;
    party->nextMachineKey = 1;
    PartyClock& clock = party->clock;
    clock.lastAskTime = 0;
    clock.offset = 0;
    clock.pendingCorrection = 0;
    clock.lastFoldTime = 0;
    clock.isSynced = 0;
    clock.lastTime = 0;
    if (isHosting)
        clock.isSynced = 1;
    party->isLeaveWanted = 0;
    party->wantedLeaveReason = 0;
    party->slots.hasSlots = 0;
    party->slots.publicSlotsTaken = 0;
    party->slots.privateSlotsTaken = 0;
    party->slots.publicSlots = slots->publicSlots;
    party->slots.privateSlots = slots->privateSlots;
    party->slots.hasSlots = slots->privateSlots + slots->publicSlots != 0;
    party->isJoinForced = isForced;
}

// 0x8268D818
bool LiveCreateMatch(MultiplayerSession* party, int32_t user, int32_t players, bool rankedMatch, bool socialMatch, bool flag2, bool flag4,
                     bool flag8, bool flag10, bool flag20, bool flag200, bool flag400, uint32_t publicSlots,
                     uint32_t privateSlots, bool constantFlags, uint8_t variableFlags)
{
    MatchSlots slots;
    slots.hasSlots = publicSlots + privateSlots != 0;
    slots.publicSlots = publicSlots;
    slots.privateSlots = privateSlots;
    party->usesPeerNetwork = flag20;
    const bool ready = party->mode == kModeLive && party->session && g_currentNetworkSettings->hasAddress == 1 &&
                       !party->state && slots.hasSlots;
    if (!ready)
    {
        // The Xbox builds the party's state text here and drops it.
        NetworkState_8268D2F0(party, "ERROR: LiveCreateMatch() FAILED");
        return false;
    }
    Common_util_82691C80(party, rankedMatch, socialMatch, true, players, players, &slots, false);
    party->session->vf2(user, flag2, flag4, flag8, flag10, flag20, false, flag200, flag400, party->slots.publicSlots,
                       party->slots.privateSlots, constantFlags, variableFlags);
    Common_util_8268C098(party, kStateCreating);
    return true;
}

// 0x8269E938
bool LocalCreateMatch(MultiplayerSession* party, int32_t players, uint32_t publicSlots, bool constantFlags, uint8_t variableFlags)
{
    MatchSlots slots;
    slots.hasSlots = publicSlots != 0;
    slots.publicSlots = publicSlots;
    slots.privateSlots = 0;
    const bool ready = party->mode == kModeLocal && party->session && !party->state && slots.hasSlots;
    if (!ready)
    {
        NetworkState_8268D2F0(party, "ERROR: LocalCreateMatch() FAILED");
        return false;
    }
    Common_util_82691C80(party, false, false, true, players, players, &slots, false);
    party->session->vf6(constantFlags, variableFlags);
    Common_util_8268C098(party, kStateCreating);
    return true;
}

// 0x8269EBA0. The match takes the title's address from the network settings.
bool SyslinkCreateMatch(MultiplayerSession* party, int32_t user, int32_t players, uint32_t publicSlots, uint32_t privateSlots,
                        bool constantFlags, uint8_t variableFlags)
{
    MatchSlots slots;
    slots.hasSlots = publicSlots + privateSlots != 0;
    slots.publicSlots = publicSlots;
    slots.privateSlots = privateSlots;
    const bool ready = party->mode == kModeSystemLink && party->session && g_currentNetworkSettings->hasAddress == 1 &&
                       !party->state && slots.hasSlots;
    if (!ready)
    {
        NetworkState_8268D2F0(party, "ERROR: SyslinkCreateMatch() FAILED");
        return false;
    }
    Common_util_82691C80(party, false, false, true, players, players, &slots, false);
    LiveSession* const session = party->session;
    session->wantsCreate = 1;
    session->wantsJoin = 0;
    session->userIndex = user;
    session->wantedMode = kSessionSystemLink;
    session->joinHostAddress = g_currentNetworkSettings->address;
    session->constantFlags = constantFlags;
    session->wantedPublicSlots = kSystemLinkSlots;
    session->wantedPrivateSlots = 0;
    session->variableFlags = variableFlags;
    LiveSession_util(session);
    Common_util_8268C098(party, kStateCreating);
    return true;
}

// 0x826926F8. A Live match goes through the session's vf3; a system link one is asked for by hand.
bool SharedVf0_util_826926F8(MultiplayerSession* party, int32_t user, int32_t localPlayers, int32_t totalPlayers, int32_t heldSlotId,
                             const XnKid* id, const XnKey* key, const XnAddr* host, bool rankedMatch, bool socialMatch, bool live,
                             bool flag2, bool flag4, bool flag8, bool flag10, bool flag100, bool flag200,
                             bool flag400, const MatchSlots* slots, uint8_t constantFlags, uint8_t variableFlags, bool isForced)
{
    Common_util_82691C80(party, rankedMatch, socialMatch, false, localPlayers, totalPlayers, slots, isForced);
    party->usesPeerNetwork = 1;
    LiveSession* const session = party->session;
    if (live)
    {
        session->vf3(user, id, key, host, flag2, flag4, flag8, flag10, true, flag100, flag200, flag400,
                     party->slots.publicSlots, party->slots.privateSlots, constantFlags, variableFlags);
    }
    else
    {
        session->wantsCreate = 0;
        session->wantsJoin = 1;
        session->userIndex = user;
        session->wantedMode = kSessionSystemLink;
        session->joinSessionId = *id;
        session->joinSessionKey = *key;
        session->joinHostAddress = *host;
        session->wantedPrivateSlots = 0;
        session->wantedPublicSlots = kSystemLinkSlots;
        session->constantFlags = constantFlags;
        session->variableFlags = variableFlags;
        LiveSession_util(session);
    }
    Common_util_8268C098(party, kStateCreating);
    party->heldSlotId = heldSlotId;
    return true;
}

// 0x82692860
bool SharedVf0_util_82692860(MultiplayerSession* party, int32_t user, int32_t localPlayers, int32_t totalPlayers, int32_t heldSlotId,
                             const XnKid* id, const XnKey* key, const XnAddr* host, bool rankedMatch, bool socialMatch, bool live,
                             bool flag2, bool flag4, bool flag8, bool flag10, bool flag100, bool flag200,
                             bool flag400, const MatchSlots* slots, uint8_t constantFlags, uint8_t variableFlags, bool isForced)
{
    const int32_t mode = party->mode;
    const bool ready = (mode == kModeLive || mode == kModeSystemLink) && !party->state && party->session &&
                       !party->session->state && static_cast<uint32_t>(user) < 4 && localPlayers &&
                       static_cast<uint32_t>(totalPlayers) >= static_cast<uint32_t>(localPlayers) && slots->hasSlots == 1;
    if (!ready)
        return false;
    return SharedVf0_util_826926F8(party, user, localPlayers, totalPlayers, heldSlotId, id, key, host, rankedMatch, socialMatch, live, flag2, flag4,
                                   flag8, flag10, flag100, flag200, flag400, slots, constantFlags, variableFlags, isForced);
}

// 0x826924D8. Joins the match when the party is idle in its mode, the match is of that mode and the slots fit.
bool Group824AD130_826924D8(MultiplayerSession* party, const std::shared_ptr<FoundMatch>* match, int32_t user,
                            uint32_t localPlayers, uint32_t players, bool gameTypeZero, const MatchSlots* slots,
                            bool constantFlags, uint8_t variableFlags)
{
    const int32_t mode = party->mode;
    const bool ready = (mode == kModeLive || mode == kModeSystemLink) && !party->state && party->session &&
                       !party->session->state && localPlayers && players && players >= localPlayers &&
                       slots->hasSlots == 1;
    const FoundMatch* const found = match->get();
    if (mode == kModeSystemLink)
    {
        if (found->isLive != 0)
            return false;
    }
    else if (mode != kModeLive || found->isLive != 1)
    {
        return false;
    }
    uint32_t gameType = 1;
    FoundMatch_FindGameTypeContext(found, &gameType);
    const bool zero = gameType == 0;
    const bool liveNonZero = mode == kModeLive && !zero;
    if (!ready)
        return false;
    return SharedVf0_util_826926F8(party, user, static_cast<int32_t>(localPlayers), static_cast<int32_t>(players), 0,
                                   reinterpret_cast<const XnKid*>(found->sessionId.data()), &found->sessionKey, &found->host,
                                   zero, liveNonZero, found->isLive == 1, false, true, true, gameTypeZero, false, false,
                                   true, slots, constantFlags, variableFlags, false);
}

// 0x8268D2F0
std::string NetworkState_8268D2F0(const MultiplayerSession* party, const std::string& title)
{
    std::ostringstream text;
    text << "NetworkState" " (" << title << "):" << std::endl;
    text << "\tGame type is set to ModeType: " << kModeTypes[party->mode] << std::endl;
    const int32_t state = party->state;
    text << "\tConnection state set to " << static_cast<long>(state) << " '" << kConnectionStates[state] << "'"
         << std::endl;
    text << "\tTime created = " << static_cast<double>(party->createTime) << std::endl;
    text << "\tIn debug mode = '" << (g_currentNetworkSettings->isDebugMode != 0) << "'" << std::endl;
    text << "\tNum generic machines = " << static_cast<long>(party->machines.size()) << std::endl;
    text << "\tTODO - more info about generic machines???" << std::endl;
    text << "\tCheck value = " << static_cast<unsigned long long>(party->checkValue) << std::endl;
    text << "\tBroad cast net id = " << static_cast<long>(party->broadcastId) << std::endl;
    text << "\tNum Recently received syslink searches = " << static_cast<long>(party->recentSearches.size()) << std::endl;
    text << "\tXOMatch = '" << (party->session ? "something" : "NULL") << "'" << std::endl;
    text << "\tTitle address exists = '" << (g_currentNetworkSettings->hasAddress != 0) << "'" << std::endl;
    return text.str();
}

// 0x82695E80
void RemoteNetMachine_util_helper(MultiplayerSession* party, bool isHost)
{
    if (isHost)
    {
        int32_t highest = 0;
        for (const auto& [key, machine] : party->machines)
        {
            if (machine->key > highest)
                highest = machine->key;
        }
        party->nextMachineKey = highest + 10;
    }
    party->vf3(isHost);
}

// 0x82695C68
NetMachine* RemoteNetMachine_util_82695C68(HostMigration* migration)
{
    for (const auto& [key, machine] : migration->party->machines)
    {
        if (!machine->isHost)
            return machine;
    }
    return nullptr;
}

// 0x82695B98
void RemoteNetMachine_util_82695B98(HostMigration* migration, bool isHeirReady, bool hostLeft)
{
    NetField1_WriteField(migration->machine->fields->migrationState(), isHeirReady ? 1 : 0, 1);
    NetField1_WriteField(migration->machine->fields->migrationState(), hostLeft ? 1 : 0, 2);
}

// 0x82695C10
void SharedVf0_util_82695C10(HostMigration* migration, uint32_t state)
{
    NetField1_WriteField(migration->machine->fields->migrationState(), state, 0);
    migration->stateTime = SystemClock_GetInstance()->GetMilliseconds();
}

// 0x826BAFF8
bool RemoteNetMachine_util_826BAFF8(HostMigration* migration, bool hostLeft)
{
    MultiplayerSession* const party = migration->party;
    if (!party->vf5() || !SharedVf0_util_82695D20(party) ||
        NetField1_ReadField(migration->machine->fields->migrationState(), 0))
        return false;
    const NetMachine* const local = party->localMachine;
    if (local && local->isHost)
        return false;
    NetMachine* const heir = RemoteNetMachine_util_82695C68(migration);
    migration->hostLeft = 0;
    if (heir)
    {
        migration->heirKey = heir->key;
        RemoteNetMachine_util_82695B98(migration, false, false);
        migration->hostLeft = hostLeft;
        RemoteNetMachine_util_helper(party, heir->vf4());
        SharedVf0_util_82695C10(migration, kMigrationPicked);
    }
    else
    {
        RemoteNetMachine_util_helper(party, false);
        SharedVf0_util_82695C10(migration, kMigrationFailed);
    }
    return true;
}

// 0x826773C0
void SharedVf0_shared_826773C0(MultiplayerSession* party, bool isDone)
{
    party->machineCodec->vf4(party, isDone);
    party->objectCodec->vf4(party, isDone);
}

// 0x82688A20
void SharedVf0_util_helper_82688A20(MultiplayerSession* party, NetMachine* old, NetMachine* heir)
{
    old->isHost = 0;
    heir->isHost = 1;
    SharedVf0_shared_826773C0(party, false);
    for (const auto& [key, link] : party->links)
    {
        if (link->linkState != kLinkLeft)
            link->isLossReported = 0;
    }
    if (heir->vf5())
        JoinReplyMsg_util_8269ED90(&party->clock, true);
}

// 0x82695E10
void SharedVf0_shared_82695E10(HostMigration* migration, const XnKid* id, const XnKey* key)
{
    NetField* const field = migration->machine->fields->migrationSession();
    NetField25_WriteBytes(field, 1, id, sizeof(*id));
    NetField25_WriteBytes(field, 2, key, sizeof(*key));
    SharedVf0_shared_826960D0(field, 1);
}

// 0x826BB128
void SharedVf0_util_helper_826BB128(HostMigration* migration)
{
    MultiplayerSession* const party = migration->party;
    NetMachine* const heir =
        SharedVf0_util_82695D20(party) ? Common_util_8268C3F0(party, migration->heirKey) : nullptr;
    if (!heir)
    {
        SharedVf0_util_82695C10(migration, kMigrationFailed);
        return;
    }
    // The Xbox reads the old host without checking there is one.
    NetMachine* const old = Common_util_8268C6B8(party);
    SharedVf0_util_helper_82688A20(party, old, heir);
    NetMachine* const link = old->vf3();
    if (link->linkState != kLinkLeft)
        DropLink(link);
    delete link;
    SharedVf0_util_82695C10(migration, kMigrationHostDropped);
}

// 0x826BB230
void SharedVf0_util_helper_826BB230(HostMigration* migration, uint32_t elapsed)
{
    MultiplayerSession* const party = migration->party;
    NetMachine* const heir =
        SharedVf0_util_82695D20(party) ? Common_util_8268C3F0(party, migration->heirKey) : nullptr;
    if (!heir)
    {
        SharedVf0_util_82695C10(migration, kMigrationFailed);
        return;
    }
    LiveSession* const session = party->session;
    if (heir->vf4())
    {
        if (party->mode == kModeSystemLink)
        {
            RemoteNetMachine_util_82695B98(migration, true, migration->hostLeft);
            SharedVf0_shared_82695E10(migration, &session->sessionInfo.sessionId, &session->sessionInfo.sessionKey);
            SharedVf0_util_82695C10(migration, kMigrationMoved);
            return;
        }
        if (party->mode == kModeLive && MigrateSession(session, session->userIndex, XSessionInfo{}, true))
        {
            RemoteNetMachine_util_82695B98(migration, true, migration->hostLeft);
            SharedVf0_util_82695C10(migration, kMigrationMigrating);
            return;
        }
        SharedVf0_util_82695C10(migration, kMigrationFailed);
        return;
    }
    if (heir->peerId >= 0)
    {
        const NetPeer* const peer = Network_FindPeer(static_cast<uint32_t>(heir->peerId));
        if (peer && peer->relayPeer != -1)
        {
            SharedVf0_util_82695C10(migration, kMigrationFailed);
            return;
        }
    }
    if (NetField1_ReadField(heir->fields->migrationState(), 1))
        SharedVf0_util_82695C10(migration, kMigrationHeirReady);
    else if (elapsed > kHeirWaitMs)
        SharedVf0_util_82695C10(migration, kMigrationFailed);
}

// 0x826BB430
void SharedVf0_util_helper_826BB430(HostMigration* migration, uint32_t elapsed)
{
    MultiplayerSession* const party = migration->party;
    NetMachine* const heir =
        SharedVf0_util_82695D20(party) ? Common_util_8268C3F0(party, migration->heirKey) : nullptr;
    if (!heir)
    {
        SharedVf0_util_82695C10(migration, kMigrationFailed);
        return;
    }
    LiveSession* const session = party->session;
    NetMachine* const link = heir->vf3();
    const uint32_t state = NetField1_ReadField(link->fields->migrationState(), 0);
    if (state == kMigrationMigrating)
    {
        if (elapsed > kHeirWaitMs)
            SharedVf0_util_82695C10(migration, kMigrationFailed);
        return;
    }
    if (state != kMigrationMoved)
    {
        SharedVf0_util_82695C10(migration, kMigrationFailed);
        return;
    }
    NetField* const field = link->fields->migrationSession();
    uint8_t bytes[0x50];
    field->vf15(bytes);
    BitStream stream{0, 0, bytes, 25, bytes, 25};
    if (!BitStream_ReadBits(&stream, 1))
    {
        if (elapsed > kSessionWaitMs)
            SharedVf0_util_82695C10(migration, kMigrationFailed);
        return;
    }
    XnKid id;
    XnKey key;
    SharedVf0_util_helper_826BBC10(field, 1, &id, sizeof(id));
    SharedVf0_util_helper_826BBC10(field, 2, &key, sizeof(key));
    if (party->mode == kModeSystemLink)
    {
        if (std::memcmp(&session->sessionInfo.sessionId, &id, sizeof(id)) == 0 &&
            std::memcmp(&session->sessionInfo.sessionKey, &key, sizeof(key)) == 0)
        {
            SharedVf0_util_82695C10(migration, kMigrationMoved);
            return;
        }
    }
    else if (party->mode == kModeLive)
    {
        XSessionInfo info;
        info.sessionId = id;
        std::memcpy(&info.hostAddress, link->address, sizeof(info.hostAddress));
        info.sessionKey = key;
        SharedVf0_shared_8266F4F8(&session->sessionInfo.sessionId, &info.sessionId);
        if (MigrateSession(session, kNoUser, info, false))
        {
            SharedVf0_util_82695C10(migration, kMigrationJoining);
            return;
        }
    }
    SharedVf0_util_82695C10(migration, kMigrationFailed);
}

// 0x826BB710. The new host waits for every link to reach the new session, then tells the others of any that didn't.
void SharedVf0_util_helper_826BB710(HostMigration* migration, uint32_t elapsed)
{
    MultiplayerSession* const party = migration->party;
    NetMachine* const heir =
        SharedVf0_util_82695D20(party) ? Common_util_8268C3F0(party, migration->heirKey) : nullptr;
    if (!heir)
    {
        SharedVf0_util_82695C10(migration, kMigrationFailed);
        return;
    }
    if (!heir->vf4())
    {
        if (!NetField1_ReadField(heir->fields->migrationState(), 0))
        {
            SharedVf0_shared_826773C0(party, true);
            party->vf4(true);
            SharedVf0_util_82695C10(migration, kMigrationIdle);
        }
        else if (elapsed > kHeirWaitMs)
        {
            SharedVf0_util_82695C10(migration, kMigrationFailed);
        }
        return;
    }
    std::vector<NetMachine*> behind;
    behind.reserve(party->links.size());
    for (const auto& [key, link] : party->links)
    {
        if (!link->fields || NetField1_ReadField(link->fields->migrationState(), 0) != kMigrationMoved)
            behind.push_back(link);
    }
    if (!behind.empty())
    {
        if (elapsed < kStragglerWaitMs)
            return;
        for (NetMachine* const link : behind)
        {
            if (link->linkState == kLinkLeft)
                continue;
            for (const auto& [key, other] : party->links)
                SendLeave(party, kMigrationLeaveContext, kTellOfLeave, link->key, other);
            DropLink(link);
        }
    }
    SharedVf0_shared_826773C0(party, true);
    NetField* const field = migration->machine->fields->migrationSession();
    SharedVf0_shared_826960D0(field, 0);
    static const XnKid kNoId{};   // unk_821657FC
    static const XnKey kNoKey{};  // unk_8200E9E8
    NetField25_WriteBytes(field, 1, &kNoId, sizeof(kNoId));
    NetField25_WriteBytes(field, 2, &kNoKey, sizeof(kNoKey));
    party->vf4(true);
    SharedVf0_util_82695C10(migration, kMigrationIdle);
}

// 0x826958D8
bool SharedVf0_util_helper_826958D8(HostMigration* migration)
{
    if (migration->machine->state != 1)
        return false;
    const auto elapsed =
        static_cast<uint32_t>(SystemClock_GetInstance()->GetMilliseconds() - migration->stateTime);
    MultiplayerSession* const party = migration->party;
    if (MigrationState(migration) && MigrationState(migration) != kMigrationFailed &&
        !SharedVf0_util_82695D20(party))
        SharedVf0_util_82695C10(migration, kMigrationFailed);
    switch (MigrationState(migration))
    {
    case kMigrationIdle:
    {
        NetMachine* const heir = RemoteNetMachine_util_82695C68(migration);
        if (!heir || !heir->vf5())
            break;
        const NetMachine* const link = heir->vf3();
        if (link->linkState == 1 && NetField1_ReadField(link->fields->migrationState(), 2) &&
            !RemoteNetMachine_util_826BAFF8(migration, true))
        {
            party->mustLeave = 1;
            party->pendingLeaveReason = kNoHostAlert;
        }
        break;
    }
    case kMigrationPicked:
        SharedVf0_util_helper_826BB128(migration);
        break;
    case kMigrationHostDropped:
        SharedVf0_util_helper_826BB230(migration, elapsed);
        break;
    case kMigrationMigrating:
    {
        if (!SharedVf0_util_82695D20(party))
        {
            SharedVf0_util_82695C10(migration, kMigrationFailed);
            break;
        }
        LiveSession* const session = party->session;
        if (session->isMigrating)
            break;
        if (session->hasMigrated)
        {
            SharedVf0_shared_82695E10(migration, &session->sessionInfo.sessionId, &session->sessionInfo.sessionKey);
            SharedVf0_shared_8266F4F8(&session->oldSessionInfo.sessionId, &session->sessionInfo.sessionId);
            SharedVf0_util_82695C10(migration, kMigrationMoved);
        }
        else
        {
            SharedVf0_util_82695C10(migration, kMigrationFailed);
        }
        break;
    }
    case kMigrationHeirReady:
        SharedVf0_util_helper_826BB430(migration, elapsed);
        break;
    case kMigrationJoining:
    {
        if (!SharedVf0_util_82695D20(party))
        {
            SharedVf0_util_82695C10(migration, kMigrationFailed);
            break;
        }
        const LiveSession* const session = party->session;
        if (!session->isMigrating)
            SharedVf0_util_82695C10(migration, session->hasMigrated ? kMigrationMoved : kMigrationFailed);
        break;
    }
    case kMigrationMoved:
        SharedVf0_util_helper_826BB710(migration, elapsed);
        break;
    default:
        break;
    }
    if (MigrationState(migration) != kMigrationFailed)
        return false;
    party->vf4(false);
    return true;
}

// 0x826AE4C0
void LeaveGameMsg_c_vf27_helper(MultiplayerSession* party, int32_t peer, uint32_t type, int32_t uid, int32_t context)
{
    NetMachine* const sender = Common_util_8268C338(party, peer);
    NetMachine* const about = Common_util_8268C3F0(party, static_cast<uint32_t>(uid));
    switch (type)
    {
    case kOwnerLeaving:
    {
        // The Xbox reads the host's key without checking there is one.
        if (uid != Common_util_8268C6B8(party)->key && Common_util_8268C6B8(party)->key != -1)
            return;
        if (party->isMatchOver)
            return;
        NetMachine* const local = party->localMachine;
        if (!local || local->state != 1 || !RemoteNetMachine_util_826BAFF8(local->hostMigration, true))
        {
            party->pendingLeaveReason = kHostLeftAlert;
            party->mustLeave = 1;
        }
        return;
    }
    case kRequestLeaving:
        if (!party->localMachine->isHost || sender->vf3()->linkState == 2)
            return;
        for (const auto& [key, link] : party->links)
        {
            if (link != sender)
                SendLeave(party, context, kTellOfLeave, sender->key, link);
        }
        DropLink(sender->vf3());
        SendLeave(party, context, kReplyAck, sender->key, sender);
        return;
    case kReplyAck:
        sender->isLeaveAcked = 1;
        return;
    case kTellOfLeave:
        if (!about)
        {
            party->knownKeys.insert(uid);
            return;
        }
        if (about->vf4())
        {
            party->pendingLeaveReason = context;
            party->mustLeave = 1;
        }
        else if (!party->isMatchOver)
        {
            DropLink(about->vf3());
            delete about;
        }
        return;
    default:
        return;
    }
}
