#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

#include "core/bit_stream.h"
#include "core/memory.h"
#include "core/system_clock.h"
#include "game/live_search.h"
#include "game/live_session.h"
#include "game/multiplayer.h"
#include "game/net_message.h"
#include "game/network.h"
#include "libraries/xnet.h"

namespace
{
constexpr int32_t kLinkActive = 1;
constexpr int32_t kLinkLeft = 2;
constexpr int32_t kMachineActive = 1; // a machine's state

// The party's connection states.
constexpr int32_t kStateToOwner = 2;     // CONNECTION_STATE_FULL_CONNECTING_TO_OWNER
constexpr int32_t kStateToOthers = 3;    // CONNECTION_STATE_FULL_CONNECTING_TO_OTHERS
constexpr int32_t kStateGlobalObj = 4;   // CONNECTION_STATE_FULL_WAITING_FOR_GLOBAL_NET_OBJ
constexpr int32_t kStateConnected = 5;   // CONNECTION_STATE_FULL_CONNECTED
constexpr int32_t kStateRemoving = 6;    // CONNECTION_STATE_FULL_REMOVING_REMOTES
constexpr int32_t kStateDeleting = 7;    // CONNECTION_STATE_FULL_DELETING_SESSION_OBJECT

// Leave reasons at the party's pendingLeaveReason.
constexpr int32_t kLeaveSlotTaken = 2;
constexpr int32_t kLeaveSlotMismatch = 3;
constexpr int32_t kLeaveHostLost = 10;
constexpr int32_t kLeaveHostTimedOut = 11;

// kPartyTimeouts's timeouts.
constexpr int32_t kTimeoutOwnerRegen = 0;
constexpr int32_t kTimeoutOwner = 1;
constexpr int32_t kTimeoutNotOwnerReroute = 2;
constexpr int32_t kTimeoutNotOwner = 3;

constexpr int32_t kConnectPending = 1;   // XNET_CONNECT_STATUS_PENDING
constexpr int32_t kConnectConnected = 2; // XNET_CONNECT_STATUS_CONNECTED
constexpr int32_t kConnectLost = 3;      // XNET_CONNECT_STATUS_LOST
constexpr uint16_t kVdpPort = 1000;
constexpr uint16_t kAfInet = 2;

constexpr uint64_t kPingMilliseconds = 1000;
constexpr float kPingSeconds = 1.0f;
constexpr float kQueryReplySeconds = 45.0f;
constexpr uint32_t kMaxReconnects = 5;
constexpr float kReconnectSeconds = 5.0f;
constexpr uint32_t kRelayMinRoom = 8;
constexpr uint32_t kMaxRelayCount = 15;
constexpr int32_t kLossContext = 21; // the LeaveGameMsg_c context of a lost connection
constexpr int32_t kTellOfLeave = 3;  // MSGTYPE_OWNER_TELL_OF_LEAVE

// SyncMachinesMsg_c's types.
constexpr int32_t kReplySingleRemote = 0;
constexpr int32_t kReplyDoesntExist = 1;
constexpr int32_t kConnectionOk = 2;
constexpr int32_t kActivateMachine = 3;

constexpr int32_t kQueryRequest = 0;
constexpr int32_t kQueryResponse = 1;
const char* const kQueryTypes[2] = {"CONNECTION_QUERY_TYPE_REQUEST", "CONNECTION_QUERY_TYPE_RESPONSE"}; // off_82D89208
constexpr int32_t kQosComplete = 4; // LiveQosProbe::state
constexpr int32_t kQosAnswered = 1; // LiveQosProbe::result
constexpr uint32_t kDefaultLoad = 32;
constexpr uint32_t kMaxLoad = 127;
constexpr int32_t kErrorLostConnection = 0;

float Now()
{
    return SystemClock_GetInstance()->GetSeconds();
}

int32_t PeerOfAddress(const uint8_t* address, const XnKid* session)
{
    XnAddr xnAddr{};
    std::memcpy(&xnAddr, address, sizeof(xnAddr));
    uint32_t inAddr = 0;
    if (NetDll_XNetXnAddrToInAddr_thunk(&xnAddr, session, &inAddr))
        return -1;
    return Network_GetOrAddPeerByInAddr(&inAddr);
}

int32_t ConnectStatus(int32_t peer)
{
    return NetDll_XNetGetConnectStatus_thunk(Network_FindPeer(static_cast<uint32_t>(peer))->socketAddress.address);
}

void Activate(NetMachine* link)
{
    link->linkState = kLinkActive;
    link->vf7();
    link->linkStateTime = Now();
}
} // namespace

