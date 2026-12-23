#pragma once

#include <cstdint>
#include <deque>
#include <map>
#include <vector>

#include "core/bit_stream.h"

class NetMessage;
struct MultiplayerSession;

// XNADDR, 36 bytes: an Xbox's addresses as XNet hands them out.
struct XnAddr
{
    uint8_t bytes[36]; // 0x00
};

// XNKID, 8 bytes: a session key.
struct XnKid
{
    uint8_t bytes[8]; // 0x00
};

// XNKEY, 16 bytes: a session's key exchange key.
struct XnKey
{
    uint8_t bytes[16]; // 0x00
};

// XNQOSINFO, 24 bytes on the Xbox: one address's QoS result.
struct XnQosInfo
{
    uint8_t flags = 0;          // 0x00, the XNET_XNQOSINFO flags: 1 complete, 2 contacted, 4 disabled, 8 data received
    uint8_t unk01 = 0;
    uint16_t probesSent = 0;        // 0x02, the probes sent
    uint16_t probesAnswered = 0;    // 0x04, the probes answered
    uint16_t dataSize = 0;          // 0x06, the size of the host's data
    uint8_t* hostData = nullptr;    // 0x08, the host's data
    uint16_t minRoundTripMs = 0;    // 0x0C, the shortest round trip in milliseconds
    uint16_t medianRoundTripMs = 0; // 0x0E, the median one
    uint32_t upBitsPerSecond = 0;   // 0x10, the upstream bits per second
    uint32_t downBitsPerSecond = 0; // 0x14, the downstream ones
};

// XNQOS: the results of a lookup, one per address.
struct XnQos
{
    uint32_t addressCount; // 0x00, the addresses
    uint32_t pendingCount; // 0x04, the ones still pending
    XnQosInfo infos[1];    // 0x08
};

// XSESSION_INFO, 60 bytes: a session's id, its host's addresses and its key.
struct XSessionInfo
{
    XnKid sessionId;    // 0x00, the session id
    XnAddr hostAddress; // 0x08, the host's addresses
    XnKey sessionKey;   // 0x2C
};

// XINVITE_INFO, 0x54 bytes on the Xbox.
struct XInviteInfo
{
    uint64_t inviteeXuid = 0; // 0x00, the invitee's XUID
    uint64_t inviterXuid = 0; // 0x08, the inviter's
    uint32_t titleId = 0;     // 0x10, the title id
    XSessionInfo sessionInfo{}; // 0x14, the session
    uint32_t fromGameInvite = 0;  // 0x50, set when it came from a game invite
};

// sockaddr_in, 16 bytes; the port and address are plain numbers here, which src/net puts in network order.
struct SockAddrIn
{
    uint16_t family;  // 0x00, 2, AF_INET
    uint16_t port;    // 0x02, the port
    uint32_t address; // 0x04, the address
    uint8_t unk08[8];
};

// What Network_AddOrUpdatePeer takes, 80 bytes on the Xbox; SharedVf0_util_8266ABA0 clears one.
struct NetPeerAddress
{
    int32_t kind;             // 0x00, 0 a secure XNet peer, 1 this machine by loopback queue, 2 system link broadcast
    uint8_t unk04;            // 0x04
    SockAddrIn socketAddress; // 0x08
    XnAddr xnAddress;         // 0x18
    XnKid sessionId;          // 0x3C
    uint8_t unk44[0xC];
};
static_assert(sizeof(NetPeerAddress) == 0x50);

// A list of net messages linked through their next and previous; each points back at it through its list.
struct IntrusiveList
{
    NetMessage* first = nullptr; // 0x00, the first
    NetMessage* last = nullptr;  // 0x04, the last
    int32_t count = 0;           // 0x08, how many
};
// Puts the message after the one given, or first when that is null.
void IntrusiveList_InsertAfter(IntrusiveList* list, NetMessage* message, NetMessage* after); // 0x8266A108
void IntrusiveList_Remove(IntrusiveList* list, NetMessage* message);                           // 0x8266A178

// vtable 0x82163330, 36 bytes on the Xbox: the packets a loopback peer has waiting, oldest first.
class LoopbackPacketQueue
{
public:
    static void* operator new(size_t size) noexcept;
    static void operator delete(void* block);

