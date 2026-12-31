#include "game/net_message.h"

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <sstream>

#include "core/bit_stream.h"
#include "core/memory.h"
#include "core/system_clock.h"
#include "game/actor_net_states.h"
#include "game/live_search.h"
#include "game/live_session.h"
#include "game/mp_series.h"
#include "game/multiplayer.h"
#include "game/net_block_list.h"
#include "game/network.h"
#include "game/profiles.h"
#include "libraries/xnet.h"

namespace
{
constexpr int32_t kSystemLinkMode = 1; // the party's mode
constexpr int32_t kConnected = 5;      // its state
constexpr int32_t kJoinType = 4;       // JoinMsg_c's type
constexpr int32_t kBuiltInTypes = 26;  // the entries of kNetMessageTypes
constexpr size_t kRecentSearches = 10; // the check values a party keeps in its recentSearches

uint8_t g_messageTypesRegistered; // 0x82E296BC, set once the message types were registered; nothing reads it

// What Network_HandleDeliveredMessages leaves behind about the message it handled last, for the debugger.
uint32_t g_handledPeer;            // 0x82E2DE88, the peer
int32_t g_handledMessageIndex;     // 0x82E2DE8C, the message's place in the peer's list
uint32_t g_peerHandledMessage;     // 0x82E2DE90, set once one of the peer's messages was handled
NetMessage* g_handledMessage;      // 0x82E2DE94, the message
int32_t g_handledMessageType;      // 0x82E2DE98, its type
uint32_t g_previousHandlingResult; // 0x82E2DE9C, the handling before the last
uint32_t g_lastHandlingResult;     // 0x82E2DEA0, the last handling

// A received message's leading protocol version: a mismatch skips the rest of the packet.
bool ReadVersion(BitStream* stream)
{
    if (BitStream_ReadBitsOrZero(stream, 32) == g_currentNetworkSettings->protocolVersion)
        return true;
    stream->byteOffset = stream->size;
    stream->bitOffset = 0;
    return false;
}

// The check value goes only when all 64 bits fit.
void WriteCheckValue(BitStream* stream, uint64_t check)
{
    if (((stream->bitOffset + 71) >> 3) + stream->byteOffset > stream->size)
        return;
    BitStream_WriteBits(stream, static_cast<uint32_t>(check >> 32), 32);
    BitStream_WriteBits(stream, static_cast<uint32_t>(check), 32);
}

// 0x826B63C8, shared by AutoRequestMsg and AutoReceiptMsg
void WriteReceiptId(const NetMessage* message, BitStream* stream)
{
    BitStream_WriteBits(stream, static_cast<uint32_t>(message->packetNumber), 32);
}

// 0x826B62B8, likewise
void ReadReceiptId(NetMessage* message, BitStream* stream)
{
    message->packetNumber = static_cast<int32_t>(BitStream_ReadBitsOrZero(stream, 32));
}
} // namespace

// 0x82DA2578
const NetMessageType kNetMessageTypes[26] = {
    {0, SysLinkFindMsg_c_Create, 0, 1, "SL Find>", 0x1F, 0x1F},
    {1, SysLinkFindResponseMsg_c_Create, 0, 1, "SL Find<", 0x1F, 0x1F},
    {2, AutoRequestMsg_Create, 0, 0, "Auto-Req", 0x1F, 0x1F},
    {3, AutoReceiptMsg_Create, 0, 0, "Auto-Rcpt", 0x1F, 0x1F},
    {4, JoinMsg_c_Create, 0, 0, "Join Req", 0x2, 0x1F},
    {5, JoinReplyMsg_c_Create, 0, 0, "Join Reply", 0x10, 0x2},
    {6, PingMsg_c_Create, 0, 0, "Ping", 0x2, 0x1F},
    {7, ConnectionErrorMsg_c_Create, 0, 0, "Conn Err", 0x2, 0x0},
    {8, SyncMachinesMsg_c_Create, 0, 0, "Sync Mach", 0x1F, 0x1F},
    {9, MachineKeysMsg_Create, 0, 0, "Sync Mach List", 0x1F, 0x1F},
    {10, LeaveGameMsg_c_Create, 0, 0, "Leave Game", 0x1F, 0x1F},
    {11, ConnectionQueryMsg_c_Create, 0, 0, "Conn Query", 0x1F, 0x1F},
    {12, NetVarMsg_c_Create, 0, 0, "Net Vars", 0x2, 0x2},
    {13, CreateNetObjMsg_c_Create, 0, 0, "Net Obj", 0x2, 0x2},
    {14, FWNetObjSpamMessage_c_Create, 0, 0, "Net Spam", 0x2, 0x2},
    {15, NetObjOwnershipRequest_c_Create, 0, 0, "Owner Request", 0x2, 0x2},
    {16, NetObjOwnershipTransfer_c_Create, 0, 0, "Owner Transfer", 0x2, 0x2},
    {17, NetObjNewOwner_c_Create, 0, 0, "New Owner", 0x2, 0x2},
    {18, NetObjOwnerVarStateSync_c_Create, 0, 0, "Owner VarState sync", 0x2, 0x2},
    {19, ForwardNetObjMsg_c_Create, 0, 0, "Forward Net Obj Msg", 0x2, 0x2},
    {20, VoiceMsg_c_Create, 0, 0, "Voice", 0x1F, 0x1F},
    {21, TalkerMuteMessage_Create, 0, 0, "Voice Mute", 0x1F, 0x1F},
    {22, PartyQosMessage_Create, 0, 0, "Party QOS", 0x1F, 0x1F},
    {23, SyncTimeMsg_c_Create, 0, 0, "Sync Time", 0x1F, 0x1F},
    {24, Arbitration_Msg_c_Create, 0, 0, "Arbitration", 0x0, 0x0},
    {25, TerminatorMsg_Create, 0, 1, "Terminator", 0x1F, 0x1F},
};

