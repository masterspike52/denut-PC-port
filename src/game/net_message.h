#pragma once

#include <cstddef>
#include <cstdint>
#include <map>
#include <string>
#include <vector>

#include "game/match_slots.h"
#include "game/network.h"

struct BitStream;
class NetFieldState;
class NetMachine;
struct IntrusiveList;
class MultiplayerObject;
struct MultiplayerSession;

// A network message type, 28 bytes on the Xbox: the 26 built in at kNetMessageTypes, and the game's from the settings'
// vf5. Network_InitSessions_helper_826BE6E8 registers them.
struct NetMessageType
{
    int32_t type;                  // 0x00, its type
    class NetMessage* (*create)(); // 0x04, makes one
    int32_t sequenceBits;          // 0x08, the bits of its sequence numbers, for g_messageSequenceBits
    uint8_t allowsBroadcast;       // 0x0C, set when the broadcast peer may send it, for g_messageAllowsBroadcast
    const char* name;              // 0x10, its name, such as "Join Req"
    uint32_t partyStates;          // 0x14, the party states it may be sent in, by Common_util_helper_8269B9B0's bits
    uint32_t unk18;                // 0x18
};
extern const NetMessageType kNetMessageTypes[26]; // 0x82DA2578

// The record a reliable net message keeps at 0x2C, 128 bytes on the Xbox.
struct NetMessageResendRecord
{
    int32_t sendInterval; // 0x00, the milliseconds between sends, or -1
    uint8_t unk04[4];
    int64_t nextSendTime; // 0x08, when to send it again; a peer's resend list is sorted by it
    int32_t sendDuration; // 0x10, how many milliseconds to keep sending it, or -1
    uint8_t unk14[4];
    int64_t giveUpTime;        // 0x18, when to give up on it, or -1
    int32_t sendCount;         // 0x20, how many times it went out
    int32_t packetNumbers[20]; // 0x24, a ring of the packet numbers it went out in
    int32_t oldestPacket;      // 0x74, the ring's oldest
    int32_t newestPacket;      // 0x78, its newest
    uint8_t unk7C[4];
};

// vtable 0x82163338, 64 bytes on the Xbox: what the network layer sends and receives.
class NetMessage
{
public:
    static void* operator new(size_t size) noexcept;
    static void operator delete(void* block);

    virtual ~NetMessage(); // 0x82675148
    virtual int32_t vf1() = 0; // its type, indexing the per type tables
    virtual std::string vf2(int32_t html) = 0; // a description
    virtual void vf3(BitStream* stream) = 0; // writes it
    virtual void vf4(BitStream* stream) = 0; // reads it
    virtual void vf5(BitStream* stream) {}  // 0x824E3AD0; writes its part of a packet's second stream
    virtual void vf6(BitStream* stream) {}  // 0x824E3AD0; reads that part
    virtual void vf7(BitStream* stream) {}  // 0x824E3AD0; called once it's in a packet
    virtual bool vf8() { return false; }  // 0x826B9BC8; set, it's dropped once it arrives
    virtual bool vf9() { return false; }  // 0x826B9BC8
    virtual bool vf10() { return false; } // 0x826B9BC8; set, the receiver answers with an ack
    virtual bool vf11() { return false; } // 0x826B9BC8; set, it's an ack for the packet number in packetNumber
    virtual bool vf12() { return false; } // 0x826B9BC8; set, it ends a packet
    virtual void vf13(uint64_t time);     // 0x823DF060, sets queueTime
    virtual int32_t vf14();               // 0x826752C8, the record's sendInterval, or 0 without one
    virtual bool vf15() { return true; }  // 0x826B9BD0; whether it may be dropped once its record gives up
    virtual bool vf16() { return true; }  // 0x826B9BD0; whether it's ready to go
    virtual bool vf17() { return false; } // 0x826B9BC8; whether a packet that went out may free it
    virtual void vf18(int32_t peer);      // 0x82B6D880, sets peer
    virtual void vf19(int32_t peer);      // 0x82B6DC08, sets relayPeer
    // Not the Xbox's: gives it to the message that carries it, if there's one, instead of being deleted.
    virtual bool GiveToCarrier() { return false; }