void* NetMachine::operator new(size_t size) noexcept
{
    return Mem_Alloc(static_cast<uint32_t>(size));
}

void NetMachine::operator delete(void* block)
{
    Mem_Free(block);
}

// 0x8268C180. The Xbox writes through null when the peer is gone.
NetMachine::NetMachine(MultiplayerSession* party, int32_t peer, uint32_t slot, int32_t key, int32_t players,
                             const std::string& name)
    : state(0), peerSlot(slot), key(key), playerCount(players), isHost(0), isLeaveAcked(0), peerId(peer), name(name), party(party)
{
    party->machines.insert({static_cast<uint32_t>(this->key), this});
    if (peerId != -1)
        *static_cast<MultiplayerSession**>(Network_FindPeer(static_cast<uint32_t>(peerId))->userData) = party;
    const float now = Now();
    lastReportTime = now;
    lastAckTime = now;
    lastHeardTime = now;
    unk20 = now;
}

// 0x8268C550
// 0x8268C2E0 is its deleting form.
NetMachine::~NetMachine()
{
    if (peerSlot != 0xFFFFFFFF)
        Common_util_helper_826882B8(party, peerSlot);
    if (peerId >= 0)
    {
        Network_RemovePeer(static_cast<uint32_t>(peerId));
        peerId = INT32_MIN;
    }
    party->machines.erase(static_cast<uint32_t>(key));
}

// 0x8268C830. The Xbox reads the host's state without checking there is one.
void NetMachine::vf7()
{
    const auto key = static_cast<uint32_t>(this->key);
    MultiplayerSession* const party = this->party;
    if (vf5())
    {
        NetMachine* const link = vf3();
        party->activeMachines.insert({key, this});
        party->activeLinks.insert({key, link});
    }
    else
    {
        party->activeMachines.insert({key, this});
    }
    fieldScope = new NetFieldScope{{}, static_cast<int32_t>(peerSlot), 0};
    party->vf18(this);
    fields->machine = this;
    NetMachine_util(fields, party->vf17(), fieldScope);
    if (isHost)
    {
        party->machineCodec->vf3(party, this);
        party->objectCodec->vf3(party, this);
    }
    else if (Common_util_8268C6B8(party)->state == kMachineActive)
    {
        fields->vf3(Common_util_8268C6B8(party));
    }
    party->machineCodec->vf6(party, this);
    party->objectCodec->vf6(party, this);
    NetMachine_vf7_helper(party, this);
    party->vf14(this);
    state = kMachineActive;
}

// 0x8268CA50
void NetMachine::vf8()
{
    MultiplayerSession* const party = this->party;
    party->vf15(this);
    for (NetVoiceRoute* route : party->voiceRoutes)
        NetMachine_vf8_helper(route, this);
    Common_util_82677560(party, this);
    delete fields;
    fields = nullptr;
    delete fieldScope;
    fieldScope = nullptr;
    const auto key = static_cast<uint32_t>(this->key);
    if (vf5())
    {
        party->activeMachines.erase(key);
        party->activeLinks.erase(key);
    }
    else
    {
        party->activeMachines.erase(key);
    }
    state = kLinkLeft;
}

// 0x82696A28
void NetMachine_vf7_helper(MultiplayerSession* party, NetMachine* machine)
{
    for (NetVoiceRoute* route : party->voiceRoutes)
    {
        VoiceRouteMachine entry{};
        entry.machine = machine;
        NetMachine_util_826C1AD0(&entry, route->party->isMatchOver ? 16 : 3);
        route->machines.push_back(entry);
        NetMachine_util_826B1A58(route);
    }
}