// 0x826C16D0
void SysLinkFindMsg_c::WriteFields(BitStream* stream)
{
    BitStream_WriteBits(stream, g_currentNetworkSettings->protocolVersion, 32);
    WriteCheckValue(stream, checkValue);
    BitStream_WriteBits(stream, searcherPartyIndex, 8);
    BitStream_WriteBits(stream, hostPartyIndex, 8);
}

// 0x826C1768
void SysLinkFindMsg_c::ReadFields(BitStream* stream)
{
    versionMatched = ReadVersion(stream);
    if (!versionMatched)
        return;
    checkValue = BitStream_ReadBitsChecked(stream, 64);
    searcherPartyIndex = BitStream_ReadBitsOrZero(stream, 8);
    hostPartyIndex = BitStream_ReadBitsOrZero(stream, 8);
}

// 0x826C18C8
std::string SysLinkFindMsg_c::FormatMessageText(int32_t)
{
    std::ostringstream text;
    text << "SysLinkFindMsg_c - ";
    if (versionMatched)
        text << "version match, check value {" << checkValue << "}, searcher's netinst id {"
             << static_cast<unsigned long>(searcherPartyIndex) << "}, host's netinst id {" << static_cast<unsigned long>(hostPartyIndex)
             << "}";
    else
        text << "version mis-match";
    return text.str();
}

// 0x826C19A0
bool SysLinkFindMsg_c::HandleForParty()
{
    if (versionMatched == 1)
    {
        if (MultiplayerSession* const party = MultiplayerSession_GetByIndex(hostPartyIndex))
            MultiplayerSession_AnswerSysLinkSearch(party, checkValue, searcherPartyIndex);
    }
    return true;
}

// 0x826BE918
NetMessage* SysLinkFindMsg_c_Create()
{
    return new SysLinkFindMsg_c;
}

// 0x826C3460. The name is the first local player's that's neither marked nor a guest.
void MultiplayerSession_AnswerSysLinkSearch(MultiplayerSession* party, uint64_t check, uint32_t searcher)
{
    if (party->isMatchOver || party->mode != kSystemLinkMode || !party->localMachine || !party->localMachine->isHost ||
        !party->AnswersSearches())
        return;
    std::list<uint64_t>& recent = party->recentSearches;
    if (std::find(recent.begin(), recent.end(), check) != recent.end())
        return;
    if (recent.size() >= kRecentSearches && !recent.empty())
        recent.pop_front();
    recent.push_back(check);
    LiveSession* const session = party->session;
    std::string name;
    for (const auto& [key, player] : party->netObjects->localObjectsByClass.at(1))
    {
        if (!static_cast<uint8_t>(PlayerFields(player)->isAi()->GetLocalValue()) && !player->profile->isGuest)
        {
            name = NetPlayer_GetName(player);
            break;
        }
    }
    auto* const response =
        new SysLinkFindResponseMsg_c(check, searcher, static_cast<uint32_t>(party->partyId), &session->sessionInfo.sessionId,
                                     &session->sessionInfo.sessionKey, &g_currentNetworkSettings->address, name.c_str(), &session->contexts,
                                     &party->slots);
    MultiplayerSession_SendMessage(party, response, party->broadcastId);
}

