#include "game/network.h"

#include <array>
#include <cstring>
#include <limits>

#include "core/memory.h"
#include "core/sha1.h"
#include "core/system_clock.h"
#include "game/engine.h"
#include "game/multiplayer.h"
#include "libraries/xnet.h"

namespace
{
constexpr int32_t kAfInet = 2;       // AF_INET
constexpr int32_t kSockDgram = 2;    // SOCK_DGRAM
constexpr int32_t kIpprotoUdp = 17;  // IPPROTO_UDP
constexpr int32_t kIpprotoVdp = 254; // IPPROTO_VDP: UDP with XNet's encryption
constexpr int32_t kSolSocket = 0xFFFF;
constexpr int32_t kSoBroadcast = 32;
constexpr uint16_t kVdpPort = 1000;
constexpr uint16_t kBroadcastPort = 1001;
constexpr int32_t kStatPeer = 2;
constexpr int32_t kWsaeHostUnreach = 10065; // WSAEHOSTUNREACH
constexpr int32_t kWsaeMsgSize = 10040;     // WSAEMSGSIZE
// The Xbox's 1024 are too few for a big vehicle in many colours, which then blocks everything behind it.
// net/transport.cpp carries 1368.
constexpr uint32_t kPacketBytes = 1344;

// 1, then the primes below 10000: the table at 0x820F6DE8.
constexpr auto kPrimes = [] {
    std::array<uint32_t, 1230> table{};
    std::array<bool, 10000> composite{};
    table[0] = 1;
    size_t count = 1;
    for (uint32_t n = 2; n < composite.size(); ++n)
    {
        if (composite[n])
            continue;
        table[count++] = n;
        for (uint32_t m = n * n; m < composite.size(); m += n)
            composite[m] = true;
    }
    return table;
}();
static_assert(kPrimes[1229] == 9973);

uint32_t ReadWordBigEndian(const uint8_t* bytes)
{
    return (uint32_t{bytes[0]} << 24) | (uint32_t{bytes[1]} << 16) | (uint32_t{bytes[2]} << 8) | bytes[3];
}

uint32_t NowMilliseconds()
{
    return static_cast<uint32_t>(SystemClock_GetInstance()->GetMilliseconds());
}

// The secure socket, opened on first use; inlined wherever a secure peer is added.
void OpenVdpSocket()
{
    if (g_secureSocket != -1)
        return;
    g_secureSocket = static_cast<int32_t>(NetDll_socket_thunk(kAfInet, kSockDgram, kIpprotoVdp));
    if (g_secureSocket == -1)
        j_NetDll_WSAGetLastError();
    uint32_t nonBlocking = 1;
    if (NetDll_ioctlsocket_thunk(g_secureSocket, kFionbio, &nonBlocking) == -1)
        j_NetDll_WSAGetLastError();
    SockAddrIn address{};
    address.family = kAfInet;
    address.port = kVdpPort;
    if (NetDll_bind_thunk(g_secureSocket, &address, sizeof(address)) == -1)
        j_NetDll_WSAGetLastError();
}

int32_t BitsLeft(const BitStream* stream)
{
    return static_cast<int32_t>(8 * stream->size - 8 * stream->byteOffset - stream->bitOffset);
}

// The peer with the hash whose newest session is the via peer's newest, or -1.
int32_t FindPeerByHash(const NetPeer* via, uint64_t hash)
{
    for (const auto& [id, peer] : g_netPeers)
    {
        if (peer && peer->xnAddressHash == hash &&
            std::memcmp(&via->sessionIds.back(), &peer->sessionIds.back(), sizeof(XnKid)) == 0)
            return static_cast<int32_t>(id);
    }
    return -1;
}

// Reads the next message type from the header part, which ends at headerEnd, and moves the stream past it.
NetMessage* ReadMessageType(BitStream* stream, uint32_t start, uint32_t headerEnd, int32_t origin)
{
    BitStream header{start & 7, start >> 3, stream->buffer, headerEnd >> 3, stream->buffer, headerEnd >> 3};
    NetMessage* const message = MultiplayerPrompts_util_helper_82675350(&header, origin);
    const uint32_t position = 8 * header.byteOffset + header.bitOffset;
    stream->byteOffset = position >> 3;
    stream->bitOffset = position & 7;
    return message;
}

// Frees the messages on the list that went out in the acked packet. A sequenced one moves its type's newest acked
// number up first, unless g_keepsAckedMessages keeps it queued.
void AckMessages(NetPeer* peer, IntrusiveList* list, int32_t packet, int32_t origin, int32_t kind, uint64_t now)
{
    NetMessage* next;
    for (NetMessage* message = list->first; message; message = next)
    {
        next = message->next;
        const NetMessageResendRecord* const record = message->resendRecord;
        if (!record || !record->sendCount || !MultiplayerPrompts_util_826752E8(message, packet))
            continue;
        if (!message->vf11() && !message->vf10() && !message->vf12())
        {
            const int32_t waited = static_cast<int32_t>(now) - static_cast<int32_t>(message->firstQueuedTime);
            MultiplayerPrompts_util_82675C90(origin, kind, 46, record->sendCount, 1);
            MultiplayerPrompts_util_82675DB0(message->vf1(), 46, record->sendCount, 1);
            MultiplayerPrompts_util_82675C90(origin, kind, 47, waited, 1);
            MultiplayerPrompts_util_82675DB0(message->vf1(), 47, waited, 1);
        }
        if (g_messageSequenceBits[message->vf1()] <= 0)
        {
            IntrusiveList_Remove(list, message);
            delete message;
            continue;
        }
        if (g_keepsAckedMessages)
            continue;
        const uint32_t sequence = message->sequence;
        PeerSequenceState* const numbers = peer->sequenceStates[message->vf1()];
        const bool newer = numbers->nextToSend <= numbers->newestAcked
                               ? sequence > numbers->newestAcked || sequence < numbers->nextToSend
                               : sequence > numbers->newestAcked && sequence < numbers->nextToSend;
        if (newer)
            numbers->newestAcked = sequence;
        IntrusiveList_Remove(list, message);
        g_deletingPeerMessages = 1;
        delete message;
        g_deletingPeerMessages = 0;
    }
}

// Copies the first bits of a global stream into the packet: the whole bytes at once, then the rest.
void CopyBits(BitStream* to, BitStream* from, uint32_t bits)
{
    const uint32_t bytes = bits >> 3;
    const auto rest = static_cast<int32_t>(bits & 7);
    MultiplayerPrompts_util_826C4A08(to, from->buffer, static_cast<int32_t>(bytes));
    if (!rest)
        return;
    from->byteOffset = bytes;
    from->bitOffset = 0;
    const uint32_t value =
        rest > static_cast<int32_t>(8 * from->size - (bits & ~7u)) ? 0 : BitStream_ReadBits(from, rest);
    BitStream_WriteBits(to, value, rest);
}

// Deletes every message on the list; flagged sets g_deletingPeerMessages around each.
void DeleteMessages(IntrusiveList* list, bool flagged)
{
    while (NetMessage* const message = list->first)
    {
        IntrusiveList_Remove(list, message);
        if (flagged)
            g_deletingPeerMessages = 1;
        if (!message->GiveToCarrier())
            delete message;
        if (flagged)
            g_deletingPeerMessages = 0;
    }
}
} // namespace

