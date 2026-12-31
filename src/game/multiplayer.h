#pragma once

#include <array>
#include <cstdint>
#include <deque>
#include <list>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

#include "core/bit_stream.h"
#include "game/huffman.h"
#include "game/live_challenges.h"
#include "game/match_slots.h"
#include "game/mp_options.h"
#include "game/net_message.h"
#include "game/network.h"

using AssetId = uint32_t;
struct Object;
struct Profile;
struct MultiplayerSession;
struct NetObjectClass;
class NetFieldState;
class LiveSession;
class PartyMessage; // 0x82165130

class NetMachine;
class NetFieldBlock;
struct NetPriorityOrigin;

// vtable 0x821639B4, only a destructor: what a net field's 0x14 points at, and a NetVarMsg_c's copy. The party's
// codec for kind reads and writes it.
struct NetFieldScope
{
    uint8_t unk00[4];
    int32_t key;  // 0x04; a net object's holds its key's bits
    int32_t kind; // 0x08, 0 for the party's machineCodec, 1 for its objectCodec
};

// What a net object's GetOwnershipPermission gives.
struct NetObjOwnershipPermission
{
    uint8_t isAllowed; // 0x00
    int32_t refusal;   // 0x04
};

// What a net object's GetHandoverPriority gives.
struct NetObjHandoverPriority
{
    float handoverPriority; // 0x00
};

// A player's net object's 0x1B8, from a FreezeMessage without a block: g_freezeDuration and g_refreezeDelay.
struct MultiplayerObject_PlayerFreeze
{
    float duration;      // 0x00
    float refreezeDelay; // 0x04
};

// A vehicle's net object's 0x1B8, from a FreezeMessage with a block.
struct MultiplayerObject_VehicleFreeze
{
    uint8_t isSet;       // 0x00, set
    int32_t blockIndex;  // 0x04, the frozen block's index in the vehicle
    float duration;      // 0x08, g_freezeDuration
    float refreezeDelay; // 0x0C, g_refreezeDelay
};

// An object in MultiplayerSession's maps, over the net object base (vtable 0x82163874, 14 slots). Each family adds its
// own functions past CarriesVoice; only the fields the game uses here are known.
class MultiplayerObject
{
public:
    virtual void Destroy(int32_t flags) = 0; // the deleting destructor; Object_DestroyAndFree passes 1
    virtual Object* GetConstFields() = 0;  // fields in the base
    virtual uint8_t* GetFields() = 0; // likewise; its net state, a position field sits at 0x194
    virtual bool TryFinishSetup() = 0;
    virtual std::string FormatDebugString(bool html) = 0; // 0x8267EE90 in the base: its text
    virtual bool CanPassToHost() = 0;
    virtual float GetDestroyDelay() = 0; // 2 in the base
    virtual bool CanRequestOwnership() = 0;
    virtual NetObjOwnershipPermission GetOwnershipPermission() = 0; // {0, 1} in the base
    virtual void OnOwnerChanged(NetMachine* oldOwner) = 0; // after the owner changed, with the one before
    // Before its sources' priorities are taken, with NetworkSettings_GetWorldPriorityOrigin's; 0x824E3AD0 in the base.
    virtual void FillPriorityOrigin(NetPriorityOrigin* origin) = 0;
    virtual NetObjHandoverPriority GetHandoverPriority() = 0; // {0} in the base
    virtual bool TakesNearbyObjects() = 0;
    virtual bool ShouldSendUpdateTo(NetMachine* link) = 0; // whether the link gets its field updates; 0x826B9BD0 in the base
    virtual uint16_t GetClassId() = 0; // its kind; objective kind 26 reads 8 and 9
    virtual bool CarriesVoice() = 0;

protected:
    // Takes the next free id of the class for the local machine and adds the object to the party's maps.
    MultiplayerObject(MultiplayerSession* party, uint16_t classId); // 0x8267B620
    // A remote object from a create message: its key, owner and field states, marked sent to its owner's link.
    explicit MultiplayerObject(const struct RemoteObjectParams* params); // 0x821639B0, 0x8267B718
    ~MultiplayerObject(); // 0x8267BE28, drops it from the party and frees its fields

public:
    uint8_t unk04[4];
    MultiplayerSession* party; // 0x08, the party it's made for
    NetObjKey key;             // 0x0C, its key
    uint8_t keepsId;           // 0x14, set, its destructor keeps its id from the class's free ids
    uint8_t unk15[3];
    NetFieldScope fieldScope; // 0x18, its fields' scope
    NetFieldBlock* fields;    // 0x24, its fields, made by its class's 0x24
    NetObjectClass* objectClass;   // 0x28, its class, whose 0x2C destroys it
    std::vector<bool> createAcked; // 0x2C, per peer slot: set once the create message sent there is freed
    int32_t ownership;  // 0x50, its ownership: 1 taken here, 2 asked for, 3 refused, 4 handed to a local machine
    float askTime;      // 0x54, SystemClock seconds when it was asked for
    float handedTime;   // 0x58, SystemClock seconds when it was handed here
    uint8_t syncNumber; // 0x5C, the sync number its create and ownership messages carry
    uint8_t isAnnounced;      // 0x5D
    uint8_t tellsLinks; // 0x5E, set, its destructor tells each link at 1 it's gone
    uint8_t unk5F;
    uint64_t createTime; // 0x60, SystemClock milliseconds when it was made
    Profile* profile;    // 0x68, NetPlayer_FindByProfile matches its profileKey
    uint8_t isLevelReady;   // 0x6C, a level's multiplayer game sets it in state 8 when online
    uint8_t areObjectsSent; // 0x6D
    uint8_t hasSentResults; // 0x6E, a level game's; state 18 sets it as it sends the results
    uint8_t ownerChanged;   // 0x6F
    int32_t playerValue;    // 0x70
    int32_t aiNumber;       // 0x74
    Object* linkedObject;   // 0x78, what NetObj_SetLinkedObject sets
    uint8_t sawLobby[4];    // 0x7C
    MultiplayerObject* entityObject; // 0x80, a player's; objective kind 4 measures from its linkedObject's position
    struct WorldLevel* level; // 0x84, the level whose multiplayer game set it up; the Xbox keeps its 0x1B60
    int32_t colour; // 0x88, a player's colour index outside a team game
    uint32_t side;  // 0x8C, its low byte goes in the level's playerSides in a team game
    uint8_t pickedCustomVehicle; // 0x90, a player's: set when it last picked a vehicle of the custom blueprints
    uint8_t goesBackwards; // 0x91, likewise; objective kind 1 sets it while the ride moves against its facing
    uint8_t hasNoRide;     // 0x92, likewise, set while the player has no ride
    uint8_t unk93[0x21];
    uint8_t wasTimeoutChecked; // 0xB4, a level game's; objective kind 4's timeout check sets it after a pass
    uint8_t unkB5[0x43];
    uint8_t isResetting;      // 0xF8, objective kind 33 sets it as it writes the state bits and waits for it to clear
    uint8_t hasSignalledWarp; // 0xF9
    uint8_t unkFA[0x108 - 0xFA];
    uint64_t lastTouchTime; // 0x108, a millisecond time objective kind 4 measures from
    uint8_t unk110[0x70];
    class NetFieldCounted* pendingState; // 0x180, a player's: the state change ActorNetObj_SetState has yet to send
    uint8_t unk184[0x28];
    MultiplayerObject* player; // 0x1AC, an entity's: the player's net object
    uint8_t actorFlags[4];     // 0x1B0
    uint8_t isFrozen; // 0x1B4, a player's: set by a FreezeMessage without a block
    uint8_t unk1B5[3];
    union
    {
        MultiplayerObject_PlayerFreeze playerFreeze;   // 0x00, a player's
        MultiplayerObject_VehicleFreeze vehicleFreeze; // 0x01, a vehicle's
    } freeze;                  // 0x1B8, what a FreezeMessage set
    uint8_t escapedBackground; // 0x1C8
    uint8_t hasBlocks; // 0x1C9, a vehicle's: set while blocks holds its blocks
    uint8_t unk1CA[2];
    std::vector<struct VehicleSeat*> blocks; // 0x1CC, a vehicle's blocks, which a seat index counts in
    uint8_t vehicleFlags[2];                // 0x1E4
    // From here a brawl object's, which objective kind 28's start fills from the objective.
    uint8_t creditsKiller; // 0x1E6, set, a vehicle's wreck credits a killer
    uint8_t unk1E7;
    uint64_t lastDamageTime; // 0x1E8, a vehicle's: SystemClock milliseconds when another player last damaged it
    Profile* lastAttacker;   // 0x1F0, that player
    uint8_t keptInRegion; // 0x1F4
    uint8_t unk1F5[3];
    const struct LevelShape* region; // 0x1F8, the objective's region
    int32_t outsideDamage;  // 0x1FC
    int32_t damageInterval; // 0x200
    uint8_t unk204[4];
    uint64_t outsideTime; // 0x208, a millisecond time: when it left region, or last lost health for it
    uint8_t wasInRegion;     // 0x210, whether it was in region at the last step
    uint8_t isOutOrWrecked;  // 0x211, what a vehicle's neverRecovers takes; set by its damagedEffect too
    uint8_t wrecksDestroyed; // 0x212
    uint8_t mustWreck;       // 0x213, a vehicle's; objective kind 23 sets it once it damaged the vehicle
    uint8_t wasWrecked;      // 0x214
    uint8_t countsLives;     // 0x215, set with startLives and livesLeft while the objective counts lives
    uint8_t unk216[2];
    int32_t startLives;    // 0x218, the lives it starts with
    int32_t livesLeft;     // 0x21C
    uint8_t hasLivesBadge; // 0x220
};

class NetField;
struct MultiplayerSession;

// A net field's value, at its 0x04; the Xbox keeps vtable 0x82116C18 in unk00.
struct NetFieldValue
{
    uint32_t unk00;
    uint32_t kind;      // 0x04, 0 to 2 a byte, 3 and 4 a word, 5 a float, 7 bytes, 8 a counted object; 9 as made
    uint32_t contents;  // 0x08, a byte, a word, or up to four bytes of an array, else the array's address
    uint32_t byteCount; // 0x0C, an array's byte count
};

struct NetFieldBlockDesc;

// vtable 0x82116B80, 88 bytes on the Xbox: a net field's description; siblings share a root through parent and
// chain through next.
class NetFieldDesc
{
public:
    static void* operator new(size_t size) noexcept;
    static void operator delete(void* block);

    explicit NetFieldDesc(int32_t ownerKind) : ownerKind(ownerKind) {} // 0x82361F10
    NetFieldDesc(const NetFieldDesc&) = delete;
    NetFieldDesc& operator=(const NetFieldDesc&) = delete;
    virtual ~NetFieldDesc(); // 0x8267B0B0; 0x82361DE0 deletes
    virtual void WriteValue(MultiplayerSession* party, BitStream* stream, const NetFieldValue* value) = 0; // writes the value
    virtual void ReadValue(MultiplayerSession* party, BitStream* stream, NetFieldValue* value) = 0;       // reads it
    virtual std::string FormatValue(int32_t asHtml, const NetFieldValue* value) = 0;                        // its text

    NetFieldValue defaultValue{0, 9, 0, 0}; // 0x04, the default value
    int32_t scopeKind = 2;                  // 0x14, its block's scope kind
    uint32_t index = 0xFFFFFFFF;            // 0x18, the field's index in its block
    int32_t ownerKind;  // 0x1C, the kind of owner side its field gets, 1 to 3
    uint8_t bypassesDirtyList = 0; // 0x20, set for a field every peer gets at once rather than through the dirty list
    uint8_t unk21[3];
    NetFieldDesc* parent = nullptr; // 0x24, the parent
    NetFieldDesc* next = nullptr;   // 0x28, the next sibling
    NetFieldBlockDesc* blockDescs = nullptr; // 0x2C, the block's descriptions it's in
    uint8_t hasFixedPeriod = 0;  // 0x30, set, a root sends every period'th update rather than on Fibonacci counts
    uint8_t unk31[3];
    uint32_t period = 0; // 0x34
    std::string name; // 0x38, its name
    uint8_t unk54 = 0;
    uint8_t leftOutOfCreate = 0; // 0x55, set, a create message leaves the value out unless it's made with includesAll
    uint8_t isAdded = 0;         // 0x56, set once it's in its block's descriptions
    uint8_t unk57;
    uint8_t minByte; // 0x58, a byte field's least value; set in a word field, the value is sent with its own bit count
    uint8_t maxByte; // 0x59, its greatest
    uint8_t unk5A[2];
    uint32_t minWord; // 0x5C, a word field's least value; in a byte field, how many bits it's sent in
    uint32_t maxWord; // 0x60, its greatest
};
// Names the description and adds it to the block's.
void NetDef_AddToBlock(NetFieldDesc* desc, NetFieldBlockDesc* descs, const std::string& name); // 0x8267B128

constexpr int kNetPeers = 16;

// A value per peer, laid out like a field's value: up to four bytes inline, or else their address. The Xbox keeps
// vtable 0x821635CC, only a destructor, in unk00.
struct NetFieldPeerValues
{
    uint8_t unk00[4];
    uint32_t kind = 9;            // 0x04, the kind, as a field value's
    uint32_t contents[kNetPeers] = {}; // 0x08
    uint32_t byteCount = 0;            // 0x48, the byte count
};

// Frees the values' arrays or drops their counted objects.
void NetFieldPeerValues_Destroy(NetFieldPeerValues* values); // 0x8267AE28
// Sets the peer's value; values as made that get bytes take a cleared array of the size for every peer first.
void NetFieldPeerValues_SetPeerValue(NetFieldPeerValues* values, uint32_t peer, const NetFieldValue* value); // 0x8267AEE8
bool NetFieldPeerValues_PeerValueEquals(const NetFieldPeerValues* values, uint32_t peer,
                                 const NetFieldValue* value); // 0x8267AC58, by the kind

class NetFieldPeers;
class NetFieldPeersSource; // 0x821633C4
class NetFieldDirect;
struct NetFieldReceived;
class NetFieldOwnerValues;
class NetFieldOwnerValuesSource; // 0x8216343C

// vtable 0x821634E0: a net field's owner side, at its 0x20. Each slot past 0 gives it as one kind, null here.
class NetFieldOwner
{
public:
    static void* operator new(size_t size) noexcept;
    static void operator delete(void* block);

    virtual ~NetFieldOwner() = default; // 0x82678318
    virtual NetFieldPeers* AsPeers() { return nullptr; } // 0x826B9BC8 for this and slots 2 to 6
    virtual NetFieldPeersSource* AsPeersSource() { return nullptr; }
    virtual NetFieldDirect* AsDirect() { return nullptr; }
    virtual NetFieldReceived* AsReceived() { return nullptr; }
    virtual NetFieldOwnerValues* AsOwnerValues() { return nullptr; }
    virtual NetFieldOwnerValuesSource* AsOwnerValuesSource() { return nullptr; }
};

// vtable 0x82163500: owner kind 1 on the machine that owns the field, its state for each peer. Slot 1 and slots
// 10 to 16 and 24 are 0x824E3AD0, which returns its argument.
class NetFieldPeers : public NetFieldOwner
{
public:
    NetFieldPeers* AsPeers() override { return this; }
    virtual uint8_t GetSyncNumber(uint32_t peer) { return syncNumbers[peer]; } // 0x8267ABD0; the sync number a NetVarMsg_c has
    virtual void ResetSyncNumber(uint32_t peer) { syncNumbers[peer] = 0; } // 0x8267ABE0
    virtual void IncrementSyncNumber(uint32_t peer) { ++syncNumbers[peer]; }   // 0x826ADCC8, before the peer's value is set
    virtual void SetPeerValue(uint32_t peer, const NetFieldValue* value) {} // sets it
    virtual void SetPeerBool(uint32_t peer, uint8_t value) {}
    virtual void SetPeerSignedByte(uint32_t peer, uint8_t value) {}
    virtual void SetPeerByte(uint32_t peer, uint8_t value) {}
    virtual void SetPeerInt(uint32_t peer, uint32_t value) {}
    virtual void SetPeerUInt(uint32_t peer, uint32_t value) {}
    virtual void SetPeerFloat(uint32_t peer, float value) {}
    virtual uint8_t GetPeerBool(uint32_t peer) { return 0; } // 0x826B9BC8 for slots 17 to 21 and 23
    virtual uint8_t GetPeerSignedByte(uint32_t peer) { return 0; }
    virtual uint8_t GetPeerByte(uint32_t peer) { return 0; }
    virtual uint32_t GetPeerInt(uint32_t peer) { return 0; }
    virtual uint32_t GetPeerUInt(uint32_t peer) { return 0; }
    virtual float GetPeerFloat(uint32_t peer) { return 0.0f; } // 0x8267AB60
    virtual bool PeerValueEquals(uint32_t peer, const NetFieldValue* value) { return false; } // NetField_HasReachedMachine's last test
    virtual void SetAndIncrementPeerValue(uint32_t peer, const NetFieldValue* value) {}

    uint8_t pendingPeers[2] = {}; // 0x04, a bit per peer slot, set while a NetVarMsg_c to it is out; it fails
                           // NetField_HasReachedMachine
    uint8_t syncNumbers[kNetPeers] = {}; // 0x06, per peer slot: the sync number
    uint8_t unk16[2];
    // 0x18, 3 once the field must be sent whole; FWNetObjSpamMessage_c counts its updates here.
    uint32_t updateCounts[kNetPeers] = {}; // 0x18
};

// vtable 0x82163568, 164 bytes on the Xbox: owner kind 1 with each peer's value, the default to start.
class NetFieldPeersWithValues : public NetFieldPeers
{
public:
    explicit NetFieldPeersWithValues(const NetFieldDesc* desc); // 0x8267AFF8
    ~NetFieldPeersWithValues() override;                         // 0x8267AB70 deletes
    void SetPeerValue(uint32_t peer, const NetFieldValue* value) override; // 0x8267ABF0
    void SetPeerBool(uint32_t peer, uint8_t value) override;  // 0x8267ABF8 for slots 11 to 13
    void SetPeerSignedByte(uint32_t peer, uint8_t value) override;
    void SetPeerByte(uint32_t peer, uint8_t value) override;
    void SetPeerInt(uint32_t peer, uint32_t value) override; // 0x8267AC08 for slots 14 and 15
    void SetPeerUInt(uint32_t peer, uint32_t value) override;
    void SetPeerFloat(uint32_t peer, float value) override;    // 0x8267AC18
    uint8_t GetPeerBool(uint32_t peer) override;              // 0x8267AC28 for slots 17 to 19
    uint8_t GetPeerSignedByte(uint32_t peer) override;
    uint8_t GetPeerByte(uint32_t peer) override;
    uint32_t GetPeerInt(uint32_t peer) override;             // 0x8267AC38 for slots 20 and 21
    uint32_t GetPeerUInt(uint32_t peer) override;
    float GetPeerFloat(uint32_t peer) override;                // 0x8267AC48
    bool PeerValueEquals(uint32_t peer, const NetFieldValue* value) override; // 0x8267AD78
    void SetAndIncrementPeerValue(uint32_t peer, const NetFieldValue* value) override; // 0x8267AD80, sets it and counts its word up

    NetFieldPeerValues peerValues; // 0x58
};

// vtable 0x82163400, 96 bytes on the Xbox: owner kind 2 on the machine that owns the field, the last value from
// each peer. Slot 4 is 0x824E3AD0.
struct NetFieldReceived : NetFieldOwner
{
    ~NetFieldReceived() override; // 0x82678528 deletes
    NetFieldReceived* AsReceived() override { return this; }

    uint8_t syncNumbers[kNetPeers] = {}; // 0x04
    NetFieldPeerValues peerValues;       // 0x14
};

// vtable 0x821633C4, 12 bytes on the Xbox: owner kind 1 elsewhere, the machine that owns it. Slot 2 is 0x824E3AD0.
class NetFieldPeersSource : public NetFieldOwner
{
public:
    NetFieldPeersSource* AsPeersSource() override { return this; }

    NetMachine* machine = nullptr; // 0x04
    uint8_t lastSync = 0;          // 0x08
};

// vtable 0x8216343C, 12 bytes on the Xbox: owner kind 3 elsewhere, likewise. Slot 6 is 0x824E3AD0.
class NetFieldOwnerValuesSource : public NetFieldOwner
{
public:
    NetFieldOwnerValuesSource* AsOwnerValuesSource() override { return this; }

    NetMachine* machine = nullptr; // 0x04
    uint8_t lastSync = 0;          // 0x08
};

// The counted object a kind 8 value holds the address of.
class NetFieldCounted
{
public:
    virtual void Write(void* party, BitStream* stream) = 0; // writes it
    virtual void Read(void* party, BitStream* stream) = 0; // reads it
    virtual int32_t GetType() = 0;               // its type, which NetworkSettings::MakeCountedValue makes it from
    virtual std::string FormatText(int32_t html) = 0; // its text, marked up when html is set
    virtual void Destroy(int32_t flags) = 0;     // the deleting destructor

    int32_t referenceCount; // 0x04, the count
};

// Frees the bytes or drops the counted object the value holds.
void NetFieldValue_Destroy(NetFieldValue* value); // 0x82361E90
// Copies the value: its own copy of more than four bytes, and a count on a counted object.
NetFieldValue* NetFieldValue_InitCopy(NetFieldValue* value, const NetFieldValue* source); // 0x8267AA50
// Likewise from the peer's slot.
NetFieldValue* NetFieldValue_InitFromPeerValue(NetFieldValue* value, const NetFieldPeerValues* values,
                                                  uint32_t peer); // 0x8267A7D0
// Assigns the source's value; a value as made that gets bytes takes a cleared array of the size first.
void NetFieldValue_Assign(NetFieldValue* value, const NetFieldValue* source); // 0x8227F428
// Likewise from the source's peer slot into the value's; as made, every slot gets its own array.
void NetFieldPeerValues_CopyPeerValue(NetFieldPeerValues* values, uint32_t peer, const NetFieldPeerValues* source,
                                    uint32_t sourcePeer); // 0x8267A338
bool NetFieldValue_Equals(const NetFieldValue* a, const NetFieldValue* b); // 0x8267A5A8, by the kind
bool NetFieldValue_EqualsPeerValue(const NetFieldValue* value, const NetFieldPeerValues* values,
                                      uint32_t peer); // 0x8267A6A8
// Points the slot at the source's counted object, dropping the old one's count first.
void RefPtr_Assign(uint32_t* slot, const uint32_t* source); // 0x8268BB18

// vtable 0x821634D8, 36 bytes on the Xbox: a net field's value as a create message carries it.
// It derives from vtable 0x821634E0, whose destructor is 0x82678318.
class NetFieldState
{
public:
    static void* operator new(size_t size) noexcept;
    static void operator delete(void* block);

    NetFieldState(MultiplayerSession* party, int32_t peer, BitStream* stream, NetFieldDesc* desc); // 0x826ADD18, reads
    NetFieldState(MultiplayerSession* party, NetField* field, const NetFieldValue* value); // 0x8267AAF8
    // Inlined in NetField_SendOrTakeState: the peer's value.
    NetFieldState(MultiplayerSession* party, NetField* field, const NetFieldPeerValues* values, uint32_t peer);
    virtual ~NetFieldState();            // 0x8267A9F0
    virtual void Write(BitStream* stream); // 0x826ADCF0, writes it

    MultiplayerSession* party;            // 0x04, the party
    NetField* sourceField = nullptr;      // 0x08, the field it was taken from
    NetFieldValue fieldValue{0, 9, 0, 0}; // 0x0C
    NetFieldDesc* desc;                   // 0x1C, how the value is coded
    int32_t peer;                         // 0x20, the peer it came from, -1 for one taken here
};