    uint8_t unk04[4];
    uint64_t queueTime = 0;   // 0x08, when it was queued; a peer's queue is sorted by it
    int32_t peer = -1;        // 0x10, the peer it goes to, or came from
    int32_t relayPeer = -1;   // 0x14, the peer that relayed it, or -1
    int32_t packetNumber = 0; // 0x18, an ack's packet number
    uint8_t hasSequence = 0;  // 0x1C, set once it has a sequence number
    uint8_t unk1D;
    uint16_t sequence = 0;          // 0x1E, its sequence number
    IntrusiveList* list = nullptr;  // 0x20, the list it's on
    NetMessage* next = nullptr;     // 0x24, the next on it
    NetMessage* previous = nullptr; // 0x28, the previous
    NetMessageResendRecord* resendRecord = nullptr; // 0x2C, made by Common_util_823DF0A0
    uint64_t lastSentTime = 0;    // 0x30, when it last went out
    uint64_t firstQueuedTime = 0; // 0x38, when it was first queued
};

// The message type's code from g_currentNetworkSettings's messageTypeCode. Type 25 ends a packet: its escape code is
// cut at the next byte boundary, and a reader running out of bits gets 25 back.
void ForwardNetObjMsg_util(int32_t type, BitStream* stream); // 0x8269A408
int32_t Network_util_8269A3A0(BitStream* stream);            // 0x8269A3A0

// Sets the record's resend time from its interval, at least 1.25 round trips (250 ms to 3 s) to a remote peer.
// A record with a time limit and no give-up time gets one too.
void MultiplayerPrompts_shared_826751C8(NetMessage* message, uint64_t now); // 0x826751C8

// 8 bytes on the Xbox: the key of g_netObjects.
struct NetObjKey
{
    uint16_t machineSlot; // 0x00
    uint16_t classId;     // 0x02
    uint16_t index;       // 0x04
    uint8_t unk06;
    uint8_t isValid; // 0x07, set when the other fields make the value
};
constexpr NetObjKey kNoNetObjKey{0x8000, 0x8000, 0x8000, 0xDE, 0}; // what a message's key starts as

// vtable 0x82165130, 80 bytes on the Xbox: the party's net messages.
class PartyMessage : public NetMessage
{
public:
    ~PartyMessage() override;
    std::string vf2(int32_t html) override;   // 0x8269B3A8, vf24's text
    void vf3(BitStream* stream) override;     // 0x8269B208
    void vf4(BitStream* stream) override;     // 0x8269B2C8
    void vf5(BitStream* stream) override;     // 0x8269BD28
    void vf6(BitStream* stream) override;     // 0x8269BD38
    bool vf9() override;                      // 0x8269B460, handles it once it has arrived
    bool vf12() override;                     // 0x823DF068
    bool vf17() override;                     // 0x823DF050
    void vf18(int32_t peer) override;         // 0x8269BCB8, takes the peer's party too
    virtual void vf20(BitStream* stream) = 0; // writes its own fields
    virtual void vf21(BitStream* stream) = 0; // reads them
    virtual void vf22(BitStream* stream) {}   // 0x824E3AD0
    virtual void vf23(BitStream* stream) {}   // 0x824E3AD0
    virtual std::string vf24(int32_t html) = 0; // its name
    virtual bool vf25(int32_t peer) { return true; }                            // 0x826B9BD0; it arrived
    virtual bool vf26(int32_t peer, MultiplayerObject* object) { return true; } // 0x826B9BD0; likewise, for a local object
    virtual bool vf27() { return true; }                                        // 0x826B9BD0
    virtual bool vf28() { return false; } // 0x826B9BC8; set, it's about the net object in objectKey
    virtual bool vf29() { return false; } // 0x826B9BC8
    virtual bool vf30() { return false; } // 0x826B9BC8
    virtual void vf31(MultiplayerSession* party); // 0x82A695E8, sets party
    bool GiveToCarrier() override;

    NetObjKey objectKey = kNoNetObjKey; // 0x40, the net object it's about
    uint8_t wasForwarded = 0;           // 0x48, set once a ForwardNetObjMsg_c carries it
    uint8_t forwardDone = 0;            // 0x49, set once that one is freed; vf9 returns it from then on
    uint8_t unk4A[2];
    MultiplayerSession* party = nullptr; // 0x4C, the party
    class ForwardNetObjMsg_c* carrier = nullptr; // not the Xbox's: the one that carries it, while it does
};