    virtual ~LoopbackPacketQueue() = default; // 0x8266A530, its deleting form

    std::deque<std::vector<uint8_t>> packets; // 0x04
};
// Takes the oldest packet into out when it fits in size, giving its length; false when it doesn't.
bool MultiplayerPrompts_util_helper_8266A2F0(LoopbackPacketQueue* queue, uint8_t* out, uint32_t size,
                                             uint32_t* length); // 0x8266A2F0
void MultiplayerPrompts_util_8266A3E8(LoopbackPacketQueue* queue, const uint8_t* data, uint32_t size); // 0x8266A3E8

// A sequenced message type's numbers on one peer, 16 bytes on the Xbox; a bit per number follows it, set once
// that one arrived. Numbers wrap at 1 << its g_messageSequenceBits bits.
struct PeerSequenceState // 0x826753E0
{
    uint32_t nextToSend;     // 0x00, the next to hand out
    uint32_t newestAcked;    // 0x04, the newest an ack came back for
    uint32_t oldestQueued;   // 0x08, the oldest still queued, found again for each packet
    uint32_t newestReceived; // 0x0C, the newest received
};

// A machine the game talks to, 5032 bytes on the Xbox; NetPeer_Ctor (0x8266AA10) makes one.
struct NetPeer
{
    static void* operator new(size_t size) noexcept;
    static void operator delete(void* block);

    NetPeer(); // 0x8266AA10

    uint32_t id = 0;         // 0x00, its id, its key in g_netPeers
    uint8_t unk04 = 0;       // 0x04, the address's unk04
    uint8_t isBroadcast = 0; // 0x05, set for the system link broadcast peer
    uint8_t isLoopback = 0;  // 0x06, set for a loopback peer
    uint8_t unk07 = 0;
    int32_t relayPeer = -1;     // 0x08, the peer whose packets carry this one's, or -1
    uint8_t announcesRelay = 0; // 0x0C, cleared once a relayed packet names it
    std::map<uint32_t, uint64_t> relayAnswerTimes; // 0x10, by peer id: when each last answered a relay
    LoopbackPacketQueue* loopbackQueue = nullptr; // 0x30, a loopback peer's packets
    SockAddrIn socketAddress{};                   // 0x34, where its packets go
    XnAddr xnAddress{};                           // 0x44
    uint64_t xnAddressHash = 0;                   // 0x68, a hash of xnAddress
    std::vector<XnKid> sessionIds;                // 0x70, the sessions it's in
    IntrusiveList sendQueue;   // 0x88, the messages waiting to go, by queue time
    IntrusiveList resendQueue; // 0x94, those waiting to go again, by their record's nextSendTime
    std::map<uint32_t, NetMessage*> ackRequests; // 0xA0, by packet number: the message that asked for its ack
    IntrusiveList receivedMessages;  // 0xC0, the messages received
    IntrusiveList deliveredMessages; // 0xCC, those handed on to the game
    int32_t nextPacketNumber = 0;    // 0xD8, the next packet number
    PeerSequenceState** sequenceStates = nullptr; // 0xDC, per message type, from SharedVf0_util_helper_826753E0
    void* userData = nullptr; // 0xE0, g_peerUserDataSize bytes of user data: its party
    // 0xE4, stats: this update's counts, counts since it was added, flagged sums, then counts and flagged sums for
    // each of the last 11 seconds. Adding a peer again clears all but the first row.
    int32_t stats[25][48]{}; // 0xE4
    uint8_t unk13A4[4];
};

