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
constexpr uint32_t kDefaultUpstreamCapacity = 32;
constexpr uint32_t kMaxUpstreamCapacity = 127;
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
    if (XNetXnAddrToInAddr(&xnAddr, session, &inAddr))
        return -1;
    return Network_GetOrAddPeerByInAddr(&inAddr);
}

int32_t ConnectStatus(int32_t peer)
{
    return XNetGetConnectStatus(Network_FindPeer(static_cast<uint32_t>(peer))->socketAddress.address);
}

void Activate(NetMachine* link)
{
    link->linkState = kLinkActive;
    link->BecomeActive();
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
        MultiplayerSession_FreePeerSlot(party, peerSlot);
    if (peerId >= 0)
    {
        Network_RemovePeer(static_cast<uint32_t>(peerId));
        peerId = INT32_MIN;
    }
    party->machines.erase(static_cast<uint32_t>(key));
}

// 0x8268C830. The Xbox reads the host's state without checking there is one.
void NetMachine::BecomeActive()
{
    const auto key = static_cast<uint32_t>(this->key);
    MultiplayerSession* const party = this->party;
    if (IsRemoteMachine())
    {
        NetMachine* const link = GetLink();
        party->activeMachines.insert({key, this});
        party->activeLinks.insert({key, link});
    }
    else
    {
        party->activeMachines.insert({key, this});
    }
    fieldScope = new NetFieldScope{{}, static_cast<int32_t>(peerSlot), 0};
    party->MakeMachineFields(this);
    fields->machine = this;
    NetFieldBlock_Init(fields, party->GetMachineFieldDescs(), fieldScope);
    if (isHost)
    {
        party->machineCodec->OnHostActivated(party, this);
        party->objectCodec->OnHostActivated(party, this);
    }
    else if (MultiplayerSession_FindHost(party)->state == kMachineActive)
    {
        fields->InitOwnerSides(MultiplayerSession_FindHost(party));
    }
    party->machineCodec->OnMachineActivated(party, this);
    party->objectCodec->OnMachineActivated(party, this);
    MultiplayerSession_AddMachineToVoiceRoutes(party, this);
    party->OnMachineActivated(this);
    state = kMachineActive;
}

// 0x8268CA50
void NetMachine::Deactivate()
{
    MultiplayerSession* const party = this->party;
    party->OnMachineDropping(this);
    for (NetVoiceRoute* route : party->voiceRoutes)
        NetVoiceRoute_RemoveMachine(route, this);
    MultiplayerSession_NotifyMachineDropped(party, this);
    delete fields;
    fields = nullptr;
    delete fieldScope;
    fieldScope = nullptr;
    const auto key = static_cast<uint32_t>(this->key);
    if (IsRemoteMachine())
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
void MultiplayerSession_AddMachineToVoiceRoutes(MultiplayerSession* party, NetMachine* machine)
{
    for (NetVoiceRoute* route : party->voiceRoutes)
    {
        VoiceRouteMachine entry{};
        entry.machine = machine;
        VoiceRouteMachine_ResetTargets(&entry, route->party->isMatchOver ? 16 : 3);
        route->machines.push_back(entry);
        NetVoiceRoute_AssignTargets(route);
    }
}

// 0x826B1780
void NetVoiceRoute_RemoveMachine(NetVoiceRoute* route, NetMachine* machine)
{
    auto& entries = route->machines;
    const auto it = std::find_if(entries.begin(), entries.end(),
                                 [machine](const VoiceRouteMachine& entry) { return entry.machine == machine; });
    if (it != entries.end())
        entries.erase(it);
    NetVoiceRoute_AssignTargets(route);
}

// 0x826882B8
void MultiplayerSession_FreePeerSlot(MultiplayerSession* party, uint32_t slot)
{
    std::deque<uint32_t>& slots = party->freePeerSlots;
    if (std::find(slots.begin(), slots.end(), slot) == slots.end())
        slots.push_back(slot);
}

// 0x82688498
void MultiplayerSession_TakePeerSlot(MultiplayerSession* party, uint32_t slot)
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
    upstreamCapacity = 0;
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
    RemoteNetMachine_MarkForActivation(this, joined);
}

// 0x82690448
// 0x82690308 is its deleting form.
RemoteNetMachine::~RemoteNetMachine()
{
    NetPriorityTable* const table = NetPriorityTable_GetInstance();
    const auto it = table->links.find(this);
    if (it != table->links.end())
        table->links.erase(it);
    party->links.erase(static_cast<uint32_t>(key));
}