// vtable 0x82163458, type 12, 128 bytes on the Xbox: a net field's new value for one machine.
class NetVarMsg_c : public PartyMessage
{
public:
    NetVarMsg_c() : desc(nullptr), netField(nullptr), scope{{}, 0, 2}, targetPeer(-1) {} // inlined in 0x826BF100
    NetVarMsg_c(NetField* field, const NetFieldValue* value, uint8_t sync, int32_t peer); // 0x8267A918
    // Inlined in NetField_SendOrTakeState: the peer's value.
    NetVarMsg_c(NetField* field, const NetFieldPeerValues* values, uint8_t sync, int32_t peer);
    ~NetVarMsg_c() override;                   // 0x826ADDB0; 0x8267A8C0 deletes
    int32_t GetType() override;                    // 0x82299350
    void WriteFields(BitStream* stream) override;     // 0x826ADE28
    void ReadFields(BitStream* stream) override;     // 0x826ADED8
    std::string FormatMessageText(int32_t asHtml) override; // 0x826AE020
    bool HandleForParty() override;                      // 0x826ADFE0

    NetFieldDesc* desc; // 0x50, how the value is coded
    NetField* netField; // 0x54, the field, null for one that arrived
    NetFieldValue fieldValue{0, 9, 0, 0}; // 0x58
    NetFieldScope scope;    // 0x68, the field's scope
    uint8_t syncNumber = 0; // 0x74, the sync number, 8 bits
    int32_t targetPeer = 0; // 0x78, the peer slot it goes to
};

// A field update FWNetObjSpamMessage_ReadVars reads back, 32 bytes on the Xbox.
struct FWNetObjSpamMessage_Var
{
    FWNetObjSpamMessage_Var(const NetObjKey& key, uint32_t index, const NetFieldValue* value, uint32_t bits);
    FWNetObjSpamMessage_Var(const FWNetObjSpamMessage_Var& other);
    FWNetObjSpamMessage_Var& operator=(const FWNetObjSpamMessage_Var&) = delete;
    ~FWNetObjSpamMessage_Var();

    NetObjKey key;                        // 0x00, the object's key
    uint32_t fieldIndex;                  // 0x08, the field's index
    NetFieldValue fieldValue{0, 9, 0, 0}; // 0x0C, its value
    uint32_t bitCount;                    // 0x1C, the bits it took
};

// vtable 0x82163930, type 14, 1152 bytes on the Xbox: the updates of a link's local objects' every-peer fields,
// packed into updates. Each object's root fields go on Fibonacci counts of their changes, or every period'th.
class FWNetObjSpamMessage_c : public PartyMessage
{
public:
    explicit FWNetObjSpamMessage_c(NetMachine* link = nullptr); // 0x82686980
    ~FWNetObjSpamMessage_c() override;         // 0x826C1668, shared
    int32_t GetType() override;                    // 0x823FDB68
    void WriteFields(BitStream* stream) override;     // 0x8267E860
    void ReadFields(BitStream* stream) override;     // 0x8267EBB0
    std::string FormatMessageText(int32_t asHtml) override; // 0x8267E8D8
    bool HandleForParty() override;                      // 0x8267EC80
    bool IsStaleIfUnsent() override { return true; }      // 0x826B9BD0

    uint8_t updates[1024];    // 0x50, the packed updates
    uint32_t objectCount = 0; // 0x450, the objects written
    uint32_t lastClass = 0;   // 0x454, the last object's class
    uint32_t lastMachine = 0; // 0x458, its machine slot
    NetMachine* link;         // 0x45C, the link it goes to
    uint8_t hasUpdates = 0;   // 0x460, set once it holds an update
    BitStream stream;         // 0x464, over updates
    uint32_t byteCount = 0;   // 0x47C, the bytes it carries
};
NetMessage* FWNetObjSpamMessage_c_Create(); // 0x826BF250
// Writes the object's root fields that are due for the link; false when none went, counting the skip.
bool FWNetObjSpamMessage_WriteObject(FWNetObjSpamMessage_c* message, MultiplayerSession* party,
                                    MultiplayerObject* object); // 0x8267E328
// Reads every update back from updates.
void FWNetObjSpamMessage_ReadVars(FWNetObjSpamMessage_c* message, std::vector<FWNetObjSpamMessage_Var>* out); // 0x8267DF00
// Hands each update to its object's field as the machine's.
void FWNetObjSpamMessage_ApplyVars(const std::vector<FWNetObjSpamMessage_Var>* vars,
                                       NetMachine* machine); // 0x8267ECF8
// Sends the link's FWNetObjSpamMessage_c: up to 900 bytes each, of the local objects that may go to it.
void NetMachine_SendStateUpdates(NetMachine* link); // 0x8267DCB8
// A local object, or one whose field has a remote owner side, and the link's peer has its create.
bool NetObj_CanSendFieldToLink(MultiplayerObject* object, NetField* field, NetMachine* link); // 0x8267CD50
bool Math_IsFibonacci(uint32_t value); // 0x826AEB40

// Sets or clears the peer's bit in the owner's AsPeers or AsOwnerValues block.
void NetField_SetPeerPending(NetField* field, uint32_t peer, bool set); // 0x82677C18
void NetField_SetOwnerPending(NetField* field, bool set);        // 0x82677D20, the AsDirect block's isPending
bool NetField_IsOwnerPending(const NetField* field);           // 0x826779E8, the AsDirect block's isPending
// The NetVarMsg_c for the field still queued for the machine, while its bit says one is out.
NetVarMsg_c* NetField_FindQueuedMessageTo(NetField* field, NetMachine* machine); // 0x82677DA8
// Likewise for the AsDirect block's machine.
NetVarMsg_c* NetField_FindQueuedMessageToOwner(NetField* field); // 0x82677EC8
// Clears the bit the message set, as it's freed.
void NetField_ClearMessagePending(NetField* field, NetVarMsg_c* message); // 0x82679C28
// A peer's queued messages: its sendQueue, then its resendQueue.
struct NetPeerMessageCursor
{
    uint32_t peerId;     // 0x00, the peer id
    NetMessage* message; // 0x04, the message
};
void NetPeerMessageCursor_Advance(NetPeerMessageCursor* cursor); // 0x8224C6C0, steps it
// The field's value for the machine: with create, a NetFieldState for a create message, unless includesAll is clear and
// the description's leftOutOfCreate set. Without, it sends the machine a NetVarMsg_c when its value there differs.
NetFieldState* NetField_SendOrTakeState(NetField* field, NetMachine* machine, bool create, bool includesAll); // 0x82678D40

// vtable 0x8216341C, 176 bytes on the Xbox: owner kind 3 on the machine that owns the field, a value for each
// peer. Slot 5 is 0x824E3AD0.
class NetFieldOwnerValues : public NetFieldOwner
{
public:
    ~NetFieldOwnerValues() override; // 0x82678718 deletes
    NetFieldOwnerValues* AsOwnerValues() override { return this; }
    virtual void IncrementSyncNumber(uint32_t peer) { ++syncNumbers[peer]; } // 0x826ADCC8, before the peer's sentValues value is set

    uint8_t pendingPeers[2] = {};        // 0x04, a bit per peer slot, as NetFieldPeers' pendingPeers
    uint8_t syncNumbers[kNetPeers] = {}; // 0x06, per peer slot: the sync number a NetVarMsg_c to it carries
    uint8_t unk16[2];
    NetFieldPeerValues peerValues; // 0x18
    NetFieldPeerValues sentValues; // 0x64, NetField_HasReachedMachine compares it with peerValues for the peer
};

// vtable 0x821633E0, 28 bytes on the Xbox: owner kind 2 elsewhere, the machine that owns the field and the value
// it last got. Slot 3 is 0x824E3AD0.
class NetFieldDirect : public NetFieldOwner
{
public:
    ~NetFieldDirect() override; // 0x826784C8 deletes
    NetFieldDirect* AsDirect() override { return this; }
    virtual void IncrementSyncNumber() { ++syncNumber; } // 0x826ADCA0, before sentValue is set

    NetMachine* machine = nullptr; // 0x04, the owning machine
    uint8_t isPending = 0;         // 0x08, set while a NetVarMsg_c to it is out
    uint8_t syncNumber = 0;        // 0x09, the sync number that message carries
    uint8_t unk0A[2];
    NetFieldValue sentValue{0, 9, 0, 0}; // 0x0C, the value the owner was last sent
};

// Makes the field's owner side for its description's kind, as the owning machine is local or not. With initial the
// value starts at the default; without, the old side goes first.
void NetField_MakeOwnerSide(NetField* field, NetMachine* machine, bool initial); // 0x82678120
void NetField_InitPeersSide(NetField* field, bool local, NetMachine* machine);                   // 0x82678268, kind 1
void NetField_InitToOwnerSide(NetField* field, bool remote, NetMachine* machine); // 0x82678360, kind 2
void NetField_InitPerPeerSide(NetField* field, bool local, NetMachine* machine);       // 0x82678588, kind 3
// The same after a change of owner: the old side goes first, and the new one keeps the field's value.
void NetField_RemakePeersSide(NetField* field, bool local, NetMachine* machine);  // 0x82678780
void NetField_RemakeToOwnerSide(NetField* field, bool remote, NetMachine* machine); // 0x82678878
void NetField_RemakePerPeerSide(NetField* field, bool local, NetMachine* machine);  // 0x826789D8
// Drops the field's queued messages for every machine, its place on the dirty list and its owner side.
void NetField_DeleteOwnerSide(NetField* field); // 0x82678B50
void NetField_DropQueuedMessageTo(NetField* field, NetMachine* machine); // 0x82677FF8, kind 1 and 3
void NetField_DropQueuedMessageToOwner(NetField* field);                      // 0x826780A8, kind 2
void MultiplayerSession_RemoveDirtyField(MultiplayerSession* party, NetField* field); // 0x826887B8, off the dirty list
// Whether a NetVarMsg_c for the field is still out: a peer's bit on the owning sides, the AsDirect block's isPending
// elsewhere.
bool NetField_IsAnyPending(const NetField* field); // 0x82677A80
// Whether a remote owner's field has settled: the owner has the value it was last sent and no message is out.
bool NetField_IsOwnerUpToDate(NetField* field); // 0x82679628
// Sends the link the dirty fields' values it lacks, then takes off the list each field every machine has.
void MultiplayerSession_SendDirtyFields(MultiplayerSession* party, NetMachine* link); // 0x82677430
// The value a machine sent, or the field's own without one, as that machine's: the owning side sends it on when the
// peer had another, and the other sides keep it for the peer.
void NetField_RecordPeerValue(NetField* field, NetMachine* machine, NetFieldState* value); // 0x82679FD8
// Every field of the description's root chain marks the peer, or every peer for -1, as needing it whole.
void NetField_MarkToSendWhole(NetField* field, int32_t peer); // 0x8267A238
// The machine's state for the field goes back to the default.
void NetField_ResetPeer(NetField* field, NetMachine* machine); // 0x826797F0
// A value from the field's owner, or a pending peer value from the machine, with checkSync only when its sync
// number is newer; always true.
bool NetField_ReceiveValue(NetField* field, NetMachine* machine, bool checkSync, uint8_t sync,
                                       const NetFieldValue* value); // 0x82679CF8

// vtable 0x82164A00, 52 bytes on the Xbox: the descriptions of a class's net fields, which its AddFields adds.
struct NetFieldBlockDesc
{
    static void* operator new(size_t size) noexcept;
    static void operator delete(void* block);

    NetFieldBlockDesc() = default;
    NetFieldBlockDesc(const NetFieldBlockDesc&) = delete;
    NetFieldBlockDesc& operator=(const NetFieldBlockDesc&) = delete;
    virtual ~NetFieldBlockDesc(); // 0x82699C78; 0x82699C20 deletes
    virtual void AddFields() = 0;       // adds the descriptions

    int32_t scopeKind = 0;           // 0x04, the scope kind its descriptions get
    uint32_t fieldCount = 0;         // 0x08, the field count
    uint32_t capacity = 0;           // 0x0C, the room in fields
    NetFieldDesc** fields = nullptr; // 0x10, by index
    uint8_t clearsPeerStates = 0;    // 0x14, set, a create message to a peer first clears the peer's field states
    std::string name;                // 0x18
};
// Adds the description to the block's, giving it its index and the block's scope kind.
void NetFieldBlockDesc_AddField(NetFieldBlockDesc* descs, NetFieldDesc* desc); // 0x82699D00

// vtable 0x821635D0: the net fields of one object or machine, at a field's 0x1C. The Xbox base ends at 0xA4; an
// object's block adds owner to ownerKey.
class NetFieldBlock
{
public:
    static void* operator new(size_t size) noexcept;
    static void operator delete(void* block);

    explicit NetFieldBlock(MultiplayerSession* party) : party(party) {} // inlined in each block's constructor
    NetFieldBlock(const NetFieldBlock&) = delete;
    NetFieldBlock& operator=(const NetFieldBlock&) = delete;
    virtual ~NetFieldBlock(); // 0x8267B268 deletes, freeing fields
    // Asked first by NetField_SendOrTakeState; 0x826B9BD0 here.
    virtual bool CanSendField(NetField*, NetMachine*) { return true; }
    virtual void InstallFields() {} // 0x824E3AD0 here: makes the fields once the description is set

    NetFieldScope* scope = nullptr; // 0x04, the object's scope
    NetField** fields = nullptr;    // 0x08, the fields by index
    MultiplayerSession* party;      // 0x0C, the party
    NetFieldBlockDesc* descs = nullptr; // 0x10
    // 0x14, per peer: updates to skip before the next FWNetObjSpamMessage_c; cleared to send a field whole.
    uint32_t updateWaits[kNetPeers] = {};    // 0x14
    uint32_t skippedUpdates[kNetPeers] = {}; // 0x54, per peer: updates skipped since the last one went
    uint8_t peersGetUpdates[kNetPeers] = {}; // 0x94, set when a field is sent whole; clear, the peer gets no updates
    NetMachine* owner = nullptr;             // 0xA4, machine that owns the object; NetObj_IsLocal asks its IsLocalMachine
    int32_t ownerPeer = 0;                   // 0xA8, its peer
    int32_t ownerKey = 0;                    // 0xAC, its key
};

// vtable 0x82116634, 180 bytes on the Xbox: a net object's fields, the base of each class's block. A class
// without fields, like the Stats party's "Global", makes just this.
class NetObjectFields : public NetFieldBlock
{
public:
    // 0x8235A3F8
    explicit NetObjectFields(MultiplayerObject* object) : NetFieldBlock(object->party), object(object) {}
    ~NetObjectFields() override; // 0x8235A460 deletes
    bool CanSendField(NetField* field, NetMachine* machine) override; // 0x8267D128

    MultiplayerObject* object; // 0xB0, the object
};
// The class's 0x24 for a block of no fields.
NetFieldBlock* NetObjectFields_Create(MultiplayerObject* object); // 0x8235F328
// Inlined in each block's InstallFields, for each field: its place by the description's index, and its links.
void InstallField(NetFieldBlock* block, NetField* field, NetFieldDesc* desc);

// vtable 0x82163390: a replicated field of a net object or machine, 56 bytes on the Xbox. Its slots 1 to 12 are
// 0x824E3AD0, and each kind of field adds its own from slot 13.
class NetField
{
public:
    explicit NetField(uint32_t bytes); // 0x82677628, a byte array's
    NetField(const NetField&) = delete;
    NetField& operator=(const NetField&) = delete;
    // Drops its queued messages, its place on the dirty list and its owner side.
    virtual ~NetField(); // 0x826776D0; 0x826775D0 deletes
    // NetField_ReceiveValue calls 5, then 1 and 3 around a change of the value, then 7; for a
    // pending peer value it calls 6, then 2 and 4 around the change, then 8, with the machine.
    virtual void OnRemoteChanging() {}
    virtual void OnPeerValueChanging(NetMachine*) {}
    virtual void OnRemoteChanged() {}
    virtual void OnPeerValueChanged(NetMachine*) {}
    virtual void OnReceiving() {}
    virtual void OnPeerValueReceiving(NetMachine*) {}
    virtual void OnReceived() {}
    virtual void OnPeerValueReceived(NetMachine*) {}
    virtual void OnLocalChanging() {} // before the value changes
    virtual void vf10() {}
    virtual void OnLocalChanged() {} // after it changed
    virtual void vf12() {}
    // The port's callers reach two of the kinds' own slots here: a scalar's 14, its value as the local machine has
    // it, which LobbyNetObject_GetLoadState asks for, and a byte array's 15, which copies its bytes out.
    virtual int32_t GetLocalValue() { return 0; }
    virtual void CopyLocalBytes(void*) {}

    NetFieldValue current;     // 0x04
    NetFieldScope* scope;      // 0x14, where its NetVarMsg_c finds it
    NetFieldDesc* desc;        // 0x18
    NetFieldBlock* block;      // 0x1C
    NetFieldOwner* owner;      // 0x20
    uint8_t checksDefaultOnly; // 0x24, set, the next NetField_SendOrTakeState only checks it against its default
    uint8_t unk25[3];
    MultiplayerSession* party; // 0x28, the party it's sent through
    uint8_t skipsDirtyPass;    // 0x2C, set, the party's dirty list pass skips it
    uint8_t unk2D[3];
    NetField* nextDirty;     // 0x30, the next on the party's dirty list
    NetField* previousDirty; // 0x34, the one before
};

// A byte array net field. Each size is its own class on the Xbox, whose slots 13 and 15 pass it.
class NetBytesField : public NetField
{
public:
    explicit NetBytesField(uint32_t bytes) : NetField(bytes) {}
    virtual void CopyBytesForMachine(uint8_t* out, NetMachine* machine) = 0; // its bytes as the machine has them
    // The size bytes from the offset, as the machine has them.
    virtual void CopyByteRangeForMachine(uint8_t* out, uint32_t offset, uint32_t size, const NetMachine* machine); // 0x824BE980
    // Likewise as the local machine has them; 0x824BEFD8.
    virtual void CopyLocalByteRange(uint8_t* out, uint32_t offset, uint32_t size);
};

// One size of byte array field; net_fields.cpp lists each instance's Xbox functions.
template <uint32_t Bytes>
class NetBytesFieldOf : public NetBytesField
{
public:
    NetBytesFieldOf() : NetBytesField(Bytes) {}
    ~NetBytesFieldOf() override;
    void CopyBytesForMachine(uint8_t* out, NetMachine* machine) override;
    void CopyLocalBytes(void* out) override;
};

// A block's byte array field. At 0x38 the Xbox adds a sub-object of vtable 0x82124430, only a destructor, with the
// block and the field.
template <uint32_t Bytes>
class NetBytesMember : public NetBytesFieldOf<Bytes>
{
public:
    explicit NetBytesMember(NetFieldBlock* block) : watcher(block) {}
    ~NetBytesMember() override;

    NetFieldBlock* watcher;        // 0x3C
    NetField* watchedField = this; // 0x40
};

using PackedNetField = NetField;

// A scalar net field; its slot 13 gives its value as the machine has it. Its constructor is inlined in each
// block's, which starts the value as 0 of the kind.
class NetScalarField : public NetField
{
public:
    explicit NetScalarField(uint32_t kind) : NetField(0) { current.kind = kind; }
    virtual int32_t GetValueForMachine(NetMachine* machine) = 0;
};

// vtable 0x82116B04: a byte or bool net field, of value kind 2 or 0.
class NetByteField : public NetScalarField
{
public:
    explicit NetByteField(uint32_t kind) : NetScalarField(kind) {}
    ~NetByteField() override;                     // 0x82362028 deletes
    int32_t GetValueForMachine(NetMachine* machine) override; // 0x8268FB00
    int32_t GetLocalValue() override;                    // 0x8268FA50, as the local machine has it
};

// vtable 0x82116BDC: a word net field, of value kind 3, 4 or 8.
class NetWordField : public NetScalarField
{
public:
    explicit NetWordField(uint32_t kind) : NetScalarField(kind) {}
    ~NetWordField() override;                     // 0x8235EBC0 deletes
    int32_t GetValueForMachine(NetMachine* machine) override; // 0x82686D40
    int32_t GetLocalValue() override;                    // 0x8268FE98, as the local machine has it
};

// A block's field with a watcher. At 0x38 the Xbox adds a sub-object (over vtable 0x82124430) holding watcher and
// watchedField; each class's hook slots tell the watcher, while there is one, of a change.
template <class Field>
class NetWatchedField : public Field
{
public:
    using Field::Field;

    void* watcher = nullptr;       // 0x3C, the watcher
    NetField* watchedField = this; // 0x40
};

struct StatsUpload; // 0x823D4E10

// A level's multiplayer game object, vtable 0x82122170, 0xB8 bytes on the Xbox. Its fields at 0x68, 0x78, 0x80,
// 0x88, 0x90 and 0x94 differ from the other objects', so they're its own here.
class LevelGameObject : public MultiplayerObject
{
public:
    explicit LevelGameObject(struct WorldLevel* level); // 0x823D5748, class 18 of g_slaveParty
    explicit LevelGameObject(const struct RemoteObjectParams* params); // a remote one, inlined in 0x824C0EA8
    ~LevelGameObject(); // 0x823D5688 without the free: lets go of the level and the stats uploads

    void Destroy(int32_t flags) override;     // 0x823D5688
    Object* GetConstFields() override;               // 0x824B11A0, its fields
    uint8_t* GetFields() override;              // 0x824B11A0
    bool TryFinishSetup() override;                  // 0x823D5800, LevelGameObject_LinkLevel
    std::string FormatDebugString(bool html) override;  // 0x8267EE90
    bool CanPassToHost() override;                  // 0x826B9BD0
    float GetDestroyDelay() override;                 // 0x82356FE8
    bool CanRequestOwnership() override;                  // 0x826B9BD0
    NetObjOwnershipPermission GetOwnershipPermission() override; // 0x824B1228
    void OnOwnerChanged(NetMachine* oldOwner) override;       // 0x823D64B8, a local one sends its state
    void FillPriorityOrigin(NetPriorityOrigin* origin) override; // 0x824E3AD0
    NetObjHandoverPriority GetHandoverPriority() override; // 0x82357AA8
    bool TakesNearbyObjects() override;                 // 0x826B9BC8
    bool ShouldSendUpdateTo(NetMachine* link) override; // 0x826B9BD0
    uint16_t GetClassId() override;             // 0x823D5680, its class
    bool CarriesVoice() override;                 // 0x826B9BC8

    struct WorldLevel* gameLevel; // 0x68, the level; the Xbox keeps its 0x1B60
    uint64_t deferTime;           // 0x78, a SystemClock millisecond time the deferred elements wait 2 ms past
    uint64_t lastUpsellTime;      // 0x80, the party timer's time the DLC upsell was last looked at
    uint8_t isHostReady;          // 0x88, set in state 0 from SlaveParty_IsHosting
    uint8_t hasStartedUploads;    // 0x90, set once state 4 has started the stats uploads
    StatsUpload* statsUploads[8]; // 0x94, per player value: its stats upload
};

// The lobby object, vtable 0x82116168, 0x70 bytes on the Xbox; g_lobby holds it. Its state runs 0 to 5 on
// the local side of its LobbyNetFields, and on the remote side for a machine that didn't make it.
class LobbyNetObject : public MultiplayerObject
{
public:
    // Its 8 player fields get it as their watcher; class 7 of the world's, or 17 under SlaveLobby.
    LobbyNetObject(MultiplayerSession* party, uint16_t classId); // inlined in its makers
    explicit LobbyNetObject(const struct RemoteObjectParams* params); // likewise, for a remote one
    ~LobbyNetObject(); // 0x82356FF8 without the free: clears g_lobby and asks for a leave with reason 24