// Queues the message for the peer, or frees it when the peer is -1 or the party's state refuses its type.
void Common_util_8269B890(MultiplayerSession* party, PartyMessage* message, int32_t target); // 0x8269B890
// The same, to the peer of the machine with that key.
void SharedVf0_util_helper_8269B798(MultiplayerSession* party, PartyMessage* message, int32_t key); // 0x8269B798
// 1 when the party's state lets the message go to the peer, 2 when it doesn't.
int32_t Common_util_helper_8269B9B0(MultiplayerSession* party, PartyMessage* message, int32_t target); // 0x8269B9B0
// The same check for one that arrived from the peer: 0 drops it, 2 refuses it.
int32_t DataRef_helper_8269B570(MultiplayerSession* party, PartyMessage* message, int32_t peer); // 0x8269B570
// Hands a message of a game type to its net object, forwarding it to the object's owner when that's remote.
bool DataRef_helper_8269BB80(MultiplayerSession* party, PartyMessage* message); // 0x8269BB80
// Sends the message to the machine that owns the net object, keyed to it.
void SlaveNetParty_util_8269B7F0(MultiplayerSession* party, PartyMessage* message, MultiplayerObject* object); // 0x8269B7F0

// vtable 0x82122488: BanjoactorFinishChallengeRoundMessage, type 28.
class BanjoactorFinishChallengeRoundMessage : public PartyMessage
{
public:
    ~BanjoactorFinishChallengeRoundMessage() override;
    int32_t vf1() override;                        // 0x823DDC58
    void vf20(BitStream* stream) override;         // 0x823D3040
    void vf21(BitStream* stream) override;         // 0x823D3098
    std::string vf24(int32_t unk) override;        // 0x823DDC20
    bool vf25(int32_t peer) override;              // 0x823D3148

    int32_t playerValue = 8; // 0x50, the rider's player value, 3 bits
    int32_t round = 0;       // 0x54, the level's roundIndex when it was sent, 5 bits
};
BanjoactorFinishChallengeRoundMessage* BanjoactorFinishChallengeRoundMessage_Create(); // 0x824B7E10

// vtable 0x821430D8: "Vehicle Kill Message", type 27, 88 bytes on the Xbox. It goes to the killer's machine, which
// tells the main world of the kill.
class VehicleKillMessage : public PartyMessage
{
public:
    ~VehicleKillMessage() override;         // 0x823DDC60, shared
    int32_t vf1() override;                 // 0x824BA470
    void vf20(BitStream* stream) override;  // 0x825F3F08
    void vf21(BitStream* stream) override;  // 0x825F3F60
    std::string vf24(int32_t unk) override; // 0x824BA438
    bool vf25(int32_t peer) override;       // 0x825F4010

    int32_t killerPlayer = 8; // 0x50, the killer's player value, 3 bits
    int32_t victimPlayer = 8; // 0x54, the destroyed vehicle's rider's, 3 bits
};
VehicleKillMessage* VehicleKillMessage_Create(); // 0x824BA478

// vtable 0x82123508: "Freeze Message", type 26, 96 bytes on the Xbox. It goes to every machine and freezes a
// player's net object, or one block of a vehicle's.
class FreezeMessage : public PartyMessage
{
public:
    ~FreezeMessage() override;              // 0x82414E88
    int32_t vf1() override;                 // 0x82414E80
    void vf20(BitStream* stream) override;  // 0x82414EF0
    void vf21(BitStream* stream) override;  // 0x82414F68
    std::string vf24(int32_t unk) override; // 0x82414E48
    bool vf25(int32_t peer) override;       // 0x82415038

    uint8_t freezesBlock = 0; // 0x50, set to freeze a block of a vehicle
    int32_t blockIndex = 0;   // 0x54, that block's index, 8 bits
    NetObjKey targetKey = kNoNetObjKey; // 0x58, the frozen net object
};
FreezeMessage* FreezeMessage_Create(); // 0x824B8CE8
extern float g_freezeDuration; // what entityAvatarProjectileFreezeezy_Init stores from its params' 0x264
extern float g_refreezeDelay;  // and from their 0x268