// 0x82690508. Pings each second, answers queries while connected, reconnects a lost peer and handles the timeouts:
// the host reports a silent machine, another reroutes or reports it, and leaves when the host goes silent.
void RemoteNetMachine::Update(float)
{
    const uint64_t now = SystemClock_GetInstance()->GetMilliseconds();
    MultiplayerSession* const party = this->party;
    if (linkState != kLinkLeft && lastAckTime + kPingSeconds < Now() && party->state != kStateToOwner &&
        now - lastPingTime >= kPingMilliseconds)
    {
        auto* const ping = new PingMsg_c;
        NetMessage_SetResendInterval(ping, -1);
        MultiplayerSession_SendMessage(party, ping, NetMachine_GetPeer(this));
        lastPingTime = now;
    }
    if (party->state == kStateConnected && linkState == kLinkActive)
        MultiplayerSession_SendQueryReply(party, NetMachine_GetPeer(this));
    const int32_t peer = NetMachine_GetPeer(this);
    if (peer != -1 && ConnectStatus(peer) == kConnectLost)
    {
        if (linkState != kLinkLeft && !party->isMatchOver)
            RemoteNetMachine_Reconnect(this);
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
        if (NetMachine_IsSilentFor(this, PartyTimeout_GetSeconds(kTimeoutOwner)))
        {
            if (!isLossReported)
            {
                MultiplayerSession_ReportLostMachine(party, key);
                isLossReported = 1;
            }
            return;
        }
        if (NetMachine_IsSilentFor(this, PartyTimeout_GetSeconds(kTimeoutOwnerRegen)) &&
            NetMachine_GetPeer(this) != -1 && ConnectStatus(NetMachine_GetPeer(this)) != kConnectPending)
            RemoteNetMachine_Reconnect(this);
        return;
    }
    if (NetMachine_IsSilentFor(this, PartyTimeout_GetSeconds(kTimeoutNotOwner)))
    {
        if (isLossReported)
            return;
        if (!isHost)
        {
            MultiplayerSession_ReportLostMachine(party, key);
        }
        else if (local->state != kMachineActive || !HostMigration_Begin(local->hostMigration, false))
        {
            party->mustLeave = 1;
            party->pendingLeaveReason = kLeaveHostTimedOut;
        }
        isLossReported = 1;
        return;
    }
    if (NetMachine_IsSilentFor(this, PartyTimeout_GetSeconds(kTimeoutNotOwnerReroute)))
    {
        RemoteNetMachine_Reconnect(this);
        RemoteNetMachine_RerouteOrReport(this);
        return;
    }
    if (isHost && NetMachine_IsSilentFor(this, PartyTimeout_GetSeconds(kTimeoutOwnerRegen)))
    {
        RemoteNetMachine_Reconnect(this);
        return;
    }
    isTimeoutHandled = 0;
}

// 0x82690BB8
void RemoteNetMachine::BecomeActive()
{
    ++party->activeLinkCount;
    NetMachine::BecomeActive();
}

// 0x82690BD0
void RemoteNetMachine::Deactivate()
{
    --party->activeLinkCount;
    NetMachine::Deactivate();
}

// 0x82691460. The local machine answers for itself; another reaches it when its last reply says so.
bool RemoteNetMachine::CanReach(NetMachine* other)
{
    if (other == this)
        return true;
    if (other->IsLocalMachine())
        return other->CanReach(this);
    if (hasMachineStatuses)
    {
        if (const MachineLinkStatus* const entry = RemoteNetMachine_FindLinkStatus(this, other->key))
            return entry->isReached != 0;
    }
    return false;
}

// 0x82690BE8
MachineLinkStatus* RemoteNetMachine_FindLinkStatus(NetMachine* link, int32_t key)
{
    for (MachineLinkStatus& entry : link->machineStatuses)
    {
        if (entry.machineKey == key)
            return &entry;
    }
    return nullptr;
}

// 0x82690978
void RemoteNetMachine_MarkForActivation(NetMachine* link, bool joined)
{
    if (!joined)
    {
        const std::vector<int32_t>& keys = link->party->keysToActivate;
        joined = std::find(keys.begin(), keys.end(), link->key) != keys.end();
    }
    MultiplayerSession_ForgetKeyToActivate(link->party, link->key);
    if (joined && !link->awaitsActivation && !link->linkState)
        link->awaitsActivation = 1;
}

// 0x82690AB8
void MultiplayerSession_ForgetKeyToActivate(MultiplayerSession* party, int32_t key)
{
    std::vector<int32_t>& keys = party->keysToActivate;
    const auto it = std::find(keys.begin(), keys.end(), key);
    if (it != keys.end())
        keys.erase(it);
}