// 0x826C3818
SysLinkFindResponseMsg_c::SysLinkFindResponseMsg_c(uint64_t check, uint32_t searcher, uint32_t host, const XnKid* id,
                                                   const XnKey* key, const XnAddr* address, const char* name,
                                                   const std::map<uint32_t, uint32_t>* contexts,
                                                   const MatchSlots* slots)
    : checkValue(check), searcherPartyIndex(searcher), hostPartyIndex(host), sessionId(*id), sessionKey(*key), hostAddress(*address), contexts(*contexts),
      slots(*slots)
{
    if (name)
        std::strncpy(hostName, name, sizeof(hostName));
    else
        hostName[0] = '\0';
}

// 0x826C3408 is the deleting form: the destructor and Mem_Free.
// 0x826C3390
SysLinkFindResponseMsg_c::~SysLinkFindResponseMsg_c() = default;

// 0x826C3960
void SysLinkFindResponseMsg_c::WriteFields(BitStream* stream)
{
    constexpr int32_t kSlotBits = 5;
    BitStream_WriteBits(stream, g_currentNetworkSettings->protocolVersion, 32);
    WriteCheckValue(stream, checkValue);
    BitStream_WriteBits(stream, searcherPartyIndex, 8);
    BitStream_WriteBits(stream, hostPartyIndex, 8);
    BitStream_WriteBytes(stream, &sessionId, sizeof(sessionId));
    BitStream_WriteBytes(stream, &sessionKey, sizeof(sessionKey));
    BitStream_WriteBytes(stream, &hostAddress, sizeof(hostAddress));
    BitStream_WriteCString(stream, hostName);
    BitStream_WriteBits(stream, static_cast<uint32_t>(contexts.size()), 32);
    for (const auto& [context, value] : contexts)
    {
        BitStream_WriteBits(stream, context, 32);
        BitStream_WriteBits(stream, value, 32);
    }
    for (const uint32_t count : {slots.publicSlotsTaken, slots.privateSlotsTaken, slots.publicSlots, slots.privateSlots})
        BitStream_WriteBits(stream, count, kSlotBits);
}

// 0x826C3B28
void SysLinkFindResponseMsg_c::ReadFields(BitStream* stream)
{
    versionMatched = ReadVersion(stream);
    if (!versionMatched)
        return;
    checkValue = BitStream_ReadBitsChecked(stream, 64);
    searcherPartyIndex = BitStream_ReadBitsOrZero(stream, 8);
    hostPartyIndex = BitStream_ReadBitsOrZero(stream, 8);
    BitStream_ReadBytes(stream, &sessionId, sizeof(sessionId));
    BitStream_ReadBytes(stream, &sessionKey, sizeof(sessionKey));
    BitStream_ReadBytes(stream, &hostAddress, sizeof(hostAddress));
    BitStream_ReadCString(stream, hostName);
    for (uint32_t count = BitStream_ReadBitsOrZero(stream, 32); count; --count)
    {
        const uint32_t context = BitStream_ReadBitsOrZero(stream, 32);
        const uint32_t value = BitStream_ReadBitsOrZero(stream, 32);
        contexts.insert({context, value});
    }
    MatchSlots_ReadBits(&slots, stream);
}

// 0x826C3DA8. The Xbox doesn't check the context lookups.
std::string SysLinkFindResponseMsg_c::FormatMessageText(int32_t asHtml)
{
    const bool html = (asHtml & 0xFF) != 0;
    std::ostringstream text;
    text << "SysLinkFindResponseMsg_c - ";
    if (!versionMatched)
    {
        text << "version mis-match";
        return text.str();
    }
    text << "version match, check value {" << checkValue << "}, searcher's netinst id {"
         << static_cast<unsigned long>(searcherPartyIndex) << "}, host's netinst id {" << static_cast<unsigned long>(hostPartyIndex)
         << "}, XNKID {" << Bytes8_ToHexString(&sessionId) << "}, XNKEY {" << Bytes16_ToHexString(&sessionKey)
         << "}, XNADDR {" << XnAddr_ToHexString(hostAddress.bytes) << "}, name {" << hostName << "}, Contexts:" << std::endl;
    for (const auto& [contextId, valueId] : contexts)
    {
        LiveContext* const context = SlaveNetParty_FindLiveContextById(party, contextId);
        const std::string value = LiveContextValue_ToDebugString(LiveSearch_FindValueById(context, valueId), html);
        text << " [" << LiveContext_ToDebugString(context, html) << "," << value << "]" << std::endl;
    }
    return text.str();
}