// vtable 0x82166898, type 19 "Forward Net Obj Msg": carries a message to the machine owning its net object.
class ForwardNetObjMsg_c : public PartyMessage
{
public:
    ForwardNetObjMsg_c() = default;
    ForwardNetObjMsg_c(PartyMessage* message, MultiplayerObject* object, int32_t peer); // 0x826C0D98
    ~ForwardNetObjMsg_c() override;
    int32_t vf1() override;                 // 0x826C0D90
    void vf20(BitStream* stream) override;  // 0x826C0B10
    void vf21(BitStream* stream) override;  // 0x826C0BB0
    std::string vf24(int32_t unk) override; // 0x826C0C60
    bool vf27() override;                   // 0x826C0CD8
    bool vf28() override { return true; }   // 0x826B9BD0

    NetObjKey forwardedKey = kNoNetObjKey; // 0x50, the object's key
    PartyMessage* message = nullptr;       // 0x58, the message
    int32_t fromPeer = -1;                 // 0x5C, the peer it came from, 16 bits
    uint8_t messageIsBorrowed = 0;         // 0x60, set while message belongs to someone else
};
NetMessage* ForwardNetObjMsg_c_Create(); // 0x826BF608

// vtable 0x821638B0, type 13: makes a net object on a peer, with its fields' values, or deletes it there.
class CreateNetObjMsg_c : public PartyMessage
{
public:
    CreateNetObjMsg_c() = default; // 0x826BFB38
    CreateNetObjMsg_c(MultiplayerObject* object, uint32_t peer, bool create); // 0x8267D910
    ~CreateNetObjMsg_c() override;           // 0x8267D740
    int32_t vf1() override;                  // 0x828B0D88
    void vf20(BitStream* stream) override;   // 0x8267D130
    void vf21(BitStream* stream) override;   // 0x8267D278
    std::string vf24(int32_t html) override; // 0x8267D428
    bool vf27() override;                    // 0x8267DA90

    NetObjKey netObjId = kNoNetObjKey;       // 0x50, the object's key
    uint32_t peerKey = 0x8000000;            // 0x58, the peer's key in the party's 0x11A4 map
    std::vector<NetFieldState*> fieldValues; // 0x5C, its fields' values, null for the ones left out
    uint8_t madeHere = 0;                    // 0x74, set when made here; freeing it marks the peer in the object's 0x2C
    uint8_t isCreate;                        // 0x75, set to create, clear to delete
    uint8_t netObjSyncNum = 0;               // 0x76, the object's sync number
};
NetMessage* Class821638B0_Create(); // 0x826BF208

// vtable 0x82165218, type 22 "Party QoS message", 152 bytes on the Xbox: a match for a machine to probe, or what its
// probe found.
class PartyQosMessage : public PartyMessage
{
public:
    ~PartyQosMessage() override;            // 0x826C1668, the deleting destructor
    int32_t vf1() override;                 // 0x826C11E8
    void vf20(BitStream* stream) override;  // 0x826C0EE0
    void vf21(BitStream* stream) override;  // 0x826C0FC0
    std::string vf24(int32_t unk) override; // 0x8269BD48
    bool vf27() override;                   // 0x826C1148, hands it to the party's 0x12F4 block

    int32_t kind = 2;              // 0x50, 0 asks the peer to probe the match, 1 is the result, 2 neither; 1 bit
    uint32_t matchId = 0x80000000; // 0x54, the match's matchNumber, 32 bits
    float quality = -1.0f;         // 0x58, the result's quality, 0 to 1 in 4 bits
    XnAddr hostAddress{};          // 0x5C, the match's host
    XnKid sessionId{};             // 0x80, its session id
    XnKey sessionKey{};            // 0x88, its key
};
NetMessage* PartyQosMessage_Create(); // 0x826BF850

// vtable 0x82166A18, type 21, 96 bytes on the Xbox: tells the machine owning a talker's player net object that a
// local talker muted or unmuted that talker.
class TalkerMuteMessage : public PartyMessage
{
public:
    TalkerMuteMessage() = default;
    TalkerMuteMessage(bool mute, uint64_t xuid) : mutes(mute), muterXuid(xuid) {} // inlined in 0x826B7FA0
    ~TalkerMuteMessage() override;           // 0x826C1668, shared with PartyQosMessage's
    int32_t vf1() override;                  // 0x826C27C8
    void vf20(BitStream* stream) override;   // 0x826C27D0
    void vf21(BitStream* stream) override;   // 0x826C2830
    std::string vf24(int32_t html) override; // 0x826C28C0
    bool vf27() override;                    // 0x826C2A00
    bool vf28() override { return true; }    // 0x826B9BD0