// 0x826700B0, its static initializer
// 0x8266F618, its atexit destructor
// 0x821B81E8, its operator[]
std::map<uint32_t, NetPeer*> g_netPeers; // 0x82E2930C
uint32_t g_lastPeerId = 0xFFFFFFFF; // 0x82D89678
int32_t g_secureSocket = -1; // 0x82D8958C
int32_t g_broadcastSocket = -1; // 0x82D89674
uint8_t g_deletingPeerMessages; // 0x82E1AA98
uint8_t g_ethernetConnected; // 0x82E1AA99
uint32_t g_maxNetPeers; // 0x82E1AA6C
uint32_t g_peerUserDataSize; // 0x82E1AA70
uint32_t g_reliablePacketsSent; // 0x82E1AA74
uint32_t g_unansweredAckCount; // 0x82E1AA78
int32_t g_messageTypeCount; // 0x82E1AA88
int32_t* g_messageSequenceBits; // 0x82E1AA80
NetMessage* (**g_messageCreators)(); // 0x82E1AA7C
uint8_t* g_messageAllowsBroadcast; // 0x82E1AA84
bool (*g_acceptsNewPeer)(int32_t peer, BitStream* stream, const XnKid* session); // 0x82E1AA40
void (*g_onUnreadablePacket)(int32_t peer, int32_t type); // 0x82E1AA44
void (*g_handleReceivedMessages)(); // 0x82E1AA48
NetMessage* (*g_createAckRequest)(int32_t packet); // 0x82E1AA4C
NetMessage* (*g_createAck)(int32_t packet); // 0x82E1AA50
void (*g_onPeerRelayChanged)(int32_t peer); // 0x82E1AA54
NetMessage* (*g_createTerminator)(); // 0x82E1AA58
void (*g_onPacketSent)(int32_t peer, BitStream* stream, bool acked); // 0x82E1AA5C
void (*g_onPacketReceived)(int32_t from, int32_t origin, BitStream* stream); // 0x82E1AA60
void (*g_onMessageSent)(int32_t peer, NetMessage* message); // 0x82E1AA64
void (*g_onMessageReceived)(int32_t peer, NetMessage* message); // 0x82E1AA68
int32_t (*g_readMessageType)(BitStream* stream); // 0x82E1AA8C
void (*g_writeMessageType)(int32_t type, BitStream* stream); // 0x82E1AA90
float g_lastLinkCheckTime; // 0x82E1AACC
uint8_t g_headerStreamBuffer[0x800]; // 0x82E15648
uint8_t g_restStreamBuffer[0x800]; // 0x82E14E48
BitStream g_headerStream{0, 0, g_headerStreamBuffer, sizeof(g_headerStreamBuffer), g_headerStreamBuffer, sizeof(g_headerStreamBuffer)}; // 0x82D9F764
BitStream g_restStream{0, 0, g_restStreamBuffer, sizeof(g_restStreamBuffer), g_restStreamBuffer, sizeof(g_restStreamBuffer)}; // 0x82D9F77C

// 0x8266A098. A binary search that settles on the entry it last looked at.
int32_t Math_NearestPrime(uint32_t n)
{
    if (n <= 1)
        return 1;
    if (n >= 9973)
        return 9973;
    uint32_t low = 0;
    uint32_t high = 1229;
    uint32_t middle = 1;
    uint32_t last;
    do
    {
        last = middle;
        middle = (high + low) >> 1;
        const uint32_t prime = kPrimes[middle];
        if (prime == n)
            break;
        if (prime <= n)
            low = middle + 1;
        else
            high = middle - 1;
    } while (middle != last);
    return static_cast<int32_t>(kPrimes[middle]);
}

// 0x8266A108
void IntrusiveList_InsertAfter(IntrusiveList* list, NetMessage* message, NetMessage* after)
{
    if (after)
    {
        if (after->next)
            after->next->previous = message;
        message->next = after->next;
        after->next = message;
    }
    else
    {
        if (list->first)
            list->first->previous = message;
        message->next = list->first;
        list->first = message;
    }
    message->previous = after;
    if (list->last == after)
        list->last = message;
    ++list->count;
    message->list = list;
}

// 0x8266A178
void IntrusiveList_Remove(IntrusiveList* list, NetMessage* message)
{
    if (message->next)
        message->next->previous = message->previous;
    if (message->previous)
        message->previous->next = message->next;
    if (list->first == message)
        list->first = message->next;
    if (list->last == message)
        list->last = message->previous;
    message->next = nullptr;
    message->previous = nullptr;
    --list->count;
    message->list = nullptr;
}

// 0x8266A1E8
bool SyncMachinesMsg_util_8266A1E8(const NetPeer* peer, const XnKid* session)
{
    for (const XnKid& entry : peer->sessionIds)
    {
        if (std::memcmp(entry.bytes, session->bytes, sizeof(entry.bytes)) == 0)
            return true;
    }
    return false;
}

void* LoopbackPacketQueue::operator new(size_t size) noexcept
{
    return Mem_Alloc(static_cast<uint32_t>(size));
}

// 0x8266A530, the deleting destructor: the deque's, then this
void LoopbackPacketQueue::operator delete(void* block)
{
    Mem_Free(block);
}

// 0x8266A2F0. The Xbox doesn't check for an empty queue.
bool MultiplayerPrompts_util_helper_8266A2F0(LoopbackPacketQueue* queue, uint8_t* out, uint32_t size, uint32_t* length)
{
    const std::vector<uint8_t>& packet = queue->packets.front();
    if (size < packet.size())
        return false;
    std::memcpy(out, packet.data(), packet.size());
    *length = static_cast<uint32_t>(packet.size());
    if (!queue->packets.empty())
        queue->packets.pop_front();
    return true;
}

// 0x8266A3E8
void MultiplayerPrompts_util_8266A3E8(LoopbackPacketQueue* queue, const uint8_t* data, uint32_t size)
{
    queue->packets.emplace_back();
    std::vector<uint8_t>& packet = queue->packets.back();
    packet.resize(size);
    std::memcpy(packet.data(), data, size);
}

// 0x8266A5A0. Starts XNet with only the struct size and flag 1 set, then Winsock 2.2.
void Network_Startup()
{
    XNetStartupParams params = {};
    params.cfgSizeOfStruct = sizeof(XNetStartupParams);
    params.cfgFlags = 1;
    g_isNetworkUp = 0;
    if (!XNetStartup(&params))
    {
        WsaData data;
        WSAStartup(0x202, &data);
    }
}

// 0x8266A610. Opens the non-blocking secure socket on port 1000, then marks the network as up.
void Network_CreateVdpSocket()
{
    if (g_secureSocket == -1)
    {
        g_secureSocket = static_cast<int32_t>(NetDll_socket_thunk(kAfInet, kSockDgram, kIpprotoVdp));
        if (g_secureSocket == -1)
        {
            j_NetDll_WSAGetLastError();
            return;
        }
        uint32_t nonBlocking = 1;
        if (NetDll_ioctlsocket_thunk(g_secureSocket, kFionbio, &nonBlocking) == -1)
            j_NetDll_WSAGetLastError();
        SockAddrIn address{};
        address.family = kAfInet;
        address.port = kVdpPort;
        if (NetDll_bind_thunk(g_secureSocket, &address, sizeof(address)) == -1)
            j_NetDll_WSAGetLastError();
    }
    g_isNetworkUp = 1;
}

// 0x8266A6E0. Makes the peer on first sight, then (re)sets its address, session, sequence state and stats.
// A new remote peer also gets a link entry. The Xbox replaces sequenceStates and loopbackQueue without freeing them.
void Network_AddOrUpdatePeer(const NetPeerAddress* address, uint32_t id)
{
    bool added = false;
    if (!Network_FindPeer(id))
    {
        NetPeer* const created = new NetPeer;
        created->id = id;
        created->sequenceStates = nullptr;
        created->userData = nullptr;
        added = true;
        g_netPeers[id] = created;
    }
    NetPeer* const peer = g_netPeers[id];
    peer->sequenceStates = SharedVf0_util_helper_826753E0();
    peer->socketAddress = address->socketAddress;
    peer->xnAddress = address->xnAddress;

    XeCryptShaState state;
    uint8_t digest[20];
    j_XeCryptShaInit(&state);
    j_XeCryptShaUpdate(&state, peer->xnAddress.bytes, sizeof(peer->xnAddress.bytes));
    XeCryptShaFinal_thunk(&state, digest);
    uint32_t words[5];
    for (int i = 0; i < 5; ++i)
        words[i] = ReadWordBigEndian(digest + 4 * i);
    const uint32_t high = words[0] ^ words[1];
    peer->xnAddressHash = (uint64_t{high} << 32) | (high ^ words[2] ^ words[3] ^ words[4]);

    peer->sessionIds.push_back(address->sessionId);
    peer->unk04 = address->unk04;
    peer->isBroadcast = address->kind == 2;
    peer->isLoopback = address->kind == 1;
    peer->loopbackQueue = address->kind == 1 ? new LoopbackPacketQueue : nullptr;
    peer->nextPacketNumber = 0;
    peer->relayPeer = -1;
    if (NetPeer* const found = Network_FindPeer(id))
        found->relayAnswerTimes.clear();
    if (!peer->userData)
    {
        peer->userData = Mem_Alloc(g_peerUserDataSize);
        std::memset(peer->userData, 0, g_peerUserDataSize);
    }
    NetPeer* const stats = Network_FindPeer(id);
    for (int row = 1; row < 25; ++row)
    {
        for (int32_t& value : stats->stats[row])
            value = 0;
    }
    MultiplayerPrompts_util_82675C90(static_cast<int32_t>(id), kStatPeer, 31, 1, 0);
    if (!added)
        return;
    NetLinkStatsTable* const links = WorldHook4_util();
    if (Network_FindPeer(id)->isLoopback || Network_FindPeer(id)->isBroadcast)
        return;
    NetLinkStats& link = links->links[id];
    SharedVf0_util_82672F20(&link, 0, id);
    SharedVf0_util_821B67D8(links, &link, SystemClock_GetInstance()->GetMilliseconds());
    links->sendRate += link.sendRate;
    MultiplayerPrompts_util_82257F50(links);
}