// 0x826C40E8
bool SysLinkFindResponseMsg_c::HandleForParty()
{
    if (versionMatched)
    {
        if (MultiplayerSession* const party = MultiplayerSession_GetByIndex(searcherPartyIndex))
            MultiplayerSession_HandleSysLinkAnswer(party, checkValue, &sessionId, &sessionKey, &hostAddress, hostName, &contexts, &slots);
    }
    return true;
}

// 0x826BE9D0
NetMessage* SysLinkFindResponseMsg_c_Create()
{
    return new SysLinkFindResponseMsg_c;
}

// 0x826C4150. This build makes no system link search, so none is ever found.
void MultiplayerSession_HandleSysLinkAnswer(MultiplayerSession* party, uint64_t check, const XnKid* id, const XnKey* key,
                                          const XnAddr* address, const char* name,
                                          const std::map<uint32_t, uint32_t>* contexts, const MatchSlots* slots)
{
    if (party->mode != kSystemLinkMode)
        return;
    for (MatchSearch* const session : party->allSearches)
    {
        if (session->kind == 0 && static_cast<SysLinkSearch*>(session)->checkValue == check)
        {
            MatchSearch_TakeSyslinkAnswer(session, id, key, address, name, contexts, slots);
            return;
        }
    }
}

// 0x826A4518
void MatchSlots_ReadBits(MatchSlots* slots, BitStream* stream)
{
    constexpr int32_t kSlotBits = 5;
    uint32_t counts[4];
    for (uint32_t& count : counts)
        count = BitStream_ReadBitsOrZero(stream, kSlotBits);
    slots->publicSlotsTaken = counts[0];
    slots->privateSlotsTaken = counts[1];
    slots->publicSlots = counts[2];
    slots->privateSlots = counts[3];
    slots->hasSlots = counts[2] + counts[3] != 0 && counts[2] >= counts[0] && counts[3] >= counts[1];
}

void AutoRequestMsg::WriteFields(BitStream* stream)
{
    WriteReceiptId(this, stream);
}

void AutoRequestMsg::ReadFields(BitStream* stream)
{
    ReadReceiptId(this, stream);
}

// 0x826B6330
std::string AutoRequestMsg::FormatMessageText(int32_t)
{
    std::ostringstream text;
    text << "CAutoRequestMsg_c - ReceiptId {" << static_cast<unsigned long>(packetNumber) << "}";
    return text.str();
}

// 0x826BEA18
NetMessage* AutoRequestMsg_Create()
{
    return new AutoRequestMsg;
}

void AutoReceiptMsg::WriteFields(BitStream* stream)
{
    WriteReceiptId(this, stream);
}

void AutoReceiptMsg::ReadFields(BitStream* stream)
{
    ReadReceiptId(this, stream);
}

// 0x826B63E0
std::string AutoReceiptMsg::FormatMessageText(int32_t)
{
    std::ostringstream text;
    text << "CAutoReceiptMsg_c - ReceiptId {" << static_cast<unsigned long>(packetNumber) << "}";
    return text.str();
}

// 0x826BEAC8
NetMessage* AutoReceiptMsg_Create()
{
    return new AutoReceiptMsg;
}

// 0x826B6F28
std::string TerminatorMsg::FormatMessageText(int32_t)
{
    return "TerminatorMsg_c ";
}

// 0x826BFA88
NetMessage* TerminatorMsg_Create()
{
    return new TerminatorMsg;
}

// 0x826BEB78
NetMessage* JoinMsg_c_Create()
{
    return new JoinMsg_c;
}

// 0x826BEC40
NetMessage* JoinReplyMsg_c_Create()
{
    return new JoinReplyMsg_c;
}

// 0x826BEC88
NetMessage* PingMsg_c_Create()
{
    return new PingMsg_c;
}

// 0x826BED38
NetMessage* ConnectionErrorMsg_c_Create()
{
    return new ConnectionErrorMsg_c;
}

// 0x826BEEB0
NetMessage* MachineKeysMsg_Create()
{
    return new MachineKeysMsg;
}

// 0x826BEF80
NetMessage* LeaveGameMsg_c_Create()
{
    return new LeaveGameMsg_c;
}

// 0x826BF030
NetMessage* ConnectionQueryMsg_c_Create()
{
    return new ConnectionQueryMsg_c;
}

