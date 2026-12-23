#include <cstdint>
#include <deque>
#include <random>
#include <sstream>
#include <stdexcept>
#include <string>

#include "core/bit_stream.h"
#include "core/system_clock.h"
#include "game/live_search.h"
#include "game/live_session.h"
#include "game/multiplayer.h"
#include "game/net_message.h"
#include "game/network.h"
#include "libraries/xnet.h"

namespace
{
constexpr int32_t kJoinMsgType = 4;
constexpr int32_t kMachineActive = 1; // a machine's state
constexpr uint32_t kMaxMachineKey = 0xFFFF;
constexpr int32_t kJoinResendMilliseconds = 1000;
constexpr int32_t kNameBufferSize = 256;

// The party's connection states.
constexpr int32_t kStateNone = 0;
constexpr int32_t kStateCreating = 1;  // CONNECTION_STATE_FULL_CREATING_SESSION_OBJECT
constexpr int32_t kStateToOwner = 2;   // CONNECTION_STATE_FULL_CONNECTING_TO_OWNER
constexpr int32_t kStateToOthers = 3;  // CONNECTION_STATE_FULL_CONNECTING_TO_OTHERS
constexpr int32_t kStateGlobalObj = 4; // CONNECTION_STATE_FULL_WAITING_FOR_GLOBAL_NET_OBJ
constexpr int32_t kStateConnected = 5; // CONNECTION_STATE_FULL_CONNECTED
constexpr int32_t kStateRemoving = 6;  // CONNECTION_STATE_FULL_REMOVING_REMOTES
constexpr int32_t kStateDeleting = 7;  // CONNECTION_STATE_FULL_DELETING_SESSION_OBJECT

// LiveSession's states.
constexpr int32_t kSessionNone = 0;
constexpr int32_t kSessionHosting = 2;
constexpr int32_t kSessionJoined = 4;

// kPartyTimeouts's timeouts.
constexpr int32_t kTimeoutJoinNoReply = 4;
constexpr int32_t kTimeoutJoinOthers = 5;
constexpr int32_t kTimeoutGlobalObj = 8;
constexpr int32_t kTimeoutLeaveRequest = 10;

// Leave reasons.
constexpr int32_t kLeaveNoSession = 1;
constexpr int32_t kLeaveHostFailed = 6;
constexpr int32_t kLeaveJoinFailed = 7;
constexpr int32_t kLeaveJoinNoReply = 17;
constexpr int32_t kLeaveJoinOthers = 18;
constexpr int32_t kLeaveGlobalObj = 19;

constexpr int32_t kConnectionOk = 2; // SyncMachinesMsg_c's SMM_CONNECTION_OK
constexpr int32_t kConnectLost = 3;  // XNET_CONNECT_STATUS_LOST
constexpr int32_t kModeLive = 2;     // the party's mode

bool IsLocalHost(const MultiplayerSession* party)
{
    return party->localMachine && party->localMachine->isHost;
}

bool TimedOut(const MultiplayerSession* party, int32_t kind)
{
    return SharedVf0_util_helper_8268C118(party, SharedVf0_util_helper_826A2C50(kind));
}

// Inlined twice: a Live party makes the service probe, letting the reference go at once.
void ProbeService(const MultiplayerSession* party)
{
    if (party->mode == kModeLive)
        QosProbeManager_FindOrCreateServiceProbe(SharedVf0_util_82252B38());
}
} // namespace

// 0x826B6480
SessionArbitration::SessionArbitration(MultiplayerSession* party) : party(party), state(0), stateTime(0)
{
}

// 0x826B6670
// 0x826B64F0 is its deleting form.
SessionArbitration::~SessionArbitration() = default;

// 0x8268E950
LocalNetMachine::LocalNetMachine(MultiplayerSession* party, int32_t peer, uint32_t slot, int32_t key, int32_t players,
                             const std::string& name)
    : NetMachine(party, peer, slot, key, players, name)
{
    party->localMachine = this;
    auto* const migration = new HostMigration{};
    migration->stateTime = 0;
    migration->heirKey = -1;
    migration->party = party;
    migration->machine = this;
    migration->hostLeft = 0;
    hostMigration = migration;
}

// 0x8268EA40
// 0x8268E9E8 is its deleting form.
LocalNetMachine::~LocalNetMachine()
{
    if (state == kMachineActive)
    {
        --party->localActiveCount;
        NetMachine::vf8();
    }
    delete hostMigration;
    hostMigration = nullptr;
    party->localMachine = nullptr;
}