    uint8_t mutes = 0;      // 0x50, set to mute, clear to unmute; 1 bit
    uint64_t muterXuid = 0; // 0x58, the muting talker's XUID, as zero-flagged bytes
};
NetMessage* TalkerMuteMessage_Create(); // 0x826BF7A0

// vtable 0x82165B30, type 15, 96 bytes on the Xbox: asks the owner of a net object to hand it over.
class NetObjOwnershipRequest_c : public PartyMessage
{
public:
    NetObjOwnershipRequest_c() = default;
    explicit NetObjOwnershipRequest_c(MultiplayerObject* object); // inlined in Common_util_8267F188
    ~NetObjOwnershipRequest_c() override;    // 0x826AF538, the deleting destructor
    int32_t vf1() override;                  // 0x82A57B08
    void vf20(BitStream* stream) override;   // 0x826AF5A0
    void vf21(BitStream* stream) override;   // 0x826AF5F8
    std::string vf24(int32_t html) override; // 0x826AF678
    bool vf27() override;                    // 0x826AF830

    uint32_t netObjSyncNum = 0;        // 0x50, m_netObjSyncNum, 8 bits
    NetObjKey netObjId = kNoNetObjKey; // 0x54, m_netObjID
};

// vtable 0x82165C48, type 16, 128 bytes on the Xbox: the owner's answer to a request, with the field values the
// new owner lacks.
class NetObjOwnershipTransfer_c : public PartyMessage
{
public:
    NetObjOwnershipTransfer_c() = default;
    NetObjOwnershipTransfer_c(NetObjKey key, uint32_t sync); // 0x826B01B0, refused: the object isn't known
    // 0x826B0078. A grant to a machine that isn't local carries the object's field values for it.
    NetObjOwnershipTransfer_c(MultiplayerObject* object, NetMachine* machine, bool granted, int32_t reason);
    ~NetObjOwnershipTransfer_c() override;   // 0x826B02A0; 0x826AF908 deletes
    int32_t vf1() override;                  // 0x828B0D90
    void vf20(BitStream* stream) override;   // 0x826AF960
    void vf21(BitStream* stream) override;   // 0x826AFA38
    std::string vf24(int32_t html) override; // 0x826AFBE8
    bool vf27() override;                    // 0x826B0020

    NetObjKey netObjId = kNoNetObjKey;          // 0x50, m_netObjID
    uint32_t netObjSyncNum = 0;                 // 0x58, m_netObjSyncNum, 8 bits
    uint8_t ownershipGranted = 0;               // 0x5C, m_ownershipGranted
    uint8_t selfTransfer = 0;                   // 0x5D, m_selfTransfer
    std::vector<NetFieldState*> updateVarsMsgs; // 0x60, m_updateVarsMsgs
    int32_t ownershipRefusedReason = 0;         // 0x78, m_ownershipRefusedReason
};

// vtable 0x82165D48, type 17, 128 bytes on the Xbox: tells the other machines who owns a net object now.
class NetObjNewOwner_c : public PartyMessage
{
public:
    NetObjNewOwner_c() = default; // 0x826B0B78
    // 0x826B0CA0, with the object's field values for the machine it goes to.
    NetObjNewOwner_c(MultiplayerObject* object, NetMachine* machine, NetMachine* owner, bool force);
    ~NetObjNewOwner_c() override;            // 0x826B0DA8; 0x826B0C48 deletes
    int32_t vf1() override;                  // 0x826B0B70
    void vf20(BitStream* stream) override;   // 0x826B0380
    void vf21(BitStream* stream) override;   // 0x826B0408
    std::string vf24(int32_t html) override; // 0x826B0550
    bool vf27() override;                    // 0x826B09D8

    NetObjKey netObjId = kNoNetObjKey;          // 0x50, m_netObjID
    uint32_t netObjSyncNum = 0;                 // 0x58, m_netObjSyncNum, 8 bits
    int32_t machineUniqueId = 0;                // 0x5C, m_machineUniqueId, 16 bits: the new owner's key
    std::vector<NetFieldState*> updateVarsMsgs; // 0x60, m_updateVarsMsgs
    float waitForCreateTime = 0.0f;             // 0x78, m_waitForCreateTime, SystemClock seconds
    uint8_t isValid = 0;                        // 0x7C, m_isValid, cleared once the new owner isn't known
    uint8_t forceTransfer = 0;                  // 0x7D, m_forceTransfer
};