// 0x826B1780
void NetMachine_vf8_helper(NetVoiceRoute* route, NetMachine* machine)
{
    auto& entries = route->machines;
    const auto it = std::find_if(entries.begin(), entries.end(),
                                 [machine](const VoiceRouteMachine& entry) { return entry.machine == machine; });
    if (it != entries.end())
        entries.erase(it);
    NetMachine_util_826B1A58(route);
}

// 0x826882B8
void Common_util_helper_826882B8(MultiplayerSession* party, uint32_t slot)
{
    std::deque<uint32_t>& slots = party->freePeerSlots;
    if (std::find(slots.begin(), slots.end(), slot) == slots.end())
        slots.push_back(slot);
}

// 0x82688498
void JoinReplyMsg_util_82688498(MultiplayerSession* party, uint32_t slot)
{
    std::deque<uint32_t>& slots = party->freePeerSlots;
    const auto it = std::find(slots.begin(), slots.end(), slot);
    if (it != slots.end())
        slots.erase(it);
}

// 0x826901C8
RemoteNetMachine::RemoteNetMachine(MultiplayerSession* party, bool joined, const XnKid* session, uint32_t slot, int32_t key,
                             const uint8_t* address, int32_t players, const std::string& name)
    : NetMachine(party, PeerOfAddress(address, session), slot, key, players, name)
{
    std::memcpy(this->address, address, sizeof(this->address));
    linkState = 0;
    isConnectionOk = 0;
    wasQueried = 0;
    isReachable = 0;
    hasMachineStatuses = 0;
    fieldsSentTime = 0.0f;
    load = 0;
    lastReconnectTime = 0.0f;
    pickCount = 0;
    lastQueryReplyTime = 0.0f;
    isTimeoutHandled = 0;
    awaitsActivation = 0;
    isLossReported = 0;
    isReconnecting = 0;
    reconnectTries = 0;
    lastPingTime = 0;
    party->links.insert({static_cast<uint32_t>(this->key), this});
    linkStateTime = Now();
    JoinMsg_util_82690978(this, joined);
}

// 0x82690448
// 0x82690308 is its deleting form.
RemoteNetMachine::~RemoteNetMachine()
{
    NetPriorityTable* const table = SlaveNetParty_util_821CF4F8();
    const auto it = table->links.find(this);
    if (it != table->links.end())
        table->links.erase(it);
    party->links.erase(static_cast<uint32_t>(key));
}

// 0x82690508. Pings each second, answers queries while connected, reconnects a lost peer and handles the timeouts:
// the host reports a silent machine, another reroutes or reports it, and leaves when the host goes silent.
void RemoteNetMachine::vf6(float)
{
    const uint64_t now = SystemClock_GetInstance()->GetMilliseconds();
    MultiplayerSession* const party = this->party;
    if (linkState != kLinkLeft && lastAckTime + kPingSeconds < Now() && party->state != kStateToOwner &&
        now - lastPingTime >= kPingMilliseconds)
    {
        auto* const ping = new PingMsg_c;
        Common_util_823DF0A0(ping, -1);
        Common_util_8269B890(party, ping, Common_util_8268C608(this));
        lastPingTime = now;
    }
    if (party->state == kStateConnected && linkState == kLinkActive)
        Common_util_826BA380(party, Common_util_8268C608(this));
    const int32_t peer = Common_util_8268C608(this);
    if (peer != -1 && ConnectStatus(peer) == kConnectLost)
    {
        if (linkState != kLinkLeft && !party->isMatchOver)
            RemoteNetMachine_vf6_helper_82691180(this);
    }
    else if (peer != -1 && ConnectStatus(peer) == kConnectConnected)
    {
        if (isReconnecting)
        {
            NetPeer* const routed = Network_FindPeer(static_cast<uint32_t>(peer));
            routed->relayPeer = -1;
            routed->announcesRelay = 0;
        }
        isReconnecting = 0;
        reconnectTries = 0;
    }

    NetMachine* const local = party->localMachine;
    if (!local || party->isMatchOver)
        return;
    if (local->isHost)
    {
        if (RemoteNetMachine_vf6_helper(this, SharedVf0_util_helper_826A2C50(kTimeoutOwner)))
        {
            if (!isLossReported)
            {
                RemoteNetMachine_shared_826BAED8(party, key);
                isLossReported = 1;
            }
            return;
        }
        if (RemoteNetMachine_vf6_helper(this, SharedVf0_util_helper_826A2C50(kTimeoutOwnerRegen)) &&
            Common_util_8268C608(this) != -1 && ConnectStatus(Common_util_8268C608(this)) != kConnectPending)
            RemoteNetMachine_vf6_helper_82691180(this);
        return;
    }
    if (RemoteNetMachine_vf6_helper(this, SharedVf0_util_helper_826A2C50(kTimeoutNotOwner)))
    {
        if (isLossReported)
            return;
        if (!isHost)
        {
            RemoteNetMachine_shared_826BAED8(party, key);
        }
        else if (local->state != kMachineActive || !RemoteNetMachine_util_826BAFF8(local->hostMigration, false))
        {
            party->mustLeave = 1;
            party->pendingLeaveReason = kLeaveHostTimedOut;
        }
        isLossReported = 1;
        return;
    }
    if (RemoteNetMachine_vf6_helper(this, SharedVf0_util_helper_826A2C50(kTimeoutNotOwnerReroute)))
    {
        RemoteNetMachine_vf6_helper_82691180(this);
        RemoteNetMachine_vf6_helper_82690DD0(this);
        return;
    }
    if (isHost && RemoteNetMachine_vf6_helper(this, SharedVf0_util_helper_826A2C50(kTimeoutOwnerRegen)))
    {
        RemoteNetMachine_vf6_helper_82691180(this);
        return;
    }
    isTimeoutHandled = 0;
}