    void Destroy(int32_t flags) override;     // 0x82356FF8
    Object* GetConstFields() override;               // 0x824B11A0, its fields
    uint8_t* GetFields() override;              // 0x824B11A0
    bool TryFinishSetup() override;                  // 0x826B9BD0
    std::string FormatDebugString(bool html) override;  // 0x8267EE90
    bool CanPassToHost() override;                  // 0x826B9BD0
    float GetDestroyDelay() override;                 // 0x82356FE8
    bool CanRequestOwnership() override;                  // 0x826B9BD0
    NetObjOwnershipPermission GetOwnershipPermission() override; // 0x82357AB8
    // A local one sends its state; then g_tookOverLobby follows whether its owner is the local machine.
    void OnOwnerChanged(NetMachine* oldOwner) override;       // 0x82357070
    void FillPriorityOrigin(NetPriorityOrigin* origin) override; // 0x824E3AD0
    NetObjHandoverPriority GetHandoverPriority() override; // 0x82357AA8
    bool TakesNearbyObjects() override;                 // 0x826B9BC8
    bool ShouldSendUpdateTo(NetMachine* link) override; // 0x826B9BD0
    uint16_t GetClassId() override;             // 0x826BAC58, 7
    bool CarriesVoice() override;                 // 0x826B9BC8
    virtual void DealPlayers();                 // 0x823570F8, deals the players out to its fields
    virtual bool IsReady();                     // 0x82357130, whether every link has its remote side caught up
    virtual bool HavePlayerFieldsReachedAll();  // 0x823571B0, whether its player fields reached every machine
    virtual void AddAiPlayers();                // 0x824E3AD0
    virtual void LoadMatchLevel();              // 0x824E3AD0
    virtual bool CanJoin();                     // 0x826B9BD0, whether a player may still join
    virtual int32_t GetJoinResponse();          // 0x826B9BC8, its JoinMsg_c response, 0 or 7
    virtual uint32_t GetMaxPlayers();           // 0x826B9BC8, how many players a match takes
    virtual bool DefersLevelElements();         // 0x826B9BD0, while true, LevelElement_CanRunOnline defers elements

    uint8_t hasDealtPlayers;     // 0x68, set by DealPlayers
    int32_t lastState; // 0x6C, the state Lobby_Update last saw
};
// The world's lobby class's 0x28: a remote lobby, which goes in g_lobby.
void LobbyNetObject_Create(struct RemoteObjectParams* params); // 0x8235F928
// Every link at 1 has the lobby's remote side at the state; one at 0 or past 2 fails it.
bool LobbyNetObject_AreLinksAtState(LobbyNetObject* lobby, int32_t state); // 0x82357390
// Puts the players' net objects in the lobby's 8 player fields, by side in a team game, shuffled otherwise.
void Lobby_DealPlayers(); // 0x82354290
// Deals the players to sides 0 and 1, at most 4 each: by party up group or by side wanted, shuffled, the undecided
// to the smaller side, then the AI players likewise.
void Lobby_DealPlayersToSides(std::deque<MultiplayerObject*> (&sides)[3]); // 0x823538C8
// The side the player wants: its series side in a sides series, else its "Wanted team" field, 2 for either.
uint32_t SlavePlayerObject_GetTeam(MultiplayerObject* player); // 0x824B2ED0
// The net object key a lobby player field holds.
NetObjKey* NetField_ReadObjKey(NetObjKey* key, NetField* field); // 0x82356E58
void NetField_WriteObjKey(NetField* field, const NetObjKey* key); // 0x82356EC0, puts it in one
// A player the lobby dealt to a field takes its index as its slot, and goes in the session there.
void Lobby_AssignPlayerSlot(MultiplayerObject* player); // 0x82354870

// Leaves g_slaveParty with the reason while its state is 1 to 5.
void SlaveParty_Leave(int32_t reason); // 0x82353820
// For each pad with a player in g_partyParty: makes a missing net player for it and its guest's sponsor when
// create is set, or destroys its net player when the profile or sponsor is gone.
void MultiplayerSession_SyncLocalPlayers(MultiplayerSession* party, bool create); // 0x82354F38
// The party's player object with that user index in its second localObjectsByClass map, or null.
MultiplayerObject* MultiplayerSession_FindPlayerByUserIndex(MultiplayerSession* party, uint32_t user); // 0x82693FD0
// Makes the party's player object for the profile and sends it to every machine.
MultiplayerObject* MultiplayerSession_CreatePlayer(MultiplayerSession* party, Profile* player); // 0x82357EE8
// Any link has the lobby's remote side at the state or past it.
bool LobbyNetObject_HasLinkReachedState(LobbyNetObject* lobby, int32_t state); // 0x82357600
// Every link at 1 has the lobby's remote side past 0; one at 0 or past 2 fails it.
bool LobbyNetObject_HaveLinksStarted(LobbyNetObject* lobby); // 0x823574C8
// Moves the lobby's state on by one, past 5 back to 0, with catchUp only while a remote side is behind the local.
void LobbyNetObject_AdvanceState(LobbyNetObject* lobby, bool catchUp); // 0x82357298
void Lobby_OnEnterState(int32_t state); // 0x82354B10, what entering the state does
// Connected with every machine known and linked, no join slots held and the lobby at state 0.
bool Lobby_IsReadyToStart(); // 0x82354988
void Lobby_UpdateAfterTakeover(); // 0x82354C10, the lobby's update while g_tookOverLobby is set
void Lobby_Update(); // 0x82354D00, and while it's clear
void MultiplayerSession_DropExpiredHeldSlots(MultiplayerSession* party); // 0x82695660, drops the join slots held 7.5 seconds
// Moves an idle arbitration of a connected host's party to state 3; whether it did.
bool MultiplayerSession_StartArbitration(MultiplayerSession* party); // 0x82695780
// Makes the leave the lobby's destructor asked for, keeps the players and lobby of a connected party going, and
// keeps g_partyBlocksPause and its count in g_pauseBlockCount in step.
void SlaveParty_Update(); // 0x8226BED8

// Links the level that's being played, once, while the state is below 5; whether it has one.
bool LevelGameObject_LinkLevel(LevelGameObject* game); // 0x823D7280
// A local object's local side state goes up by one below 5; a remote one's remote side goes up by one, with
// catchUp only while behind its local side.
void LevelGameObject_AdvanceLoadState(LevelGameObject* game, bool catchUp); // 0x823D73E0
// Every machine of g_slaveParty's at 1 has the remote side at the state; one at 0 or past 2 fails it.
bool LevelGameObject_AreLinksAtLoadState(LevelGameObject* game, int32_t state); // 0x823D74C8
// Any machine has the remote side at the state or past it.
bool LevelGameObject_HasLinkReachedLoadState(LevelGameObject* game, int32_t state); // 0x823D7600
// Every local entity's net object in the current world has reached every machine.
bool LevelGameObject_AreLocalObjectsSent(); // 0x823D76E8
// Starts a stats upload for each player value with a score: its place, or its loss and side in a team game.
void LevelGameObject_StartStatsUploads(LevelGameObject* game); // 0x823D60F8
// Moves the game on while every machine has the object and its fields: state 0 waits, 1 and 2 run the deferred
// elements, 3 sets the start time.
void LevelGameObject_UpdateAfterTakeover(LevelGameObject* game); // 0x823D6538
// Takes the side field with the greatest second value any machine has.
void LevelGameObject_RecoverTeamScorer(LevelGameObject* game); // 0x823D6670
// The per frame update: moves the state on, sends the stats in state 4, shows the DLC upsell every 30 seconds in
// state 3, then hands every player the state.
void LevelGameObject_Update(LevelGameObject* game); // 0x823D5808

// vtable 0x82116D80, 628 bytes on the Xbox: a player's fields, the block its net object's GetConstFields returns.
// The Stats party's "Player" description, PlayerNetFieldDescs, names them.
class PlayerNetFields : public NetObjectFields
{
public:
    explicit PlayerNetFields(MultiplayerObject* object); // 0x823609D0
    ~PlayerNetFields() override;                          // 0x82360788; 0x82360858 deletes
    void InstallFields() override;                                 // 0x82692FF8

    NetBytesFieldOf<8>* xuid() { return &xuidField; }
    NetBytesFieldOf<16>* gamerTag() { return &gamerTagField; }
    NetByteField* userIndex() { return &userIndexField; }
    NetByteField* hasHeadset() { return &headsetField; }
    NetByteField* isPrivateSlot() { return &privateSlotField; }
    NetByteField* isAi() { return &aiField; }
    NetByteField* hasGamercard() { return &gamercardField; }
    NetByteField* isGuest() { return &guestField; }

    NetBytesFieldOf<8> xuidField;      // 0xB4, "XUID"
    NetBytesFieldOf<16> gamerTagField; // 0xEC, "Gamer Tag": up to 16 bytes of the name
    NetByteField userIndexField{2};    // 0x124, "User index"
    NetByteField headsetField{0};      // 0x15C, "Has headset"; clear, the player shows no voice icon
    NetByteField privateSlotField{0};  // 0x194, "Private Slot"
    NetByteField aiField{0};           // 0x1CC, "Is AI"; NetPlayer_IsMuted skips a player with it set
    NetByteField gamercardField{0};    // 0x204, "Has Valid Gamercard"
    NetByteField guestField{0};        // 0x23C, "Is Guest"
};
// Inlined: a player's fields.
inline PlayerNetFields* PlayerFields(const MultiplayerObject* player)
{
    return static_cast<PlayerNetFields*>(player->fields);
}
// The Stats party's "Player" class's 0x24.
NetFieldBlock* PlayerNetFields_Create(MultiplayerObject* object); // 0x8235F440

// vtable 0x821647C8, 112 bytes on the Xbox: a player's net object, class 1, with PlayerNetFields fields and its
// profile in profile. A human one holds a voice and a session slot, and sits in its machine's players.
class PlayerNetObject : public MultiplayerObject
{
public:
    PlayerNetObject(MultiplayerSession* party, Profile* profile, bool privateSlot); // 0x82692A68, a local player's
    // A remote player's, from a create message; its profile is made from the fields.
    explicit PlayerNetObject(const RemoteObjectParams* params); // 0x82692BD8
    ~PlayerNetObject(); // 0x82692B70 without the free

    void Destroy(int32_t flags) override;     // 0x82692B70
    Object* GetConstFields() override;               // 0x824B11A0, fields
    uint8_t* GetFields() override;              // 0x824B11A0
    bool TryFinishSetup() override;                  // 0x826B9BD0
    std::string FormatDebugString(bool html) override;  // 0x826933E8
    bool CanPassToHost() override;                  // 0x826B9BC8
    float GetDestroyDelay() override;                 // 0x8227F418
    bool CanRequestOwnership() override;                  // 0x826B9BD0
    NetObjOwnershipPermission GetOwnershipPermission() override; // 0x82357AB8
    void OnOwnerChanged(NetMachine* oldOwner) override;       // 0x824E3AD0
    void FillPriorityOrigin(NetPriorityOrigin* origin) override; // 0x824E3AD0
    NetObjHandoverPriority GetHandoverPriority() override; // 0x82357AA8
    bool TakesNearbyObjects() override;                 // 0x826B9BC8
    bool ShouldSendUpdateTo(NetMachine* link) override; // 0x826B9BD0
    uint16_t GetClassId() override;             // 0x826B9BD0, its class
    bool CarriesVoice() override;                 // 0x826B9BD0
    // The Xbox vtable ends before these, which only the "Party" and "Slave" parties' players have.
    virtual void Update();              // called each frame
    virtual bool HasEntity();           // LevelGame_GetPlayerInfo only asks for the entity while it's true
    virtual Object* GetEntity();        // its ride's linked object
    virtual void UpdateColourAndSide(); // called once it has a slot

    PlayerNetFields* Fields() { return static_cast<PlayerNetFields*>(fields); }
};
// The Stats party's "Player" class's 0x28.
void PlayerNetObject_Create(RemoteObjectParams* params); // 0x8235F490
// A human player takes a voice outside local play, then its session slot, and joins its machine's players.
void PlayerNetObject_JoinParty(PlayerNetObject* player); // 0x82693788
// Undoes that.
void PlayerNetObject_LeaveParty(PlayerNetObject* player); // 0x82693850
// Joins the player to the party's session, or queues it while a call is under way.
void MultiplayerSession_SubmitPlayerJoin(MultiplayerSession* party, MultiplayerObject* player, bool privateSlot); // 0x82693C90
// Likewise takes it off.
void MultiplayerSession_SubmitPlayerLeave(MultiplayerSession* party, MultiplayerObject* player,
                                        bool privateSlot); // 0x82693D78

bool NetObjKey_Less(const NetObjKey* a, const NetObjKey* b); // 0x822B51F0
struct NetObjKeyLess
{
    bool operator()(const NetObjKey& a, const NetObjKey& b) const
    {
        return NetObjKey_Less(&a, &b);
    }
};
using NetObjMap = std::map<NetObjKey, MultiplayerObject*, NetObjKeyLess>;
using MultiplayerObjectMap = NetObjMap; // a class's objects by key

// What a create message hands a class's 0x28 to make a remote object; vtable 0x821639B0, only a destructor.
struct RemoteObjectParams
{
    // 0x82686A28 is its deleting destructor.
    NetObjKey key;                           // 0x04, the object's key
    NetMachine* machine;                      // 0x0C, the machine it's made for
    std::vector<NetFieldState*>* fieldStates; // 0x10, its fields' states
};

// An entry of PartyNetObjects's 0x10C list, 56 bytes on the Xbox: a net object class.
struct NetObjectClass
{
    std::string name;    // 0x00, its name
    uint16_t classId;    // 0x1C, its class id
    uint16_t maxObjects; // 0x1E, how many object ids it hands out
    uint16_t idBits;     // 0x20, the bits of its objects' keys' index
    uint8_t unk22[2];
    NetFieldBlock* (*makeFields)(MultiplayerObject* object); // 0x24, makes an object's fields
    void (*makeRemote)(RemoteObjectParams* params); // 0x28, makes a remote object
    void (*destroy)(MultiplayerObject* object);     // 0x2C, destroys one; without it the object frees itself
    NetFieldBlockDesc* fieldDescs;                  // 0x30, its fields
    uint8_t handsOverObjects; // 0x34, set, MultiplayerSession_BalanceObjectOwners hands its local objects to other machines
    uint8_t unk35[3];
};
// Adds a net object class to the party, naming its description after it; its keys get the bits ids - 1 needs.
void MultiplayerSession_AddNetObjectClass(const std::string& name, uint16_t classId, uint16_t ids,
                                 NetFieldBlock* (*makeFields)(MultiplayerObject* object),
                                 void (*makeRemote)(RemoteObjectParams* params),
                                 void (*destroy)(MultiplayerObject* object), NetFieldBlockDesc* desc,
                                 MultiplayerSession* party, bool flag); // 0x8267C018

// vtable 0x821638AC, 296 bytes on the Xbox: the party's net objects and their classes.
struct PartyNetObjects
{
    static void* operator new(size_t size) noexcept;
    static void operator delete(void* block);

    explicit PartyNetObjects(MultiplayerSession* party) : party(party) {} // 0x82680278
    virtual ~PartyNetObjects() = default; // 0x826804B0; 0x82680458 deletes


    NetObjMap objects;                                // 0x04, the party's net objects by key
    std::vector<MultiplayerObjectMap> objectsByClass; // 0x24, per class
    uint8_t unk34[8];
    NetObjMap localObjects;                                // 0x3C, the local ones by key
    std::vector<MultiplayerObjectMap> localObjectsByClass; // 0x5C, the local ones per class
    uint8_t unk6C[8];
    std::list<MultiplayerObject*> objectList;      // 0x74, every object in the order made
    std::list<MultiplayerObject*> settlingObjects; // 0x90, objects whose ownership is still settling
    // 0xAC, objects to destroy by SystemClock milliseconds when marked; each goes after its GetDestroyDelay seconds.
    std::map<MultiplayerObject*, uint64_t> objectsToDestroy;  // 0xAC
    std::multimap<uint32_t, MultiplayerObject*> stateSenders; // 0xCC, local ones whose class sends field states first
    std::vector<std::deque<uint16_t>> freeIds;     // 0xEC, per class: its free object ids
    uint8_t unkFC[8] = {};
    int32_t objectCount = 0;       // 0x104, how many objects there are
    uint8_t isDroppingMachine = 0; // 0x108, set while the object codec drops a machine
    uint8_t unk109[3];
    std::vector<NetObjectClass> classes; // 0x10C, by a key's classId
    MultiplayerSession* party;           // 0x124, the party
};
// Adds a new object to the maps and the 0x74 list; a local one goes in the local maps too.
void PartyNetObjects_Add(PartyNetObjects* objects, MultiplayerObject* object); // 0x82680818
void PartyNetObjects_AddLocal(PartyNetObjects* objects, MultiplayerObject* object); // 0x82680C60, local maps
void PartyNetObjects_AddStateSender(PartyNetObjects* objects, MultiplayerObject* object); // 0x82680BA0, the 0xCC map
// Takes the object out of every map and list.
void PartyNetObjects_Remove(PartyNetObjects* objects, MultiplayerObject* object); // 0x82680910
void PartyNetObjects_RemoveLocal(PartyNetObjects* objects, MultiplayerObject* object); // 0x82680E88, local maps
void PartyNetObjects_RemoveStateSender(PartyNetObjects* objects, MultiplayerObject* object); // 0x82680F50, the 0xCC map
void PartyNetObjects_RemoveSettling(PartyNetObjects* objects, MultiplayerObject* object); // 0x82680A90, the 0x90 list
void PartyNetObjects_CancelDestroy(PartyNetObjects* objects, MultiplayerObject* object); // 0x82680B28, the 0xAC map
// The key the machine slot's next object of the class gets; its id comes off the class's free ids.
NetObjKey PartyNetObjects_AllocKey(PartyNetObjects* objects, uint16_t machine, uint16_t classId); // 0x82680600
// Gives every class a full list of free ids, 0 up to its maxObjects.
void PartyNetObjects_ResetFreeIds(PartyNetObjects* objects); // 0x82681000
// Takes the id off the class's free ids, if it's there.
void PartyNetObjects_RemoveFreeId(PartyNetObjects* objects, uint16_t classId, uint16_t id); // 0x826806D8

// A key's class goes in g_currentNetworkSettings's classCode, its noClass for none; a key with one adds 4 bits of
// machineSlot and its class's bits of index.
void NetObjID_WriteBits(const NetObjKey* key, MultiplayerSession* party, BitStream* stream); // 0x8268EB50
void NetObjID_ReadBits(NetObjKey* key, MultiplayerSession* party, BitStream* stream);        // 0x8268EBE0
void NetClassId_Write(uint32_t value, BitStream* stream);                          // 0x8268EF30
uint32_t NetClassId_Read(BitStream* stream);                                     // 0x8268EFB8
extern uint32_t g_netValueBits;  // the bits 0x8268EF30 has written
extern uint32_t g_netValueCount; // how many values it has written

// What a machine's 0x4C points at: its field block, vtable 0x82116AF0 in the base party (304 bytes on the Xbox).
// The block base ends at 0xA4 here, so NetFieldBlock's owner to ownerKey go unused.
struct NetMachineFields : NetFieldBlock
{
    explicit NetMachineFields(MultiplayerSession* party); // 0x823623B8
    ~NetMachineFields() override;                         // 0x82362080; 0x82362100 deletes
    void InstallFields() override;                                  // 0x82362158, puts its fields in fields
    // Gives its fields their owner sides, as its own machine is local or not; 0x82362218.
    virtual void InitOwnerSides(NetMachine* host);
    virtual void OnHostMigration(bool) {} // 0x824E3AD0: told through the machines' codec

    NetBytesMember<1> migrationStateField;  // 0xA4, "Migration state": its bits read through NetField1_ReadField
    // 0xE8, "Migration new session", 25 bytes: whether the new session is set, then its XnKid and XnKey
    // (dword_82164960).
    NetBytesMember<25> migrationSessionField; // 0xE8
    NetMachine* machine = nullptr;            // 0x12C, the machine
    // The "Party" and "Slave" blocks add fields of their own kinds at 0x130 to 0x1D8. Their constructors point
    // these at them, standing in for the Xbox offsets the shared code reads.
    // 0x130: a session as MatchField_WriteSession writes it, 62 bytes. In the "Party" party, the "Slave" match the
    // machine is in; in the "Slave" party, the session of the machine's own party, to party up with.
    NetField* sessionField = nullptr; // 0x130
    // 0x168: in the "Party" party, a state byte MultiplayerPrompts_IsMatchmaking reads. In the "Slave" party, three
    // flags and a 16-bit seed (PartyInfo_WriteField).
    NetField* stateOrInfoField = nullptr; // 0x168
    // 0x1A0: in the "Slave" party, 30 bits of the party clock's milliseconds the results were stamped at. In the
    // "Party" party, a flag and a 16-bit seed (SmallPartyInfo_ReadField).
    NetField* seedOrTimeField = nullptr;  // 0x1A0
    NetField* isInCarparkField = nullptr; // 0x1D8, a bool: g_isOnline and UIManager::isInLobby both set (0x824CFF48)
    NetField* migrationState() { return &migrationStateField; }
    NetField* migrationSession() { return &migrationSessionField; }
    NetField* session() { return sessionField; }
    NetField* stateOrInfo() { return stateOrInfoField; }
    NetField* seedOrTime() { return seedOrTimeField; }
    NetField* isInCarpark() { return isInCarparkField; }
};

struct HostMigration;

// An entry of a link's 0xAC vector, 12 bytes on the Xbox.
struct MachineLinkStatus
{
    int32_t machineKey; // 0x00, a machine's key
    uint8_t isReached;  // 0x04, set when the link reaches it
    uint8_t unk05[3];
    int32_t count; // 0x08, counted instead of 1 while isReached is set
};

// vtable 0x82163F38: a machine in the party, the values of its machines map, and its localMachine. Its
// constructor adds it there; the base leaves AsLocal to IsRemoteMachine and CanReach pure.
class NetMachine
{
public:
    static void* operator new(size_t size) noexcept;
    static void operator delete(void* block);

    // Takes the peer slot and key, and gives the peer's user data the party.
    NetMachine(MultiplayerSession* party, int32_t peer, uint32_t slot, int32_t key, int32_t players,
                  const std::string& name); // 0x8268C180
    virtual ~NetMachine(); // 0x8268C550; 0x8268C2E0 is its deleting form
    virtual void AsLocal() = 0;
    virtual NetMachine* AsRemote() = 0; // likewise itself for a remote machine; MultiplayerSession_CountActivePlayers reads it
    virtual NetMachine* GetLink() = 0; // the link to it: itself for a remote machine (0x821646A0), null for the local
    virtual bool IsLocalMachine() = 0; // NetMachine_GetPeer calls it while peerId isn't -1; set for the local machine
    virtual bool IsRemoteMachine() = 0; // asked before its peer's queues are searched for a NetVarMsg_c
    virtual void Update(float step) {} // 0x824E3AD0 in the base: its update, each party update
    virtual void BecomeActive(); // 0x8268C830: its activation, which makes its field block
    virtual void Deactivate(); // 0x8268CA50: drops it from the party, its state going to 2
    // PartyMove_Start drops a machine for which this is false with any other in the match.
    virtual bool CanReach(NetMachine* other) = 0;