// 0x8268EAD0
void LocalNetMachine::vf7()
{
    ++party->localActiveCount;
    NetMachine::vf7();
}

// 0x8268EAE8
void LocalNetMachine::vf8()
{
    --party->localActiveCount;
    NetMachine::vf8();
}

// 0x8268EB00
bool LocalNetMachine::vf9(NetMachine* other)
{
    return other == this || other->vf2()->isReachable;
}

// 0x826872E8
// 0x82687378 is its deleting form.
JoinMsg_c::~JoinMsg_c() = default;

// 0x826B6860
int32_t JoinMsg_c::vf1()
{
    return kJoinMsgType;
}

// 0x826B6C00
void JoinMsg_c::vf20(BitStream* stream)
{
    BitStream_WriteBits(stream, protocolVersion, 16);
    BitStream_WriteBytes(stream, &joinNumber, sizeof(joinNumber));
    const bool local = static_cast<uint32_t>(localPlayers) > 1;
    BitStream_WriteBits(stream, local, 1);
    if (local)
        BitStream_WriteBits(stream, static_cast<uint32_t>(localPlayers - 1), 2);
    const bool total = localPlayers != totalPlayers;
    BitStream_WriteBits(stream, total, 1);
    if (total)
        BitStream_WriteBits(stream, static_cast<uint32_t>(totalPlayers - 1), 4);
    const bool slot = heldSlotId != 0;
    BitStream_WriteBits(stream, slot, 1);
    if (slot)
        BitStream_WriteBits(stream, static_cast<uint32_t>(heldSlotId), 4);
    BitStream_WriteBits(stream, joinerParty, 8);
    BitStream_WriteBits(stream, hostParty, 8);
    BitStream_WriteBits(stream, constantFlags != 0, 1);
    if (constantFlags)
        BitStream_WriteBits(stream, constantFlags, 8);
    BitStream_WriteBits(stream, variableFlags != 0, 1);
    if (variableFlags)
        BitStream_WriteBits(stream, variableFlags, 8);
    const bool named = !joinerName.empty();
    BitStream_WriteBits(stream, named, 1);
    if (named)
        BitStream_WriteCString(stream, joinerName.c_str());
    BitStream_WriteBits(stream, isForced != 0, 1);
}

// 0x826B6868. One of another protocol version empties the stream.
void JoinMsg_c::vf21(BitStream* stream)
{
    protocolVersion = BitStream_ReadBitsOrZero(stream, 16);
    if (protocolVersion != g_currentNetworkSettings->protocolVersion)
    {
        isVersionMatched = 0;
        stream->bitOffset = 0;
        stream->byteOffset = stream->size;
        return;
    }
    isVersionMatched = 1;
    BitStream_ReadBytes(stream, &joinNumber, sizeof(joinNumber));
    localPlayers = BitStream_ReadBool(stream) ? static_cast<int32_t>(BitStream_ReadBitsOrZero(stream, 2)) + 1 : 1;
    totalPlayers = BitStream_ReadBool(stream) ? static_cast<int32_t>(BitStream_ReadBitsOrZero(stream, 4)) + 1 : localPlayers;
    heldSlotId = BitStream_ReadBool(stream) ? static_cast<int32_t>(BitStream_ReadBitsOrZero(stream, 4)) : 0;
    joinerParty = BitStream_ReadBitsOrZero(stream, 8);
    hostParty = BitStream_ReadBitsOrZero(stream, 8);
    constantFlags = BitStream_ReadBool(stream) ? static_cast<uint8_t>(BitStream_ReadBitsOrZero(stream, 8)) : 0;
    variableFlags = BitStream_ReadBool(stream) ? static_cast<uint8_t>(BitStream_ReadBitsOrZero(stream, 8)) : 0;
    if (BitStream_ReadBool(stream))
    {
        char name[kNameBufferSize];
        BitStream_ReadCString(stream, name);
        joinerName.assign(name);
    }
    isForced = BitStream_ReadBool(stream);
}