void* NetPeer::operator new(size_t size) noexcept
{
    return Mem_Alloc(static_cast<uint32_t>(size));
}

void NetPeer::operator delete(void* block)
{
    Mem_Free(block);
}

// 0x8266AA10
NetPeer::NetPeer() = default;

// 0x8266ABA0
void SharedVf0_util_8266ABA0(NetPeerAddress* address, int32_t kind)
{
    *address = {};
    address->kind = kind;
}

// 0x8266AC38. The peer at the XNet address, added as a secure peer on port 1000 when it isn't known.
int32_t Network_GetOrAddPeerByInAddr(const uint32_t* address)
{
    XnAddr xnAddr;
    XnKid session;
    if (NetDll_XNetInAddrToXnAddr_thunk(*address, &xnAddr, &session))
        return -1;
    const int32_t found = Network_FindPeerIdByXnAddr(address, &xnAddr, &session);
    if (found >= 0)
        return found;
    if (g_netPeers.size() >= g_maxNetPeers)
        return -1;
    OpenVdpSocket();
    const int32_t id = static_cast<int32_t>(Network_AllocPeerId());
    if (id >= 0)
    {
        NetPeerAddress peer{};
        peer.kind = 0;
        peer.unk04 = 1;
        peer.socketAddress.family = kAfInet;
        peer.socketAddress.port = kVdpPort;
        peer.socketAddress.address = *address;
        peer.xnAddress = xnAddr;
        peer.sessionId = session;
        Network_AddOrUpdatePeer(&peer, static_cast<uint32_t>(id));
    }
    return id;
}

// 0x8266ADB8
int32_t Common_util_helper_8266ADB8(int32_t peer)
{
    int32_t count = 0;
    if (peer < 0)
        return 0;
    for (const auto& [id, other] : g_netPeers)
    {
        if (other && other->relayPeer == peer)
            ++count;
    }
    return count;
}

// 0x8266AEA8
int32_t Common_util_helper_8266AEA8(int32_t peer)
{
    int32_t count = 0;
    if (peer < 0 || !Network_HasPeer(static_cast<uint32_t>(peer)))
        return 0;
    const uint32_t now = NowMilliseconds();
    for (const auto& [id, other] : g_netPeers)
    {
        if (!other)
            continue;
        const auto it = other->relayAnswerTimes.find(static_cast<uint32_t>(peer));
        if (it == other->relayAnswerTimes.end())
            continue;
        const uint32_t heard = static_cast<uint32_t>(it->second);
        if (heard && now > heard && now - heard < 5000)
            ++count;
    }
    return count;
}

// 0x8266B0E0. Opens the broadcast socket on port 1001, then adds the peer sending to 255.255.255.255 there.
int32_t SharedVf0_helper_8266B0E0()
{
    if (g_broadcastSocket == -1)
    {
        g_broadcastSocket = static_cast<int32_t>(NetDll_socket_thunk(kAfInet, kSockDgram, kIpprotoUdp));
        if (g_broadcastSocket == -1)
            j_NetDll_WSAGetLastError();
        uint32_t nonBlocking = 1;
        if (NetDll_ioctlsocket_thunk(g_broadcastSocket, kFionbio, &nonBlocking) == -1)
            j_NetDll_WSAGetLastError();
        const int32_t broadcast = 1;
        if (setsockopt(g_broadcastSocket, kSolSocket, kSoBroadcast, &broadcast, sizeof(broadcast)) == -1)
            j_NetDll_WSAGetLastError();
        SockAddrIn address{};
        address.family = kAfInet;
        address.port = kBroadcastPort;
        if (NetDll_bind_thunk(g_broadcastSocket, &address, sizeof(address)) == -1)
            j_NetDll_WSAGetLastError();
    }
    const int32_t found = SharedVf0_util_8226BDB0();
    if (found >= 0 || g_netPeers.size() >= g_maxNetPeers)
        return found;
    const int32_t id = static_cast<int32_t>(Network_AllocPeerId());
    if (id >= 0)
    {
        NetPeerAddress address;
        SharedVf0_util_8266ABA0(&address, 2);
        address.socketAddress.family = kAfInet;
        address.socketAddress.address = 0xFFFFFFFF;
        address.socketAddress.port = kBroadcastPort;
        Network_AddOrUpdatePeer(&address, static_cast<uint32_t>(id));
    }
    return id;
}

// 0x8266B210
int32_t JoinReplyMsg_util()
{
    if (g_netPeers.size() >= g_maxNetPeers)
        return -1;
    const int32_t id = static_cast<int32_t>(Network_AllocPeerId());
    if (id >= 0)
    {
        NetPeerAddress address;
        SharedVf0_util_8266ABA0(&address, 1);
        Network_AddOrUpdatePeer(&address, static_cast<uint32_t>(id));
    }
    return id;
}

// 0x8266B280
bool Network_HasPeer(uint32_t id)
{
    return g_netPeers.find(id) != g_netPeers.end();
}

// 0x8266B2E8. Frees the peer's messages, acks, sequence state, loopback queue and user data, and stops
// relaying through it; its secure address is unregistered unless the connection is already lost.
void Network_RemovePeer(uint32_t id)
{
    const auto it = g_netPeers.find(id);
    if (it == g_netPeers.end())
        return;
    SharedVf0_util_helper_82672AB0(WorldHook4_util(), id);
    NetPeer* const peer = it->second;
    if (peer->sequenceStates)
    {
        Mem_Free(peer->sequenceStates);
        peer->sequenceStates = nullptr;
    }
    DeleteMessages(&peer->resendQueue, true);
    DeleteMessages(&peer->sendQueue, true);
    DeleteMessages(&peer->receivedMessages, false);
    DeleteMessages(&peer->deliveredMessages, false);
    for (const auto& [packet, ack] : peer->ackRequests)
        delete ack;
    peer->ackRequests.clear();
    MultiplayerPrompts_util_82675C90(static_cast<int32_t>(id), kStatPeer, 32, 1, 0);
    peer->relayPeer = -1;
    if (NetPeer* const found = Network_FindPeer(id))
        found->relayAnswerTimes.clear();
    if (peer->socketAddress.address && NetDll_XNetGetConnectStatus_thunk(peer->socketAddress.address) != 3)
        NetDll_XNetUnregisterInAddr_thunk(peer->socketAddress.address);
    if (peer->isLoopback)
    {
        delete peer->loopbackQueue;
        peer->loopbackQueue = nullptr;
        peer->isLoopback = 0;
    }
    for (const auto& [otherId, other] : g_netPeers)
    {
        if (other && other->relayPeer == static_cast<int32_t>(id))
            other->relayPeer = -1;
    }
    Mem_Free(peer->userData);
    peer->userData = nullptr;
    delete peer;
    it->second = nullptr;
    g_netPeers.erase(it);
}