    int32_t state;        // 0x04, MultiplayerSession_CanMigrateHost needs the local one at 1; 2 once dropped
    uint32_t peerSlot;    // 0x08, its peer slot
    int32_t key;          // 0x0C, its key; what a game message that arrives from it is handed
    int32_t playerCount;  // 0x10, MultiplayerSession_CountPlayers sums these
    float lastHeardTime;  // 0x14, SystemClock seconds; a link's timeouts run from it
    float lastReportTime; // 0x18, likewise, set as it's made
    float lastAckTime;    // 0x1C, likewise; a link pings once it's a second old
    float unk20;          // 0x20
    uint8_t isHost;       // 0x24, set for the host; MultiplayerSession_HasHost looks for one that's set
    uint8_t isLeaveAcked; // 0x25, set once the host acked its leave request
    uint8_t unk26[2];
    int32_t peerId; // 0x28, -1 for none
    std::string name; // 0x2C, its name
    NetFieldScope* fieldScope = nullptr; // 0x48, made on activation for its peer slot
    NetMachineFields* fields = nullptr; // 0x4C, made on activation by the party's MakeMachineFields
    MultiplayerSession* party;         // 0x50, the party
    // 0x54, its player objects; 0x82693788 adds one and 0x82693850 removes it. The Xbox's size at 0x70 is what
    // Lobby_IsReadyToStart waits to match playerCount.
    std::set<MultiplayerObject*> players; // 0x54
    union
    {
        HostMigration* hostMigration; // 0x74, the local machine's host migration
        uint8_t address[0x24];        // 0x74, a remote machine's 36 bytes, compared whole between parties
    };
    int32_t linkState; // 0x98, 1 for one in the 0x11C4 map that gets the party's objects; at 2, left, and only
                   // messages with bit 0x10 may go to its peer
    float linkStateTime;   // 0x9C, SystemClock seconds when linkState last changed, as when it left
    // The rest belongs to a link (vtable 0x821646A0, 232 bytes on the Xbox).
    float fieldsSentTime;       // 0xA0, SystemClock seconds when its net fields were last sent
    uint8_t isConnectionOk;     // 0xA4, set once it reported its connections ok, for the host to activate it
    uint8_t wasQueried;         // 0xA5, set once a ConnectionQueryMsg_c went to it
    uint8_t isReachable;        // 0xA6, RemoteNetMachine_Reroute only picks a link with it set
    uint8_t hasMachineStatuses; // 0xA7, set once machineStatuses is filled in
    uint32_t upstreamCapacity; // 0xA8, its capacity: its upstream bits per second over 4096
    std::vector<MachineLinkStatus> machineStatuses; // 0xAC, the other machines as it sees them
    int32_t pickCount;        // 0xC4, RemoteNetMachine_Reroute adds one each time it picks this link
    uint8_t isTimeoutHandled; // 0xC8, set once its timeout was handled
    uint8_t awaitsActivation; // 0xC9, set once the host asked for it to be activated before it was connected
    uint8_t isLossReported;   // 0xCA, set once its loss was reported; cleared when the party gets a new host
    uint8_t isReconnecting;   // 0xCB, set once it tried to reconnect, till the connection's up
    uint32_t reconnectTries;  // 0xCC, its reconnect tries, at most 5
    float lastReconnectTime;  // 0xD0, SystemClock seconds of the last
    uint64_t lastPingTime;    // 0xD8, SystemClock milliseconds of its last PingMsg_c
    float lastQueryReplyTime; // 0xE0, SystemClock seconds of its last ConnectionQueryMsg_c reply, 0 for none
};

// vtable 0x821646A0, 232 bytes on the Xbox: a remote machine, its own link.
class RemoteNetMachine : public NetMachine
{
public:
    // Its peer from the address, then into the 0x11C4 map; a joined one asked to be activated already is marked.
    RemoteNetMachine(MultiplayerSession* party, bool joined, const XnKid* session, uint32_t slot, int32_t key,
                  const uint8_t* address, int32_t players, const std::string& name); // 0x826901C8
    // The host's link to a joiner on a known peer, never marked joined.
    RemoteNetMachine(MultiplayerSession* party, int32_t peer, uint32_t slot, int32_t key, const uint8_t* address,
                  int32_t players, const std::string& name); // 0x82690360
    ~RemoteNetMachine() override; // 0x82690448; 0x82690308 is its deleting form
    void AsLocal() override {}        // 0x826B9BC8
    RemoteNetMachine* AsRemote() override { return this; } // 0x824E3AD0
    RemoteNetMachine* GetLink() override { return this; } // 0x824E3AD0
    bool IsLocalMachine() override { return false; }             // 0x826B9BC8
    bool IsRemoteMachine() override { return true; }              // 0x826B9BD0
    void Update(float step) override; // 0x82690508
    void BecomeActive() override;           // 0x82690BB8, counting it in the party's 0x115C
    void Deactivate() override;           // 0x82690BD0
    bool CanReach(NetMachine* other) override; // 0x82691460, whether it reaches the other
};

// vtable 0x821644CC, 120 bytes on the Xbox: the local machine, the party's localMachine while it lives, with its host
// migration at hostMigration.
class LocalNetMachine : public NetMachine
{
public:
    LocalNetMachine(MultiplayerSession* party, int32_t peer, uint32_t slot, int32_t key, int32_t players,
                  const std::string& name); // 0x8268E950
    ~LocalNetMachine() override; // 0x8268EA40; 0x8268E9E8 is its deleting form
    void AsLocal() override {}                           // 0x824E3AD0
    NetMachine* AsRemote() override { return nullptr; } // 0x826B9BC8
    NetMachine* GetLink() override { return nullptr; } // 0x826B9BC8
    bool IsLocalMachine() override { return true; }             // 0x826B9BD0
    bool IsRemoteMachine() override { return false; }            // 0x826B9BC8
    void BecomeActive() override; // 0x8268EAD0, counting it in the party's 0x1158
    void Deactivate() override; // 0x8268EAE8
    bool CanReach(NetMachine* other) override; // 0x8268EB00: itself, or a machine whose link has isReachable set
};
// The link's entry for the machine key in machineStatuses, or null.
MachineLinkStatus* RemoteNetMachine_FindLinkStatus(NetMachine* link, int32_t key); // 0x82690BE8
// A joined link not yet asked to be activated is marked for it once its key is in the party's 0x1208 list.
void RemoteNetMachine_MarkForActivation(NetMachine* link, bool joined);        // 0x82690978
void MultiplayerSession_ForgetKeyToActivate(MultiplayerSession* party, int32_t key); // 0x82690AB8, drops the key from 0x1208
// Whether the link has heard nothing for the seconds.
bool NetMachine_IsSilentFor(const NetMachine* link, float seconds); // 0x8268C650
// A link the local machine can't reach: a relay through another link, else its loss is reported to the host.
void RemoteNetMachine_RerouteOrReport(NetMachine* link); // 0x82690DD0
// Routes the link's peer through the link that reaches it with the most room; true when it's done or not ours to do.
bool RemoteNetMachine_Reroute(NetMachine* link); // 0x82690E98
void RemoteNetMachine_Reconnect(NetMachine* link); // 0x82691180, reconnects, backing off 5 s a try
// Tells the host the machine with the key was lost.
void MultiplayerSession_ReportLostMachine(MultiplayerSession* party, int32_t key); // 0x826BAED8
// Returns the slot to the party's free ones.
void MultiplayerSession_FreePeerSlot(MultiplayerSession* party, uint32_t slot); // 0x826882B8
void MultiplayerSession_TakePeerSlot(MultiplayerSession* party, uint32_t slot); // 0x82688498, takes it from them
// Registers the address with the session and connects to it, its peer's address and port 1000 set.
void Network_ConnectToXnAddr(int32_t peer, const XnKid* session); // 0x8224BB28
// Handles a SyncMachinesMsg_c from the peer: makes the link to a machine it tells of, or activates one.
bool MultiplayerSession_HandleSyncMachinesMessage(MultiplayerSession* party, int32_t peer, int32_t type, const uint8_t* address,
                                   const XnKid* session, uint32_t slot, uint32_t key, bool joined, uint32_t players,
                                   const std::string* name); // 0x826B5818
// Sends the peer a ConnectionQueryMsg_c reply, at most every 45 s; true when it went.
bool MultiplayerSession_SendQueryReply(MultiplayerSession* party, int32_t peer); // 0x826BA380
// Handles a ConnectionErrorMsg_c: of the lost machine and the one telling of it, one is dropped at random.
bool MultiplayerSession_HandleConnectionError(MultiplayerSession* party, int32_t peer, int32_t type, int32_t key); // 0x826BAC60

NetMachine* MultiplayerSession_FindMachineByKey(MultiplayerSession* party, uint32_t key); // 0x8268C3F0, null when not there
NetMachine* MultiplayerSession_FindMachineByPeer(MultiplayerSession* party, int32_t peer);  // 0x8268C338, the one on that peer
NetMachine* MultiplayerSession_FindMachineBySlot(MultiplayerSession* party, uint32_t slot); // 0x8268C498, the one in that peer slot
// The machine of the 0x1184 map whose address is these 36 bytes, or null.
NetMachine* MultiplayerSession_FindLinkByAddress(MultiplayerSession* party, const uint8_t* address); // 0x82691518
// Tells the party's other links that the link was booted, then marks it left; nothing for one already gone.
void MultiplayerSession_BootLink(MultiplayerSession* party, NetMachine* link); // 0x82691280
int32_t NetMachine_GetPeer(NetMachine* peer);                     // 0x8268C608
void NetMessage_SetResendInterval(NetMessage* message, int32_t interval);         // 0x823DF0A0

// The party's clock in microseconds: offset offsets the local time, and pendingCorrection is still to be folded
// into it.
struct PartyClock
{
    uint8_t unk00[8];
    MultiplayerSession* party; // 0x08, the party
    uint8_t unk0C[4];
    uint64_t lastAskTime = 0; // 0x10, SystemClock milliseconds when the host was last asked for its clock
    uint8_t isSynced; // 0x18, set once the host's clock was heard; LevelGame_RecordOnlineResults only stamps results then
    uint8_t unk19[7];
    int64_t offset = 0;            // 0x20
    int64_t pendingCorrection = 0; // 0x28
    uint64_t lastFoldTime = 0;     // 0x30, the local time it last folded at
    uint64_t lastTime = 0;         // 0x38, the last time it gave
    int32_t slowAnswers = 0;       // not the Xbox's: the host's answers in a row that came too late to go by
};

// What the local machine's 0x74 points at: the host migration, its state in field 0 of machine's migrationState.
struct HostMigration
{
    uint8_t unk00[8];
    uint64_t stateTime;        // 0x08, SystemClock milliseconds when the state was last set
    int32_t heirKey;           // 0x10, the key of the machine to take over as host
    MultiplayerSession* party; // 0x14, the party
    NetMachine* machine;       // 0x18, a machine whose 0x4C MultiplayerSession_IsMigratingHost reads
    uint8_t hostLeft;          // 0x1C
};

// The first machine of the party's machines map that isn't the host.
NetMachine* HostMigration_FindHeir(HostMigration* migration); // 0x82695C68
// Writes the two flags to fields 1 and 2 of the state.
void HostMigration_SetFlags(HostMigration* migration, bool isHeirReady, bool hostLeft); // 0x82695B98
void HostMigration_SetState(HostMigration* migration, uint32_t state); // 0x82695C10, stamps stateTime too
// When the party may migrate and the local machine isn't host: picks the heir and goes to state 1, or 7 with none.
bool HostMigration_Begin(HostMigration* migration, bool hostLeft); // 0x826BAFF8
// Runs the migration on the local machine; true once it failed and the party is to go.
bool HostMigration_Step(HostMigration* migration); // 0x826958D8
void HostMigration_StepDropOldHost(HostMigration* migration); // 0x826BB128, state 1: the old host is dropped
// State 2: the heir moves the session to itself; anyone else waits for it to.
void HostMigration_StepMoveSession(HostMigration* migration, uint32_t elapsed); // 0x826BB230
void HostMigration_StepFollowHeir(HostMigration* migration, uint32_t elapsed); // 0x826BB430, state 4
void HostMigration_StepWaitForOthers(HostMigration* migration, uint32_t elapsed); // 0x826BB710, state 6
// Publishes the new session's id and key in the local machine's field25 and marks them set.
void HostMigration_PublishSession(HostMigration* migration, const XnKid* id, const XnKey* key); // 0x82695E10
// Makes the heir the host; links still in the party clear isLossReported.
void MultiplayerSession_ChangeHost(MultiplayerSession* party, NetMachine* old, NetMachine* heir); // 0x82688A20
void MultiplayerSession_NotifyHostMigration(MultiplayerSession* party, bool isDone); // 0x826773C0, tells both codecs
// The 25-byte migration field: bit 0 is whether the session is set, then its 8-byte id and 16-byte key.
void MigrationField_WriteFlag(NetField* field, uint32_t set);                                    // 0x826960D0
void MigrationField_WriteBytes(NetField* field, uint32_t index, const void* data, int32_t count);      // 0x82696160
void MigrationField_ReadBytes(NetField* field, uint32_t index, void* out, int32_t count);    // 0x826BBC10
void NetField_SetBytes25(NetField* field, const uint8_t* bytes);                                  // 0x82696210

// An entry of the arbitration's 0x18 vector, 8 bytes on the Xbox: a machine the host asked to register.
struct ArbitrationMachine
{
    int32_t machineKey;   // 0x00, the machine's key
    uint8_t isSettled;    // 0x04, set once it answered or was given up on
    uint8_t isRegistered; // 0x05, set when it answered that it registered
    uint8_t unk06[2];
};

// The party's 0xF0 object, its arbitration (vtable 0x821661B8, 48 bytes on the Xbox). The host's states run 3 to 8,
// anyone else's 0 to 2 then 9; 10 failed.
struct SessionArbitration
{
    explicit SessionArbitration(MultiplayerSession* party); // 0x826B6480
    virtual ~SessionArbitration(); // 0x826B6670; 0x826B64F0 is its deleting form

    uint8_t unk04[4];
    MultiplayerSession* party; // 0x08, the party
    int32_t state;             // 0x0C, the state
    uint64_t stateTime;        // 0x10, SystemClock milliseconds when the state was set
    std::vector<ArbitrationMachine> machines; // 0x18, the machines the host waits on
};
void SessionArbitration_SetState(SessionArbitration* arbitration, int32_t state); // 0x826B6548
bool SessionArbitration_IsRunning(const SessionArbitration* object); // 0x826B65B0, whether its state is 1 to 8 or 10
bool SessionArbitration_IsDone(const SessionArbitration* object); // 0x826B6610, whether its state is 9
// Runs the arbitration's state each party update.
void SessionArbitration_Step(SessionArbitration* arbitration); // 0x826BD328
void SessionArbitration_ReportRegistration(SessionArbitration* arbitration); // 0x826BD7C0, state 1: tells the host the result
void SessionArbitration_WaitForMachines(SessionArbitration* arbitration); // 0x826BD420, state 3: waits for every machine
void SessionArbitration_AskMachines(SessionArbitration* arbitration); // 0x826BD560, state 4: asks them to register
void SessionArbitration_WaitForAnswers(SessionArbitration* arbitration); // 0x826BD960, state 5: registers once all reply
// State 6: once registered, drops every machine with a player Live didn't register.
void SessionArbitration_DropUnregistered(SessionArbitration* arbitration); // 0x826BDB08
void SessionArbitration_Finish(SessionArbitration* arbitration); // 0x826BDF70, state 8: tells them it's done
// Notes the machine's answer while the host waits for them in state 5.
void SessionArbitration_NoteAnswer(SessionArbitration* arbitration, const NetMachine* machine,
                                   bool registered); // 0x826B6710
// The machines of the 0x11A4 map that are local or haven't left.
int32_t MultiplayerSession_CountPresentMachines(MultiplayerSession* party); // 0x8268CEA0

// vtable 0x8216529C, 104 bytes on the Xbox: a party's "Global" net object, class 0, kept in its globalObject. Its
// slots end at 13, as the base's do.
class PartyGlobalObject : public MultiplayerObject
{
public:
    explicit PartyGlobalObject(MultiplayerSession* party) : MultiplayerObject(party, 0) {}
    explicit PartyGlobalObject(const RemoteObjectParams* params) : MultiplayerObject(params) {}
    ~PartyGlobalObject(); // 0x8269E680 without the free: the party's globalObject goes

    void Destroy(int32_t flags) override;     // 0x8269E680
    Object* GetConstFields() override;               // 0x824B11A0, its fields
    uint8_t* GetFields() override;              // 0x824B11A0
    bool TryFinishSetup() override;                  // 0x826B9BD0
    std::string FormatDebugString(bool html) override;  // 0x8267EE90
    bool CanPassToHost() override;                  // 0x826B9BD0
    float GetDestroyDelay() override;                 // 0x8269E778
    bool CanRequestOwnership() override;                  // 0x826B9BC8
    NetObjOwnershipPermission GetOwnershipPermission() override; // 0x8269E760
    void OnOwnerChanged(NetMachine* oldOwner) override;       // 0x824E3AD0
    void FillPriorityOrigin(NetPriorityOrigin* origin) override; // 0x824E3AD0
    NetObjHandoverPriority GetHandoverPriority() override; // 0x82357AA8
    bool TakesNearbyObjects() override;                 // 0x826B9BC8
    bool ShouldSendUpdateTo(NetMachine* link) override; // 0x826B9BD0
    uint16_t GetClassId() override;
    bool CarriesVoice() override;
};
// The Stats party's "Global" class's 0x28; the object goes in the party's globalObject.
void PartyGlobalObject_Create(RemoteObjectParams* params); // 0x8235F3D0

class NetVarMsg_c;

// The party's net field codecs, vtable 0x82165E4C, 12 bytes on the Xbox: machineCodec for a field scope's kind 0,
// the machines' blocks, and objectCodec for kind 1, the net objects'.
class NetFieldCodec
{
public:
    static void* operator new(size_t size) noexcept;
    static void operator delete(void* block);

    explicit NetFieldCodec(int32_t kind) : scopeKind(kind) {}
    virtual ~NetFieldCodec() = default; // 0x826B1658
    virtual void PrepareFieldDescs(MultiplayerSession* party) = 0; // sizes indexBits for the descriptions it codes
    virtual void RemakeFields(MultiplayerSession* party) = 0; // drops the fields of each of its blocks
    virtual void OnHostActivated(MultiplayerSession* party, NetMachine* machine) = 0; // told of a host activated here
    virtual void OnHostMigration(MultiplayerSession* party, bool isDone) = 0; // told by MultiplayerSession_NotifyHostMigration
    virtual void vf5() {} // 0x824E3AD0
    virtual void OnMachineActivated(MultiplayerSession* party, NetMachine* machine) = 0; // told of any machine activated
    virtual void OnMachineDropped(MultiplayerSession* party, NetMachine* machine) = 0; // told of a machine that's dropped
    virtual bool HandleMessage(NetVarMsg_c* message); // 0x826C19F8, handles one that arrived
    // The field the scope and description name, or null.
    virtual NetField* FindField(MultiplayerSession* party, const NetFieldScope* scope, const NetFieldDesc* desc) = 0;
    // Writes the scope and which of its fields the description is.
    virtual void WriteFieldId(MultiplayerSession* party, BitStream* stream, const NetFieldScope* scope, NetFieldDesc* desc) = 0;
    // Reads them back.
    virtual void ReadFieldId(MultiplayerSession* party, BitStream* stream, NetFieldScope* scope, NetFieldDesc** desc) = 0;
    // The class's description at the index; none in the base (0x826B16A0).
    virtual void FindClassFieldDesc(MultiplayerSession* party, uint32_t type, uint32_t index, NetFieldDesc** out);
    virtual std::string FormatScope(int32_t asHtml, const NetFieldScope* scope, MultiplayerSession* party) = 0; // its text

    int32_t scopeKind;     // 0x04, the scope kind it codes
    int32_t indexBits = 0; // 0x08, the bits of a description's index
};

// vtable 0x82165DDC: the machines' codec. A scope's key is the machine's peer slot.
class MachineFieldCodec : public NetFieldCodec
{
public:
    MachineFieldCodec() : NetFieldCodec(0) {}
    void PrepareFieldDescs(MultiplayerSession* party) override;                      // 0x826B0FA0
    void RemakeFields(MultiplayerSession* party) override;                      // 0x826B1038
    void OnHostActivated(MultiplayerSession* party, NetMachine* machine) override; // 0x826B10E8
    void OnHostMigration(MultiplayerSession* party, bool isDone) override;         // 0x826B11B0
    void OnMachineActivated(MultiplayerSession* party, NetMachine* machine) override; // 0x826B1278
    void OnMachineDropped(MultiplayerSession* party, NetMachine* machine) override; // 0x826B1328
    NetField* FindField(MultiplayerSession* party, const NetFieldScope* scope, const NetFieldDesc* desc) override; // 0x826B13E0
    void WriteFieldId(MultiplayerSession* party, BitStream* stream, const NetFieldScope* scope,
              NetFieldDesc* desc) override; // 0x826B1468
    void ReadFieldId(MultiplayerSession* party, BitStream* stream, NetFieldScope* scope,
              NetFieldDesc** desc) override; // 0x826B14C8
    std::string FormatScope(int32_t unk, const NetFieldScope* scope, MultiplayerSession* party) override; // 0x826B15C0
};

// vtable 0x82165E14: the net objects' codec. A scope's key is the object's packed key.
class ObjectFieldCodec : public NetFieldCodec
{
public:
    ObjectFieldCodec() : NetFieldCodec(1) {}
    void PrepareFieldDescs(MultiplayerSession* party) override;                      // 0x8267C1C8
    void RemakeFields(MultiplayerSession* party) override;                      // 0x8267C2E0
    void OnHostActivated(MultiplayerSession*, NetMachine*) override {}             // 0x824E3AD0
    void OnHostMigration(MultiplayerSession*, bool) override {}                    // 0x824E3AD0
    void OnMachineActivated(MultiplayerSession* party, NetMachine* machine) override; // 0x8267C390
    void OnMachineDropped(MultiplayerSession* party, NetMachine* machine) override; // 0x8267C4C8
    NetField* FindField(MultiplayerSession* party, const NetFieldScope* scope, const NetFieldDesc* desc) override; // 0x8267C988
    void WriteFieldId(MultiplayerSession* party, BitStream* stream, const NetFieldScope* scope,
              NetFieldDesc* desc) override; // 0x8267CB40
    void ReadFieldId(MultiplayerSession* party, BitStream* stream, NetFieldScope* scope,
              NetFieldDesc** desc) override; // 0x8267CBB8
    void FindClassFieldDesc(MultiplayerSession* party, uint32_t type, uint32_t index, NetFieldDesc** out) override; // 0x8267CCE0
    std::string FormatScope(int32_t unk, const NetFieldScope* scope, MultiplayerSession* party) override; // 0x8267CA38
};

// The key a packed value names: class in bits 13 up, machine in 9 to 12, id in 0 to 8; g_currentNetworkSettings's
// noClass as the class is no key.
void NetObjID_FromPacked(NetObjKey* key, uint32_t packed); // 0x8268EED0
// The key packed likewise; inline on the Xbox.
uint32_t PackedKey(const NetObjKey& key);
// Drops each field of the block, then remakes them.
void NetFieldBlock_Remake(NetFieldBlock* block); // 0x8267B3C8
// Resets the machine's state in each field of the block.
void NetFieldBlock_ResetForMachine(NetFieldBlock* block, NetMachine* machine); // 0x8267B468
// Each field of the block lets go of the machine that's dropped.
void NetFieldBlock_DropMachine(NetFieldBlock* block, NetMachine* machine); // 0x8267B4D8
// The field lets go of the dropped machine: an owner side on it is dropped, a field owned here forgets it.
void NetField_DropMachine(NetField* field, NetMachine* machine); // 0x82679A50
// Marks the object to be destroyed: its 0xAC entry gets the SystemClock milliseconds now.
void PartyNetObjects_MarkForDestruction(PartyNetObjects* objects, MultiplayerObject* object); // 0x82680DB8
bool MultiplayerSession_IsEnding(MultiplayerSession* party); // 0x8268BC28, its state is 6 or 7