// 0x8268C650
bool NetMachine_IsSilentFor(const NetMachine* link, float seconds)
{
    return link->lastHeardTime + seconds < Now();
}

// 0x82690DD0
void RemoteNetMachine_RerouteOrReport(NetMachine* link)
{
    if (link->isTimeoutHandled)
        return;
    MultiplayerSession* const party = link->party;
    if (link->isHost)
    {
        NetMachine* const local = party->localMachine;
        if (!local || local->state != kMachineActive || !HostMigration_Begin(local->hostMigration, false))
        {
            party->mustLeave = 1;
            party->pendingLeaveReason = kLeaveHostLost;
        }
    }
    else if (!RemoteNetMachine_Reroute(link) && !link->isLossReported)
    {
        MultiplayerSession_ReportLostMachine(party, link->key);
        link->isLossReported = 1;
    }
    link->isTimeoutHandled = 1;
}

// 0x82690E98. Only the machine with the lower key reroutes; a host is the relay of last resort, and is passed over
// for another link with as much room. The Xbox reads the link's peer and the host unchecked.
bool RemoteNetMachine_Reroute(NetMachine* link)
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
        const int32_t otherPeer = NetMachine_GetPeer(other);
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
        const MachineLinkStatus* const entry = RemoteNetMachine_FindLinkStatus(other, link->key);
        if (!entry || !entry->isReached)
            continue;
        const uint32_t room = NetMachine_GetSpareCapacity(other);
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
        best = MultiplayerSession_FindHost(party)->GetLink();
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
    const int32_t from = NetMachine_GetPeer(link);
    const int32_t via = NetMachine_GetPeer(best);
    if (from == -1 || via == -1)
        return false;
    NetPeer* const target = Network_FindPeer(static_cast<uint32_t>(from));
    target->relayPeer = via;
    target->announcesRelay = 1;
    return true;
}

// 0x82691180
void RemoteNetMachine_Reconnect(NetMachine* link)
{
    const float now = Now();
    const uint32_t tries = link->reconnectTries;
    if (!(now - link->lastReconnectTime >= static_cast<float>(tries + 1) * kReconnectSeconds && tries < kMaxReconnects))
        return;
    link->reconnectTries = tries + 1;
    link->lastReconnectTime = now;
    link->isReconnecting = 1;
    const int32_t peer = NetMachine_GetPeer(link);
    if (peer != -1 && ConnectStatus(peer) != kConnectPending)
        Network_ConnectToXnAddr(NetMachine_GetPeer(link), &link->party->session->sessionInfo.sessionId);
}

// 0x826BAED8. The Xbox sends to the host unchecked.
void MultiplayerSession_ReportLostMachine(MultiplayerSession* party, int32_t key)
{
    NetMachine* const host = MultiplayerSession_FindHost(party);
    if (party->state == kStateDeleting || party->state == kStateRemoving)
        return;
    auto* const message = new ConnectionErrorMsg_c(key);
    NetMessage_SetResendInterval(message, -1);
    MultiplayerSession_SendMessage(party, message, NetMachine_GetPeer(host));
}

// 0x8224BB28. The Xbox reads through null when the peer is gone.
void Network_ConnectToXnAddr(int32_t peer, const XnKid* session)
{
    const uint32_t address = Network_FindPeer(static_cast<uint32_t>(peer))->socketAddress.address;
    if (address && XNetGetConnectStatus(address) != kConnectLost)
        XNetUnregisterInAddr(address);
    uint32_t inAddr = 0;
    if (XNetXnAddrToInAddr(&Network_FindPeer(static_cast<uint32_t>(peer))->xnAddress, session, &inAddr))
        return;
    NetPeer* const target = Network_FindPeer(static_cast<uint32_t>(peer));
    target->socketAddress.family = kAfInet;
    target->socketAddress.address = inAddr;
    target->socketAddress.port = kVdpPort;
    XNetConnect(inAddr);
}