// 0x8266B960. Matches the XNADDR within the session first, then the IN_ADDR alone.
int32_t Network_FindPeerIdByXnAddr(const uint32_t* address, const XnAddr* xnAddr, const XnKid* session)
{
    for (const auto& [id, peer] : g_netPeers)
    {
        if (std::memcmp(xnAddr->bytes, peer->xnAddress.bytes, sizeof(xnAddr->bytes)) == 0 &&
            SyncMachinesMsg_util_8266A1E8(peer, session))
        {
            if (static_cast<int32_t>(id) != -1)
                return static_cast<int32_t>(id);
            break;
        }
    }
    if (address && *address)
    {
        for (const auto& [id, peer] : g_netPeers)
        {
            if (peer->socketAddress.address == *address)
                return static_cast<int32_t>(id);
        }
    }
    return -1;
}

// 0x8266BB88. Moves the resends that are due back onto the send queue, dropping those whose record gave up.
void MultiplayerPrompts_util_helper_8266BB88(NetPeer* peer, uint64_t now)
{
    const int64_t time = static_cast<int64_t>(now);
    NetMessage* next;
    for (NetMessage* message = peer->resendQueue.first; message; message = next)
    {
        next = message->next;
        if (time < message->resendRecord->nextSendTime)
            break;
        IntrusiveList_Remove(&peer->resendQueue, message);
        const int64_t giveUp = message->resendRecord->giveUpTime;
        if (giveUp >= 0 && giveUp <= time && message->vf15())
        {
            delete message;
            continue;
        }
        if (!message->resendRecord || !message->resendRecord->sendCount)
            message->firstQueuedTime = now;
        message->vf13(now);
        NetMessage* after = peer->sendQueue.last;
        while (after && after->queueTime > message->queueTime)
            after = after->previous;
        IntrusiveList_InsertAfter(&peer->sendQueue, message, after);
    }
}

// 0x8266BC98. A number fits within a quarter past the newest acked and half past the oldest still out.
bool MultiplayerPrompts_util_helper_8266BC98(NetPeer* peer, uint32_t id, uint64_t now, NetMessage* message,
                                             OutgoingPacket* packet)
{
    const auto peerId = static_cast<int32_t>(id);
    bool numbered = false;
    const bool split = !peer->isBroadcast;
    const int32_t kind = peer->relayPeer < 0 ? kStatPeer : 0;
    if (g_messageSequenceBits[message->vf1()] <= 0)
    {
        message->vf3(&g_headerStream);
        if (split)
            message->vf5(&g_restStream);
    }
    else
    {
        if (!packet->oldestNumbersFound)
        {
            PeerSequenceState** const state = peer->sequenceStates;
            for (int32_t type = 0; type < g_messageTypeCount; ++type)
            {
                if (state[type])
                    state[type]->oldestQueued = state[type]->nextToSend;
            }
            MultiplayerPrompts_util_826757B0(state, &peer->sendQueue);
            MultiplayerPrompts_util_826757B0(state, &peer->resendQueue);
            packet->oldestNumbersFound = 1;
        }
        uint32_t sequence;
        if (!message->hasSequence)
        {
            sequence = peer->sequenceStates[message->vf1()]->nextToSend;
            const int32_t type = message->vf1();
            const PeerSequenceState* const numbers = peer->sequenceStates[type];
            const uint32_t count = 1u << g_messageSequenceBits[type];
            const uint32_t acked = numbers->newestAcked;
            uint32_t ahead = (count >> 2) + acked;
            if (ahead >= count)
                ahead -= count;
            bool fits = ahead <= acked ? sequence >= acked || sequence <= ahead
                                       : sequence >= acked && sequence <= ahead;
            if (fits)
            {
                const uint32_t oldest = numbers->oldestQueued;
                uint32_t limit = (count >> 1) + oldest;
                if (limit >= count)
                    limit -= count;
                fits = limit <= oldest ? sequence >= oldest || sequence < limit
                                       : sequence >= oldest && sequence < limit;
            }
            if (!fits)
            {
                MultiplayerPrompts_util_82675C90(peerId, kind, 36, 1, 0);
                MultiplayerPrompts_util_82675DB0(message->vf1(), 36, 1, 0);
                IntrusiveList_Remove(&peer->sendQueue, message);
                if (!message->resendRecord)
                {
                    g_deletingPeerMessages = 1;
                    delete message;
                    g_deletingPeerMessages = 0;
                    return true;
                }
                MultiplayerPrompts_shared_826751C8(message, now);
                NetMessage* after = peer->resendQueue.last;
                while (after && after->resendRecord->nextSendTime > message->resendRecord->nextSendTime)
                    after = after->previous;
                IntrusiveList_InsertAfter(&peer->resendQueue, message, after);
                return true;
            }
            message->hasSequence = 1;
            numbered = true;
            message->sequence = static_cast<uint16_t>(sequence);
        }
        else
        {
            sequence = message->sequence;
        }
        message->vf3(&g_headerStream);
        if (split)
            message->vf5(&g_restStream);
        BitStream_WriteBits(&g_headerStream, sequence, g_messageSequenceBits[message->vf1()]);
    }

    const uint32_t headerBits = 8 * g_headerStream.byteOffset + g_headerStream.bitOffset;
    const uint32_t restBits = 8 * g_restStream.byteOffset + g_restStream.bitOffset;
    uint32_t total = (headerBits + 7) & ~7u;
    if (split)
        total += restBits + 16;
    if (total > 8 * packet->stream->size)
    {
        if (numbered)
        {
            message->hasSequence = 0;
            message->sequence = 0;
        }
        return false;
    }
    int32_t lastType;
    int32_t lastRestBits;
    if (!message->resendRecord || packet->ackRequest)
    {
        MultiplayerPrompts_util_82675C90(peerId, kind, 16, 1, 0);
        MultiplayerPrompts_util_82675DB0(message->vf1(), 16, 1, 0);
        MultiplayerPrompts_util_82675DB0(message->vf1(), 3, static_cast<int32_t>(headerBits - packet->headerBits), 0);
        lastRestBits = static_cast<int32_t>(restBits - packet->restBits);
        lastType = message->vf1();
    }
    else
    {
        // The first reliable message in the packet brings the message asking for its ack.
        packet->packetNumber = peer->nextPacketNumber;
        packet->ackRequest = g_createAckRequest(packet->packetNumber);
        packet->ackRequest->vf18(peerId);
        packet->ackRequest->vf3(&g_headerStream);
        packet->ackRequest->vf5(&g_restStream);
        const uint32_t askHeaderBits = 8 * g_headerStream.byteOffset + g_headerStream.bitOffset;
        const uint32_t askRestBits = 8 * g_restStream.byteOffset + g_restStream.bitOffset;
        uint32_t withAsk = ((askHeaderBits + 7) & ~7u) + askRestBits;
        if (split)
            withAsk += 16;
        if (withAsk > 8 * packet->stream->size)
        {
            if (numbered)
            {
                message->hasSequence = 0;
                message->sequence = 0;
            }
            delete packet->ackRequest;
            packet->ackRequest = nullptr;
            return false;
        }
        MultiplayerPrompts_util_82675C90(peerId, kind, 16, 1, 0);
        MultiplayerPrompts_util_82675DB0(message->vf1(), 16, 1, 0);
        MultiplayerPrompts_util_82675DB0(message->vf1(), 3, static_cast<int32_t>(headerBits - packet->headerBits), 0);
        MultiplayerPrompts_util_82675DB0(message->vf1(), 4, static_cast<int32_t>(restBits - packet->restBits), 0);
        MultiplayerPrompts_util_82675C90(peerId, kind, 16, 1, 0);
        MultiplayerPrompts_util_82675DB0(packet->ackRequest->vf1(), 16, 1, 0);
        MultiplayerPrompts_util_82675DB0(packet->ackRequest->vf1(), 3, static_cast<int32_t>(askHeaderBits - headerBits), 0);
        lastType = packet->ackRequest->vf1();
        lastRestBits = static_cast<int32_t>(askRestBits - restBits);
    }
    MultiplayerPrompts_util_82675DB0(lastType, 4, lastRestBits, 0);
    IntrusiveList_Remove(&peer->sendQueue, message);
    IntrusiveList_InsertAfter(&packet->messages, message, packet->messages.last);
    if (message->resendRecord && message->resendRecord->sendCount)
    {
        const auto resentHeader = static_cast<int32_t>(headerBits - packet->headerBits);
        const auto resentRest = static_cast<int32_t>(restBits - packet->restBits);
        MultiplayerPrompts_util_82675C90(peerId, kind, 17, 1, 0);
        MultiplayerPrompts_util_82675DB0(message->vf1(), 17, 1, 0);
        MultiplayerPrompts_util_82675C90(peerId, kind, 18, resentHeader, 0);
        MultiplayerPrompts_util_82675DB0(message->vf1(), 18, resentHeader, 0);
        MultiplayerPrompts_util_82675C90(peerId, kind, 19, resentRest, 0);
        MultiplayerPrompts_util_82675DB0(message->vf1(), 19, resentRest, 0);
    }
    if (g_messageSequenceBits[message->vf1()] > 0)
    {
        MultiplayerPrompts_util_82675C90(peerId, kind, 37, 1, 0);
        MultiplayerPrompts_util_82675DB0(message->vf1(), 37, 1, 0);
        MultiplayerPrompts_util_82675C90(peerId, kind, 38, g_messageSequenceBits[message->vf1()], 0);
        MultiplayerPrompts_util_82675DB0(message->vf1(), 38, g_messageSequenceBits[message->vf1()], 0);
        if (message->resendRecord && message->resendRecord->sendCount)
        {
            MultiplayerPrompts_util_82675C90(peerId, kind, 39, 1, 0);
            MultiplayerPrompts_util_82675DB0(message->vf1(), 39, 1, 0);
            MultiplayerPrompts_util_82675C90(peerId, kind, 40, g_messageSequenceBits[message->vf1()], 0);
            MultiplayerPrompts_util_82675DB0(message->vf1(), 40, g_messageSequenceBits[message->vf1()], 0);
        }
    }
    if (numbered)
    {
        const int32_t type = message->vf1();
        PeerSequenceState* const numbers = peer->sequenceStates[type];
        if (++numbers->nextToSend >= 1u << g_messageSequenceBits[type])
            numbers->nextToSend = 0;
    }
    packet->headerBits = 8 * g_headerStream.byteOffset + g_headerStream.bitOffset;
    packet->restBits = 8 * g_restStream.byteOffset + g_restStream.bitOffset;
    message->vf7(&g_headerStream);
    message->lastSentTime = now;
    if (g_onMessageSent)
        g_onMessageSent(peerId, message);
    return true;
}