// 0x82690BB8
void RemoteNetMachine::vf7()
{
    ++party->activeLinkCount;
    NetMachine::vf7();
}

// 0x82690BD0
void RemoteNetMachine::vf8()
{
    --party->activeLinkCount;
    NetMachine::vf8();
}

// 0x82691460. The local machine answers for itself; another reaches it when its last reply says so.
bool RemoteNetMachine::vf9(NetMachine* other)
{
    if (other == this)
        return true;
    if (other->vf4())
        return other->vf9(this);
    if (hasMachineStatuses)
    {
        if (const MachineLinkStatus* const entry = RemoteNetMachine_shared(this, other->key))
            return entry->isReached != 0;
    }
    return false;
}

// 0x82690BE8
MachineLinkStatus* RemoteNetMachine_shared(NetMachine* link, int32_t key)
{
    for (MachineLinkStatus& entry : link->machineStatuses)
    {
        if (entry.machineKey == key)
            return &entry;
    }
    return nullptr;
}

// 0x82690978
void JoinMsg_util_82690978(NetMachine* link, bool joined)
{
    if (!joined)
    {
        const std::vector<int32_t>& keys = link->party->keysToActivate;
        joined = std::find(keys.begin(), keys.end(), link->key) != keys.end();
    }
    JoinMsg_util_helper(link->party, link->key);
    if (joined && !link->awaitsActivation && !link->linkState)
        link->awaitsActivation = 1;
}

// 0x82690AB8
void JoinMsg_util_helper(MultiplayerSession* party, int32_t key)
{
    std::vector<int32_t>& keys = party->keysToActivate;
    const auto it = std::find(keys.begin(), keys.end(), key);
    if (it != keys.end())
        keys.erase(it);
}

// 0x8268C650
bool RemoteNetMachine_vf6_helper(const NetMachine* link, float seconds)
{
    return link->lastHeardTime + seconds < Now();
}

// 0x82690DD0
void RemoteNetMachine_vf6_helper_82690DD0(NetMachine* link)
{
    if (link->isTimeoutHandled)
        return;
    MultiplayerSession* const party = link->party;
    if (link->isHost)
    {
        NetMachine* const local = party->localMachine;
        if (!local || local->state != kMachineActive || !RemoteNetMachine_util_826BAFF8(local->hostMigration, false))
        {
            party->mustLeave = 1;
            party->pendingLeaveReason = kLeaveHostLost;
        }
    }
    else if (!RemoteNetMachine_vf6_helper_82690E98(link) && !link->isLossReported)
    {
        RemoteNetMachine_shared_826BAED8(party, link->key);
        link->isLossReported = 1;
    }
    link->isTimeoutHandled = 1;
}