// 0x826B5818. A machine told of twice, or in a slot another holds, makes the party leave.
bool MultiplayerSession_HandleSyncMachinesMessage(MultiplayerSession* party, int32_t peer, int32_t type, const uint8_t* address,
                                   const XnKid* session, uint32_t slot, uint32_t key, bool joined, uint32_t players,
                                   const std::string* name)
{
    NetMachine* const from = MultiplayerSession_FindMachineByPeer(party, peer)->GetLink();
    NetMachine* const local = party->localMachine;
    switch (type)
    {
    case kReplySingleRemote: {
        if (party->state == kStateDeleting || party->state == kStateRemoving)
            return true;
        if (!local)
            return false;
        std::erase(party->awaitedKeys, static_cast<int32_t>(key));
        if (const NetMachine* const known = MultiplayerSession_FindMachineByKey(party, key))
        {
            if (known->peerSlot != slot)
            {
                party->mustLeave = 1;
                party->pendingLeaveReason = kLeaveSlotMismatch;
            }
            return true;
        }
        if (MultiplayerSession_FindMachineBySlot(party, slot))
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
        MultiplayerSession_TakePeerSlot(party, slot);
        auto* const link = new RemoteNetMachine(party, joined, session, slot, static_cast<int32_t>(key), address,
                                             static_cast<int32_t>(players), *name);
        if (link->key >= party->localMachine->key)
            return true;
        auto* const query = new ConnectionQueryMsg_c(kQueryRequest);
        NetMessage_SetResendInterval(query, -1);
        MultiplayerSession_SendMessage(party, query, NetMachine_GetPeer(link));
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
        NetMachine* const machine = MultiplayerSession_FindMachineByKey(party, key);
        if (local && machine == local)
        {
            if (party->state != kStateToOthers)
                return true;
            machine->BecomeActive();
            MultiplayerSession_SetState(party, kStateGlobalObj);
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
        NetMachine* const link = machine->GetLink();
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
int32_t ConnectionQueryMsg_c::GetType()
{
    return 11;
}

// 0x826B9F10
void ConnectionQueryMsg_c::WriteFields(BitStream* stream)
{
    BitStream_WriteBits(stream, static_cast<uint32_t>(queryType), 1);
    if (queryType != kQueryResponse)
        return;
    BitStream_WriteBits(stream, upstreamCapacity, 7);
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
void ConnectionQueryMsg_c::ReadFields(BitStream* stream)
{
    queryType = static_cast<int32_t>(BitStream_ReadBitsOrZero(stream, 1));
    upstreamCapacity = 0;
    if (queryType != kQueryResponse)
        return;
    upstreamCapacity = BitStream_ReadBitsOrZero(stream, 7);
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
std::string ConnectionQueryMsg_c::FormatMessageText(int32_t)
{
    std::ostringstream text;
    text << "ConnectionQueryMsg_c - reply {" << kQueryTypes[queryType] << "}";
    return text.str();
}

// 0x826B9C88. A query marks the link as answering and gets a reply; a reply fills the link's view in.
bool ConnectionQueryMsg_c::HandleForParty()
{
    MultiplayerSession* const party = this->party;
    NetMachine* const link = MultiplayerSession_FindMachineByPeer(party, peer)->GetLink();
    MultiplayerSession_FindMachineByPeer(party, relayPeer);
    if (queryType == kQueryRequest)
    {
        if (!link->isReachable)
            link->isReachable = 1;
        MultiplayerSession_SendQueryReply(party, peer);
        return true;
    }
    if (queryType != kQueryResponse)
        return true;
    if (!link->isReachable)
        link->isReachable = 1;
    link->upstreamCapacity = upstreamCapacity;
    link->machineStatuses = machines;
    link->hasMachineStatuses = 1;
    link->pickCount = 0;
    return true;
}

// 0x826BA240. A machine reached directly counts the peers it relays and answered lately, at most 15.
void ConnectionQueryMsg_FillMachineStatuses(ConnectionQueryMsg_c* message, MultiplayerSession* party)
{
    for (const auto& [key, link] : party->activeLinks)
    {
        MachineLinkStatus entry{};
        entry.machineKey = link->key;
        const int32_t peer = NetMachine_GetPeer(link);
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
                static_cast<uint32_t>(Network_CountPeersRelayedBy(peer) + Network_CountPeersRelayedTo(peer));
            entry.count = static_cast<int32_t>(std::min(count, kMaxRelayCount));
        }
        message->machines.push_back(entry);
    }
}

// 0x826BA380. Sends this machine's capacity: its upstream bits per second over 4096, from 16 to 127, or 32 unknown.
bool MultiplayerSession_SendQueryReply(MultiplayerSession* party, int32_t peer)
{
    const float now = Now();
    NetMachine* const link = MultiplayerSession_FindMachineByPeer(party, peer)->GetLink();
    bool first = true;
    if (link->lastQueryReplyTime != 0.0f)
    {
        first = false;
        if (now - link->lastQueryReplyTime < kQueryReplySeconds)
            return false;
    }
    link->lastQueryReplyTime = now;
    auto* const reply = new ConnectionQueryMsg_c(kQueryResponse);
    ConnectionQueryMsg_FillMachineStatuses(reply, party);
    const std::shared_ptr<LiveQosProbe> probe = QosProbeManager_FindOrCreateServiceProbe(QosProbeManager_GetInstance());
    if (probe && probe->state == kQosComplete && probe->result == kQosAnswered)
    {
        const double bits = std::clamp(static_cast<double>(probe->qosInfo.upBitsPerSecond), 65536.0, 524288.0);
        uint32_t capacity = static_cast<uint32_t>(static_cast<int64_t>(bits)) >> 12;
        if (!capacity)
            capacity = 1;
        reply->upstreamCapacity = std::min(capacity, kMaxUpstreamCapacity);
    }
    else
    {
        reply->upstreamCapacity = kDefaultUpstreamCapacity;
    }
    if (first)
        NetMessage_SetResendInterval(reply, -1);
    MultiplayerSession_SendMessage(party, reply, peer);
    return true;
}

// 0x826C1668, shared
ConnectionErrorMsg_c::~ConnectionErrorMsg_c() = default;

// 0x826BAC58
int32_t ConnectionErrorMsg_c::GetType()
{
    return 7;
}

// 0x826BAA90
void ConnectionErrorMsg_c::WriteFields(BitStream* stream)
{
    BitStream_WriteBits(stream, static_cast<uint32_t>(errorType), 4);
    if (errorType == kErrorLostConnection)
        BitStream_WriteBits(stream, static_cast<uint32_t>(machineKey), 16);
}

// 0x826BAAF0
void ConnectionErrorMsg_c::ReadFields(BitStream* stream)
{
    errorType = static_cast<int32_t>(BitStream_ReadBitsOrZero(stream, 4));
    if (errorType == kErrorLostConnection)
        machineKey = static_cast<int32_t>(BitStream_ReadBitsOrZero(stream, 16));
}

// 0x826BABA8
std::string ConnectionErrorMsg_c::FormatMessageText(int32_t)
{
    std::ostringstream text;
    text << "ConnectionErrorMsg_c - lost connection, UID { " << static_cast<long>(machineKey) << "}";
    return text.str();
}

// 0x826BAC40
bool ConnectionErrorMsg_c::HandleForParty()
{
    return MultiplayerSession_HandleConnectionError(party, peer, errorType, machineKey);
}

// 0x826BAC60. Every link hears the dropped machine left.
bool MultiplayerSession_HandleConnectionError(MultiplayerSession* party, int32_t peer, int32_t type, int32_t key)
{
    if (MultiplayerSession_IsMigratingHost(party))
        return false;
    NetMachine* const from = MultiplayerSession_FindMachineByPeer(party, peer)->GetLink();
    if (type != kErrorLostConnection)
        return true;
    NetMachine* const machine = MultiplayerSession_FindMachineByKey(party, static_cast<uint32_t>(key));
    if (!machine)
        return true;
    NetMachine* const lost = machine->GetLink();
    if (!lost || (from && from->linkState == kLinkLeft) || lost->linkState == kLinkLeft)
        return true;
    NetMachine* drop = lost;
    if (from && !(std::rand() % 2))
        drop = from;
    for (const auto& [linkKey, link] : party->links)
    {
        auto* const message = new LeaveGameMsg_c(kLossContext, kTellOfLeave, drop->key);
        NetMessage_SetResendInterval(message, -1);
        MultiplayerSession_SendMessage(party, message, NetMachine_GetPeer(link));
    }
    if (drop->linkState == kLinkActive)
        drop->Deactivate();
    else
        MultiplayerSession_NotifyMachineDropped(drop->party, drop);
    drop->linkState = kLinkLeft;
    drop->linkStateTime = Now();
    return true;
}

// 0x826C1668, shared
PingMsg_c::~PingMsg_c() = default;

// 0x826BBF00
int32_t PingMsg_c::GetType()
{
    return 6;
}

// 0x826BBE20
void PingMsg_c::WriteFields(BitStream*)
{
    ++party->pingsWritten;
}

// 0x826BBE38
std::string PingMsg_c::FormatMessageText(int32_t)
{
    return "PingMsg_c";
}

// 0x826BBEB0
bool PingMsg_c::HandleForParty()
{
    if (MultiplayerSession* const party = this->party)
    {
        MultiplayerSession_FindMachineByPeer(party, peer);
        ++party->pingsHandled;
    }
    return true;
}