// 0x8266C680. Lays out the header's length, the header, a pad to the byte, then the rest; reliable messages go to
// wait for their ack and the others are freed.
bool MultiplayerPrompts_util_helper_8266C680(NetPeer* peer, uint32_t id, uint64_t now, OutgoingPacket* packet)
{
    const auto peerId = static_cast<int32_t>(id);
    const int32_t kind = peer->relayPeer < 0 ? kStatPeer : 0;
    const bool split = !peer->isBroadcast;
    BitStream* const stream = packet->stream;
    uint16_t headerBytes = static_cast<uint16_t>((packet->headerBits + 7) >> 3);
    if (split)
        MultiplayerPrompts_util_826C4A08(stream, &headerBytes, 2);
    CopyBits(stream, &g_headerStream, packet->headerBits);
    if (g_createTerminator && (stream->bitOffset & 7))
    {
        NetMessage* const pad = g_createTerminator();
        pad->vf18(peerId);
        pad->vf3(stream);
        delete pad;
    }
    int32_t padBits = static_cast<int32_t>(stream->bitOffset & 7);
    if (padBits)
    {
        padBits = 8 - padBits;
        BitStream_WriteBits(stream, 0, padBits);
    }
    if (split)
        CopyBits(stream, &g_restStream, packet->restBits);

    bool reliable = false;
    while (NetMessage* const message = packet->messages.first)
    {
        if ((!message->resendRecord || !message->resendRecord->sendCount) && !message->vf11() && !message->vf10() && !message->vf12())
        {
            const int32_t waited = static_cast<int32_t>(now) - static_cast<int32_t>(message->firstQueuedTime);
            MultiplayerPrompts_util_82675C90(peerId, kind, 45, waited, 1);
            MultiplayerPrompts_util_82675DB0(message->vf1(), 45, waited, 1);
        }
        IntrusiveList_Remove(&packet->messages, message);
        NetMessageResendRecord* const record = message->resendRecord;
        if (!record)
        {
            delete message;
            continue;
        }
        if (++record->newestPacket >= 20)
            record->newestPacket = 0;
        if (record->newestPacket == record->oldestPacket || record->oldestPacket < 0)
        {
            if (++record->oldestPacket >= 20)
                record->oldestPacket = 0;
        }
        record->packetNumbers[record->newestPacket] = packet->packetNumber;
        ++record->sendCount;
        MultiplayerPrompts_shared_826751C8(message, now);
        NetMessage* after = peer->resendQueue.last;
        while (after && after->resendRecord->nextSendTime > record->nextSendTime)
            after = after->previous;
        IntrusiveList_InsertAfter(&peer->resendQueue, message, after);
        reliable = true;
    }

    if (MultiplayerPrompts_util_82675A00(peerId, kind))
    {
        int32_t relay = peer->relayPeer;
        int32_t target = peerId;
        if (relay < 0)
        {
            target = -1;
            relay = peerId;
        }
        MultiplayerPrompts_shared_82675FF8(MultiplayerPrompts_shared_82675F70(), stream, relay, target, kind, true,
                                           split, now);
    }
    if (g_onPacketSent)
        g_onPacketSent(peerId, stream, reliable);
    const int32_t size = static_cast<int32_t>(stream->byteOffset + (stream->bitOffset != 0));
    const int32_t payload = size - (split ? 2 : 0);
    const int32_t padding = payload % 8 == 0 ? 0 : 8 - payload % 8;
    uint32_t sent = 0;
    if (peer->isLoopback)
    {
        MultiplayerPrompts_util_8266A3E8(peer->loopbackQueue, stream->buffer, static_cast<uint32_t>(size));
    }
    else
    {
        const int32_t socket = peer->isBroadcast ? g_broadcastSocket : g_secureSocket;
        WsaBuf buffer{static_cast<uint32_t>(size), stream->buffer};
        sent = static_cast<uint32_t>(size);
        const SockAddrIn* const to = peer->relayPeer < 0 ? &peer->socketAddress : &Network_FindPeer(peer->relayPeer)->socketAddress;
        if (WSASendTo(static_cast<uint32_t>(socket), &buffer, 1, &sent, 0, to, sizeof(SockAddrIn), nullptr,
                      nullptr) != 0)
        {
            int32_t last;
            if (j_NetDll_WSAGetLastError() == kWsaeHostUnreach)
            {
                MultiplayerPrompts_util_82675C90(peerId, kind, 6, 1, 0);
                MultiplayerPrompts_util_82675C90(peerId, kind, 7, padding + payload, 0);
                MultiplayerPrompts_util_82675C90(peerId, kind, 8, static_cast<int32_t>(packet->headerBits), 0);
                MultiplayerPrompts_util_82675C90(peerId, kind, 9, static_cast<int32_t>(packet->restBits), 0);
                last = 10;
            }
            else
            {
                MultiplayerPrompts_util_82675C90(peerId, kind, 11, 1, 0);
                MultiplayerPrompts_util_82675C90(peerId, kind, 12, padding + payload, 0);
                MultiplayerPrompts_util_82675C90(peerId, kind, 13, static_cast<int32_t>(packet->headerBits), 0);
                MultiplayerPrompts_util_82675C90(peerId, kind, 14, static_cast<int32_t>(packet->restBits), 0);
                last = 15;
            }
            MultiplayerPrompts_util_82675C90(peerId, kind, last, 8 * padding + padBits, 0);
            return false;
        }
    }
    MultiplayerPrompts_util_82672C90(WorldHook4_util(), id, static_cast<int32_t>(sent), reliable);
    MultiplayerPrompts_util_82675C90(peerId, kind, 0, 1, 0);
    MultiplayerPrompts_util_82675C90(peerId, kind, 1, padding + payload, 0);
    MultiplayerPrompts_util_82675C90(peerId, kind, 3, static_cast<int32_t>(packet->headerBits), 0);
    MultiplayerPrompts_util_82675C90(peerId, kind, 4, static_cast<int32_t>(packet->restBits), 0);
    MultiplayerPrompts_util_82675C90(peerId, kind, 5, 8 * padding + padBits, 0);
    MultiplayerPrompts_shared_82675E70(peerId, kind, payload);
    MultiplayerPrompts_util_82675C90(peerId, kind, 44, payload, 1);
    return true;
}