// 0x826BF100
NetMessage* NetVarMsg_c_Create()
{
    return new NetVarMsg_c;
}

// 0x826BF338
NetMessage* NetObjOwnershipRequest_c_Create()
{
    return new NetObjOwnershipRequest_c;
}

// 0x826BF400
NetMessage* NetObjOwnershipTransfer_c_Create()
{
    return new NetObjOwnershipTransfer_c;
}

// 0x826BF4E0
NetMessage* NetObjNewOwner_c_Create()
{
    return new NetObjNewOwner_c;
}

// 0x826BF528
NetMessage* NetObjOwnerVarStateSync_c_Create()
{
    return new NetObjOwnerVarStateSync_c;
}

// 0x824BC110
NetMessageType NetworkSettings::GetMessageType(int32_t type) const
{
    switch (type)
    {
    case 26:
        return {26, []() -> NetMessage* { return FreezeMessage_Create(); }, 0, 0, "Freeze Message", 0, 0};
    case 27:
        return {27, []() -> NetMessage* { return VehicleKillMessage_Create(); }, 4, 0, "Vehicle Kill Message", 0, 0};
    case 28:
        return {28, []() -> NetMessage* { return BanjoactorFinishChallengeRoundMessage_Create(); }, 0, 0,
                "Banjoactor finish challenge round message", 0, 0};
    default:
        return {};
    }
}

// 0x824BC1F0. Types 1 and 2 both make the default state; the Xbox reads before its table for type 0.
NetFieldCounted* NetworkSettings::MakeCountedValue(int32_t type) const
{
    switch (type)
    {
    case 0:
        std::abort();
    case 1:
    case 2:
        return ActorNetObjVDTStateDefault_Create();
    case 3:
        return BanjoactorNetObjVDTStateDriveVehicle_Create();
    case 4:
        return BanjoactorNetObjVDTStateDriveBuggy_Create();
    case 5:
        return BanjoactorNetObjVDTStateKnockDown_Create();
    case 6:
        return BanjoactorNetObjVDTStateLastHitBy_Create();
    case 7:
        return VehicleBlockList_Create();
    case 8:
        return GameLiveSeriesVDT_Create();
    case 9:
        return ComponentOptionsVDT_Create();
    default:
        std::abort();
    }
}

// 0x826BE6E8
bool Network_RegisterMessageTypes()
{
    bool complete = true;
    g_messageTypesRegistered = 1;
    for (const NetMessageType& entry : kNetMessageTypes)
    {
        if (!entry.create)
        {
            complete = false;
            continue;
        }
        g_messageCreators[entry.type] = entry.create;
        g_messageSequenceBits[entry.type] = entry.sequenceBits;
        g_messageAllowsBroadcast[entry.type] = entry.allowsBroadcast;
        NetworkStats_SetMessageTypeName(entry.type, entry.name);
    }
    for (int32_t type = kBuiltInTypes; type < g_currentNetworkSettings->messageTypeCount; ++type)
    {
        const NetMessageType entry = g_currentNetworkSettings->GetMessageType(type);
        if (!entry.create)
            continue;
        g_messageCreators[entry.type] = entry.create;
        g_messageSequenceBits[entry.type] = entry.sequenceBits;
        g_messageAllowsBroadcast[entry.type] = entry.allowsBroadcast;
        NetworkStats_SetMessageTypeName(entry.type, entry.name);
    }
    return complete;
}