// vtable 0x82165A68, type 18, 120 bytes on the Xbox: the new owner's field values for a machine, or word that it
// doesn't know the object.
class NetObjOwnerVarStateSync_c : public PartyMessage
{
public:
    NetObjOwnerVarStateSync_c() = default;
    explicit NetObjOwnerVarStateSync_c(NetObjKey key); // 0x826AF240, unknown
    // 0x826AF310, the object's field values for the machine.
    NetObjOwnerVarStateSync_c(MultiplayerObject* object, NetMachine* machine);
    ~NetObjOwnerVarStateSync_c() override;   // 0x826AF3F8; 0x826AEC10 deletes
    int32_t vf1() override;                  // 0x823D5680, shared with LevelGameObject's vf14
    void vf20(BitStream* stream) override;   // 0x826AEC68
    void vf21(BitStream* stream) override;   // 0x826AECE0
    std::string vf24(int32_t html) override; // 0x826AEDA0
    bool vf27() override;                    // 0x826AF1A8
    virtual std::vector<NetFieldState*>* vf32(); // 0x826AEC08

    NetObjKey netObjId = kNoNetObjKey;        // 0x50, m_netObjID
    std::vector<NetFieldState*> syncVarsMsgs; // 0x58, m_syncVarsMsgs
    uint8_t netObjKnown = 0;                  // 0x70, m_netObjKnown
    uint32_t newOwnerMachineUniqueId = 0;     // 0x74, m_newOwnerMachineUniqueId; freeing marks that machine in the 0x2C
};

// vtable 0x821658D8, type 10: a machine leaving the party. The types are MSGTYPE_OWNER_LEAVING, _REQUEST_LEAVING,
// _REPLY_ACK and _OWNER_TELL_OF_LEAVE.
class LeaveGameMsg_c : public PartyMessage
{
public:
    LeaveGameMsg_c() : leaveContext(0), leaveType(0), machineKey(0) {} // inlined in 0x826BEF80; unset on the Xbox
    LeaveGameMsg_c(int32_t context, int32_t type, int32_t uid) : leaveContext(context), leaveType(type), machineKey(uid) {}
    ~LeaveGameMsg_c() override;                    // 0x826AE1C8, the deleting destructor
    int32_t vf1() override;                        // 0x82616550
    void vf20(BitStream* stream) override;         // 0x826AE348
    void vf21(BitStream* stream) override;         // 0x826AE258
    std::string vf24(int32_t unk) override;        // 0x826AE3B0
    bool vf27() override;                          // 0x826AE470
    void vf31(MultiplayerSession* party) override; // 0x826AE4A8, counts itself in the party's heldLeaveCount

    int32_t leaveContext; // 0x50, the leave context, 6 bits
    int32_t leaveType;    // 0x54, the type, 2 bits
    int32_t machineKey;   // 0x58, the key of the machine it's about, 16 bits
};
// Handles one from the peer. A host drops a machine that asks to leave and tells the others; the others go when
// the host leaves, or drop the machine they're told of.
void LeaveGameMsg_c_vf27_helper(MultiplayerSession* party, int32_t peer, uint32_t type, int32_t uid,
                                int32_t context); // 0x826AE4C0

// vtable 0x821666D8, type 24 "Arbitration::Msg_c", 104 bytes on the Xbox: the host asks a machine to register for
// arbitration with the nonce, the machine answers whether it did, and the host says it's done.
class Arbitration_Msg_c : public PartyMessage
{
public:
    Arbitration_Msg_c() = default;
    explicit Arbitration_Msg_c(uint64_t nonce) : kind(0), nonce(nonce) {}   // inlined in 0x826BD560
    explicit Arbitration_Msg_c(bool registered) : kind(1), didRegister(registered) {} // inlined in 0x826BD7C0
    ~Arbitration_Msg_c() override;          // 0x826C1668, shared with PartyQosMessage's
    int32_t vf1() override;                 // 0x826C3080
    void vf20(BitStream* stream) override;  // 0x826C3088
    void vf21(BitStream* stream) override;  // 0x826C3138
    std::string vf24(int32_t unk) override; // 0x826B66D8
    bool vf27() override;                   // 0x826C31D8