// An entry of the party's 0x12CC list, 12 bytes on the Xbox.
struct DeletedNetObject
{
    float time;    // 0x00, SystemClock seconds when it was added
    NetObjKey key; // 0x04
};

// A voice packet queued for a machine, 20 bytes on the Xbox with vtable 0x821639B4.
struct PartyVoicePacket
{
    uint32_t userIndex = 0; // 0x04, the sending player's user index
    uint8_t bytes[10] = {}; // 0x08, the packet
};

// An entry of VoiceRouteMachine's 0x0C, 36 bytes on the Xbox.
struct VoiceTarget
{
    NetMachine* machine = nullptr;          // 0x00, a machine it's given
    std::deque<PartyVoicePacket> packets;  // 0x04, the voice packets to send it
};

// vtable 0x82165E8C, 36 bytes on the Xbox: a machine's entry in a NetVoiceRoute.
struct VoiceRouteMachine
{
    NetMachine* machine;              // 0x04, the machine
    uint32_t targetCount;             // 0x08, how many targets holds
    std::vector<VoiceTarget> targets; // 0x0C
};

// vtable 0x82165E88, 64 bytes on the Xbox: an entry of the party's 0x12B0 list.
struct NetVoiceRoute
{
    NetVoiceRoute(MultiplayerSession* party, const std::string& name); // inlined in 0x826968A0
    virtual ~NetVoiceRoute(); // 0x826B1708; 0x826B16B0 deletes

    MultiplayerSession* party; // 0x04, the party
    uint32_t kind = 0;         // 0x08, its kind; voice goes through kind 0's
    std::vector<VoiceRouteMachine> machines; // 0x0C, one per machine
    std::string name;     // 0x24, its name
};
// Gives the party a kind 0 entry of the name unless it has one.
void MultiplayerSession_AddVoiceRoute(MultiplayerSession* party, const std::string& name); // 0x826968A0

// Sizes each entry to 3 machines, 16 once the party's isMatchOver is set. Then, turning the sorted keys once per
// machine, gives the front one the keys from place (the local machine's place * that count + 1) on.
void NetVoiceRoute_AssignTargets(NetVoiceRoute* list); // 0x826B1A58
void VoiceRouteMachine_ResetTargets(VoiceRouteMachine* entry, uint32_t count); // 0x826C1AD0, empties it to count entries
// The route's entry for the machine, or null.
VoiceRouteMachine* NetVoiceRoute_FindMachine(NetVoiceRoute* route, NetMachine* machine); // 0x826B1FB0
// An activated machine gets an entry in each of the party's routes, and a dropped one loses it.
void MultiplayerSession_AddMachineToVoiceRoutes(MultiplayerSession* party, NetMachine* machine); // 0x82696A28
void NetVoiceRoute_RemoveMachine(NetVoiceRoute* route, NetMachine* machine);      // 0x826B1780
// The party's player object of the user index whose fields the machine owns, or null.
MultiplayerObject* MultiplayerSession_FindMachinePlayer(MultiplayerSession* party, NetMachine* machine, uint8_t user); // 0x826940B8
// Queues count 10-byte voice packets from the machine's player for each machine the route gives them to, and for
// that player's remote talker when it plays them.
void NetVoiceRoute_QueuePackets(NetVoiceRoute* route, NetMachine* machine, uint8_t user, const uint8_t* data,
                   uint32_t count); // 0x826B18C8

// vtable 0x82166998, type 20 "VoiceMsg_c", 112 bytes on the Xbox: up to 10 voice packets from a machine.
class VoiceMsg_c : public PartyMessage
{
public:
    ~VoiceMsg_c() override;                 // 0x826BE638; 0x826BE690 is its deleting form
    int32_t GetType() override;                 // 0x826C21E8, shared
    void WriteFields(BitStream* stream) override;  // 0x826C2318
    void ReadFields(BitStream* stream) override;  // 0x826C21F0
    void WriteTailFields(BitStream* stream) override;  // 0x826C2518, the packets' bytes
    void ReadTailFields(BitStream* stream) override;  // 0x826C2428
    std::string FormatMessageText(int32_t unk) override; // 0x826C25F0
    bool HandleForParty() override;                   // 0x826C26A8, queues each packet on the party's kind 0 route

    uint32_t senderSlot = 0; // 0x50, the sending machine's peer slot, 4 bits
    uint32_t routeKind = 0;  // 0x54, the route's kind, 2 bits
    std::vector<PartyVoicePacket> packets; // 0x58, the packets, each with a 2-bit user index
};
NetMessage* VoiceMsg_c_Create(); // 0x826BF6D0
// Sends the route's queued voice packets, 10 to a VoiceMsg_c, to each machine they're for.
void NetVoiceRoute_SendPackets(NetVoiceRoute* route); // 0x821C9FC0

// vtable 0x82166918, type 23 "SyncTimeMsg_c", 128 bytes on the Xbox: a request for the host's party clock, or the
// reply. Times are milliseconds; the requester's send time goes out plus 100000.
class SyncTimeMsg_c : public PartyMessage
{
public:
    ~SyncTimeMsg_c() override;              // 0x826C1668, shared
    int32_t GetType() override;                 // 0x826C13C8
    void WriteFields(BitStream* stream) override;  // 0x826C13D0
    void ReadFields(BitStream* stream) override;  // 0x826C14F0
    std::string FormatMessageText(int32_t unk) override; // 0x826C1630
    bool HandleForParty() override;                   // 0x826C11F0, answers a request; a reply sets the party's clock

    uint8_t isRequest = 1;           // 0x50, set for a request
    int64_t requestTime = -1;        // 0x58, when the request went out, by the requester's clock
    int64_t replyArrivalTime = -1;   // 0x60, when the reply arrived
    int64_t requestArrivalTime = -1; // 0x68, when the request arrived
    uint8_t unk70[8];
    int64_t hostTime = -1; // 0x78, the host's party clock as it replied
};
NetMessage* SyncTimeMsg_c_Create(); // 0x826BF920

// vtable 0x82165F78, type 8 "SyncMachinesMsg_c", 168 bytes on the Xbox: tells a machine of another in the party.
// Its types: 0 SMM_REPLY_SINGLE_REMOTE, 1 SMM_REPLY_SINGLE_REMOTE_DOESNT_EXIST, 2 SMM_CONNECTION_OK, 3 SMM_ACTIVATE_MACHINE.
class SyncMachinesMsg_c : public PartyMessage
{
public:
    SyncMachinesMsg_c() = default;
    explicit SyncMachinesMsg_c(const NetMachine* machine); // 0x826B5198, type 0 about the machine
    ~SyncMachinesMsg_c() override;          // 0x826B50B0; 0x826B5140 is its deleting form
    int32_t GetType() override;                 // 0x82A6AA10
    void WriteFields(BitStream* stream) override;  // 0x826B52F8
    void ReadFields(BitStream* stream) override;  // 0x826B5430
    std::string FormatMessageText(int32_t unk) override; // 0x826B5680
    bool HandleForParty() override;                   // 0x826B5290

    int32_t syncType = 0;     // 0x50, the type, 2 bits
    uint8_t address[0x24]{};  // 0x54, the machine's address, for type 0
    uint32_t peerSlot = 0;    // 0x78, its peer slot, 4 bits
    uint32_t machineKey = 0;  // 0x7C, its key, 16 bits
    uint8_t isConnected = 0;  // 0x80, set when its linkState is 1
    uint32_t playerCount = 0; // 0x84, its player count, 1 to 4
    std::string machineName;  // 0x88, its name
};
NetMessage* SyncMachinesMsg_c_Create(); // 0x826BEDE8

// vtable 0x82163CB0, type 4, 152 bytes on the Xbox: a joiner asks the host to let it in. One of another protocol
// version is read no further and left clear.
class JoinMsg_c : public PartyMessage
{
public:
    ~JoinMsg_c() override;                  // 0x826872E8; 0x82687378 is its deleting form
    int32_t GetType() override;                 // 0x826B6860
    void WriteFields(BitStream* stream) override;  // 0x826B6C00
    void ReadFields(BitStream* stream) override;  // 0x826B6868
    std::string FormatMessageText(int32_t unk) override; // 0x826B6E00
    bool HandleForParty() override;                   // 0x826B67E8, hands it to the host's party

    uint8_t isVersionMatched = 0; // 0x50, set when its version matched
    uint32_t protocolVersion = 0; // 0x54, the protocol version, 16 bits
    int32_t localPlayers = 1;     // 0x58, the joiner's local players, 1 to 4
    int32_t totalPlayers = 1;     // 0x5C, its players in all, 1 to 16
    int32_t heldSlotId = 0;       // 0x60, the id of the slot it holds, 4 bits; 0 for none
    uint64_t joinNumber = 0;      // 0x68, the join number, random
    uint32_t joinerParty = 0;     // 0x70, the joiner's party index in g_parties, 8 bits
    uint32_t hostParty = 0;       // 0x74, the host's, likewise
    std::string joinerName;       // 0x78, the joiner's name
    uint8_t constantFlags = 0;    // 0x94, the game's constant flags, its session's
    uint8_t variableFlags = 0;    // 0x95, its variable flags
    uint8_t isForced = 0;         // 0x96, the joiner's isJoinForced
};
// The party at the index of g_parties; out of range throws, as the Xbox's does.
MultiplayerSession* MultiplayerSession_GetByIndex(uint32_t index); // 0x826885D0
// The party's next free peer slot, taken off the front of freePeerSlots.
uint32_t MultiplayerSession_TakeFreePeerSlot(MultiplayerSession* party); // 0x826883D0
std::string NetMachine_GetLocalName(); // 0x8268D558, a copy of an empty static name
// Starts the party in its session: a host makes the local machine and goes to state 4; a joiner links to the
// session's host, sends it a JoinMsg_c and goes to state 2. False when the key or slot is taken.
bool MultiplayerSession_EnterSession(MultiplayerSession* party, bool host); // 0x8268BCE0
// Whether the party's state was set more than the seconds ago.
bool MultiplayerSession_HasBeenInStateFor(const MultiplayerSession* party, float seconds); // 0x8268C118
// Frees the arbitration and resets the shared clock and isMatchOver.
void MultiplayerSession_ResetClockAndArbitration(MultiplayerSession* party); // 0x826929F8
// The party's connection state machine, each party update: creating, joining, waiting for the global object,
// leaving and tearing down.
void MultiplayerSession_StepState(MultiplayerSession* party); // 0x821D02A8
// The host's side of a JoinMsg_c from the peer: it releases the joiner's held slots, links to it and answers with a
// JoinReplyMsg_c. A refused joiner's link is dropped at once; with no key or slot free, the peer is let go.
void MultiplayerSession_AnswerJoin(MultiplayerSession* party, int32_t peer, int32_t localPlayers, int32_t totalPlayers,
                           int32_t slotId, uint64_t joinNumber, uint8_t constantFlags, uint8_t variableFlags,
                           const std::string* name, uint8_t isForced); // 0x82694E80

// vtable 0x821645F8, 32 bytes on the Xbox: the net objects keyed to a joiner's peer slot, by class and id.
class JoinerObjectList
{
public:
    struct Entry
    {
        uint16_t classId;  // 0x00, the class
        uint16_t objectId; // 0x02, the id
    };

    JoinerObjectList() = default;
    JoinerObjectList(uint16_t slot, MultiplayerSession* party); // 0x8268F2B0
    virtual ~JoinerObjectList() = default; // 0x8268F868, the deleting destructor

    std::vector<Entry> entries; // 0x04
    uint16_t peerSlot = 0;      // 0x1C, the peer slot
};
// The slot, then each object's class in g_currentNetworkSettings's classCode (again only when it changes) and its id.
void JoinerObjectList_Write(const JoinerObjectList* objects, MultiplayerSession* party, BitStream* stream); // 0x8268F1A8
void JoinerObjectList_Read(JoinerObjectList* objects, MultiplayerSession* party, BitStream* stream); // 0x8268F010

// vtable 0x821665A0, type 5, 176 bytes on the Xbox: the host's answer to a JoinMsg_c, with the host's and the
// joiner's machine slots and keys when it's let in.
class JoinReplyMsg_c : public PartyMessage
{
public:
    JoinReplyMsg_c() = default; // 0x826BE510
    JoinReplyMsg_c(uint64_t joinNumber, int32_t response, int32_t slotId, uint32_t hostSlot, int32_t hostKey,
                   int32_t hostPlayers, uint32_t joinerSlot, int32_t joinerKey, const std::string& name,
                   MultiplayerSession* party); // 0x826BC5F0
    ~JoinReplyMsg_c() override;             // 0x826BBF08; 0x826BBFB0 is its deleting form
    int32_t GetType() override;                 // 0x826BC6E0
    void WriteFields(BitStream* stream) override;  // 0x826BC2C8
    void ReadFields(BitStream* stream) override;  // 0x826BC008
    std::string FormatMessageText(int32_t unk) override; // 0x826BC438
    bool HandleForParty() override;                   // 0x826BC580

    uint32_t hostSlot = 0;          // 0x50, the host's peer slot, 4 bits
    int32_t hostKey = 0;            // 0x54, the host's key, 16 bits
    int32_t hostPlayers = 1;        // 0x58, the host's players, 1 to 4
    uint32_t joinerSlot = 0;        // 0x5C, the joiner's peer slot, 4 bits
    int32_t joinerKey = 0;          // 0x60, the joiner's key, 16 bits
    int32_t response = 0;           // 0x64, the response, 4 bits: 0 JOIN_RESPONSE_TYPE_SUCCESSFUL
    uint64_t joinNumber = 0;        // 0x68, the JoinMsg_c's join number
    int32_t heldSlotId = 0;         // 0x70, the id of the slots held for the joiner's other players, 4 bits; 0 for none
    std::string hostName;           // 0x74, the host's name
    JoinerObjectList joinerObjects; // 0x90, the net objects still keyed to the joiner's peer slot
};
// The joiner's side: on success it makes the local machine, gives the host link its slot, key and name, and asks
// for the other machines; a refusal leaves with reason 16.
void MultiplayerSession_HandleJoinReply(MultiplayerSession* party, uint64_t joinNumber, int32_t response, int32_t slotId,
                                uint32_t hostSlot, int32_t hostKey, int32_t hostPlayers, uint32_t joinerSlot,
                                int32_t joinerKey, const std::string* name, const JoinerObjectList* objects); // 0x82695410
// Moves the machine to the key in the party's 0x1164 and 0x11A4 maps, and its link in 0x1184 and 0x11C4.
void MultiplayerSession_ChangeMachineKey(MultiplayerSession* party, NetMachine* machine, int32_t key); // 0x8268CBD8

// vtable 0x82166658, type 9, 112 bytes on the Xbox: a joiner asks the host for every machine's key (type 0) or for
// one machine (type 2); type 1 is the host's reply with the keys.
class MachineKeysMsg : public PartyMessage
{
public:
    MachineKeysMsg() : requestType(0) {} // inlined in 0x826BEEB0; the Xbox leaves requestType unset
    explicit MachineKeysMsg(int32_t type) : requestType(type) {} // 0x826BCBF0
    ~MachineKeysMsg() override;             // 0x826BD2B8, the deleting destructor
    int32_t GetType() override;                 // 0x826BCC98, shared
    void WriteFields(BitStream* stream) override;  // 0x826BCCA0
    void ReadFields(BitStream* stream) override;  // 0x826BCDF8
    std::string FormatMessageText(int32_t unk) override; // 0x826BCF58
    bool HandleForParty() override;                   // 0x826BC6E8

    int32_t requestType;              // 0x50, the type, 2 bits
    std::vector<int32_t> machineKeys; // 0x54, machine keys, 16 bits each
};
// A host answers type 0 with the keys of its links but the asker's; the joiner, connecting to the others, asks for
// each of them. Type 2 introduces the asker and that machine to each other.
void MultiplayerSession_HandleMachineKeysMsg(MultiplayerSession* party, int32_t peer, int32_t type,
                               const std::vector<int32_t>* keys); // 0x826BC720
// Writes the string's bytes and its terminator, 8 bits each; false once one doesn't fit.
bool BitStream_WriteCString(BitStream* stream, const char* text); // 0x826B6178
// Reads up to 255 characters and the terminator into a 256-byte buffer; true when it was cut short.
bool BitStream_ReadCString(BitStream* stream, char* out); // 0x826B5F30
// "0x" then the 36 bytes as two hex digits each.
std::string XnAddr_ToHexString(const uint8_t* address); // 0x826B5FD8

// vtable 0x821663D8, type 11, 112 bytes on the Xbox: asks a link how it reaches the other machines (type 0), or
// answers with its capacity and the machines it reaches (type 1).
class ConnectionQueryMsg_c : public PartyMessage
{
public:
    explicit ConnectionQueryMsg_c(int32_t type = 0) : queryType(type) {} // 0x826B9D50
    ~ConnectionQueryMsg_c() override;       // 0x826B9BD8; 0x826B9C30 is its deleting form
    int32_t GetType() override;                 // 0x826BA128
    void WriteFields(BitStream* stream) override;  // 0x826B9F10
    void ReadFields(BitStream* stream) override;  // 0x826B9E00
    std::string FormatMessageText(int32_t unk) override; // 0x826BA080
    bool HandleForParty() override;                   // 0x826B9C88

    int32_t queryType;                       // 0x50, the type, 1 bit
    std::vector<MachineLinkStatus> machines; // 0x54, the machines, each with a 16-bit key and a 4-bit count
    uint32_t upstreamCapacity = 0;                       // 0x6C, the sender's capacity, 7 bits
};
// Fills the reply in with the party's activated machines.
void ConnectionQueryMsg_FillMachineStatuses(ConnectionQueryMsg_c* message, MultiplayerSession* party); // 0x826BA240
MachineLinkStatus ConnectionQueryMsg_c_ReadEntry(BitStream* stream); // 0x826BA130

// vtable 0x82166488, type 7, 88 bytes on the Xbox: tells the host a machine was lost.
class ConnectionErrorMsg_c : public PartyMessage
{
public:
    ConnectionErrorMsg_c() = default;
    explicit ConnectionErrorMsg_c(int32_t key) : machineKey(key) {} // inlined in 0x826BAED8
    ~ConnectionErrorMsg_c() override;       // 0x826C1668, shared
    int32_t GetType() override;                 // 0x826BAC58
    void WriteFields(BitStream* stream) override;  // 0x826BAA90
    void ReadFields(BitStream* stream) override;  // 0x826BAAF0
    std::string FormatMessageText(int32_t unk) override; // 0x826BABA8
    bool HandleForParty() override;                   // 0x826BAC40

    int32_t errorType = 0;  // 0x50, the type, 4 bits: 0 a lost connection
    int32_t machineKey = 0; // 0x54, the lost machine's key, 16 bits
};

// vtable 0x82164620, type 6, 80 bytes on the Xbox: keeps a link's connection up.
class PingMsg_c : public PartyMessage
{
public:
    ~PingMsg_c() override;                  // 0x826C1668, shared
    int32_t GetType() override;                 // 0x826BBF00
    void WriteFields(BitStream* stream) override;  // 0x826BBE20, counts it in the party's pingsWritten
    void ReadFields(BitStream*) override {}       // 0x824E3AD0
    std::string FormatMessageText(int32_t unk) override; // 0x826BBE38
    bool HandleForParty() override;                   // 0x826BBEB0, counts it in the party's pingsHandled
};


// A slot the host holds for a joiner, dropped 7.5 seconds after it was taken.
struct HeldJoinSlot
{
    int32_t id;      // 0x00, the id the join reply carries, 1 to 15
    float takenTime; // 0x04, SystemClock seconds when it was taken
};

// A player to join to or leave the party's session, 16 bytes on the Xbox.
struct PendingSessionPlayer
{
    uint64_t xuid;         // 0x00, a remote player's XUID
    int32_t userIndex;     // 0x08, a local player's user index
    uint8_t isLocal;       // 0x0C, set for a local player
    uint8_t joins;         // 0x0D, set to join, clear to leave
    uint8_t isPrivateSlot; // 0x0E, set for a private slot
    uint8_t unk0F;
};

// One value of a Live context, vtable 0x821654B0, 36 bytes on the Xbox.
struct LiveContextValue
{
    LiveContextValue() = default;
    LiveContextValue(const LiveContextValue&) = default;
    LiveContextValue& operator=(const LiveContextValue&) = default;
    virtual ~LiveContextValue(); // 0x826A4178, its deleting form 0x826A41E0

    uint32_t id;      // 0x04, the value
    std::string name; // 0x08, its name
};

// A Live context the party can set, vtable 0x821654AC, 60 bytes on the Xbox.
struct LiveContext
{
    LiveContext() = default;
    LiveContext(const LiveContext&) = default;
    LiveContext& operator=(const LiveContext&) = default;
    virtual ~LiveContext(); // 0x826A4238, its deleting form 0x826A42C0

    std::vector<LiveContextValue> values; // 0x04, its values
    uint32_t id;                          // 0x1C, the context id
    std::string name;                     // 0x20, its name
};

struct MatchSearchRef;
class InviteSendCall;
class LiveQosProbe;

// A match a search found, vtable 0x821657EC, 0xC8 bytes on the Xbox.
class FoundMatch
{
public:
    static void* operator new(size_t size) noexcept;
    static void operator delete(void* block);

    // At 0x826AAE70: probes 1 asks the party's QoS probes for a 1-probe look at the host, 2 for an 8-probe one.
    FoundMatch(MultiplayerSession* party, uint64_t now, const XnKid* id, const XnKey* key, const XnAddr* host,
                  const std::string& name, int32_t live, const MatchSlots* slots, int32_t probes);
    virtual ~FoundMatch(); // 0x826AB048, the deleting destructor; the body is 0x826AB0A0

    uint8_t unk04[4];
    std::vector<std::pair<uint32_t, uint32_t>> contexts; // 0x08, its Live contexts: the context id, then the value id
    std::array<uint8_t, 8> sessionId; // 0x20, copied byte by byte; matchmaking keeps the joined ones'. The session id.
    XnKey sessionKey; // 0x28, its key
    XnAddr host;      // 0x38, its host
    int32_t isLive;   // 0x5C, 0 for system link, 1 for Live
    uint64_t foundTime;   // 0x60, what the search's update was handed when it made it
    uint32_t matchNumber; // 0x68, what the QoS probes of it are filed under: its party's nextMatchNumber then
    std::string name;          // 0x6C, its name; Live searches leave it empty
    MultiplayerSession* party; // 0x88, the party whose liveContexts contexts's ids are looked up in
    std::shared_ptr<LiveQosProbe> probe; // 0x8C, its QoS probe
    uint8_t isProbed = 0;      // 0x94, matchmaking state 8 waits for it, dropping matches with isWorthTrying clear
    uint8_t isWorthTrying = 0; // 0x95, set once its QoS answer makes it worth trying
    uint8_t hasConnected = 0;  // 0x96
    float pingQuality = 0.0f;     // 0x98
    uint8_t isProbeAnswered = 0;  // 0x9C
    uint8_t constantFlags = 0;    // 0x9D
    uint8_t variableFlags = 0;    // 0x9E, its UIManager_GetSessionVariableFlags bits
    int16_t protocolVersion = -1; // 0xA0, its protocol version
    // Its QoS score is ((roomScore + unkAC) / 2 + probeScore) / 2, clamped to 0 to 1, and 0 while probeScore + unkAC is
    // under 0.3.
    float roomScore = 0.0f;  // 0xA4
    float probeScore = 0.0f; // 0xA8
    float unkAC = 1.0f;      // 0xAC, matchmaking state 3 resets it to 1 before scoring
    MatchSlots slots; // 0xB0, the Xbox keeps its vtable 0x821639B4 here
};
// Adds a Live context and its value to the match.
void FoundMatch_AddContext(FoundMatch* match, uint32_t context, uint32_t value); // 0x826AA790