// 0x8266CE80. Sends packets while the oldest queued message is due, up to the link's budget for a remote peer.
// Each starts with a relay header: a bit, then for a relayed peer 0, whether it's new, and its hash.
void MultiplayerPrompts_util_helper_8266CE80(uint32_t id)
{
    NetPeer* const peer = g_netPeers[id];
    const uint64_t now = SystemClock_GetInstance()->GetMilliseconds();
    MultiplayerPrompts_util_helper_8266BB88(peer, now);
    uint32_t budget = 0;
    const bool loopback = Network_FindPeer(id)->isLoopback;
    const bool broadcast = Network_FindPeer(id)->isBroadcast;
    if (!loopback && !broadcast)
        budget = MultiplayerPrompts_util_helper_82672E08(WorldHook4_util(), id);
    uint32_t sent = 0;
    bool due;
    do
    {
        if (!loopback && !broadcast && sent >= budget)
            break;
        due = peer->sendQueue.first && static_cast<uint32_t>(now) >= static_cast<uint32_t>(peer->sendQueue.first->queueTime);
        if (!due)
            break;
        uint8_t buffer[kPacketBytes + 128];
        BitStream stream{0, 0, buffer, kPacketBytes, buffer, kPacketBytes};
        g_headerStream.bitOffset = 0;
        g_headerStream.byteOffset = 0;
        g_restStream.bitOffset = 0;
        g_restStream.byteOffset = 0;
        OutgoingPacket packet;
        packet.stream = &stream;
        if (!peer->isBroadcast)
        {
            if (peer->relayPeer < 0)
            {
                BitStream_WriteBits(&g_headerStream, 0, 1);
            }
            else
            {
                BitStream_WriteBits(&g_headerStream, 1, 1);
                BitStream_WriteBits(&g_headerStream, 0, 1);
                BitStream_WriteBits(&g_headerStream, peer->announcesRelay == 0, 1);
                BitStream_WriteBytes(&g_headerStream, &peer->xnAddressHash, 8);
            }
        }
        NetMessage* message = peer->sendQueue.first;
        while (message)
        {
            if (!message->vf16())
            {
                message = message->next;
                continue;
            }
            NetMessage* const next = message->next;
            if (!MultiplayerPrompts_util_helper_8266BC98(peer, id, now, message, &packet))
                break;
            message = next;
        }
        if (packet.ackRequest)
        {
            packet.ackRequest->lastSentTime = now;
            peer->ackRequests[static_cast<uint32_t>(packet.packetNumber)] = packet.ackRequest;
            packet.ackRequest = nullptr;
            ++peer->nextPacketNumber;
        }
        if (packet.messages.first)
            sent += MultiplayerPrompts_util_helper_8266C680(peer, id, now, &packet) ? 1 : 0;
        else
            due = false;
    } while (due);
    if (!sent)
        return;
    for (NetMessage* message = peer->sendQueue.first; message;)
    {
        NetMessage* const next = message->next;
        if (!message->resendRecord && message->vf17())
            delete message;
        message = next;
    }
}

// 0x8266D1A8
void MultiplayerPrompts_util_helper_8266D1A8()
{
    for (const auto& [id, peer] : g_netPeers)
    {
        MultiplayerPrompts_util_helper_8266CE80(id);
        MultiplayerPrompts_util_helper_8266F338(peer);
    }
}

// 0x8266D278. An unknown sender becomes a secure peer while the network is up, if g_acceptsNewPeer accepts the
// packet; either way its bits are read again from the start.
int32_t MultiplayerPrompts_util_helper_8266D278(const SockAddrIn* from, BitStream* stream)
{
    XnAddr xnAddr;
    XnKid session;
    if (NetDll_XNetInAddrToXnAddr_thunk(from->address, &xnAddr, &session))
    {
        MultiplayerPrompts_util_82675C90(0, kStatPeer, 27, 1, 0);
        return -1;
    }
    const int32_t found = Network_FindPeerIdByXnAddr(&from->address, &xnAddr, &session);
    if (found >= 0)
        return found;
    if (!g_isNetworkUp)
    {
        MultiplayerPrompts_util_82675C90(0, kStatPeer, 27, 1, 0);
        return found;
    }
    const auto id = static_cast<int32_t>(Network_AllocPeerId());
    if (id < 0)
    {
        MultiplayerPrompts_util_82675C90(0, kStatPeer, 28, 1, 0);
        return id;
    }
    OpenVdpSocket();
    NetPeerAddress address{};
    address.socketAddress = *from;
    address.xnAddress = xnAddr;
    address.sessionId = session;
    Network_AddOrUpdatePeer(&address, static_cast<uint32_t>(id));
    if (!g_acceptsNewPeer)
    {
        MultiplayerPrompts_util_82675C90(id, kStatPeer, 30, 1, 0);
        return id;
    }
    if (BitsLeft(stream) >= 16)
        BitStream_ReadBits(stream, 16);
    const bool relayed = BitsLeft(stream) >= 1 && BitStream_ReadBits(stream, 1);
    if (relayed || !g_acceptsNewPeer(id, stream, &session))
    {
        MultiplayerPrompts_util_82675C90(id, kStatPeer, 29, 1, 0);
        Network_RemovePeer(static_cast<uint32_t>(id));
        stream->bitOffset = 0;
        stream->byteOffset = 0;
        return -1;
    }
    MultiplayerPrompts_util_82675C90(id, kStatPeer, 30, 1, 0);
    stream->bitOffset = 0;
    stream->byteOffset = 0;
    return id;
}