// 0x82690E98. Only the machine with the lower key reroutes; a host is the relay of last resort, and is passed over
// for another link with as much room. The Xbox reads the link's peer and the host unchecked.
bool RemoteNetMachine_vf6_helper_82690E98(NetMachine* link)
{
    MultiplayerSession* const party = link->party;
    const int32_t peer = link->peerId;
    NetPeer* const own = peer >= 0 ? Network_FindPeer(static_cast<uint32_t>(peer)) : nullptr;
    const int32_t oldRelay = own ? own->relayPeer : -1;
    if (party->localMachine->key < link->key)
        return true;
    NetPeer* const routed = Network_FindPeer(static_cast<uint32_t>(peer));
    routed->relayPeer = -1;
    routed->announcesRelay = 0;
    NetMachine* best = nullptr;
    uint32_t bestRoom = 0;
    for (const auto& [key, other] : party->links)
    {
        if (other == link)
            continue;
        const int32_t otherPeer = Common_util_8268C608(other);
        if (otherPeer == -1 || otherPeer == oldRelay || !other->isReachable)
            continue;
        if (otherPeer >= 0)
        {
            const NetPeer* const relay = Network_FindPeer(static_cast<uint32_t>(otherPeer));
            if (relay && relay->relayPeer != -1)
                continue;
        }
        if (!other->hasMachineStatuses)
            continue;
        const MachineLinkStatus* const entry = RemoteNetMachine_shared(other, link->key);
        if (!entry || !entry->isReached)
            continue;
        const uint32_t room = RemoteNetMachine_util_82690CB0(other);
        if (room < kRelayMinRoom)
            continue;
        if (best && best->isHost ? room < bestRoom : room <= bestRoom)
            continue;
        bestRoom = room;
        best = other;
    }
    if (!best)
    {
        if (link->isHost || party->localMachine->isHost)
            return false;
        best = Common_util_8268C6B8(party)->vf3();
        if (!best)
            return false;
        if (best->peerId >= 0)
        {
            const NetPeer* const relay = Network_FindPeer(static_cast<uint32_t>(best->peerId));
            if (relay && relay->relayPeer != -1)
                return false;
        }
    }
    ++best->pickCount;
    const int32_t from = Common_util_8268C608(link);
    const int32_t via = Common_util_8268C608(best);
    if (from == -1 || via == -1)
        return false;
    NetPeer* const target = Network_FindPeer(static_cast<uint32_t>(from));
    target->relayPeer = via;
    target->announcesRelay = 1;
    return true;
}

// 0x82691180
void RemoteNetMachine_vf6_helper_82691180(NetMachine* link)
{
    const float now = Now();
    const uint32_t tries = link->reconnectTries;
    if (!(now - link->lastReconnectTime >= static_cast<float>(tries + 1) * kReconnectSeconds && tries < kMaxReconnects))
        return;
    link->reconnectTries = tries + 1;
    link->lastReconnectTime = now;
    link->isReconnecting = 1;
    const int32_t peer = Common_util_8268C608(link);
    if (peer != -1 && ConnectStatus(peer) != kConnectPending)
        Network_ConnectToXnAddr(Common_util_8268C608(link), &link->party->session->sessionInfo.sessionId);
}

// 0x826BAED8. The Xbox sends to the host unchecked.
void RemoteNetMachine_shared_826BAED8(MultiplayerSession* party, int32_t key)
{
    NetMachine* const host = Common_util_8268C6B8(party);
    if (party->state == kStateDeleting || party->state == kStateRemoving)
        return;
    auto* const message = new ConnectionErrorMsg_c(key);
    Common_util_823DF0A0(message, -1);
    Common_util_8269B890(party, message, Common_util_8268C608(host));
}