// A Live session or search, vtable 0x821656CC, 100 bytes on the Xbox. It files itself in its party's allSearches, and
// clears the references still pointing at it when it goes.
class MatchSearch
{
public:
    static void* operator new(size_t size) noexcept;
    static void operator delete(void* block);

    MatchSearch(MultiplayerSession* party, int32_t maxMatches, int32_t kind, int32_t probeMode); // 0x826A6E30
    virtual ~MatchSearch(); // 0x826A6FB0, the deleting destructor; the body is 0x826A80C8
    virtual bool vf1() = 0; // a session's matches are only folded into another's while both have it set
    virtual bool IsDoneWhileRunning() = 0; // asked while searchState is 1: whether the search counts as done
    // Search criteria, taken while it hasn't started: a context by its and its value's names, then properties.
    virtual bool AddContextCriterion(const std::string& context, const std::string& value) { return false; } // 0x826B9BC8
    virtual bool AddInt32Property(uint32_t id, int32_t value) { return false; } // 0x826B9BC8
    virtual bool AddInt64Property(uint32_t id, int64_t value) { return false; } // 0x826B9BC8
    virtual bool AddDoubleProperty(uint32_t id, double value) { return false; } // 0x826B9BC8
    virtual std::string FormatHtml() const = 0; // its state as an HTML table
    virtual void Update(uint64_t now) = 0;  // the update: takes the matches in once the search is done
    virtual bool Start() = 0;              // starts it, false when it can't

    std::vector<std::shared_ptr<FoundMatch>> matches; // 0x04, the matches to try, the next first
    MultiplayerSession* party; // 0x1C, its party
    uint32_t searchNumber;     // 0x20, its number, from g_lastSessionNumber
    int32_t kind;              // 0x24, 1 a matchmaking query, 2 a look-up of one session
    int32_t probeKind;         // 0x28, its matches' QoS probes: 0 none, 1 one probe, 2 eight
    int32_t searchState = 0;   // 0x2C, its search: 2 and 3 count as done, 1 asks IsDoneWhileRunning, the rest don't
    uint32_t maxMatches;       // 0x30, the most matches it asks for
    std::vector<MatchSearchRef*> references; // 0x34, the references that point at it
};
extern uint32_t g_lastSessionNumber; // the last session number handed out

// A system link search, kind 0. Only the code taking its answers is left in this build, so nothing derives from it.
class SysLinkSearch : public MatchSearch
{
public:
    uint64_t checkValue; // 0x60, the check value its answers carry
};

// A pointer to a Live session that the session lists, 4 bytes on the Xbox. Copies and destruction go through
// MatchSearchRef_Set, as the Xbox's do, so the session's list follows the reference.
struct MatchSearchRef
{
    MatchSearchRef() = default;
    MatchSearchRef(const MatchSearchRef& other);
    MatchSearchRef& operator=(const MatchSearchRef& other);
    ~MatchSearchRef();

    MatchSearch* search = nullptr; // 0x00
};

// Points the reference at the session, moving it from the old one's list to the new one's.
void MatchSearchRef_Set(MatchSearchRef* ref, MatchSearch* session); // 0x826A6BB8
// Clears every reference in the list, then the list.
void MatchSearchRefs_Clear(std::vector<MatchSearchRef>* refs); // 0x824D57B8
// Points a new reference at the party's first Live session, or at none; the caller clears it.
MatchSearchRef* MultiplayerSession_GetSearch(MatchSearchRef* out, struct MultiplayerSession* party); // 0x826A6970
bool MultiplayerSession_HasSearch(struct MultiplayerSession* party); // 0x826A69E8, whether it has a Live session
// The session's match whose matchNumber is the id, or the end.
std::vector<std::shared_ptr<FoundMatch>>::iterator MatchSearch_FindMatchEntry(MatchSearch* session,
                                                                                        uint32_t id); // 0x826A7DC0
std::shared_ptr<FoundMatch> MatchSearch_FindMatch(MatchSearch* session, uint32_t id); // 0x826A7EC0

// What the "Party" party keeps at 0x12F0, 64 bytes on the Xbox: it takes the "Slave" party into the match the
// party's host moves to. The "Party" party's is PartyPartyMover, over vtable 0x821650C4.
class PartyMover
{
public:
    virtual ~PartyMover() = default; // 0x8269A4F0 deletes
    // The XSession flags 2, 4, 8, 0x10, 0x100, 0x200 and 0x400 to join with.
    virtual void PrepareToJoin(bool unk11, bool unk12, bool* flag2, bool* flag4, bool* flag8, bool* flag10, bool* flag100,
                     bool* flag200, bool* flag400) = 0;
    // Whether to move without the machines that haven't joined yet.
    virtual bool CanLeaveBehind(const std::vector<NetMachine*>* missing, bool expired) = 0;

    uint8_t unk04[4];
    int32_t state; // 0x08, 0 idle, 1 moving, 2 moved, 3 off; at 0 or 2 UIManager_SharePartyInfo
                   // sets the "Slave" party's flag 1
    int32_t step;   // 0x0C, the step of a move, set by PartyMover_SetStep
    float stepTime; // 0x10, SystemClock seconds when step changed
    MultiplayerSession* leader;   // 0x14, the party whose mode follower follows
    MultiplayerSession* follower; // 0x18, the party made to follow it
    int32_t joinUser;             // 0x1C, the user index to join with; -1 for none
    uint8_t isMoveWanted; // 0x20, set while a move is wanted
    uint8_t hasAnswer;    // 0x21, set once the party's GetFollowAnswer answered
    uint8_t mayMove;      // 0x22, set when it answered to go
    uint8_t unk23;
    uint32_t gameMode;   // 0x24, the "Game Mode" value id PartyMover_StartMove sets, or the move's
    uint8_t wasToldToGo; // 0x28, set once the host said go while the join was under way
    uint8_t unk29[7];
    uint64_t joinTime; // 0x30, SystemClock milliseconds to join at; 0 for none yet
    NetField* moveField; // 0x38, the party's move field
    uint8_t unk3C[4];
};
void PartyMover_SetStep(PartyMover* block, int32_t state); // 0x826C0AB0
// The block's step in each party update, by state; the steps of a move are by step.
void PartyMover_Step(PartyMover* block); // 0x8269A538
void PartyMover_UpdateIdle(PartyMover* block); // 0x826BFC08, idle
void PartyMover_UpdateMove(PartyMover* block); // 0x826BFDD8, moving
void PartyMover_GatherMachines(PartyMover* block); // 0x826BFFC0, step 2
void PartyMover_WaitForGoDelivery(PartyMover* block); // 0x826C03F8, step 3
void PartyMover_JoinMatch(PartyMover* block); // 0x826C0520, step 4
void PartyMover_WaitForHostGo(PartyMover* block); // 0x826C0908, step 6
bool MultiplayerSession_EnterSystemLinkMode(MultiplayerSession* party); // 0x8269EAC8, like 0x8268D740 for mode 1

// A match to probe and how it went, 80 bytes on the Xbox.
struct MatchProbe
{
    std::shared_ptr<LiveQosProbe> qosProbe; // 0x00, the QoS probe of the host, once asked for
    uint32_t matchNumber = 0; // 0x08, the match's
    int32_t state = 0;        // 0x0C, 0 not yet, 1 probing, 2 done, 3 failed
    float quality = 0.0f;     // 0x10, the quality found
    XnAddr host{};            // 0x14, the match's host
    XnKid sessionId{};        // 0x38, its session id
    XnKey sessionKey{};       // 0x40, its key
};
// A remote machine's probes, 28 bytes on the Xbox.
struct MachineMatchProbes
{
    int32_t machineKey = 0; // 0x00, the machine's key
    std::vector<MatchProbe> probes; // 0x04
};

// vtable 0x82165298, 68 bytes on the Xbox: what the "Party" party keeps at 0x12F4.
struct PartyMatchProbes
{
    // Inlined in 0x8235BD10.
    PartyMatchProbes(MultiplayerSession* host, MultiplayerSession* searcher) : party(host), searchParty(searcher) {}
    virtual ~PartyMatchProbes() = default; // 0x8269BD80 deletes

    std::vector<MachineMatchProbes> remoteProbes; // 0x04, the remote machines' probes of the matches
    std::vector<MatchProbe> localProbes;          // 0x1C, the local machine's
    MultiplayerSession* party;       // 0x34, the party that hosts the probes
    MultiplayerSession* searchParty; // 0x38, the party whose Live session found the matches
    int32_t state = 0;      // 0x3C, 1 probing, 3 nothing found
    float stateTime = 0.0f; // 0x40, SystemClock seconds when it was last cleared or started
};
// While party is hosted here and searchParty's session is done searching, drops the matches without room for the
// party's players, scores the rest by room and asks every machine to probe them.
void PartyMatchProbes_Start(PartyMatchProbes* block); // 0x8269BFA0
// A probe request is kept unless the host is already listed; a result is filed under the machine's key.
bool PartyMatchProbes_HandleMessage(PartyMatchProbes* block, int32_t machine, int32_t kind, uint32_t match,
                               float quality, const XnAddr* host, const XnKid* id, const XnKey* key); // 0x8269D0B0
// Clears both vectors and state and stamps the time.
void PartyMatchProbes_Reset(PartyMatchProbes* block); // 0x8269BF48
// The block's step in each party update, by state.
void PartyMatchProbes_Step(PartyMatchProbes* block); // 0x8269BDF8
bool PartyMatchProbes_StepLocalProbes(PartyMatchProbes* block, bool report); // 0x8269CDC8, true once all answered
void PartyMatchProbes_ScoreMatches(PartyMatchProbes* block); // 0x8269C670, scores the matches

// g_slaveParty, g_partyParty and g_statsParty point at one of these: the parties "Slave", "Party" and "Stats"
// (vtables 0x82004C00, 0x820045C0 and 0x820043D8 over the base 0x82163D30).
struct MultiplayerSession
{
    // Adds itself to g_parties; party 0 also listens for accepted invites.
    MultiplayerSession(int32_t id, const std::string& name); // 0x826873D0
    MultiplayerSession(const MultiplayerSession&) = delete;
    MultiplayerSession& operator=(const MultiplayerSession&) = delete;
    // Starts it once: the broadcast peer, the free peer slots, the codecs and a first update.
    virtual void Initialise();         // 0x82687CA0
    virtual ~MultiplayerSession(); // 0x82687AE8; 0x82687A90 deletes
    // Makes the player's object, PlayerNetObject, in the session's private slots when unk is set.
    virtual MultiplayerObject* CreatePlayer(Profile* player, bool usesPrivateSlot); // 0x826939A0
    virtual void OnMigrationBegin(bool) {} // 0x824E3AD0 in the base: told by MultiplayerSession_PrepareForNewHost
    // Told how a host migration ended: set once it's done, clear when it failed. 0x824E3AD0 in the base.
    virtual void OnMigrationEnd(bool) {}
    virtual bool AllowsHostMigration() { return false; } // 0x826B9BC8: whether a host may hand the party on
    virtual bool BalancesObjectOwners() { return true; }  // 0x826B9BD0: set, MultiplayerSession_Update balances the objects' owners
    virtual void OnPhaseChange(int32_t, int32_t) {} // 0x824E3AD0: the MultiplayerSession_SetState phase changed
    virtual bool AnswersSearches() { return true; }   // 0x826B9BD0: whether a system link host answers searches
    // The host's JoinMsg_c response for a joiner, 0 to let it in; the base's (0x826B9BD0) refuses with 1.
    virtual int32_t GetJoinResponse(int32_t, int32_t, int32_t, int32_t, uint8_t, uint8_t, uint8_t) { return 1; }
    virtual PartyMover* GetMover() { return nullptr; } // 0x826B9BC8; the "Party" party's mover (0x824B4908)
    virtual void vf11() {}                                   // 0x826B9BC8
    virtual PartyMatchProbes* GetMatchProbes() { return nullptr; } // 0x826B9BC8; the "Party" party's matchProbes (0x824B4910)
    // The "Party" party's (0x8235BE98) answers whether to follow its host into a match: 0 yes, 1 no, 2 not yet.
    virtual int32_t GetFollowAnswer() { return 0; } // 0x826B9BC8
    virtual void OnMachineActivated(NetMachine*) {}    // 0x824E3AD0: a machine was activated
    virtual void OnMachineDropping(NetMachine*) {}    // 0x824E3AD0: one is being dropped
    virtual void MakeMachineFieldDescs();                    // 0x826886F0: makes machineFieldDescs, the machines' field descriptions
    virtual NetFieldBlockDesc* GetMachineFieldDescs();      // 0x8235D098: machineFieldDescs
    virtual void MakeMachineFields(NetMachine* machine); // 0x82688750: makes the machine's fields
    virtual void MakeGlobalObject(); // 0x8269E6E8: makes the "Global" object, PartyGlobalObject, as globalObject
    virtual void AddNetObjectClasses() = 0; // adds the net object classes
    // A packet to the peer was acked or not; the base (0x826881C8) stamps the machine's lastReportTime, and lastAckTime
    // if acked.
    virtual void OnPacketSent(int32_t peer, BitStream* stream, bool acked);
    // One came from the peer; the base (0x82688230) stamps its machine's lastHeardTime, and the origin's.
    virtual void OnPacketReceived(int32_t from, int32_t origin, BitStream* stream);
    // The "Slave" party's alone; the others' Xbox vtables end at OnPacketReceived.
    virtual void MakeLobby() = 0; // makes the lobby object
    virtual void SendToHost(PartyMessage* message) = 0; // sends the message to the host
    virtual void SendToObjectOwner(PartyMessage* message, Object* object) = 0; // sends it to the object's net object
    virtual bool HasNoPlayerInGarage() = 0; // whether no local player is in the current world's challenges
    virtual void OnPlayersForceLeave() = 0; // told before a leave with reason 25 or 26; empty in the "Slave" party

    uint8_t unk04[4];
    int32_t broadcastId;  // 0x08, its broadcast net id
    int32_t pingsHandled; // 0x0C, the PingMsg_c handled
    int32_t pingsWritten; // 0x10, the PingMsg_c written
    int32_t partyId;      // 0x14, what a Live host gives as property 0x10000003
    uint8_t isUpdating;   // 0x18, set while MultiplayerSession_Update runs
    uint8_t unk19[3];
    float createTime;   // 0x1C, when it was made
    uint8_t isInitialised; // 0x20
    uint8_t isJoinPending; // 0x21, set while joinSession waits for UIManager_UpdateJoinRequests
    uint8_t unk22[2];
    int32_t joinUser; // 0x24, a pad index, 255 for the first session player; 4 after MultiplayerSession_ResetJoinRequest
    XSessionInfo joinSession; // 0x28, the session to join
    uint8_t forcesJoin; // 0x64, set to join it even if it kicked us; an accepted invite's fFromGameInvite
    uint8_t unk65[3];
    std::list<InviteSendCall*> pendingInvites; // 0x68, the invites being sent, each freed once its call is done
    void* inviteListener;                      // 0x84, the notification listener for accepted invites
    MatchSlots joinSlots; // 0x88, its slots; their hasSlots is clear for a system link match
    std::shared_ptr<LiveQosProbe> joinProbe; // 0xA0, the QoS probe that fills joinSlots in for a system link match
    uint8_t joinConstantFlags; // 0xA8, its constantFlags
    uint8_t joinVariableFlags; // 0xA9, its UIManager_GetSessionVariableFlags bits
    int16_t joinVersion;       // 0xAA, its protocol version, -1 for none
    uint8_t isJoinLost;        // 0xAC, set to show message 41
    uint8_t unkAD[3];
    // 0xB0, SystemClock milliseconds by the XUID invited, dropped after 5 seconds.
    std::map<uint64_t, uint64_t> inviteTimes;       // 0xB0
    class FriendsEnumerator* friendsEnumerators[4]; // 0xD0, per user, the friends enumeration running
    class FriendList* friendLists[4];               // 0xE0, per user, the friends it found
    SessionArbitration* arbitration; // 0xF0
    int32_t heldLeaveCount;          // 0xF4, how many LeaveGameMsg_c are held for it
    MatchSlots slots;                // 0xF8, the slots asked for
    uint8_t isJoinForced;            // 0x110
    uint8_t unk111[3];
    int32_t localPlayers;   // 0x114
    int32_t totalPlayers;   // 0x118
    int32_t heldSlotId;     // 0x11C, MultiplayerSession_StartJoin sets it; the id of the slots the host held for the joiner
    int32_t lastHeldSlotId; // 0x120, the last id the host gave held slots, 1 to 15
    LiveSession* session;     // 0x124, made by MultiplayerSession_EnterLiveMode
    uint32_t nextMatchNumber; // 0x128, the next match number: FoundMatch_Ctor hands them out as its matchNumber
    uint8_t isLeaving; // 0x12C, set while MultiplayerSession_LeaveNow runs
    uint8_t unk12D[3];
    int32_t joinRefusal;  // 0x130, the JoinReplyMsg_c response that refused the join
    uint8_t usesPeerNetwork; // 0x134, the flag 0x20 asked for
    uint8_t unk135[3];
    int32_t mode; // 0x138, the mode: 0 none, 1 system link, 2 Live, 3 local; at 2 Session_UpdatePlayers needs a
                    // profile's multiplayerPrivilege at 2 too
    uint8_t isLeaveWanted; // 0x13C, set with wantedLeaveReason: a leave asked for in phase 1
    uint8_t unk13D[3];
    int32_t wantedLeaveReason; // 0x140, its reason
    uint8_t mustLeave;         // 0x144, set with pendingLeaveReason
    uint8_t unk145[3];
    int32_t pendingLeaveReason; // 0x148, 14 once a delete message came for an object of class 0; 8 when the host left
    int32_t leaveReason;        // 0x14C, the reason it left
    int32_t state; // 0x150, the connection state, 0 to 7 (5 connected); Session_UpdatePresence checks it for 5
    float stateTime;            // 0x154, SystemClock seconds when state was set
    uint64_t joinNumber; // 0x158, the join number of the JoinMsg_c it sent
    std::list<HeldJoinSlot> heldSlots; // 0x160, the slots held for joiners
    std::vector<LiveContext> liveContexts;                   // 0x17C, the Live contexts by name
    std::vector<PendingSessionPlayer> pendingSessionPlayers; // 0x194, to join or leave its session once it's idle
    uint8_t unk1AC[4];
    uint64_t checkValue; // 0x1B0, its check value
    std::list<uint64_t> recentSearches; // 0x1B8, the check values of the last 10 system link searches answered
    uint8_t isMatchOver; // 0x1D4, set once MultiplayerSession_SetMatchOver ran
    uint8_t unk1D5[3];
    std::vector<MatchSearchRef> searches; // 0x1D8, its Live sessions; MultiplayerSession_GetSearch takes the first
    std::set<MatchSearch*> allSearches; // 0x1F0, every session or search made for it, while it lives
    std::list<uint32_t> peersToRemove;  // 0x210, peer ids to remove at the next update, if they're still there
    uint8_t unk22C[4];
    uint8_t xboxParty[0xF08]; // 0x230, handed to the library at 0x82C0B3C8 on notification 0x0E040002
    void* xboxPartyListener;        // 0x1138, the notification listener for that
    uint8_t mustReportLinks; // 0x113C, set till the host is told the links to the others are up
    uint8_t unk113D[3];
    std::vector<int32_t> awaitedKeys; // 0x1140, keys a SyncMachinesMsg_c reply clears
    int32_t localActiveCount; // 0x1158, 1 while the local machine is activated
    int32_t activeLinkCount;  // 0x115C, the links activated
    int32_t nextMachineKey;   // 0x1160, the next machine key: 10 past the highest
    std::map<uint32_t, NetMachine*> activeMachines; // 0x1164, machines read like localMachine; the key is 4 bytes
    std::map<uint32_t, NetMachine*> activeLinks;    // 0x1184, machines; the key's type isn't known, it's 4 bytes
    std::map<uint32_t, NetMachine*> machines;       // 0x11A4; the key's type isn't known, it's 4 bytes on the Xbox
    std::map<uint32_t, NetMachine*> links;          // 0x11C4, likewise: the links
    NetMachine* localMachine; // 0x11E4, the local machine
    std::deque<uint32_t> freePeerSlots;  // 0x11E8, the free peer slots
    std::vector<int32_t> keysToActivate; // 0x1208, keys of machines the host asked to activate before they were known
    std::set<int32_t> knownKeys; // 0x1220, the keys a link was made for, or that left before one was
    PartyClock clock; // 0x1240, the shared clock
    MachineFieldCodec* machineCodec; // 0x1280, the machines' net field codec
    ObjectFieldCodec* objectCodec;   // 0x1284, the net objects'
    NetFieldBlockDesc* machineFieldDescs; // 0x1288, the machines' field descriptions
    NetField* dirtyFields; // 0x128C, the dirty net fields
    PartyGlobalObject* globalObject; // 0x1290, the party's own object; PartyFields and SlaveFields read it
    std::string name; // 0x1294, the name its LiveSession copies
    std::list<NetVoiceRoute*> voiceRoutes;      // 0x12B0
    std::list<DeletedNetObject> deletedObjects; // 0x12CC, the objects deleted before their create message came
    PartyNetObjects* netObjects; // 0x12E8
    uint8_t unk12EC[4];
    PartyMover* mover;             // 0x12F0, the "Party" party's
    PartyMatchProbes* matchProbes; // 0x12F4, likewise
};
// Asks AddNetObjectClasses for the net object classes, sizes the per class maps for them and makes the two codecs.
void MultiplayerSession_SetUpNetObjects(MultiplayerSession* party); // 0x826B0E88

// The "Stats" party, vtable 0x820043D8, whose net objects are its players and "Global". The Xbox builds it over
// 0x82142160, the same but for a pure AddNetObjectClasses, whose deleting destructor 0x824B4068 it shares.
struct StatsNetParty : MultiplayerSession
{
    using MultiplayerSession::MultiplayerSession;
    ~StatsNetParty() override; // 0x824B4068
    void MakeMachineFieldDescs() override;                    // 0x824B47F0, as the base's
    void MakeMachineFields(NetMachine* machine) override; // 0x824B4840, as the base's
    void MakeGlobalObject() override;                    // 0x824B4890, as the base's
    void AddNetObjectClasses() override;                    // 0x8235B988
    // These aren't in the Xbox vtable, which ends at OnPacketReceived.
    void MakeLobby() override;
    void SendToHost(PartyMessage* message) override;
    void SendToObjectOwner(PartyMessage* message, Object* object) override;
    bool HasNoPlayerInGarage() override;
    void OnPlayersForceLeave() override;
};

// What Multiplayer_Get returns: the current game's live challenge.
using CurrentLiveChallenge = LiveChallenge;