// The peers by id; Network_InitPeerMap (0x826700B0) and Network_DestroyPeerMap (0x8266F618) make and free it.
extern std::map<uint32_t, NetPeer*> g_netPeers;
extern uint32_t g_lastPeerId;          // the last peer id handed out
extern int32_t g_secureSocket;         // the secure (VDP) socket on port 1000, or -1
extern int32_t g_broadcastSocket;      // the system link broadcast socket on port 1001, or -1
extern uint8_t g_deletingPeerMessages; // set while a peer's messages are deleted
extern uint8_t g_ethernetConnected;    // the Ethernet link's state when the network started
extern uint32_t g_maxNetPeers;         // the most peers there may be
extern uint32_t g_peerUserDataSize;    // the size of a peer's userData
extern uint32_t g_reliablePacketsSent; // packets with reliable messages sent to remote peers
extern uint32_t g_unansweredAckCount;  // acks to remote peers that were never answered
extern int32_t g_messageTypeCount;     // how many message types there are
extern int32_t* g_messageSequenceBits; // per message type: the bits of its sequence numbers, 0 for unsequenced
extern NetMessage* (**g_messageCreators)(); // per message type: makes one, or null
extern uint8_t* g_messageAllowsBroadcast; // per message type: set when the system link broadcast peer may send it
extern uint32_t g_hasSequenceState;       // 0x82E1AA94, set once a peer's sequence state was made
extern uint32_t g_readingPeer;            // 0x82E1AAA8, the peer whose packet is being read, for the sequence stats
extern uint32_t g_ignoresAcks;            // 0x82E1AAC0, set, acks are ignored
extern uint32_t g_keepsAckedMessages;     // 0x82E1AAC4, set, acked messages stay queued
extern int32_t g_networkStats[25][48]; // 0x82E15E48, the stats of every peer together, laid out as NetPeer::stats
extern uint32_t g_networkStatsEnabled;  // 0x82E1AA9C, set once the stats are on
extern int32_t g_networkStatsRow;       // 0x82E1AAA0, the second the stats go in, 0 to 10
extern uint32_t g_networkStatsSecond;   // 0x82E1AAA4, the SystemClock second it stands for
extern int32_t g_statsMessageTypeCount; // 0x82E1AAAC, how many message types have stats
extern int32_t (*g_messageTypeStats)[25][48]; // 0x82E1AAB0, per message type: its stats
extern char (*g_messageTypeNames)[65];        // 0x82E1AAB4, per message type: its name
extern uint32_t g_statsCountPeerZero; // 0x82D895C8, 1; clear, the stats leave out peer 0
extern uint32_t g_statsOnlyOnePeer;   // 0x82D895CC, set, the stats count only g_statsPeer
extern int32_t g_statsPeer;           // 0x82D895D0
extern int32_t g_statsExcludedKind;   // 0x82D895D4, 1 or 2 leaves that stat kind out of the stats

// The handlers Network_InitSessions_helper_82699F20 installs; nothing sets g_onUnreadablePacket, AA64 or AA68.
extern bool (*g_acceptsNewPeer)(int32_t peer, BitStream* stream, const XnKid* session);
extern void (*g_onUnreadablePacket)(int32_t peer, int32_t type); // a packet that couldn't be read, after a message type
extern void (*g_handleReceivedMessages)();
extern NetMessage* (*g_createAckRequest)(int32_t packet); // the message asking for the packet number's ack
extern NetMessage* (*g_createAck)(int32_t packet);        // an ack for the packet number
extern void (*g_onPeerRelayChanged)(int32_t peer);
extern NetMessage* (*g_createTerminator)();
extern void (*g_onPacketSent)(int32_t peer, BitStream* stream, bool acked);
extern void (*g_onPacketReceived)(int32_t from, int32_t origin, BitStream* stream); // a received packet's header
extern void (*g_onMessageSent)(int32_t peer, NetMessage* message);
extern void (*g_onMessageReceived)(int32_t peer, NetMessage* message); // each message read
extern int32_t (*g_readMessageType)(BitStream* stream); // reads a message type
extern void (*g_writeMessageType)(int32_t type, BitStream* stream); // writes one; nothing calls it
extern float g_lastLinkCheckTime; // SystemClock seconds of the last Ethernet link check