    int32_t kind = 2;        // 0x50, 0 asks to register, 1 answers, 2 says it's done; 2 bits
    uint64_t nonce = 0;      // 0x58, the nonce to register with
    uint8_t didRegister = 0; // 0x60, the answer: set when it registered
};
NetMessage* Class821666D8_Create(); // 0x826BF9D0

// vtable 0x82166B40, type 0 "SL Find>", 104 bytes on the Xbox: a system link search, broadcast to the hosts. Nothing
// in this build sends one.
class SysLinkFindMsg_c : public PartyMessage
{
public:
    int32_t vf1() override { return 0; }    // 0x826B9BC8
    void vf20(BitStream* stream) override;  // 0x826C16D0
    void vf21(BitStream* stream) override;  // 0x826C1768
    std::string vf24(int32_t unk) override; // 0x826C18C8
    bool vf27() override;                   // 0x826C19A0

    uint64_t checkValue = 0;         // 0x50, the search's check value
    uint32_t searcherPartyIndex = 0; // 0x58, the searcher's party index in g_parties, 8 bits
    uint32_t hostPartyIndex = 0;     // 0x5C, the host's, 8 bits
    uint8_t versionMatched = 0;      // 0x60, set when its protocol version matched
};
NetMessage* Class82166B40_Create(); // 0x826BE918
// A system link host answers a search it hasn't lately with its session's details, its first local player's name
// and its slots.
void SysLinkFindMsg_c_vf27_helper(MultiplayerSession* party, uint64_t check, uint32_t searcher); // 0x826C3460

// vtable 0x82166C80, type 1 "SL Find<", 472 bytes on the Xbox: a system link host's answer to a SysLinkFindMsg_c.
class SysLinkFindResponseMsg_c : public PartyMessage
{
public:
    SysLinkFindResponseMsg_c() = default; // 0x826C4238
    SysLinkFindResponseMsg_c(uint64_t check, uint32_t searcher, uint32_t host, const XnKid* id, const XnKey* key,
                             const XnAddr* address, const char* name, const std::map<uint32_t, uint32_t>* contexts,
                             const MatchSlots* slots); // 0x826C3818
    ~SysLinkFindResponseMsg_c() override;      // 0x826C3390; 0x826C3408 deletes
    int32_t vf1() override { return 1; }       // 0x826B9BD0
    void vf20(BitStream* stream) override;     // 0x826C3960
    void vf21(BitStream* stream) override;     // 0x826C3B28
    std::string vf24(int32_t asHtml) override; // 0x826C3DA8
    bool vf27() override;                      // 0x826C40E8

    uint64_t checkValue = 0;         // 0x50, the search's check value
    uint32_t searcherPartyIndex = 0; // 0x58, the searcher's party index in g_parties, 8 bits
    uint32_t hostPartyIndex = 0;     // 0x5C, the host's, 8 bits
    XnKid sessionId{};               // 0x60, the host's session
    XnKey sessionKey{};              // 0x68, its key
    XnAddr hostAddress{};            // 0x78, the host's addresses
    uint8_t versionMatched = 0;      // 0x9C, set when its protocol version matched
    char hostName[256]{};            // 0x9D, the host's name
    std::map<uint32_t, uint32_t> contexts; // 0x1A0, the session's Live contexts: the context id, then the value id
    MatchSlots slots;                      // 0x1C0, its slots
};
NetMessage* SysLinkFindResponseMsg_c_Create(); // 0x826BE9D0
// Hands the answer to the party's system link search with the check value; this build makes no such search.
void SysLinkFindResponseMsg_c_vf27_helper(MultiplayerSession* party, uint64_t check, const XnKid* id, const XnKey* key,
                                          const XnAddr* address, const char* name,
                                          const std::map<uint32_t, uint32_t>* contexts,
                                          const MatchSlots* slots); // 0x826C4150
// Four 5-bit counts: the public and private slots taken, then the slots; hasSlots is set when they add up.
void SysLinkFindResponseMsg_c_vf21_helper(MatchSlots* slots, BitStream* stream); // 0x826A4518

// vtable 0x82163E90, type 2 "Auto-Req", 80 bytes on the Xbox ("CAutoRequestMsg_c"): asks the peer for a receipt with
// the id in packetNumber.
class AutoRequestMsg : public PartyMessage
{
public:
    int32_t vf1() override { return 2; }    // 0x82353320
    bool vf10() override { return true; }   // 0x826B9BD0
    void vf20(BitStream* stream) override;  // 0x826B63C8
    void vf21(BitStream* stream) override;  // 0x826B62B8
    std::string vf24(int32_t unk) override; // 0x826B6330
};
NetMessage* AutoRequestMsg_Create(); // 0x826BEA18