// 0x826B6E00
std::string JoinMsg_c::vf24(int32_t)
{
    std::ostringstream text;
    text << "JoinMsg_c - join number {" << joinNumber << "}, joiner's net inst id {" << static_cast<unsigned long>(joinerParty)
         << "}, host's net inst id {" << static_cast<unsigned long>(hostParty) << "}, num local players {"
         << static_cast<unsigned long>(localPlayers) << "}, num total players {" << static_cast<unsigned long>(totalPlayers)
         << "}, game constant flags {" << static_cast<char>(constantFlags) << "}, game variable flags {"
         << static_cast<char>(variableFlags) << "}, name {" << joinerName << "}";
    return text.str();
}

// 0x826B67E8
bool JoinMsg_c::vf27()
{
    if (MultiplayerSession* const party = Common_util_826885D0(hostParty))
        JoinMsg_c_vf27_helper(party, peer, localPlayers, totalPlayers, heldSlotId, joinNumber, constantFlags, variableFlags, &joinerName, isForced);
    return true;
}

// 0x826885D0
MultiplayerSession* Common_util_826885D0(uint32_t index)
{
    return g_parties.at(index);
}

// 0x826883D0. The Xbox throws on an empty deque here too.
uint32_t JoinMsg_util_826883D0(MultiplayerSession* party)
{
    std::deque<uint32_t>& slots = party->freePeerSlots;
    if (slots.empty())
        throw std::out_of_range("invalid deque<T> subscript");
    const uint32_t slot = slots.front();
    slots.pop_front();
    return slot;
}

// 0x8268D558
std::string JoinReplyMsg_util_8268D558()
{
    static const std::string name;
    return name;
}

// 0x8268BCE0
bool UsesStr_unknown(MultiplayerSession* party, bool host)
{
    if (host)
    {
        const int32_t peer = JoinReplyMsg_util();
        const auto key = static_cast<uint32_t>(party->nextMachineKey);
        if (static_cast<uint32_t>(++party->nextMachineKey) > kMaxMachineKey)
            party->nextMachineKey = 1;
        if (Common_util_8268C3F0(party, key))
            return false;
        const uint32_t slot = JoinMsg_util_826883D0(party);
        if (Common_util_8268C498(party, slot))
            return false;
        new LocalNetMachine(party, peer, slot, static_cast<int32_t>(key), party->localPlayers, JoinReplyMsg_util_8268D558());
        party->localMachine->isHost = 1;
        party->localMachine->vf7();
        Common_util_8268C098(party, kStateGlobalObj);
        party->localPlayers = 0;
        party->totalPlayers = 0;
        return true;
    }

    const XSessionInfo& session = party->session->sessionInfo;
    NetMachine* const link =
        new RemoteNetMachine(party, true, &session.sessionId, 0xFFFFFFFF, -1, reinterpret_cast<const uint8_t*>(&session.hostAddress),
                          -1, "(unknown)");
    link->isHost = 1;

    std::random_device random;
    const uint64_t joinNumber = (static_cast<uint64_t>(random()) << 32) | random();

    auto* const message = new JoinMsg_c;
    message->isVersionMatched = 1;
    message->protocolVersion = g_currentNetworkSettings->protocolVersion;
    message->localPlayers = party->localPlayers;
    message->totalPlayers = party->totalPlayers;
    message->heldSlotId = party->heldSlotId;
    message->joinNumber = joinNumber;
    message->joinerParty = static_cast<uint32_t>(party->partyId);
    message->hostParty = static_cast<uint32_t>(party->partyId);
    message->joinerName = JoinReplyMsg_util_8268D558();
    message->constantFlags = party->session->constantFlags;
    message->variableFlags = party->session->variableFlags;
    message->isForced = party->isJoinForced;
    party->heldSlotId = 0;
    Common_util_823DF0A0(message, kJoinResendMilliseconds);
    Common_util_8269B890(party, message, Common_util_8268C608(link));
    Common_util_8268C098(party, kStateToOwner);
    party->totalPlayers = 0;
    party->joinNumber = joinNumber;
    return true;
}

// 0x8268C118
bool SharedVf0_util_helper_8268C118(const MultiplayerSession* party, float seconds)
{
    return party->stateTime + seconds < SystemClock_GetInstance()->GetSeconds();
}

// 0x826929F8
void SharedVf0_util_helper_826929F8(MultiplayerSession* party)
{
    delete party->arbitration;
    party->arbitration = nullptr;
    PartyClock& clock = party->clock;
    clock.lastAskTime = 0;
    clock.offset = 0;
    clock.pendingCorrection = 0;
    clock.lastFoldTime = 0;
    clock.isSynced = 0;
    clock.lastTime = 0;
    party->isMatchOver = 0;
}