int32_t Math_NearestPrime(uint32_t n); // 0x8266A098, the largest prime up to n from a table below 10000
bool SyncMachinesMsg_util_8266A1E8(const NetPeer* peer, const XnKid* session); // 0x8266A1E8, it's in the session
void Network_Startup();         // 0x8266A5A0
void Network_CreateVdpSocket(); // 0x8266A610
void Network_AddOrUpdatePeer(const NetPeerAddress* address, uint32_t id); // 0x8266A6E0
void SharedVf0_util_8266ABA0(NetPeerAddress* address, int32_t kind);      // 0x8266ABA0
int32_t Network_GetOrAddPeerByInAddr(const uint32_t* address);            // 0x8266AC38, -1 when it can't
int32_t Common_util_helper_8266ADB8(int32_t peer); // 0x8266ADB8, how many peers it relays
int32_t Common_util_helper_8266AEA8(int32_t peer); // 0x8266AEA8, how many peers it answered in the last 5 s
int32_t SharedVf0_helper_8266B0E0(); // 0x8266B0E0, the system link broadcast peer, made on first use
int32_t JoinReplyMsg_util();         // 0x8266B210, a new loopback peer
bool Network_HasPeer(uint32_t id);   // 0x8266B280
void Network_RemovePeer(uint32_t id); // 0x8266B2E8
int32_t Network_FindPeerIdByXnAddr(const uint32_t* address, const XnAddr* xnAddr,
                                   const XnKid* session); // 0x8266B960, -1 when not known
uint32_t Network_AllocPeerId(); // 0x8266F118, -1 when they've run out
NetPeer* Network_FindPeer(uint32_t id); // 0x8266F298, null when not there
int32_t SharedVf0_util_8226BDB0();      // 0x8226BDB0, the first peer sending to the broadcast address, or -1
void SharedVf0_shared_8266F4F8(const XnKid* session, const XnKid* added); // 0x8266F4F8

// The transport: messages leave in packets with acks, and come back as acks or resends.
// A packet being filled, 36 bytes on the Xbox. Messages write into the two global streams first.
struct OutgoingPacket // 0x8266CE80
{
    BitStream* stream = nullptr;      // 0x00, the packet
    IntrusiveList messages;           // 0x04, the messages in it
    int32_t packetNumber = 0;         // 0x10, its packet number, once it asks for an ack
    NetMessage* ackRequest = nullptr; // 0x14, the message asking for the ack
    uint32_t headerBits = 0;          // 0x18, the bits in g_headerStream so far
    uint32_t restBits = 0;            // 0x1C, those in g_restStream
    uint8_t oldestNumbersFound = 0;   // 0x20, set once each type's oldest number still out was found
};
extern BitStream g_headerStream; // a packet's header, then each message (0x800 bytes at 0x82E15648)
extern BitStream g_restStream;   // each message's part after the header's (0x800 bytes at 0x82E14E48)

void MultiplayerPrompts_util_helper_8266BB88(NetPeer* peer, uint64_t now); // 0x8266BB88, moves due resends back
// Writes the message, numbering it when its type is sequenced; false when it doesn't fit. One that can't be
// numbered yet goes back to wait, or is dropped without a record.
bool MultiplayerPrompts_util_helper_8266BC98(NetPeer* peer, uint32_t id, uint64_t now, NetMessage* message,
                                             OutgoingPacket* packet); // 0x8266BC98
bool MultiplayerPrompts_util_helper_8266C680(NetPeer* peer, uint32_t id, uint64_t now,
                                             OutgoingPacket* packet); // 0x8266C680, false when it couldn't go
int32_t MultiplayerPrompts_util_helper_8266D278(const SockAddrIn* from, BitStream* stream); // 0x8266D278, -1 if refused
int32_t MultiplayerPrompts_util_helper_8266D550(NetPeer* peer, int32_t id, uint64_t now, int32_t direction,
                                                int32_t unnamed, BitStream* stream, int32_t size); // 0x8266D550
void MultiplayerPrompts_util_helper_8266DCA8(NetPeer* peer, int32_t from, int32_t origin, NetMessage* message,
                                             uint64_t now, int32_t kind); // 0x8266DCA8
bool MultiplayerPrompts_util_helper_8266E470(int32_t socket, int32_t id); // 0x8266E470
void MultiplayerPrompts_util_helper_8266CE80(uint32_t peer); // 0x8266CE80, sends what's due to the peer
void MultiplayerPrompts_util_helper_8266D1A8(); // 0x8266D1A8, sends to every peer and drops lost acks
void MultiplayerPrompts_util_helper_8266EE08(); // 0x8266EE08, reads every socket and loopback queue
void MultiplayerPrompts_util_helper_8266EF68(); // 0x8266EF68, hands each peer's received messages on
void MultiplayerPrompts_util_helper_8266F338(NetPeer* peer); // 0x8266F338, drops acks older than 2 s