// vtable 0x82163E10, type 3 "Auto-Rcpt", 80 bytes on the Xbox ("CAutoReceiptMsg_c"): the receipt for packetNumber.
class AutoReceiptMsg : public PartyMessage
{
public:
    int32_t vf1() override { return 3; }    // 0x826B6478
    bool vf8() override { return true; }    // 0x826B9BD0
    bool vf11() override { return true; }   // 0x826B9BD0
    void vf20(BitStream* stream) override;  // 0x826B63C8, shared with AutoRequestMsg's
    void vf21(BitStream* stream) override;  // 0x826B62B8, likewise
    std::string vf24(int32_t unk) override; // 0x826B63E0
};
NetMessage* AutoReceiptMsg_Create(); // 0x826BEAC8

// vtable 0x82163D90, type 25 "Terminator", 80 bytes on the Xbox ("TerminatorMsg_c"): ends a packet.
class TerminatorMsg : public PartyMessage
{
public:
    int32_t vf1() override { return 25; }   // 0x826B6FA0
    void vf20(BitStream*) override {}       // 0x824E3AD0
    void vf21(BitStream*) override {}       // 0x824E3AD0
    std::string vf24(int32_t unk) override; // 0x826B6F28
    bool vf29() override { return true; }   // 0x826B9BD0
};
NetMessage* TerminatorMsg_Create(); // 0x826BFA88

// The Create functions of the types whose classes live elsewhere.
NetMessage* Class82163CB0_Create();  // 0x826BEB78, JoinMsg_c
NetMessage* Class821665A0_Create();  // 0x826BEC40, JoinReplyMsg_c
NetMessage* Class82164620_Create();  // 0x826BEC88, PingMsg_c
NetMessage* Class82166488_Create();  // 0x826BED38, ConnectionErrorMsg_c
NetMessage* MachineKeysMsg_Create(); // 0x826BEEB0
NetMessage* Class821658D8_Create();  // 0x826BEF80, LeaveGameMsg_c
NetMessage* Class821663D8_Create();  // 0x826BF030, ConnectionQueryMsg_c
NetMessage* Class82163458_Create();  // 0x826BF100, NetVarMsg_c
NetMessage* Class82165B30_Create();  // 0x826BF338, NetObjOwnershipRequest_c
NetMessage* Class82165C48_Create();  // 0x826BF400, NetObjOwnershipTransfer_c
NetMessage* Unreferenced_826BF4E0(); // 0x826BF4E0, NetObjNewOwner_c
NetMessage* Class82165A68_Create();  // 0x826BF528, NetObjOwnerVarStateSync_c

// Fills the per type tables from kNetMessageTypes and the settings' game types; false when a built-in type has no
// Create.
bool Network_InitSessions_helper_826BE6E8(); // 0x826BE6E8
// Makes the per type tables, registers the types, starts the network and installs the handlers.
void Network_InitSessions_helper_82699F20(); // 0x82699F20
// g_acceptsNewPeer: a packet from an unknown sender is let in when it's a JoinMsg_c of this protocol version for a
// party hosting a connected session here.
bool Network_InitSessions_callback_82687D90(int32_t peer, BitStream* stream, const XnKid* session); // 0x82687D90
// g_handleReceivedMessages: each peer's received messages are handed on, freeing the ones that were handled.
void Network_InitSessions_callback(); // 0x82258D70
NetMessage* Network_InitSessions_callback_82687F28(int32_t receipt); // 0x82687F28, g_createAckRequest
NetMessage* Network_InitSessions_callback_82687FE8(int32_t receipt); // 0x82687FE8, g_createAck
void Network_InitSessions_callback_826880A8(int32_t peer); // 0x826880A8, g_onPeerRelayChanged: reconnects to the peer
// g_onPacketSent and g_onPacketReceived: hand the packet's news to the peer's party.
void Network_InitSessions_callback_82688108(int32_t peer, BitStream* stream, bool acked); // 0x82688108
void Network_InitSessions_callback_82688168(int32_t from, int32_t origin, BitStream* stream); // 0x82688168