// The singleton Multiplayer_GetInfo makes on first use, at 0x82E2B920.
struct MultiplayerInfo
{
    MultiplayerSession* party;      // 0x00, g_partyParty
    MultiplayerSession* slaveParty; // 0x04, g_slaveParty
    struct MultiPlayerMenu_c* menu; // 0x08, the multiplayer menu: MultiPlayerMenu_c_OnInit sets it, OnUninit clears it
    uint8_t isSeries; // 0x0C, set for a series: the host's menu's matchType at 3, a client's party's 0x130 source at 3
    uint8_t unk0D[3];
    int32_t seriesType; // 0x10, the series type (strings at off_82D8CEF4): all, races, tasks, custom, 4 none
    std::vector<ChallengeMenuEntry> seriesChallenges; // 0x14, a custom series' challenges
    int32_t seriesGames; // 0x2C, the series' games
    uint32_t gamesStarted; // 0x30, the games started so far
    uint8_t includesDlc; // 0x34, what the series' challenge lookups pass LiveChallenges_GetByIndex as first
    uint8_t hadTwoWorlds;       // 0x35, more than one world slot was in use at the last update
    uint8_t isSeriesRunning;    // 0x36, set while a series runs
    uint8_t hasStartedNextGame; // 0x37, set once MultiplayerPrompts_StartMM started the next game
    uint8_t showsSeriesResults; // 0x38, set, the next update shows the series results
    uint8_t holdsTransitions;   // 0x39, set, leaving the series drops a transitions hold (g_transitionHolds)
    uint8_t unk3A[0x2];
    uint32_t leavesAutomatically; // 0x3C
    uint32_t menuReturnCount;     // 0x40
    uint32_t seriesEndedCount;    // 0x44, raised as each series ends
    uint32_t promptUpdates;       // 0x48, the updates the online prompt has run, cleared when a series ends
    uint8_t unk4C;                // 0x4C
    uint8_t unk4D;                // 0x4D
    uint8_t unk4E;                // 0x4E
    uint8_t unk4F;                // 0x4F
    uint8_t unk50;                // 0x50
};
extern MultiplayerInfo* g_multiplayerInfo;

// 0x82E28820, which g_currentNetworkSettings points at once Network_InitSessions has run: the network settings. On
// the Xbox its vtable is 0x8214221C over a base's 0x82142238; their virtual slots aren't modelled yet.
struct NetworkSettings
{
    explicit NetworkSettings(uint32_t version); // 0x82699E08
    ~NetworkSettings(); // 0x824B4118 deletes
    // The text of an ownership refusal's reason and of a leave's; empty for any other. Slots 3 and 4.
    std::string GetOwnershipReasonText(uint32_t reason) const; // 0x824BC218
    std::string GetLeaveReasonText(uint32_t reason) const; // 0x824BC368
    // The game's message types, 26 to 28; any other is all zero. Slot 5.
    NetMessageType GetMessageType(int32_t type) const; // 0x824BC110
    // A new counted value of the type, as NetDefVariable_c reads them; slot 6.
    NetFieldCounted* MakeCountedValue(int32_t type) const; // 0x824BC1F0

    uint8_t unk00[4];
    XnAddr address{};       // 0x04, this console's addresses
    uint8_t hasAddress = 0; // 0x28, set once Network_Update fetched address
    uint8_t unk29[3];
    uint32_t addressStatus = 0;    // 0x2C, what XNetGetTitleXnAddr returned for it
    uint32_t maxPeers = 32;        // 0x30, how many peers there may be
    int32_t messageTypeCount = 29; // 0x34, how many message types there are
    uint32_t noClass = 19;         // 0x38, NetObjKey_Less's value for keys with isValid clear
    uint32_t countedTypeCount = 10;           // 0x3C
    uint32_t protocolVersion;      // 0x40, the protocol version
    uint32_t countedTypeBits;                // 0x44, the bits unk3C needs
    uint8_t isDebugMode;           // 0x48, ReplaySaving_Update clears it
    uint8_t unk49[3];
    HuffmanTree messageTypeCode; // 0x4C, the message types' code, with the escape for type 25
    HuffmanTree classCode;       // 0x70, a code of 20 symbols
    float unk94 = 0.05f;      // 0x94, ReplaySaving_Update sets it to 0.1
    float unk98[53] = {};     // 0x98, ReplaySaving_Update clears them
    uint8_t unk16C[26] = {};  // 0x16C, likewise
};
// GetOwnershipReasonText's layers below the game's own: the base's reasons, 0 to 5, then the world's, to 9.
std::string NetworkSettings_GetBaseOwnershipReasonText(uint32_t reason); // 0x8269A138
std::string NetworkSettings_GetWorldOwnershipReasonText(uint32_t reason);          // 0x8235BBA8
// GetLeaveReasonText's: the base's reasons, 0 to 21, then the world's, to 27.
std::string NetworkSettings_GetBaseLeaveReasonText(uint32_t reason); // 0x8269A1E0
std::string NetworkSettings_GetWorldLeaveReasonText(uint32_t reason);                    // 0x8235BC48
extern uint32_t g_protocolVersion; // the protocol version: the low 16 bits of the build date's asset id
extern NetworkSettings g_networkSettings;
extern NetworkSettings* g_currentNetworkSettings;
extern std::vector<MultiplayerSession*> g_parties; // the parties; MultiplayerSession's constructor adds each

extern NetObjMap g_netObjects; // the net objects

extern uint8_t g_isNetworkReady;
extern MultiplayerSession* g_slaveParty;
extern MultiplayerSession* g_partyParty;
extern MultiplayerSession* g_statsParty; // a third party, which Live_Init makes
extern uint8_t g_canMakeNetEntities;
extern uint8_t g_isPumpingLeave; // guards MultiplayerLeave_Pump against reentry
extern uint8_t g_canPumpNetwork;
extern uint8_t g_isOnline;
extern LobbyNetObject* g_lobby; // with g_isOnline set, world state 2 waits for its state 4
extern uint8_t g_partyBlocksPause; // set while online with the party connected and its activeLinks not empty; it's
                                   // counted in g_pauseBlockCount
extern uint8_t g_tookOverLobby;   // set by LobbyNetObject::OnOwnerChanged: the lobby runs 0x82354C10 over 0x82354D00
extern uint8_t g_makesNetObjects; // set and cleared by SlaveParty_OnStateChange
extern uint8_t g_isLeavePending;  // set with g_leaveReason when the lobby is destroyed: a leave to make
extern int32_t g_leaveReason;     // its reason, 24 for the lobby
// "gameLiveMenuStateComponentOptions_n::VDT_c", vtable 0x82142428, 28 bytes on the Xbox: five option values the
// party's 0x210 field holds. Its base vtable is 0x8210D5B0.
class ComponentOptionsVDT : public NetFieldCounted
{
public:
    static void* operator new(size_t size) noexcept;
    static void operator delete(void* block);

    ComponentOptionsVDT();
    void Write(void* unk, BitStream* stream) override; // 0x824B6C40
    void Read(void* unk, BitStream* stream) override; // 0x824B6D20
    int32_t GetType() override;                          // 0x826BCC98, 9
    std::string FormatText(int32_t html) override;          // 0x824B6DF0
    void Destroy(int32_t flags) override;                // 0x8227F910, the base's deleting destructor

    uint32_t options[5] = {}; // 0x08
};
ComponentOptionsVDT* ComponentOptionsVDT_Create(); // 0x824B7208, with the default options

extern CurrentLiveChallenge* g_liveChallenge;
extern LobbyNetObject* g_matchSettings;             // the match's lobby; MatchLobbyFields reads it
extern ComponentOptionsVDT* g_componentOptions;     // the options while g_matchSettings is null
// Puts the options in g_matchSettings's 0x468 field, or without it in g_componentOptions, dropping the old ones.
void Multiplayer_SetComponentOptions(ComponentOptionsVDT* options); // 0x824B20C8
extern uint8_t g_isTeamGame;   // whether it's a team game while g_matchSettings is null
extern uint8_t g_isCoop;       // Multiplayer_IsCoopGame's byte while g_matchSettings is null
extern uint32_t g_vehicleType; // Multiplayer_GetVehicleType's value while it's null
extern uint32_t g_playerColours[8];    // per player value: the colour NetPlayer_GetColour gives
extern uint32_t g_playerColourPaintAssets[8];     // per g_playerColours entry: its "paint_colours" entry's asset id
extern int32_t g_playerColourIndicators[8]; // per g_playerColours entry: its HUD indicator type
extern std::string g_playerColourNames[8]; // per g_playerColours entry: the colour's name for a font tag
extern int32_t g_sideColours[2];     // per side in a team game: the player value whose colour it takes
extern int32_t g_sideColourIndicators[2]; // per side: its HUD indicator type
extern std::u16string g_banjosBearsName; // side 0's name
extern std::u16string g_gruntysGangName; // side 1's name

void MultiplayerLeave_Pump();              // 0x823588A8
void PartyParty_UpdatePlayers();   // 0x82266EB0
// The network update, at most 35 times a second: the sockets, voice, each party, the QoS probes and the sends.
void Network_Update();            // 0x8224C4B8
// A party's update: its peers, machines, links, sessions, invites and objects; step is the network step's seconds.
void MultiplayerSession_Update(MultiplayerSession* party, float step); // 0x82246EE8

// The party's timeouts in seconds by kind, from GENERAL_MACHINE_IF_OWNER_OR_TIMEOUT_TO_OWNER_TRY_REGEN (0) to
// LEAVE_REQUEST (10), 16 bytes each on the Xbox.
struct PartyTimeout // 0x82D89310
{
    int32_t kind;       // 0x00, its kind
    float seconds;      // 0x04, the seconds
    uint8_t isUnscaled; // 0x08, set to skip g_timeoutScale's scale
    const char* name;   // 0x0C, its name
};
extern const PartyTimeout kPartyTimeouts[11];       // 0x82D89310
float PartyTimeout_GetSeconds(int32_t kind); // 0x826A2C50

void MultiplayerSession_DrainXboxPartyNotifications(MultiplayerSession* party); // 0x826ADAA8, the 0x1138 listener's notifications
void MultiplayerSession_ForgetDeletedObjects(MultiplayerSession* party, float now); // 0x82257DF8, drops 0x12CC entries over 10 s
void MultiplayerSession_UpdateInvites(MultiplayerSession* party); // 0x822527D8, invites accepted and sent, inviteTimes
// Prunes the object lists and destroys the objects marked in netObjects's objectsToDestroy once their time is up.
void MultiplayerSession_DestroyMarkedObjects(MultiplayerSession* party); // 0x8224C180
// Joins or leaves pendingSessionPlayers once the party is connected and idle, then empties it.
void MultiplayerSession_FlushPendingPlayers(MultiplayerSession* party); // 0x821D09B0
bool MultiplayerSession_IsBusy(MultiplayerSession* party); // 0x82693C28, a call is under way
void MultiplayerSession_ApplyPendingPlayer(MultiplayerSession* party, const PendingSessionPlayer* entry); // 0x82693E60
// For each class with handsOverObjects set and two or more local objects over its share, hands the local object with
// the highest GetHandoverPriority to the machine with the most room per object of the class.
void MultiplayerSession_BalanceObjectOwners(MultiplayerSession* party); // 0x8224BC58
int32_t MultiplayerSession_CountMachinesInGame(MultiplayerSession* party); // 0x821CF210, the 0x11A4 machines in the game
int32_t Math_RoundHalfAwayFromZero(float value); // 0x82C4F408, rounds halves away from 0
uint32_t NetMachine_GetSpareCapacity(const NetMachine* link); // 0x82690CB0, 0 without machineStatuses or with none left
// With the party idle, sessionless and in state 0 and g_currentNetworkSettings's hasAddress at 1: makes its session,
// state 2.
bool MultiplayerSession_EnterLiveMode(MultiplayerSession* party); // 0x8268D740
// While g_isNetworkReady is set: runs the prompts, every player's Update and the session's UI, then clears the
// session's playersChanged.
void MultiplayerPrompts_Update();        // 0x821CF670
CurrentLiveChallenge* Multiplayer_Get(); // 0x824B1FA8
bool Multiplayer_IsTeamGame();                       // 0x824B2068
bool Multiplayer_IsCoopGame(); // 0x8226D180, g_matchSettings's byte at 0x430, or g_isCoop without it
uint32_t Multiplayer_GetVehicleType(); // 0x824B2008, g_matchSettings's byte at 0x3C0, or g_vehicleType without it
// Online, past the UI manager's isInLobby, with g_lobby at state 4 or later, in a challenge that allows it
// and Multiplayer_IsCoopGame clear.
bool Multiplayer_CanRewind(); // 0x821B4CD0
uint8_t Multiplayer_GetRound(MultiplayerInfo* info); // 0x824E4640
MultiplayerInfo* Multiplayer_GetInfo();             // 0x824E3B80, made on first use
bool NetObj_IsLocal(MultiplayerObject* object);      // 0x8267EE30
// "NETOBJ{Local|Remote key}", in HTML with colours when html is set.
std::string NetObj_FormatDebugString(MultiplayerObject* object, bool html); // 0x8267EE90
// Sets the object's key and its fields' scope, makes its fields through its class and adds it to the party.
void NetObj_Init(MultiplayerObject* object, uint16_t classId, const NetObjKey* key, NetMachine* machine); // 0x8267B940
// The block's owning machine, its peer and its key.
void NetFieldBlock_SetOwner(NetFieldBlock* block, NetMachine* machine); // 0x8267B5B8
// Points the block at the description and scope and gives it an empty field array, then has it make its fields.
void NetFieldBlock_Init(NetFieldBlock* block, NetFieldBlockDesc* desc, NetFieldScope* scope); // 0x8267B328
// Every field of the block gets its owner side for the block's machine.
void NetFieldBlock_MakeOwnerSides(NetFieldBlock* block, bool initial); // 0x8267B548
// Takes back a create message to the machine that's still queued, then sends it the object's delete.
void NetObj_SendDelete(MultiplayerObject* object, NetMachine* machine); // 0x8267CF90

// What NetworkSettings_GetWorldPriorityOrigin gives: the static at 0x82E2B9C0, vtable 0x82124430, 32 bytes on the Xbox.
struct NetPriorityOrigin
{
    float position[4] = {}; // 0x10, a position; the Xbox fills it from two vector registers nothing sets (v45, v77)
};
NetPriorityOrigin* NetworkSettings_GetWorldPriorityOrigin(); // 0x8235BB38, g_currentNetworkSettings's vf1
// The base's, a static of its own (0x82E2B79C) that has no position on the Xbox.
NetPriorityOrigin* NetworkSettings_GetBasePriorityOrigin(); // 0x8269A0B8

// What a priority source's GetPriority gives.
struct NetUpdatePriority
{
    uint32_t priority; // 0x00, 50 to 100 for SlavePlayerPriority's, higher nearer the origin
};

// vtable 0x82165320, 8 bytes: a net object's update priority, in NetPriorityTable's lists while it lives.
class NetPrioritySource
{
public:
    explicit NetPrioritySource(MultiplayerObject* object); // inlined into its makers, as SlavePlayerObject_Ctor
    virtual ~NetPrioritySource(); // 0x8269F058
    virtual NetUpdatePriority GetPriority(NetPriorityOrigin* origin) = 0;

    MultiplayerObject* object; // 0x04
};

// vtable 0x8216531C, dword_82E309AC: priority sources by the link to the machine that owns their objects, and a list
// of the local ones.
struct NetPriorityTable
{
    // 0x8269F230 is its destructor.
    // 0x8269F1D8 is the deleting form.
    struct Entry
    {
        std::map<MultiplayerObject*, uint64_t> priorities; // 0x00, per object: its summed priority; 50 once sent
        std::list<NetPrioritySource*> sources;             // 0x20, the link's sources
        uint8_t unk3C[4];
        uint64_t sendThreshold = 0;  // 0x40, the lowest sum that still gets sent
        uint32_t thresholdCount = 0; // 0x48, how many objects of priorities at sendThreshold still get sent
    };
    std::map<NetMachine*, Entry> links;         // 0x04, the key is 4 bytes on the Xbox
    std::list<NetPrioritySource*> localSources; // 0x24, the sources of local objects
};
NetPriorityTable* NetPriorityTable_GetInstance(); // 0x821CF4F8, made on first use
// Lists the source: under the local objects, or under its owner link's entry, made if it's missing.
void NetPriorityTable_AddSource(NetPriorityTable* table, NetPrioritySource* source); // 0x8269F2A8
void NetPriorityTable_RemoveSource(NetPriorityTable* table, NetPrioritySource* source); // 0x8269F4E8, takes it out of every list
// For each machine whose peer has sends due: adds each 0xCC object's best priority from its sources there to its
// sum, then marks the highest sums, twice the peer's sendRate of them, as the ones that get sent.
void NetPriorityTable_ChooseObjectsToSend(NetPriorityTable* table, MultiplayerSession* party); // 0x821CFCA0
// Takes a dying object out of every entry's map.
void NetPriorityTable_RemoveObject(NetPriorityTable* table, MultiplayerObject* object); // 0x8269FF50
// The link's entry, made if it's missing, with its map and list emptied and its 0x40 and 0x48 cleared.
NetPriorityTable::Entry* NetPriorityTable_ResetLink(NetPriorityTable* table, NetMachine* link); // 0x826A00B8
// Moves the object's source between the lists after its owner changed from oldOwner: to the new owner link's entry,
// or to the 0x24 list once it's local, dropping the object from the entries' maps when it went remote from here.
void NetPriorityTable_MoveObjectToNewOwner(NetPriorityTable* table, MultiplayerObject* object, NetMachine* oldOwner); // 0x8269F9C8
// Whether the link's entry has the object past its sendThreshold, or at it while thresholdCount is set; false without
// either.
bool NetPriorityTable_IsChosenToSend(NetPriorityTable* table, MultiplayerObject* object, NetMachine* link); // 0x8269F678
// The object's value in the link's entry goes to 50, thresholdCount counting one less at sendThreshold when it was
// sent.
void NetPriorityTable_ResetObjectPriority(NetPriorityTable* table, MultiplayerObject* object, NetMachine* link,
                                    bool sent); // 0x8269F8A0

// A local object counts as taken; one that may change hands asks its owner for it, once.
void NetObj_RequestOwnership(MultiplayerObject* object); // 0x8267F188
// Hands a local object to the link, by force or while GetOwnershipPermission allows it: the others hear of the new
// owner, the link gets the transfer and the values it lacks, and the object's fields go to the new owner's side.
void NetObj_HandOver(MultiplayerObject* object, NetMachine* link, bool force); // 0x8267F340
// The owner's answer to a request from the peer: a grant while it has the object there and its
// GetOwnershipPermission allows it.
void NetObj_HandleOwnershipRequest(MultiplayerObject* object, int32_t peer, uint8_t sync); // 0x8267F4F0
// A transfer from the peer: a refusal marks the object refused; a grant makes it local, with the values sent.
void NetObj_HandleOwnershipTransfer(MultiplayerObject* object, bool granted, uint32_t sync, int32_t peer,
                                    std::vector<NetFieldState*>* values); // 0x8267F678
// On the owner: the peer's values for the object, or the peer doesn't know it and gets its fields reset and a create.
void NetObj_HandleVarStateSync(MultiplayerObject* object, bool known, int32_t peer,
                               std::vector<NetFieldState*>* values); // 0x8267F8C0
// A newer sync number makes the machine of that key the owner, unless its link has left, and sends it the values.
void NetObj_HandleNewOwner(MultiplayerObject* object, uint32_t sync, uint32_t owner,
                                  std::vector<NetFieldState*>* values); // 0x8267FB00
// Whether the sync number is ahead of the object's by less than 128; the same number passes only with force.
bool NetObj_IsSyncNumberNewer(MultiplayerObject* object, uint8_t sync, bool force); // 0x8267FC30
// Sends a NetObjNewOwner_c to every link but the new owner's and the ones that left.
void NetObj_AnnounceNewOwner(MultiplayerObject* object, NetMachine* owner, bool force); // 0x8267FE70
// Whether the object's ownership has settled, so it leaves the party's 0x90 list; one handed here re-announces it.
bool NetObj_SettleOwnership(MultiplayerObject* object); // 0x8267FC88
// The values of the object's fields that aren't sent whole, for the machine, then its fields' state there reset.
void NetObj_CollectFieldStates(MultiplayerObject* object, NetMachine* machine,
                                  std::vector<NetFieldState*>* values); // 0x8267FF88
// A bit for each value, then the value when it's there.
void NetFieldStates_Write(BitStream* stream, const std::vector<NetFieldState*>* values); // 0x826800C8
// Reads them back: a value, or null, for each field of the key's class, those sent whole without a bit.
void NetFieldStates_Read(MultiplayerSession* party, NetObjKey key, int32_t peer, BitStream* stream,
                          std::vector<NetFieldState*>* values); // 0x82680150
// Each value there goes to its field as from the machine it came from.
void NetObj_ApplyFieldStates(MultiplayerObject* object, std::vector<NetFieldState*>* values); // 0x8267B860
// Makes the machine the object's owner: the party's maps, the block's owner and its fields' sides follow.
void NetObj_SetOwner(MultiplayerObject* object, NetMachine* owner); // 0x8267F058
void NetObj_ClearDefaultOnlyChecks(MultiplayerObject* object); // 0x8267F490, clears each field's 0x24
// Puts the object on the 0x90 list unless it's there.
void PartyNetObjects_AddSettling(PartyNetObjects* objects, MultiplayerObject* object); // 0x82680D20
MultiplayerObject* PartyNetObjects_Find(PartyNetObjects* objects, const NetObjKey* key); // 0x82680558
bool NetObjID_Equals(const NetObjKey* a, const NetObjKey* b); // 0x8268ECE0
std::string NetObjID_ToStringWithMachineName(const NetObjKey* key, bool html, MultiplayerSession* party); // 0x8268ED58
std::string NetObjID_ToString(const NetObjKey* key, bool html);                                     // 0x8268EE20
// Whether the key is on the party's list of objects deleted before their create message came.
bool MultiplayerSession_WasObjectDeleted(MultiplayerSession* party, NetObjKey key);        // 0x82688848
void MultiplayerSession_RememberDeletedObject(MultiplayerSession* party, NetObjKey key); // 0x82688920, puts it on that list
// The first time it's called with the party's state at 1 to 5, runs NetVoiceRoute_AssignTargets on its 0x12B0 list.
void MultiplayerSession_SetMatchOver(MultiplayerSession* party); // 0x8269E788
// For a local object, sends it to every peer in the party's 0x11C4 map at 1, then marks it 0x5D and 0x5E.
void NetObj_SendCreateToAll(MultiplayerObject* object); // 0x8267BB18
// Resets the peer's create state for the object and sends it a create message.
void NetObj_SendCreate(MultiplayerObject* object, NetMachine* peer); // 0x8267CDE8
void MultiplayerSession_AddDirtyField(MultiplayerSession* party, NetField* field); // 0x82688688, puts it on the dirty list
void NetField_SetBool(NetField* field, bool value);                        // 0x82686AD0
void NetField_SetByteInRange(NetField* field, uint8_t value);              // 0x8268FC18
void NetField_SetUIntInRange(NetField* field, uint32_t value);             // 0x8268FF48
// Points a kind 8 field at the counted object as the scalar sets do, then drops the reference it was handed.
void NetField_SetRefPtr(NetField* field, NetFieldCounted* object); // 0x82686E58
void RefPtr_AssignRaw(uint32_t* slot, NetFieldCounted* object);    // 0x8268BBA8, releases the old one, counts the new
void NetFieldPeerValues_SetObject(NetFieldPeerValues* values, uint32_t peer, NetFieldCounted* object); // 0x826871A8
void NetFieldValue_SetBytes(NetFieldValue* value, const uint8_t* bytes); // 0x822B7F20
void NetFieldPeerValues_SetBytes(NetFieldPeerValues* values, uint32_t peer, const uint8_t* bytes); // 0x822B7E38
void NetField_SetPackedByte(NetField* field, const uint8_t* bytes); // 0x822B5270, one byte
// The field's bytes for the local peer: from the owner's AsReceived or AsOwnerValues values, else its own value.
const uint8_t* NetField_GetBytesForMachine(const NetField* field, const NetMachine* local); // 0x8235EDD8
const uint8_t* NetField_GetBytesForLocalMachine(const NetField* field); // 0x82356F28, likewise with its party's localMachine
void NetField_SetBytes2(NetField* field, const uint8_t* bytes);                           // 0x823D8328
void NetField_SetBytes3(NetField* field, const uint8_t* bytes);                           // 0x823D7FD8
void NetField_SetBytes4(NetField* field, const uint8_t* bytes);                           // 0x8250A238
void NetField_SetBytes5(NetField* field, const uint8_t* bytes);                           // 0x823D89C8
void NetField_SetBytes6(NetField* field, const uint8_t* bytes);                     // 0x822B5F98, 6 bytes
void NetField_SetBytes8(NetField* field, const uint8_t* bytes);                           // 0x826944F8
void NetField_SetBytes10(NetField* field, const uint8_t* bytes);                          // 0x823D8678
void NetField_SetBytes16(NetField* field, const uint8_t* bytes);                          // 0x82694840
void NetField_SetBytes62(NetField* field, const uint8_t* bytes);                          // 0x824D11A8
void NetField_SetBytes64(NetField* field, const uint8_t* bytes);                          // 0x824CF2E8
// Three 15-bit magnitudes after their sign bits, in 32nds.
void NetField_ReadPosition(NetField* field, float* out);      // 0x822B42E8
void NetField_WritePosition(NetField* field, const float* v); // 0x822B4430
// The angle in 256ths of a half turn, then the axis as NetQuat_WriteAxis writes it.
void NetField_ReadRotation(NetField* field, struct Vec4* out);      // 0x822B45B0
void NetField_WriteRotation(NetField* field, const struct Vec4* q); // 0x822B46A0
// The 22 bits of net_vectors.h's packed vectors.
void NetField_ReadVec3Mag7(NetField* field, float* out);      // 0x822B47F0
void NetField_WriteVec3Mag7(NetField* field, const float* v); // 0x822B4888
void NetField_ReadVec3Mag6(NetField* field, float* out);      // 0x822B4920
// One byte of three values: a from -1 to 1 in 6ths, then b and c from 0 to 1 in thirds.
void NetField_WriteQuantizedTriple(NetField* field, float a, float b, float c);    // 0x825F40D0
void NetField_ReadQuantizedTriple(NetField* field, float* a, float* b, float* c); // 0x825F41E0
void NetField_SetIntInRange(NetField* field, int32_t value); // 0x8268F8C8, a signed word field, within its range
// Packs isHidden, vanishes, isGone and showsScore, a bit each in that order, into its state's 0x38C field.
void NetObj_WriteStateBits(MultiplayerObject* object, bool isGone, bool isHidden, bool vanishes, bool showsScore); // 0x822B2200