// 0x8224BB28. The Xbox reads through null when the peer is gone.
void Network_ConnectToXnAddr(int32_t peer, const XnKid* session)
{
    const uint32_t address = Network_FindPeer(static_cast<uint32_t>(peer))->socketAddress.address;
    if (address && NetDll_XNetGetConnectStatus_thunk(address) != kConnectLost)
        NetDll_XNetUnregisterInAddr_thunk(address);
    uint32_t inAddr = 0;
    if (NetDll_XNetXnAddrToInAddr_thunk(&Network_FindPeer(static_cast<uint32_t>(peer))->xnAddress, session, &inAddr))
        return;
    NetPeer* const target = Network_FindPeer(static_cast<uint32_t>(peer));
    target->socketAddress.family = kAfInet;
    target->socketAddress.address = inAddr;
    target->socketAddress.port = kVdpPort;
    NetDll_XNetConnect_thunk(inAddr);
}

// 0x826B5818. A machine told of twice, or in a slot another holds, makes the party leave.
bool SyncMachinesMsg_c_vf27_helper(MultiplayerSession* party, int32_t peer, int32_t type, const uint8_t* address,
                                   const XnKid* session, uint32_t slot, uint32_t key, bool joined, uint32_t players,
                                   const std::string* name)
{
    NetMachine* const from = Common_util_8268C338(party, peer)->vf3();
    NetMachine* const local = party->localMachine;
    switch (type)
    {
    case kReplySingleRemote: {
        if (party->state == kStateDeleting || party->state == kStateRemoving)
            return true;
        if (!local)
            return false;
        std::erase(party->awaitedKeys, static_cast<int32_t>(key));
        if (const NetMachine* const known = Common_util_8268C3F0(party, key))
        {
            if (known->peerSlot != slot)
            {
                party->mustLeave = 1;
                party->pendingLeaveReason = kLeaveSlotMismatch;
            }
            return true;
        }
        if (Common_util_8268C498(party, slot))
        {
            party->mustLeave = 1;
            party->pendingLeaveReason = kLeaveSlotTaken;
            return true;
        }
        if (!party->knownKeys.insert(static_cast<int32_t>(key)).second)
            return true;
        XnAddr xnAddr{};
        std::memcpy(&xnAddr, address, sizeof(xnAddr));
        Network_FindPeerIdByXnAddr(nullptr, &xnAddr, session);
        JoinReplyMsg_util_82688498(party, slot);
        auto* const link = new RemoteNetMachine(party, joined, session, slot, static_cast<int32_t>(key), address,
                                             static_cast<int32_t>(players), *name);
        if (link->key >= party->localMachine->key)
            return true;
        auto* const query = new ConnectionQueryMsg_c(kQueryRequest);
        Common_util_823DF0A0(query, -1);
        Common_util_8269B890(party, query, Common_util_8268C608(link));
        link->wasQueried = 1;
        return true;
    }
    case kReplyDoesntExist:
        std::erase(party->awaitedKeys, static_cast<int32_t>(key));
        return true;
    case kConnectionOk:
        if (local && local->isHost && !from->linkState && !from->isConnectionOk)
            from->isConnectionOk = 1;
        return true;
    case kActivateMachine: {
        NetMachine* const machine = Common_util_8268C3F0(party, key);
        if (local && machine == local)
        {
            if (party->state != kStateToOthers)
                return true;
            machine->vf7();
            Common_util_8268C098(party, kStateGlobalObj);
            for (const auto& [linkKey, link] : party->links)
            {
                if (link->awaitsActivation && !link->linkState)
                    Activate(link);
            }
            return true;
        }
        if (!machine)
        {
            party->keysToActivate.push_back(static_cast<int32_t>(key));
            return true;
        }
        NetMachine* const link = machine->vf3();
        if (party->state == kStateConnected || party->state == kStateGlobalObj)
        {
            if (!link->linkState)
                Activate(link);
        }
        else if (!link->awaitsActivation && !link->linkState)
        {
            link->awaitsActivation = 1;
        }
        return true;
    }
    default:
        return true;
    }
}

// 0x826B9BD8
// 0x826B9C30 is its deleting form.
ConnectionQueryMsg_c::~ConnectionQueryMsg_c() = default;

// 0x826BA128
int32_t ConnectionQueryMsg_c::vf1()
{
    return 11;
}