// 0x8266D550. A relayed packet names a peer by its hash. Direction 0 asks this machine to pass it on, marked as
// from the sender; direction 1 brings one from that peer, which then talks through the sender. Returns the
// peer it's from, or -1 when it's not for this machine.
int32_t MultiplayerPrompts_util_helper_8266D550(NetPeer* peer, int32_t id, uint64_t now, int32_t direction,
                                                int32_t unnamed, BitStream* stream, int32_t size)
{
    const bool split = !peer->isBroadcast;
    if (direction == 1)
    {
        uint64_t hash = 0;
        BitStream_ReadBytes(stream, &hash, 8);
        const int32_t origin = FindPeerByHash(peer, hash);
        if (MultiplayerPrompts_util_82675A00(origin, 1))
            MultiplayerPrompts_shared_82675FF8(MultiplayerPrompts_shared_82675F70(), stream, id, origin, 1, false,
                                               split, now);
        if (unnamed || origin == -1)
            return origin;
        NetPeer* const known = origin >= 0 ? Network_FindPeer(static_cast<uint32_t>(origin)) : nullptr;
        const int32_t relay = known ? known->relayPeer : -1;
        if (relay != id && g_onPeerRelayChanged)
            g_onPeerRelayChanged(origin);
        NetPeer* const relayed = Network_FindPeer(static_cast<uint32_t>(origin));
        relayed->relayPeer = id;
        relayed->announcesRelay = 0;
        return origin;
    }
    if (direction != 0)
        return -1;

    uint64_t hash = 0;
    BitStream_ReadBytes(stream, &hash, 8);
    const int32_t target = FindPeerByHash(peer, hash);
    MultiplayerPrompts_util_82675C90(id, 0, 20, 1, 0);
    MultiplayerPrompts_util_82675C90(id, 0, 21, size, 0);
    MultiplayerPrompts_util_82675C90(id, 0, 22, size, 0);
    if (MultiplayerPrompts_util_82675A00(id, 0))
        MultiplayerPrompts_shared_82675FF8(MultiplayerPrompts_shared_82675F70(), stream, id, target, 0, false, split,
                                           now);
    if (target < 0)
        return -1;
    NetPeer* const to = g_netPeers[static_cast<uint32_t>(target)];
    if (to->relayPeer >= 0)
        return -1;
    // Turns the relay header around in place: direction 1, then the sender's hash.
    BitStream rewrite{0, 0, stream->buffer, static_cast<uint32_t>(size), stream->buffer, static_cast<uint32_t>(size)};
    if (8 * size >= 16)
        BitStream_ReadBits(&rewrite, 16);
    if (BitsLeft(&rewrite) >= 1)
        BitStream_ReadBits(&rewrite, 1);
    BitStream_WriteBits(&rewrite, 1, 1);
    if (BitsLeft(&rewrite) >= 1)
        BitStream_ReadBits(&rewrite, 1);
    BitStream_WriteBytes(&rewrite, &peer->xnAddressHash, 8);
    MultiplayerPrompts_util_82675C90(target, 1, 0, 1, 0);
    MultiplayerPrompts_util_82675C90(target, 1, 1, size, 0);
    MultiplayerPrompts_util_82675C90(target, 1, 2, size, 0);
    MultiplayerPrompts_shared_82675E70(target, 1, size);
    MultiplayerPrompts_util_82675C90(target, 1, 44, size, 1);
    if (MultiplayerPrompts_util_82675A00(target, 1))
        MultiplayerPrompts_shared_82675FF8(MultiplayerPrompts_shared_82675F70(), stream, target, id, 1, true, split,
                                           now);
    const int32_t socket = peer->isBroadcast ? g_broadcastSocket : g_secureSocket;
    WsaBuf buffer{stream->size, stream->buffer};
    uint32_t sent = stream->size;
    if (WSASendTo(static_cast<uint32_t>(socket), &buffer, 1, &sent, 0, &to->socketAddress, sizeof(SockAddrIn), nullptr,
                  nullptr) != 0)
        j_NetDll_WSAGetLastError();
    peer->relayAnswerTimes[static_cast<uint32_t>(target)] = SystemClock_GetInstance()->GetMilliseconds();
    return -1;
}

// 0x8266DCA8. Answers a message wanting an ack, frees what an ack covers, then queues the message for the game
// unless it's a repeat or out of its sequence window.
void MultiplayerPrompts_util_helper_8266DCA8(NetPeer* peer, int32_t from, int32_t origin, NetMessage* message,
                                             uint64_t now, int32_t kind)
{
    if (message->vf10())
    {
        NetMessage* const ack = g_createAck(message->packetNumber);
        ack->vf18(origin);
        if (origin != from)
            ack->vf19(from);
        ack->vf13(now);
        IntrusiveList_InsertAfter(&peer->sendQueue, ack, nullptr);
    }
    if (message->vf11() && !g_ignoresAcks)
    {
        AckMessages(peer, &peer->resendQueue, message->packetNumber, origin, kind, now);
        AckMessages(peer, &peer->sendQueue, message->packetNumber, origin, kind, now);
        const auto it = peer->ackRequests.find(static_cast<uint32_t>(message->packetNumber));
        if (it != peer->ackRequests.end())
        {
            NetMessage* const asked = it->second;
            MultiplayerPrompts_util_82672BB0(WorldHook4_util(), asked);
            delete asked;
            peer->ackRequests.erase(it);
        }
    }
    MultiplayerPrompts_util_82675C90(origin, kind, 26, 1, 0);
    MultiplayerPrompts_util_82675DB0(message->vf1(), 26, 1, 0);
    bool keep = true;
    if (g_messageSequenceBits[message->vf1()] > 0)
    {
        g_readingPeer = static_cast<uint32_t>(origin);
        const uint32_t sequence = message->sequence;
        keep = MultiplayerPrompts_util_82675890(peer->sequenceStates, message->vf1(), sequence);
    }
    if (keep && !message->vf8())
        IntrusiveList_InsertAfter(&peer->receivedMessages, message, peer->receivedMessages.last);
    else
        delete message;
}