// 0x82699F20. A peer's user data holds its party; the Xbox's 4 bytes are a pointer's size here.
void Network_InitMessaging()
{
    const int32_t count = g_currentNetworkSettings->messageTypeCount;
    g_readMessageType = NetMessageType_Read;
    g_writeMessageType = NetMessageType_Write;
    g_messageTypeCount = count;
    g_messageCreators =
        static_cast<NetMessage* (**)()>(Mem_Alloc(static_cast<uint32_t>(sizeof(*g_messageCreators) * count)));
    g_messageSequenceBits = static_cast<int32_t*>(Mem_Alloc(static_cast<uint32_t>(4 * count)));
    g_messageAllowsBroadcast = static_cast<uint8_t*>(Mem_Alloc(static_cast<uint32_t>(count)));
    for (int32_t type = 0; type < count; ++type)
    {
        g_messageCreators[type] = nullptr;
        g_messageSequenceBits[type] = 0;
        g_messageAllowsBroadcast[type] = 0;
    }
    g_hasSequenceState = 0;
    NetworkStats_CreateMessageTypes(count);
    Network_RegisterMessageTypes();
    Network_Startup();
    Network_CreateVdpSocket();
    XOnlineStartup();
    g_lastLinkCheckTime = SystemClock_GetInstance()->GetSeconds();
    g_ethernetConnected = XNetGetEthernetLinkStatus() & 1;
    g_peerUserDataSize = sizeof(MultiplayerSession*);
    g_maxNetPeers = g_currentNetworkSettings->maxPeers;
    NetworkStats_ClearTotals();
    g_networkStatsRow = 0;
    g_networkStatsSecond = static_cast<uint32_t>(SystemClock_GetInstance()->GetMilliseconds() / 1000);
    g_acceptsNewPeer = Network_CanAcceptNewPeer;
    g_networkStatsEnabled = 1;
    g_handleReceivedMessages = Network_HandleDeliveredMessages;
    g_createAckRequest = Network_CreateAckRequest;
    g_createAck = Network_CreateAck;
    g_onPeerRelayChanged = Network_ReconnectRelayedPeer;
    g_createTerminator = TerminatorMsg_Create;
    g_onPacketSent = Network_NotifyPacketSent;
    g_onPacketReceived = Network_NotifyPacketReceived;
}

// 0x82687D90
bool Network_CanAcceptNewPeer(int32_t peer, BitStream* stream, const XnKid*)
{
    if (NetMessageType_Read(stream) != kJoinType)
        return false;
    auto* const join = new JoinMsg_c;
    join->Read(stream);
    const uint32_t host = join->hostParty;
    const bool matched = join->isVersionMatched != 0;
    delete join;
    if (!matched)
        return false;
    MultiplayerSession* const party = MultiplayerSession_GetByIndex(host);
    if (!party || MultiplayerSession_IsMigratingHost(party))
        return false;
    if (!party->localMachine || !party->localMachine->isHost || party->state != kConnected)
        return false;
    if (MultiplayerSession_FindMachineByPeer(party, peer))
        return false;
    return Network_FindPeer(static_cast<uint32_t>(peer)) != nullptr;
}

// 0x82258D70
void Network_HandleDeliveredMessages()
{
    for (const auto& [id, entry] : g_netPeers)
    {
        g_handledPeer = id;
        g_handledMessageIndex = 0;
        g_peerHandledMessage = 0;
        NetMessage* message = Network_FindPeer(id)->deliveredMessages.first;
        while (message)
        {
            g_handledMessage = message;
            g_handledMessageType = message->GetType();
            const bool handled = message->Handle();
            g_previousHandlingResult = g_lastHandlingResult;
            g_lastHandlingResult = handled;
            g_peerHandledMessage = g_peerHandledMessage || handled;
            NetMessage* const next = message->next;
            if (handled)
            {
                IntrusiveList_Remove(&Network_FindPeer(id)->deliveredMessages, message);
                delete message;
            }
            message = next;
            ++g_handledMessageIndex;
        }
    }
}

// 0x82687F28
NetMessage* Network_CreateAckRequest(int32_t receipt)
{
    auto* const message = new AutoRequestMsg;
    message->packetNumber = receipt;
    return message;
}

// 0x82687FE8
NetMessage* Network_CreateAck(int32_t receipt)
{
    auto* const message = new AutoReceiptMsg;
    message->packetNumber = receipt;
    return message;
}

// 0x826880A8. The Xbox reads the user data of a peer that isn't there.
void Network_ReconnectRelayedPeer(int32_t peer)
{
    NetPeer* const entry = Network_FindPeer(static_cast<uint32_t>(peer));
    if (MultiplayerSession* const party = *static_cast<MultiplayerSession**>(entry->userData))
        Network_ConnectToXnAddr(peer, &party->session->sessionInfo.sessionId);
}

// 0x82688108
void Network_NotifyPacketSent(int32_t peer, BitStream* stream, bool acked)
{
    NetPeer* const entry = Network_FindPeer(static_cast<uint32_t>(peer));
    if (MultiplayerSession* const party = *static_cast<MultiplayerSession**>(entry->userData))
        party->OnPacketSent(peer, stream, acked);
}

// 0x82688168
void Network_NotifyPacketReceived(int32_t from, int32_t origin, BitStream* stream)
{
    NetPeer* const entry = Network_FindPeer(static_cast<uint32_t>(from));
    if (MultiplayerSession* const party = *static_cast<MultiplayerSession**>(entry->userData))
        party->OnPacketReceived(from, origin, stream);
}