// The sequence numbers and the stats.
bool MultiplayerPrompts_util_826752E8(const NetMessage* message, int32_t packet); // 0x826752E8, it went out in it
// Reads a message type and makes one of it; null for a bad type or one the broadcast peer may not send.
NetMessage* MultiplayerPrompts_util_helper_82675350(BitStream* stream, int32_t peer); // 0x82675350
PeerSequenceState** SharedVf0_util_helper_826753E0(); // 0x826753E0, one block: the table, then each type's state
void MultiplayerPrompts_util_helper_82675548(int32_t peer, int32_t type, uint8_t missed); // 0x82675548, a stat per bit
// Moves the newest received up to the number, counting the numbers it skips that never arrived.
void MultiplayerPrompts_util_helper_826755C0(PeerSequenceState** state, int32_t type, uint32_t sequence); // 0x826755C0
void MultiplayerPrompts_util_826757B0(PeerSequenceState** state, const IntrusiveList* list); // 0x826757B0
// Marks the number received; false for a repeat or one outside the window.
bool MultiplayerPrompts_util_82675890(PeerSequenceState** state, int32_t type, uint32_t sequence); // 0x82675890
bool MultiplayerPrompts_util_82675A00(int32_t peer, int32_t kind); // 0x82675A00, whether the stats count it
void Network_InitSessions_helper_82675A78(); // 0x82675A78, clears all but this update's stats
void MultiplayerPrompts_util_helper_8225FBF0(); // 0x8225FBF0, clears this update's stats
void MultiplayerPrompts_util_helper_821D3190(); // 0x821D3190, moves the stats on to a new second when there is one
void Network_InitSessions_helper_82675B50(int32_t count); // 0x82675B50, makes the per type stats
void Network_InitSessions_helper_82675C20(int32_t type, const char* name); // 0x82675C20
// Adds value to the peer's counter for the stat, and flagged to its flagged sum; kind 2 is the peer itself.
void MultiplayerPrompts_util_82675C90(int32_t peer, int32_t kind, int32_t stat, int32_t value,
                                      int32_t flagged); // 0x82675C90
void MultiplayerPrompts_util_82675DB0(int32_t type, int32_t stat, int32_t value, int32_t flagged); // 0x82675DB0
void MultiplayerPrompts_shared_82675E70(int32_t peer, int32_t kind, int32_t value); // 0x82675E70, keeps stat 43's peak

// A packet the capture keeps, 56 bytes on the Xbox.
struct CapturedPacket // 0x82675FF8
{
    uint8_t* bytes = nullptr; // 0x00, its own copy of the bytes
    BitStream stream{};       // 0x04, reading that copy from the start
    int32_t peer = 0;         // 0x1C, the peer
    int32_t relayedPeer = 0;  // 0x20
    int32_t statKind = 0;     // 0x24, the stat kind
    uint8_t wasSent = 0;      // 0x28, set for one sent
    uint8_t isSplit = 0;      // 0x29
    uint64_t time = 0;        // 0x30, when
};

// The last 2400 packets sent and received, by capture number.
struct PacketCapture // 0x82675F70
{
    PacketCapture();  // 0x82676910
    ~PacketCapture(); // 0x82676370, run at exit

    std::map<uint16_t, CapturedPacket> packets;          // 0x00
    std::map<uint16_t, CapturedPacket>::iterator oldest; // 0x20, the oldest
};
extern uint16_t g_nextCaptureNumber; // 0x82E1AAB8, the next capture number
extern int32_t g_lastCaptureNumber;  // 0x82D89574, the last one, or -1
extern uint32_t g_captureDisabled; // 0x82D895D8, set, nothing is captured
PacketCapture* MultiplayerPrompts_shared_82675F70(); // 0x82675F70
void MultiplayerPrompts_shared_82675FF8(PacketCapture* capture, const BitStream* stream, int32_t peer, int32_t relayedPeer,
                                        int32_t kind, bool sent, bool isSplit, uint64_t now); // 0x82675FF8