// 0x821D02A8. In state 6 the Xbox reads the host of a party that isn't host without checking there is one.
void SharedVf0_util_helper_821D02A8(MultiplayerSession* party)
{
    switch (party->state)
    {
    case kStateCreating:
        switch (party->session->state)
        {
        case kSessionNone:
            party->leaveReason = kLeaveNoSession;
            Common_util_8268C098(party, kStateDeleting);
            SharedVf0_util_helper_826929F8(party);
            Common_util_8268C098(party, kStateNone);
            return;
        case kSessionHosting:
            if (!UsesStr_unknown(party, true))
            {
                SharedVf0_shared_82691AB0(party, kLeaveHostFailed);
                return;
            }
            break;
        case kSessionJoined:
            if (!UsesStr_unknown(party, false))
            {
                SharedVf0_shared_82691AB0(party, kLeaveJoinFailed);
                return;
            }
            break;
        default:
            return;
        }
        party->arbitration = new SessionArbitration(party);
        return;

    case kStateToOwner:
        if (party->isLeaveWanted)
            SharedVf0_shared_82691AB0(party, party->wantedLeaveReason);
        else if (TimedOut(party, kTimeoutJoinNoReply))
            SharedVf0_shared_82691AB0(party, kLeaveJoinNoReply);
        return;

    case kStateToOthers:
        // Once no reply is awaited and every link asked has answered, the host hears the links are up.
        if (party->mustReportLinks && party->awaitedKeys.empty())
        {
            bool ready = true;
            for (const auto& [key, link] : party->links)
            {
                if (link->wasQueried && !link->isReachable)
                    ready = false;
            }
            if (ready)
            {
                party->mustReportLinks = 0;
                auto* const message = new SyncMachinesMsg_c;
                message->syncType = kConnectionOk;
                Common_util_823DF0A0(message, -1);
                Common_util_8269B890(party, message, Common_util_8268C608(Common_util_8268C6B8(party)));
            }
        }
        if (party->isLeaveWanted)
            SharedVf0_shared_82691AB0(party, party->wantedLeaveReason);
        else if (TimedOut(party, kTimeoutJoinOthers))
            SharedVf0_shared_82691AB0(party, kLeaveJoinOthers);
        return;

    case kStateGlobalObj:
        if (IsLocalHost(party))
        {
            Common_util_8268C098(party, kStateConnected);
            ProbeService(party);
            party->vf19();
            Common_util_8267BB18(party->globalObject);
        }
        else if (party->globalObject)
        {
            Common_util_8268C098(party, kStateConnected);
            ProbeService(party);
        }
        else if (TimedOut(party, kTimeoutGlobalObj))
        {
            SharedVf0_shared_82691AB0(party, kLeaveGlobalObj);
        }
        return;

    case kStateConnected:
        if (party->isLeaveWanted == 1)
            SharedVf0_util_82691E00(party, party->wantedLeaveReason);
        return;

    case kStateRemoving:
    {
        // Done once the leave request timed out, or every link (the host, for anyone else) acked it or is gone.
        bool done = TimedOut(party, kTimeoutLeaveRequest);
        if (!done && party->localMachine->isHost)
        {
            done = true;
            for (const auto& [key, link] : party->links)
                done = done && link->isLeaveAcked;
        }
        else if (!done)
        {
            NetMachine* const owner = Common_util_8268C6B8(party);
            done = owner->isLeaveAcked || Common_util_8268C608(owner) == -1 ||
                   NetDll_XNetGetConnectStatus_thunk(
                       Network_FindPeer(static_cast<uint32_t>(Common_util_8268C608(owner)))->socketAddress.address) ==
                       kConnectLost;
        }
        if (!done)
            return;
        for (auto it = party->machines.begin(); it != party->machines.end();)
        {
            NetMachine* const machine = it->second;
            ++it;
            delete machine;
        }
        party->localMachine = nullptr;
        party->knownKeys.clear();
        party->keysToActivate.clear();
        party->deletedObjects.clear();
        party->session->vf8();
        Common_util_8268C098(party, kStateDeleting);
        return;
    }

    case kStateDeleting:
        if (party->session->state == kSessionNone)
        {
            SharedVf0_util_helper_826929F8(party);
            Common_util_8268C098(party, kStateNone);
        }
        return;

    default:
        return;
    }
}