// 0x826B9F10
void ConnectionQueryMsg_c::vf20(BitStream* stream)
{
    BitStream_WriteBits(stream, static_cast<uint32_t>(queryType), 1);
    if (queryType != kQueryResponse)
        return;
    BitStream_WriteBits(stream, load, 7);
    for (const MachineLinkStatus& entry : machines)
    {
        BitStream_WriteBits(stream, 1, 1);
        BitStream_WriteBits(stream, static_cast<uint32_t>(entry.machineKey), 16);
        BitStream_WriteBits(stream, entry.isReached != 0, 1);
        if (entry.isReached)
            BitStream_WriteBits(stream, static_cast<uint32_t>(entry.count), 4);
    }
    BitStream_WriteBits(stream, 0, 1);
}

// 0x826B9E00
void ConnectionQueryMsg_c::vf21(BitStream* stream)
{
    queryType = static_cast<int32_t>(BitStream_ReadBitsOrZero(stream, 1));
    load = 0;
    if (queryType != kQueryResponse)
        return;
    load = BitStream_ReadBitsOrZero(stream, 7);
    while (BitStream_ReadBitsOrZero(stream, 1))
        machines.push_back(ConnectionQueryMsg_c_ReadEntry(stream));
}

// 0x826BA130
MachineLinkStatus ConnectionQueryMsg_c_ReadEntry(BitStream* stream)
{
    MachineLinkStatus entry{};
    entry.machineKey = static_cast<int32_t>(BitStream_ReadBitsOrZero(stream, 16));
    const uint32_t reached = BitStream_ReadBitsOrZero(stream, 1);
    entry.isReached = reached != 0;
    entry.count = reached ? static_cast<int32_t>(BitStream_ReadBitsOrZero(stream, 4)) : 0;
    return entry;
}

// 0x826BA080
std::string ConnectionQueryMsg_c::vf24(int32_t)
{
    std::ostringstream text;
    text << "ConnectionQueryMsg_c - reply {" << kQueryTypes[queryType] << "}";
    return text.str();
}

// 0x826B9C88. A query marks the link as answering and gets a reply; a reply fills the link's view in.
bool ConnectionQueryMsg_c::vf27()
{
    MultiplayerSession* const party = this->party;
    NetMachine* const link = Common_util_8268C338(party, peer)->vf3();
    Common_util_8268C338(party, relayPeer);
    if (queryType == kQueryRequest)
    {
        if (!link->isReachable)
            link->isReachable = 1;
        Common_util_826BA380(party, peer);
        return true;
    }
    if (queryType != kQueryResponse)
        return true;
    if (!link->isReachable)
        link->isReachable = 1;
    link->load = load;
    link->machineStatuses = machines;
    link->hasMachineStatuses = 1;
    link->pickCount = 0;
    return true;
}

// 0x826BA240. A machine reached directly counts the peers it relays and answered lately, at most 15.
void Common_util_helper_826BA240(ConnectionQueryMsg_c* message, MultiplayerSession* party)
{
    for (const auto& [key, link] : party->activeLinks)
    {
        MachineLinkStatus entry{};
        entry.machineKey = link->key;
        const int32_t peer = Common_util_8268C608(link);
        const NetPeer* const relay = peer >= 0 ? Network_FindPeer(static_cast<uint32_t>(peer)) : nullptr;
        if (peer == -1 || (relay && relay->relayPeer != -1))
        {
            entry.isReached = 0;
            entry.count = 0;
        }
        else
        {
            entry.isReached = 1;
            const auto count =
                static_cast<uint32_t>(Common_util_helper_8266ADB8(peer) + Common_util_helper_8266AEA8(peer));
            entry.count = static_cast<int32_t>(std::min(count, kMaxRelayCount));
        }
        message->machines.push_back(entry);
    }
}