// Microseconds since the first call, from SystemClock::GetMicroseconds.
uint64_t PartyClock_GetLocalTime();                        // 0x8269EF28
uint64_t PartyClock_GetTime(PartyClock* clock); // 0x8269EFA0, folds in up to half the time passed
// While joining or joined and not host, asks the host for its clock every 2.5 seconds, or now when forced.
void PartyClock_AskHost(PartyClock* clock, bool force); // 0x8269ED90
// Puts the party clock's milliseconds, plus the slowest link clamped to 2.5 to 4 seconds, in the game state's 0x354.
void LevelGameObject_ScheduleStart(MultiplayerObject* game);           // 0x823D6860
bool LevelGameObject_CanStart(MultiplayerObject* game);           // 0x823D6900, whether the game may start
void NetPlayer_SetScore(MultiplayerObject* player, int32_t score, const int32_t* pair); // 0x824B2D08
void LevelGameObject_WritePlayerResult(MultiplayerObject* game, uint32_t value, int32_t place, int32_t score,
                                const int32_t* pair, float time, bool unused, bool finished,
                                bool active); // 0x823D6A18
void LevelGameObject_ScheduleRound(MultiplayerObject* game, uint32_t round, bool now); // 0x823D6C60
uint32_t LevelGameObject_UpdateRound(MultiplayerObject* game);             // 0x823D6D68, the round
void LevelGameObject_WriteAwardPoints(MultiplayerObject* game, int32_t winner);  // 0x823D6FD0
bool NetFieldPeerValues_SlotsEqual(const NetFieldPeerValues* a, uint32_t peerA, const NetFieldPeerValues* b,
                              uint32_t peerB); // 0x8267A460
bool NetField_IsSendPending(NetField* field, NetMachine* machine); // 0x826778E0
bool NetField_HasReachedMachine(NetField* field, NetMachine* machine); // 0x82679468
bool NetField_HasReachedAll(NetField* field);                               // 0x82679718
// Every machine in the object's party is at 1 and has freed the object's create message.
bool NetObj_IsCreatedOnAllLinks(MultiplayerObject* object); // 0x8267BBF0
// Every field of the object's class not sent at once that has an owner side has reached every machine.
bool NetObj_HaveFieldsReachedAll(MultiplayerObject* object); // 0x8267BCE8
// The party is at 1 to 5 with a local machine at 1, its 0xF0 object idle and isMatchOver clear.
bool MultiplayerSession_CanMigrateHost(MultiplayerSession* party); // 0x82695D20
// MultiplayerSession_CanMigrateHost, and the first value of the field its local machine's 0x74 leads to is set.
bool MultiplayerSession_IsMigratingHost(MultiplayerSession* party); // 0x82695848
// The index's value from the field's first byte, by the bit offsets and widths at 0x82164924 and 0x821648E8.
uint32_t NetField1_ReadField(NetField* field, uint32_t index); // 0x82695F58
void NetField1_WriteField(NetField* field, uint32_t value, uint32_t index); // 0x82696020, likewise
void NetField_SetBytes1(NetField* field, const uint8_t* bytes);             // 0x82696558

// The party's phase from state: 0 at 0, 1 for 1 to 4, 2 at 5, 3 at 6 or 7, else 4.
int32_t MultiplayerSession_GetPhase(const MultiplayerSession* party); // 0x8268BC50
// Sets state and its time, telling the party's OnPhaseChange when the phase changed.
void MultiplayerSession_SetState(MultiplayerSession* party, int32_t state); // 0x8268C098
NetMachine* MultiplayerSession_FindHost(MultiplayerSession* party); // 0x8268C6B8, the host, or null
// Tells the party's 0x1280 and 0x1284 of the dropped machine.
void MultiplayerSession_NotifyMachineDropped(MultiplayerSession* party, NetMachine* machine); // 0x82677560
// Leaves the party: in phase 1 the leave is kept for later, in phase 2 it's done now.
void MultiplayerSession_RequestLeave(MultiplayerSession* party, int32_t reason); // 0x82691D98
// In a match, tells the other machines the local one is leaving and drops them; false when it wasn't in one.
bool MultiplayerSession_LeaveNow(MultiplayerSession* party, int32_t reason); // 0x82691E00
// Drops the party at once without telling anyone: every link and the local machine go, and the session is asked to
// go. False only while it's already deleting its session.
bool MultiplayerSession_DropWithoutNotice(MultiplayerSession* party, int32_t reason); // 0x82691AB0
// Readies the party for a match with these slots, and sets the users' context 0x800A to !rankedMatch.
void MultiplayerSession_PrepareForMatch(MultiplayerSession* party, bool rankedMatch, bool socialMatch, bool isHosting, int32_t localPlayers, int32_t totalPlayers,
                          const MatchSlots* slots, bool isForced); // 0x82691C80
// Readies the party and asks its session to join: a Live one through RequestJoin, a system link one by hand.
bool MultiplayerSession_StartJoin(MultiplayerSession* party, int32_t user, int32_t localPlayers, int32_t totalPlayers, int32_t heldSlotId,
                             const XnKid* id, const XnKey* key, const XnAddr* host, bool rankedMatch, bool socialMatch, bool live,
                             bool flag2, bool flag4, bool flag8, bool flag10, bool flag100, bool flag200,
                             bool flag400, const MatchSlots* slots, uint8_t constantFlags, uint8_t variableFlags,
                             bool isForced); // 0x826926F8
// MultiplayerSession_StartJoin for an idle Live or system link party whose session isn't busy, a user below 4, localPlayers
// players fitting totalPlayers and slots asked for; false otherwise.
bool MultiplayerSession_TryJoin(MultiplayerSession* party, int32_t user, int32_t localPlayers, int32_t totalPlayers, int32_t heldSlotId,
                             const XnKid* id, const XnKey* key, const XnAddr* host, bool rankedMatch, bool socialMatch, bool live,
                             bool flag2, bool flag4, bool flag8, bool flag10, bool flag100, bool flag200,
                             bool flag400, const MatchSlots* slots, uint8_t constantFlags, uint8_t variableFlags,
                             bool isForced); // 0x82692860
bool MultiplayerSession_JoinFoundMatch(MultiplayerSession* party, const std::shared_ptr<FoundMatch>* match, int32_t user,
                            uint32_t localPlayers, uint32_t players, bool gameTypeZero, const MatchSlots* slots,
                            bool constantFlags, uint8_t variableFlags); // 0x826924D8
// The match's game type context (0x800A) value; false, leaving value alone, when it has none.
bool FoundMatch_FindGameTypeContext(const FoundMatch* match, uint32_t* value); // 0x826AA840
// Starts an idle mover's move with the "Game Mode" value, while the follower is up and the leader is hosted here.
void PartyMover_StartMove(PartyMover* block, uint32_t gameMode); // 0x8269A758
// In mode 2 with a session, online and idle, asks the session to host a match with the flags and slots; false
// when it can't.
bool LiveCreateMatch(MultiplayerSession* party, int32_t user, int32_t players, bool rankedMatch, bool socialMatch, bool flag2, bool flag4,
                     bool flag8, bool flag10, bool flag20, bool flag200, bool flag400, uint32_t publicSlots,
                     uint32_t privateSlots, bool constantFlags, uint8_t variableFlags); // 0x8268D818
// In mode 3 with a session, idle, asks the session for a local match; false when it can't.
bool LocalCreateMatch(MultiplayerSession* party, int32_t players, uint32_t publicSlots, bool constantFlags,
                      uint8_t variableFlags); // 0x8269E938
// In mode 1 with a session, online and idle, makes the system link match by hand; false when it can't.
bool SyslinkCreateMatch(MultiplayerSession* party, int32_t user, int32_t players, uint32_t publicSlots, uint32_t privateSlots,
                        bool constantFlags, uint8_t variableFlags); // 0x8269EBA0
// Sets the user's Live property while the party has a session in a mode; whether it has one.
bool MultiplayerSession_SetLiveProperty(MultiplayerSession* party, uint32_t user, uint32_t id, int32_t value); // 0x8268DA30
std::string MultiplayerSession_DescribeNetworkState(const MultiplayerSession* party, const std::string& title); // 0x8268D2F0
// With isHost set, puts nextMachineKey 10 past the highest machine key; then hands it to the party's OnMigrationBegin.
void MultiplayerSession_PrepareForNewHost(MultiplayerSession* party, bool isHost); // 0x82695E80

// The part of a link from 0x30 that 0x82672A48 destroys.
struct LinkPacketCounts
{
    uint32_t lostCount = 0;               // 0x00, 0x30
    std::deque<uint32_t> lostHistory;     // 0x04, 0x34
    uint32_t reliableCount = 0;           // 0x24, 0x54
    std::deque<uint32_t> reliableHistory; // 0x28, 0x58
    uint32_t packetCount = 0;             // 0x48, 0x78
    std::vector<uint32_t> packetHistory;  // 0x4C, 0x7C, the last two packetCounts
    std::vector<float> lossRatios;        // 0x64, 0x94, the last two ratios of lostHistory's total to reliableHistory's
    ~LinkPacketCounts();                  // 0x82672A48
};

// A link's figures: 0x118 bytes on the Xbox, both the totals and each peer's entry in NetLinkStatsTable.
struct NetLinkStats // 0x826729E0
{
    NetLinkStats(); // 0x826729E0

    uint8_t isTotals = 0;          // 0x00, 1 for the totals
    uint32_t peerKey = 0;          // 0x04, the peer's key
    uint32_t roundTripSum = 0;     // 0x08
    uint32_t roundTripCount = 0;   // 0x0C
    std::vector<float> latencies;  // 0x10, two 300s after a reset
    float latency = 0.0f;          // 0x28, 500 after a reset; NetLinkStatsTable_GetSlowestLatency takes the greatest
    uint32_t latencyIndex = 0;     // 0x2C
    LinkPacketCounts packetCounts; // 0x30
    float lossRatio = 0.0f;        // 0xAC
    float packetRate = 0.0f;       // 0xB0
    uint32_t packetIndex = 0;      // 0xB4
    uint32_t lossIndex = 0;        // 0xB8
    float sendRate = 0.0f;         // 0xBC, 10 for a peer, 0 for the totals
    uint64_t lastRaiseTime = 0;    // 0xC0, a SystemClock millisecond time
    uint64_t lastDropTime = 0;     // 0xC8
    uint32_t sendsAllowed = 0;     // 0xD0
    uint64_t lastSendTime = 0;     // 0xD8, likewise a time
    uint64_t lastRefillTime = 0;   // 0xE0, likewise
    float sendTokens = 0.0f;       // 0xE8
    uint32_t byteCount = 0;        // 0xF0
    std::vector<uint32_t> byteHistory; // 0xF4
    float byteRate = 0.0f;  // 0x10C
    uint32_t byteIndex = 0; // 0x110
};

// The totals with a link per peer; Network_AddOrUpdatePeer adds a peer's link.
struct NetLinkStatsTable : NetLinkStats // 0x821BD070
{
    NetLinkStatsTable();  // 0x826728C8
    ~NetLinkStatsTable(); // 0x82D01460, run at exit

    uint64_t lastRollTime = 0;              // 0x118, a SystemClock millisecond time
    std::map<uint32_t, NetLinkStats> links; // 0x120, by peer key
    uint64_t lastUpdateTime = 0;            // 0x140, likewise a time
    uint64_t updateInterval = 0;            // 0x148, 33
    uint8_t hasLossyLink = 0;               // 0x150
};

// The live party params: dialog ids by name, from the live_partyparams and dlc_live_partyparams assets.
extern std::map<std::string, uint32_t> g_livePartyParams;
void Live_LoadPartyParams();                           // 0x823E9850, Live_Init's
// Resets the network settings, makes the "Party", "Slave" and "Stats" parties and starts them, then Live_Init and
// the live challenges.
void Network_InitSessions(); // 0x824B4180
// Points g_slaveParty, 5C and 60 at the parties and loads the network enums, their code and the party params.
bool Live_Init(); // 0x82358768
uint32_t LivePartyParams_Get(const std::string& name); // 0x823E9958, 0 when it's not there

void NetLinkStats_Reset(NetLinkStats* link, uint8_t isTotals, uint32_t key); // 0x82672F20, resets it
// Rolls the link's counts into its two-entry averages, then adjusts its sendRate.
void NetLinkStats_Roll(NetLinkStatsTable* links, NetLinkStats* link, uint64_t now); // 0x821B67D8
// Sets the link's sendRate from its averages, held to 5 to 15 (times the peers for the totals).
void NetLinkStats_AdjustSendRate(NetLinkStatsTable* links, NetLinkStats* link, uint64_t now); // 0x821B65F8
uint32_t PacketHistory_Sum(std::deque<uint32_t>::const_iterator first,
                                        std::deque<uint32_t>::const_iterator last); // 0x82674D30, the sum
NetLinkStatsTable* NetLinkStatsTable_Get();                             // 0x821BD070
// Once a second balances the links' rates against the totals; then hands each peer its sends for this frame.
void NetLinkStatsTable_Update(NetLinkStatsTable* links); // 0x82257F50
// A remote peer's link: dropping one takes its sendRate off the totals, leaving them at least 5.
void NetLinkStatsTable_RemovePeer(NetLinkStatsTable* links, uint32_t peer); // 0x82672AB0
// An ack came back: adds its round trip to the remote peer's link and the totals.
void NetLinkStatsTable_CountRoundTrip(NetLinkStatsTable* links, const NetMessage* ack); // 0x82672BB0
// A packet went out to a remote peer: counts it, and whether it held reliable messages, and its bytes with 44 for
// the headers, and when.
void NetLinkStatsTable_CountPacket(NetLinkStatsTable* links, uint32_t peer, int32_t size, bool reliable); // 0x82672C90
float NetLinkStatsTable_GetLatency(const NetLinkStatsTable* links, uint32_t peer); // 0x82672DA8, its latency
// 0x82672E08, its sendsAllowed
uint32_t NetLinkStatsTable_GetSendsAllowed(const NetLinkStatsTable* links, uint32_t peer);
float NetLinkStatsTable_GetSlowestLatency(const NetLinkStatsTable* links);   // 0x82672E68, the greatest latency, at least 0
void NetObj_SetLinkedObject(MultiplayerObject* object, Object* linked); // 0x8236B028
// The party's HasNoPlayerInGarage: false while a local player is in the current world's challenge.
bool SlaveParty_HasNoPlayerInGarage(MultiplayerSession* party); // 0x824BC640
// Gives each object of g_networkedObjects that asks for one a net object, while the party is at 5.
void NetworkedObjects_MakeNetObjects(); // 0x821EBE98
int32_t LobbyNetObject_GetLoadState(MultiplayerObject* object); // 0x82357230, the state of its object's local or remote side
int32_t LevelGameObject_GetLoadState(MultiplayerObject* object); // 0x823D7378, likewise for a multiplayer game object
// Unpacks a player value's score field; the four ints are sent 100 up.
void LevelGameObject_ReadPlayerResult(PackedNetField* field, bool* has, int32_t* place, int32_t* score, int32_t* pair,
                              float* time, bool* finished, bool* stayed); // 0x823D7138
// Unpacks a side's field from the game object; the second value is sent 100 up.
void LevelGameObject_ReadTeamResult(MultiplayerObject* game, int32_t side, int32_t* place, int32_t* score); // 0x823D6B60
// Unpacks the 2-byte field into 1, 5, 3 and 1 bits.
void TeamScorerField_Read(PackedNetField* field, uint32_t* out); // 0x823D7D70
// Packs the four values into the 2-byte field, as TeamScorerField_Read unpacks them.
void TeamScorerField_Write(NetField* field, const uint32_t* values); // 0x823D7E20
// Unpacks the 2-byte field into 1, 5 and 3 bits.
void AwardPointsField_Read(PackedNetField* field, uint32_t* out); // 0x823D7EA8
// The player's colour: a fixed one online while UIManager's isInLobby is set, else its side's or its own.
uint32_t* NetPlayer_GetColour(uint32_t* out, const MultiplayerObject* player); // 0x824B2B48
int32_t MultiplayerSession_CountPlayers(MultiplayerSession* party); // 0x8268CDE8
int32_t MultiplayerSession_CountActivePlayers(MultiplayerSession* party); // 0x8268D060
int32_t MultiplayerSession_CountRemainingPlayers(MultiplayerSession* party);           // 0x8268CF78
bool MultiplayerSession_HasHost(MultiplayerSession* party);    // 0x8268C768
void MultiplayerSession_ResetJoinRequest(MultiplayerSession* party); // 0x826ABB00
// Probes the host of the session to join for its slots, until the probe ends.
void MultiplayerSession_ProbeJoinHost(MultiplayerSession* party); // 0x826ABB90
bool MultiplayerSession_EnterLocalMode(MultiplayerSession* party); // 0x8269E888, adds a mode 3 session
void MultiplayerSession_DeleteSearches(MultiplayerSession* party); // 0x826A6A38, deletes its sessions and searches
// An idle party in a mode with an idle session wrapper drops both and goes back to no mode; true when it did.
bool MultiplayerSession_LeaveMode(MultiplayerSession* party); // 0x82696D78
NetVoiceRoute* MultiplayerSession_FindVoiceRoute(MultiplayerSession* party, uint32_t kind); // 0x82696B98
// Sets the user's Live context to the named value while the party is up in a mode; true when it did.
bool MultiplayerSession_SetLiveContext(MultiplayerSession* party, uint32_t userIndex, const std::string& context,
                             const std::string& value); // 0x826A2DA8
// Adds a Live context of the id and name, with no values yet.
void SlaveNetParty_AddLiveContext(MultiplayerSession* party, uint32_t id, const std::string& name); // 0x826A2C80
LiveContext* SlaveNetParty_FindLiveContextByName(MultiplayerSession* party, const std::string& name); // 0x826A2E30
LiveContextValue* LiveSearch_FindValueByName(LiveContext* context, const std::string& name); // 0x826A3010
LiveContext* SlaveNetParty_FindLiveContextById(MultiplayerSession* party, uint32_t id); // 0x826A2F40, null for none
LiveContextValue* LiveSearch_FindValueById(LiveContext* context, uint32_t id); // 0x826A3120, null for none
// The value's id and name as "CVAL[id, name]", or as HTML.
std::string LiveContextValue_ToDebugString(const LiveContextValue* value, bool html); // 0x826A31F0
// The context's id and name as "CTX[id, name]", or as HTML.
std::string LiveContext_ToDebugString(const LiveContext* context, bool html); // 0x826A32D0
// The name of the match's value for the named context, empty when it has none; the Xbox doesn't check the lookups.
std::string FoundMatch_GetContextValueStringByName(const FoundMatch* match, const std::string& name); // 0x826AB1B8
// The match as "MATCH[...]": its slots, name, id, kind, QoS and game mode, for the debug match list.
std::string FoundMatch_ToDebugString(const FoundMatch* match); // 0x826AA910
// Its QoS score: ((roomScore + unkAC) / 2 + probeScore) / 2, clamped to 0 to 1, and 0 while probeScore + unkAC is
// under 0.3.
float FoundMatch_GetScore(const FoundMatch* match); // 0x826AB148

// A position in the second map of g_slaveParty's objectsByClass, or of its localObjectsByClass; the Xbox keeps
// {party, map, node}.
struct MultiplayerObjectCursor
{
    MultiplayerSession* party;              // 0x00
    MultiplayerObjectMap::iterator current; // 0x04
};
MultiplayerObjectCursor* NetPlayers_Begin(MultiplayerObjectCursor* cursor); // 0x823D7F58, at the first object
bool NetPlayers_IsAtEnd(const MultiplayerObjectCursor* cursor);             // 0x82267030, at the end
MultiplayerObjectCursor* LocalNetPlayers_Begin(MultiplayerObjectCursor* cursor); // 0x822B5100, in localObjectsByClass
bool LocalNetPlayers_IsAtEnd(const MultiplayerObjectCursor* cursor);             // 0x822B5180
// The map at the index, range-checked.
MultiplayerObjectMap& MultiplayerObjectMaps_Get(std::vector<MultiplayerObjectMap>& maps, uint32_t index); // 0x82266F78
MultiplayerObject* NetPlayer_FindBySlot(int32_t slot); // 0x82357FB8, null when none has that playerValue
uint64_t NetPlayer_GetXuid(MultiplayerObject* player);    // 0x826933A0, its XUID
// The player of the party's second class with the XUID, or null.
MultiplayerObject* MultiplayerSession_FindPlayerByXuid(MultiplayerSession* party, const uint64_t* xuid); // 0x826941B0
uint8_t NetPlayer_GetUserIndex(MultiplayerObject* player); // 0x82692D20, its user index
std::string NetPlayer_GetName(MultiplayerObject* player); // 0x82693270, its name
// Whether the player's voice is coming through: a local player's talking, a remote one's heard lately.
bool NetPlayer_IsTalking(MultiplayerObject* player); // 0x826932E0
// Off while a local profile lacks the communications privilege; a remote player must not be muted either.
bool NetPlayer_IsHeardTalking(MultiplayerObject* player); // 0x82693B60
// Whether a remote player is muted by the other's user or, without the other, by any player in the party's
// localObjectsByClass[1].
bool NetPlayer_IsMuted(MultiplayerObject* player, MultiplayerObject* other); // 0x826939F0
MultiplayerObject* NetPlayer_FindByProfile(const Profile* profile); // 0x823580A8, null when none matches