// 0x8266E470. Reads one packet from the socket, or from the loopback peer's queue; false once there's none.
// Message types come from the header part, and each message reads its own fields after them.
bool MultiplayerPrompts_util_helper_8266E470(int32_t socket, int32_t id)
{
    const uint64_t now = SystemClock_GetInstance()->GetMilliseconds();
    uint8_t buffer[kPacketBytes + 128];
    BitStream stream{0, 0, buffer, kPacketBytes + 128, buffer, kPacketBytes + 128};
    uint32_t received = 0;
    SockAddrIn from{};
    bool failed;
    if (id < 0 || !Network_FindPeer(static_cast<uint32_t>(id))->isLoopback)
    {
        int32_t fromLength = sizeof(SockAddrIn);
        uint32_t flags = 0;
        WsaBuf buffers{stream.size, stream.buffer};
        failed = Socket_RecvFrom(static_cast<uint32_t>(socket), &buffers, 1, &received, &flags, &from, &fromLength,
                                 nullptr, nullptr) != 0;
    }
    else
    {
        LoopbackPacketQueue* const queue = g_netPeers[static_cast<uint32_t>(id)]->loopbackQueue;
        failed = !queue->packets.empty() &&
                 !MultiplayerPrompts_util_helper_8266A2F0(queue, stream.buffer, stream.size, &received);
    }
    if (failed)
    {
        if (j_NetDll_WSAGetLastError() == kWsaeMsgSize)
        {
            MultiplayerPrompts_util_82675C90(0, kStatPeer, 27, 1, 0);
            if (g_onUnreadablePacket)
                g_onUnreadablePacket(id, -1);
        }
        return false;
    }
    if (!received)
        return false;
    stream.size = received;
    if (id < 0)
    {
        id = MultiplayerPrompts_util_helper_8266D278(&from, &stream);
        if (id < 0)
            return true;
    }

    NetPeer* const peer = g_netPeers[static_cast<uint32_t>(id)];
    const bool split = !peer->isBroadcast;
    uint16_t headerBytes = 0;
    uint32_t headerEnd;
    if (split)
    {
        BitStream_ReadBytes(&stream, &headerBytes, 2);
        headerEnd = 8 * (headerBytes + 2);
    }
    else
    {
        headerEnd = 8 * stream.size;
    }
    bool relayed = false;
    int32_t kind = kStatPeer;
    int32_t unnamed = 2;
    if (split)
    {
        relayed = BitsLeft(&stream) >= 1 && BitStream_ReadBits(&stream, 1);
        if (relayed)
        {
            kind = BitsLeft(&stream) >= 1 ? static_cast<int32_t>(BitStream_ReadBits(&stream, 1)) : 0;
            unnamed = BitsLeft(&stream) >= 1 ? static_cast<int32_t>(BitStream_ReadBits(&stream, 1)) : 0;
        }
    }
    if (MultiplayerPrompts_util_82675A00(id, kStatPeer) && !relayed)
        MultiplayerPrompts_shared_82675FF8(MultiplayerPrompts_shared_82675F70(), &stream, id, -1, kStatPeer, false,
                                           split, now);
    const int32_t origin =
        relayed ? MultiplayerPrompts_util_helper_8266D550(peer, id, now, kind, unnamed, &stream,
                                                          static_cast<int32_t>(received))
                : id;
    if (g_onPacketReceived)
    {
        const uint32_t position = 8 * stream.byteOffset + stream.bitOffset;
        g_onPacketReceived(id, origin, &stream);
        stream.byteOffset = position >> 3;
        stream.bitOffset = position & 7;
    }
    if (origin < 0)
        return true;

    NetPeer* const target = g_netPeers[static_cast<uint32_t>(origin)];
    IntrusiveList messages;
    uint32_t start = 8 * stream.byteOffset + stream.bitOffset;
    NetMessage* message = ReadMessageType(&stream, start, headerEnd, origin);
    if (!message && g_onUnreadablePacket)
        g_onUnreadablePacket(origin, -1);
    while (message)
    {
        message->vf18(origin);
        if (origin != id)
            message->vf19(id);
        message->vf4(&stream);
        if (g_onMessageReceived)
            g_onMessageReceived(origin, message);
        if (g_messageSequenceBits[message->vf1()] > 0)
        {
            const int32_t bits = g_messageSequenceBits[message->vf1()];
            message->sequence =
                static_cast<uint16_t>(bits > BitsLeft(&stream) ? 0 : BitStream_ReadBits(&stream, bits));
            message->hasSequence = 1;
            MultiplayerPrompts_util_82675C90(origin, kind, 41, 1, 0);
            MultiplayerPrompts_util_82675DB0(message->vf1(), 41, 1, 0);
            MultiplayerPrompts_util_82675C90(origin, kind, 42, g_messageSequenceBits[message->vf1()], 0);
            MultiplayerPrompts_util_82675DB0(message->vf1(), 42, g_messageSequenceBits[message->vf1()], 0);
        }
        const uint32_t end = 8 * stream.byteOffset + stream.bitOffset;
        MultiplayerPrompts_util_82675DB0(message->vf1(), 23, static_cast<int32_t>(end - start), 0);
        if (message->vf12())
        {
            delete message;
            break;
        }
        IntrusiveList_InsertAfter(&messages, message, messages.last);
        start = 8 * stream.byteOffset + stream.bitOffset;
        message = ReadMessageType(&stream, start, headerEnd, origin);
        if (!message && g_onUnreadablePacket)
            g_onUnreadablePacket(origin, messages.last ? messages.last->vf1() : -1);
    }

    int32_t padBits = static_cast<int32_t>(stream.bitOffset & 7);
    if (padBits)
    {
        padBits = 8 - padBits;
        if (padBits <= BitsLeft(&stream))
            BitStream_ReadBits(&stream, padBits);
    }
    if (split)
    {
        for (NetMessage* read = messages.first; read; read = read->next)
        {
            const uint32_t before = 8 * stream.byteOffset + stream.bitOffset;
            read->vf6(&stream);
            const uint32_t after = 8 * stream.byteOffset + stream.bitOffset;
            MultiplayerPrompts_util_82675DB0(read->vf1(), 24, static_cast<int32_t>(after - before), 0);
        }
    }
    const int32_t payload = static_cast<int32_t>(received) - (split ? 2 : 0);
    const int32_t padding = payload % 8 == 0 ? 0 : 8 - payload % 8;
    MultiplayerPrompts_util_82675C90(origin, kind, 20, 1, 0);
    MultiplayerPrompts_util_82675C90(origin, kind, 21, padding + payload, 0);
    MultiplayerPrompts_util_82675C90(origin, kind, 23, static_cast<int32_t>(headerEnd - (split ? 16 : 0)) - padBits, 0);
    MultiplayerPrompts_util_82675C90(origin, kind, 24, static_cast<int32_t>(8 * stream.byteOffset - headerEnd + stream.bitOffset),
                                     0);
    MultiplayerPrompts_util_82675C90(origin, kind, 25, 8 * padding + padBits, 0);
    while (NetMessage* const read = messages.first)
    {
        IntrusiveList_Remove(&messages, read);
        MultiplayerPrompts_util_helper_8266DCA8(target, id, origin, read, now, kind);
    }
    return true;
}

// 0x8266EE08. Reads the secure socket, then the broadcast socket for its peer, then every loopback queue, until
// each runs dry.
void MultiplayerPrompts_util_helper_8266EE08()
{
    SystemClock_GetInstance()->GetMilliseconds();
    if (g_secureSocket != -1)
    {
        while (MultiplayerPrompts_util_helper_8266E470(g_secureSocket, -1))
        {
        }
    }
    if (g_broadcastSocket != -1)
    {
        const int32_t broadcast = SharedVf0_util_8226BDB0();
        if (broadcast >= 0)
        {
            while (MultiplayerPrompts_util_helper_8266E470(g_broadcastSocket, broadcast))
            {
            }
        }
    }
    for (const auto& [id, peer] : g_netPeers)
    {
        if (!Network_FindPeer(id)->isLoopback)
            continue;
        while (MultiplayerPrompts_util_helper_8266E470(0, static_cast<int32_t>(id)))
        {
        }
    }
}

// 0x8266EF68. Moves each peer's receivedMessages onto the end of its deliveredMessages, then calls
// g_handleReceivedMessages.
void MultiplayerPrompts_util_helper_8266EF68()
{
    for (const auto& [id, peer] : g_netPeers)
    {
        if (!peer)
            continue;
        IntrusiveList& from = peer->receivedMessages;
        IntrusiveList& to = peer->deliveredMessages;
        if (!from.first)
            continue;
        if (to.first)
        {
            to.last->next = from.first;
            from.first->previous = to.last;
        }
        else
        {
            to.first = from.first;
        }
        to.last = from.last;
        for (NetMessage* message = from.first; message; message = message->next)
            message->list = &to;
        to.count += from.count;
        from = {};
    }
    if (g_handleReceivedMessages)
        g_handleReceivedMessages();
}

// 0x8266F118. The next free id after the last, wrapping at INT_MAX; -1 when every one up to it is taken.
uint32_t Network_AllocPeerId()
{
    static const uint32_t maxId = static_cast<uint32_t>(std::numeric_limits<int32_t>::max());
    uint32_t id = g_lastPeerId + 1 == maxId ? 0 : g_lastPeerId + 1;
    auto it = g_netPeers.find(id);
    if (it == g_netPeers.end())
    {
        g_lastPeerId = id;
        return id;
    }
    for (++it; it != g_netPeers.end(); ++it)
    {
        if (it->first > id + 1)
            break;
        id = it->first;
    }
    if (it == g_netPeers.end() && id == maxId)
    {
        g_lastPeerId = 0xFFFFFFFF;
        return 0xFFFFFFFF;
    }
    g_lastPeerId = id + 1;
    return id + 1;
}

// 0x8266F298
NetPeer* Network_FindPeer(uint32_t id)
{
    const auto it = g_netPeers.find(id);
    return it == g_netPeers.end() ? nullptr : it->second;
}

// 0x8226BDB0
int32_t SharedVf0_util_8226BDB0()
{
    for (const auto& [id, peer] : g_netPeers)
    {
        if (peer && peer->isBroadcast)
            return static_cast<int32_t>(id);
    }
    return -1;
}

// 0x8266F338. Frees the acks that went out over 2 s ago; one to a remote peer counts as lost on its link.
void MultiplayerPrompts_util_helper_8266F338(NetPeer* peer)
{
    const uint32_t now = NowMilliseconds();
    for (auto it = peer->ackRequests.begin(); it != peer->ackRequests.end();)
    {
        NetMessage* const ack = it->second;
        if (now - static_cast<uint32_t>(ack->lastSentTime) <= 2000)
        {
            ++it;
            continue;
        }
        NetLinkStatsTable* const links = WorldHook4_util();
        const int32_t target = ack->peer;
        if (!Network_FindPeer(target)->isLoopback && !Network_FindPeer(target)->isBroadcast)
        {
            ++links->links.find(static_cast<uint32_t>(target))->second.packetCounts.lostCount;
            ++g_unansweredAckCount;
            ++links->packetCounts.lostCount;
        }
        delete ack;
        it = peer->ackRequests.erase(it);
    }
}

// 0x8266F4F8. Adds the session to every peer already in the first one.
void SharedVf0_shared_8266F4F8(const XnKid* session, const XnKid* added)
{
    for (const auto& [id, peer] : g_netPeers)
    {
        if (peer && SyncMachinesMsg_util_8266A1E8(peer, session))
            peer->sessionIds.push_back(*added);
    }
}