// 0x826BA380. The load is the service's upstream bits per second over 4096, from 16 to 127, or 32 without them.
bool Common_util_826BA380(MultiplayerSession* party, int32_t peer)
{
    const float now = Now();
    NetMachine* const link = Common_util_8268C338(party, peer)->vf3();
    bool first = true;
    if (link->lastQueryReplyTime != 0.0f)
    {
        first = false;
        if (now - link->lastQueryReplyTime < kQueryReplySeconds)
            return false;
    }
    link->lastQueryReplyTime = now;
    auto* const reply = new ConnectionQueryMsg_c(kQueryResponse);
    Common_util_helper_826BA240(reply, party);
    const std::shared_ptr<LiveQosProbe> probe = QosProbeManager_FindOrCreateServiceProbe(SharedVf0_util_82252B38());
    if (probe && probe->state == kQosComplete && probe->result == kQosAnswered)
    {
        const double bits = std::clamp(static_cast<double>(probe->qosInfo.upBitsPerSecond), 65536.0, 524288.0);
        uint32_t load = static_cast<uint32_t>(static_cast<int64_t>(bits)) >> 12;
        if (!load)
            load = 1;
        reply->load = std::min(load, kMaxLoad);
    }
    else
    {
        reply->load = kDefaultLoad;
    }
    if (first)
        Common_util_823DF0A0(reply, -1);
    Common_util_8269B890(party, reply, peer);
    return true;
}

// 0x826C1668, shared
ConnectionErrorMsg_c::~ConnectionErrorMsg_c() = default;

// 0x826BAC58
int32_t ConnectionErrorMsg_c::vf1()
{
    return 7;
}

// 0x826BAA90
void ConnectionErrorMsg_c::vf20(BitStream* stream)
{
    BitStream_WriteBits(stream, static_cast<uint32_t>(errorType), 4);
    if (errorType == kErrorLostConnection)
        BitStream_WriteBits(stream, static_cast<uint32_t>(machineKey), 16);
}

// 0x826BAAF0
void ConnectionErrorMsg_c::vf21(BitStream* stream)
{
    errorType = static_cast<int32_t>(BitStream_ReadBitsOrZero(stream, 4));
    if (errorType == kErrorLostConnection)
        machineKey = static_cast<int32_t>(BitStream_ReadBitsOrZero(stream, 16));
}

// 0x826BABA8
std::string ConnectionErrorMsg_c::vf24(int32_t)
{
    std::ostringstream text;
    text << "ConnectionErrorMsg_c - lost connection, UID { " << static_cast<long>(machineKey) << "}";
    return text.str();
}

// 0x826BAC40
bool ConnectionErrorMsg_c::vf27()
{
    return ConnectionErrorMsg_c_vf27_helper(party, peer, errorType, machineKey);
}

// 0x826BAC60. Every link hears the dropped machine left.
bool ConnectionErrorMsg_c_vf27_helper(MultiplayerSession* party, int32_t peer, int32_t type, int32_t key)
{
    if (MultiplayerPrompts_util_82695848(party))
        return false;
    NetMachine* const from = Common_util_8268C338(party, peer)->vf3();
    if (type != kErrorLostConnection)
        return true;
    NetMachine* const machine = Common_util_8268C3F0(party, static_cast<uint32_t>(key));
    if (!machine)
        return true;
    NetMachine* const lost = machine->vf3();
    if (!lost || (from && from->linkState == kLinkLeft) || lost->linkState == kLinkLeft)
        return true;
    NetMachine* drop = lost;
    if (from && !(std::rand() % 2))
        drop = from;
    for (const auto& [linkKey, link] : party->links)
    {
        auto* const message = new LeaveGameMsg_c(kLossContext, kTellOfLeave, drop->key);
        Common_util_823DF0A0(message, -1);
        Common_util_8269B890(party, message, Common_util_8268C608(link));
    }
    if (drop->linkState == kLinkActive)
        drop->vf8();
    else
        Common_util_82677560(drop->party, drop);
    drop->linkState = kLinkLeft;
    drop->linkStateTime = Now();
    return true;
}

// 0x826C1668, shared
PingMsg_c::~PingMsg_c() = default;

// 0x826BBF00
int32_t PingMsg_c::vf1()
{
    return 6;
}

// 0x826BBE20
void PingMsg_c::vf20(BitStream*)
{
    ++party->pingsWritten;
}

// 0x826BBE38
std::string PingMsg_c::vf24(int32_t)
{
    return "PingMsg_c";
}

// 0x826BBEB0
bool PingMsg_c::vf27()
{
    if (MultiplayerSession* const party = this->party)
    {
        Common_util_8268C338(party, peer);
        ++party->pingsHandled;
    }
    return true;
}
