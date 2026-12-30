#include "game/net_message.h"

#include <algorithm>
#include <iomanip>
#include <sstream>

#include "core/bit_stream.h"
#include "core/memory.h"
#include "core/system_clock.h"
#include "game/audio.h"
#include "game/huffman.h"
#include "game/live_session.h"
#include "game/mp_objectives.h"
#include "game/multiplayer.h"
#include "game/network.h"
#include "game/profiles.h"
#include "game/session.h"
#include "game/worlds.h"

namespace
{
// The type table's bit for the type; the check is signed, so a negative type reads before the table, as on the Xbox.
bool Allowed(int32_t type, uint32_t bit)
{
    return type < 26 && (kNetMessageTypes[type].partyStates & bit);
}

// The same for receiving: the type's last mask holds the party states it's taken in.
bool IsTaken(int32_t type, uint32_t bit)
{
    return type < 26 && (kNetMessageTypes[type].unk18 & bit);
}
} // namespace

void* NetMessage::operator new(size_t size) noexcept
{
    return Mem_Alloc(static_cast<uint32_t>(size));
}

// 0x826750F0, the deleting destructor
void NetMessage::operator delete(void* block)
{
    Mem_Free(block);
}

// 0x82675148. Clears its sequence number, frees its record and leaves the list it's on.
NetMessage::~NetMessage()
{
    if (hasSequence)
    {
        hasSequence = 0;
        sequence = 0;
    }
    if (resendRecord)
    {
        Mem_Free(resendRecord);
        resendRecord = nullptr;
    }
    if (list)
        IntrusiveList_Remove(list, this);
}

// 0x823DF060
void NetMessage::vf13(uint64_t time)
{
    queueTime = time;
}

// 0x826752C8
int32_t NetMessage::vf14()
{
    return resendRecord ? resendRecord->sendInterval : 0;
}

// 0x82B6D880
void NetMessage::vf18(int32_t peer)
{
    this->peer = peer;
}

// 0x82B6DC08
void NetMessage::vf19(int32_t peer)
{
    relayPeer = peer;
}

// 0x826751C8. The round trip floor can't leave the interval negative, so the 400 ms fallback never applies.
void MultiplayerPrompts_shared_826751C8(NetMessage* message, uint64_t now)
{
    int32_t interval = message->vf14();
    const int32_t target = message->peer;
    if (!Network_FindPeer(target)->isLoopback && !Network_FindPeer(target)->isBroadcast)
    {
        const auto roundTrip = static_cast<uint32_t>(
            static_cast<int64_t>(MultiplayerPrompts_util_82672DA8(WorldHook4_util(), target) * 1.25f));
        const uint32_t floor = std::clamp(roundTrip, 250u, 3000u);
        if (interval < static_cast<int32_t>(floor))
            interval = static_cast<int32_t>(floor);
        if (interval < 0)
            interval = 400;
    }
    NetMessageResendRecord* const record = message->resendRecord;
    record->nextSendTime = static_cast<int64_t>(interval) + static_cast<int64_t>(now);
    if (record->sendDuration >= 0 && record->giveUpTime < 0)
        record->giveUpTime = static_cast<int64_t>(record->sendDuration) + static_cast<int64_t>(now);
}

// 0x8269A408
void ForwardNetObjMsg_util(int32_t type, BitStream* stream)
{
    HuffmanTree* const tree = &g_currentNetworkSettings->messageTypeCode;
    HuffmanSymbol symbol;
    if (type != 25)
    {
        HuffmanTree_EncodeSymbol(tree, Common_util_82696E60(&symbol, tree, static_cast<uint32_t>(type)), stream);
        return;
    }
    Common_util_82696E60(&symbol, tree, static_cast<uint32_t>(tree->leaves.size()) - 1);
    const uint32_t boundary = (8 * stream->byteOffset + stream->bitOffset + 7) & ~7u;
    HuffmanTree_EncodeSymbol(tree, &symbol, stream);
    if (8 * stream->byteOffset + stream->bitOffset > boundary)
    {
        stream->byteOffset = boundary >> 3;
        stream->bitOffset = boundary & 7;
    }
}

// 0x8269A3A0
int32_t Network_util_8269A3A0(BitStream* stream)
{
    HuffmanTree* const tree = &g_currentNetworkSettings->messageTypeCode;
    const auto* const leaf = static_cast<HuffmanLeaf*>(HuffmanTree_DecodeSymbol(tree, tree->root, stream));
    HuffmanSymbol symbol;
    Common_util_82696E60(&symbol, tree, leaf->symbol);
    return symbol.isEscape ? 25 : static_cast<int32_t>(symbol.symbol);
}

// Inlined in the messages' destructors, such as PartyQosMessage's.
PartyMessage::~PartyMessage()
{
    objectKey.unk06 = 0x21;
}

// 0x8269B3A8
std::string PartyMessage::vf2(int32_t html)
{
    std::ostringstream text;
    text << vf24(html);
    return text.str();
}

// 0x8269B208. The type, then the object's key when it's about one, then its own fields.
void PartyMessage::vf3(BitStream* stream)
{
    ForwardNetObjMsg_util(vf1(), stream);
    if (vf28())
    {
        const NetObjKey key = objectKey;
        NetObjID_WriteBits(&key, party, stream);
    }
    vf20(stream);
}

// 0x8269B2C8
void PartyMessage::vf4(BitStream* stream)
{
    if (vf28())
    {
        NetObjKey key = kNoNetObjKey;
        NetObjID_ReadBits(&key, party, stream);
        objectKey = key;
    }
    vf21(stream);
}

// 0x8269BD28
void PartyMessage::vf5(BitStream* stream)
{
    vf22(stream);
}

// 0x8269BD38
void PartyMessage::vf6(BitStream* stream)
{
    vf23(stream);
}

// 0x8269B460. Once forwarded, whether the forward was freed; past the party's checks the game types go to their
// net object and the others to vf27.
bool PartyMessage::vf9()
{
    vf1();
    const int32_t check = party ? DataRef_helper_8269B570(party, this, peer) : 1;
    if (!check)
        return false;
    if (check != 1)
        return true;
    if (wasForwarded)
        return forwardDone;
    if (vf1() >= 26)
        return DataRef_helper_8269BB80(party, this);
    return vf27();
}

// 0x823DF068
bool PartyMessage::vf12()
{
    return vf29();
}

// 0x823DF050
bool PartyMessage::vf17()
{
    return vf30();
}

// 0x8269BCB8. The Xbox reads the party from address 0 when the peer isn't there.
void PartyMessage::vf18(int32_t peer)
{
    this->peer = peer;
    if (peer < 0)
        return;
    NetPeer* const found = Network_FindPeer(static_cast<uint32_t>(peer));
    auto* const data = static_cast<MultiplayerSession**>(found ? found->userData : nullptr);
    if (MultiplayerSession* const party = *data)
        vf31(party);
}

// 0x82A695E8
void PartyMessage::vf31(MultiplayerSession* party)
{
    this->party = party;
}

// 0x8269B570
int32_t DataRef_helper_8269B570(MultiplayerSession* party, PartyMessage* message, int32_t peer)
{
    const int32_t type = message->vf1();
    const int32_t state = party->state;
    if (!state)
        return IsTaken(type, 1) ? 1 : 2;
    if (state == 7 || state == 6)
        return IsTaken(type, 4) ? 1 : 2;
    NetMachine* const member = Common_util_8268C338(party, peer);
    const NetMachine* const info = member ? member->vf3() : nullptr;
    if (info && info->linkState == 2)
        return IsTaken(type, 0x10) ? 1 : 2;
    if (state == 2 || state == 3 || state == 1 || state == 4)
        return IsTaken(type, 2) ? 1 : 0;
    if (info && !info->linkState && !IsTaken(type, 8))
        return 0;
    return 1;
}

// 0x8269B7F0
void SlaveNetParty_util_8269B7F0(MultiplayerSession* party, PartyMessage* message, MultiplayerObject* object)
{
    message->objectKey = object->key;
    Common_util_8269B890(party, message, reinterpret_cast<NetFieldBlock*>(object->vf1())->ownerPeer);
}

// 0x8269B890
void Common_util_8269B890(MultiplayerSession* party, PartyMessage* message, int32_t target)
{
    if (target == -1)
    {
        delete message;
        return;
    }
    message->vf1();
    message->vf31(party);
    if (Common_util_helper_8269B9B0(party, message, target) != 1)
    {
        delete message;
        return;
    }
    message->peer = target;
    const uint64_t now = SystemClock_GetInstance()->GetMilliseconds();
    message->vf13(now);
    NetPeer* const peer = g_netPeers[static_cast<uint32_t>(target)];
    NetMessage* after = peer->sendQueue.last;
    while (after && after->queueTime > message->queueTime)
        after = after->previous;
    IntrusiveList_InsertAfter(&peer->sendQueue, message, after);
    message->firstQueuedTime = now;
}

// 0x8269B9B0
int32_t Common_util_helper_8269B9B0(MultiplayerSession* party, PartyMessage* message, int32_t target)
{
    const int32_t type = message->vf1();
    const int32_t state = party->state;
    if (!state)
        return Allowed(type, 1) ? 1 : 2;
    if (state == 7 || state == 6)
        return Allowed(type, 4) ? 1 : 2;
    if (target)
    {
        NetMachine* const member = Common_util_8268C338(party, target);
        const NetMachine* const info = member ? member->vf3() : nullptr;
        if (info && info->linkState == 2)
            return Allowed(type, 0x10) ? 1 : 2;
    }
    if (state == 2 || state == 3 || state == 1 || state == 4)
        return Allowed(type, 2) ? 1 : 2;
    return 1;
}

// 0x8269BB80. The Xbox doesn't check that the sender is still in the party.
bool DataRef_helper_8269BB80(MultiplayerSession* party, PartyMessage* message)
{
    NetMachine* const member = Common_util_8268C338(party, message->peer);
    if (!member)
        return true;
    if (!message->vf28())
        return message->vf25(member->key);
    MultiplayerObject* const object = Class821638AC_FindNetObj(party->netObjects, &message->objectKey);
    if (!object)
        return true;
    if (NetObj_IsLocal(object))
        return message->vf26(member->key, object);
    auto* const forward = new ForwardNetObjMsg_c(message, object, member->key);
    Common_util_823DF0A0(forward, -1);
    SlaveNetParty_util_8269B7F0(party, forward, object);
    return false;
}

// 0x823DDC60, the deleting destructor
BanjoactorFinishChallengeRoundMessage::~BanjoactorFinishChallengeRoundMessage() {}

// 0x823DDC58
int32_t BanjoactorFinishChallengeRoundMessage::vf1()
{
    return 28;
}

// 0x823D3040
void BanjoactorFinishChallengeRoundMessage::vf20(BitStream* stream)
{
    BitStream_WriteBits(stream, static_cast<uint32_t>(playerValue), 3);
    BitStream_WriteBits(stream, static_cast<uint32_t>(round), 5);
}

// 0x823D3098
void BanjoactorFinishChallengeRoundMessage::vf21(BitStream* stream)
{
    playerValue = static_cast<int32_t>(BitStream_ReadBitsOrZero(stream, 3));
    round = static_cast<int32_t>(BitStream_ReadBitsOrZero(stream, 5));
}

// 0x823DDC20
std::string BanjoactorFinishChallengeRoundMessage::vf24(int32_t)
{
    return "Banjoactor finish challenge round message";
}

// 0x823D3148. In the main world's level, while the round matches and the rider takes part, marks the rider done in
// the group started last and tells objective kind 3.
bool BanjoactorFinishChallengeRoundMessage::vf25(int32_t)
{
    Profile* const rider = Session_FindPlayerByValue(playerValue);
    if (!rider)
        return true;
    GameWorld* world = nullptr;
    for (const WorldSlot& slot : g_worldSlots)
    {
        if (slot.sceneId == 1)
        {
            world = slot.world;
            break;
        }
    }
    if (!world || !world->level)
        return true;
    WorldLevel* const level = world->level;
    const uint32_t value = Session_LookupPlayerValue(rider);
    if (static_cast<uint32_t>(level->roundIndex) != static_cast<uint32_t>(round) || !level->playersInRound[value])
        return true;
    WorldHook4_util_825015F0(level, level->currentGroupId)->results[value] = 1;
    FnTable82122488_util(level, value);
    return true;
}

// 0x824B7E10
BanjoactorFinishChallengeRoundMessage* BanjoactorFinishChallengeRoundMessage_Create()
{
    return new BanjoactorFinishChallengeRoundMessage;
}

// 0x823DDC60, the deleting destructor shared with BanjoactorFinishChallengeRoundMessage
VehicleKillMessage::~VehicleKillMessage() {}

// 0x824BA470
int32_t VehicleKillMessage::vf1()
{
    return 27;
}

// 0x825F3F08
void VehicleKillMessage::vf20(BitStream* stream)
{
    BitStream_WriteBits(stream, static_cast<uint32_t>(killerPlayer), 3);
    BitStream_WriteBits(stream, static_cast<uint32_t>(victimPlayer), 3);
}

// 0x825F3F60
void VehicleKillMessage::vf21(BitStream* stream)
{
    killerPlayer = static_cast<int32_t>(BitStream_ReadBitsOrZero(stream, 3));
    victimPlayer = static_cast<int32_t>(BitStream_ReadBitsOrZero(stream, 3));
}

// 0x824BA438
std::string VehicleKillMessage::vf24(int32_t)
{
    return "Vehicle Kill Message";
}

// 0x825F4010. With the killer's net player here, posts the kill to the main world's level.
bool VehicleKillMessage::vf25(int32_t)
{
    const MultiplayerObject* const killer = NetPlayer_FindBySlot(killerPlayer);
    if (!killer)
        return true;
    WorldMessageAwardKill message;
    WorldMessage_Init(&message, kObjMsgBanjoChallengeMultiPlayerAwardKill);
    message.killer = killer->profile;
    const MultiplayerObject* const destroyed = NetPlayer_FindBySlot(victimPlayer);
    message.victim = destroyed ? destroyed->profile : nullptr;
    for (const WorldSlot& slot : g_worldSlots)
    {
        if (slot.sceneId == 1)
        {
            if (slot.world)
                WorldMessages_Post(slot.world, &message);
            break;
        }
    }
    return true;
}

// 0x824BA478
VehicleKillMessage* VehicleKillMessage_Create()
{
    return new VehicleKillMessage;
}

float g_freezeDuration = 0.0f; // 0x82E19ADC
float g_refreezeDelay = 0.0f;  // 0x82E19AE0

// 0x82414E88
FreezeMessage::~FreezeMessage()
{
    targetKey.unk06 = 0x21;
}

// 0x82414E80
int32_t FreezeMessage::vf1()
{
    return 26;
}

// 0x82414EF0
void FreezeMessage::vf20(BitStream* stream)
{
    NetObjID_WriteBits(&targetKey, party, stream);
    BitStream_WriteBits(stream, freezesBlock != 0, 1);
    if (freezesBlock)
        BitStream_WriteBits(stream, static_cast<uint32_t>(blockIndex), 8);
}

// 0x82414F68
void FreezeMessage::vf21(BitStream* stream)
{
    NetObjID_ReadBits(&targetKey, party, stream);
    freezesBlock = BitStream_ReadBitsOrZero(stream, 1) != 0;
    if (freezesBlock)
        blockIndex = static_cast<int32_t>(BitStream_ReadBitsOrZero(stream, 8));
}

// 0x82414E48
std::string FreezeMessage::vf24(int32_t)
{
    return "Freeze Message";
}

// 0x82415038
bool FreezeMessage::vf25(int32_t)
{
    MultiplayerObject* const object = Class821638AC_FindNetObj(party->netObjects, &targetKey);
    if (!object)
        return true;
    if (freezesBlock)
    {
        MultiplayerObject_VehicleFreeze& freeze = object->freeze.vehicleFreeze;
        freeze.isSet = 1;
        freeze.blockIndex = blockIndex;
        freeze.duration = g_freezeDuration;
        freeze.refreezeDelay = g_refreezeDelay;
    }
    else
    {
        object->isFrozen = 1;
        object->freeze.playerFreeze.refreezeDelay = g_refreezeDelay;
        object->freeze.playerFreeze.duration = g_freezeDuration;
    }
    return true;
}

// 0x824B8CE8
FreezeMessage* FreezeMessage_Create()
{
    return new FreezeMessage;
}

// 0x826C0D98. The message stays the caller's, and is marked as carried.
ForwardNetObjMsg_c::ForwardNetObjMsg_c(PartyMessage* message, MultiplayerObject* object, int32_t peer)
    : forwardedKey(object->key), message(message), fromPeer(peer), messageIsBorrowed(1)
{
    message->wasForwarded = 1;
    message->carrier = this;
}

// 0x826C0E50
// 0x826BE5E0, the deleting destructor
ForwardNetObjMsg_c::~ForwardNetObjMsg_c()
{
    if (message)
    {
        message->forwardDone = 1;
        message->carrier = nullptr;
        if (!messageIsBorrowed)
            delete message;
    }
    forwardedKey.unk06 = 0x21;
}

// The peer it came from can go while it still waits to go on.
bool PartyMessage::GiveToCarrier()
{
    if (!carrier)
        return false;
    carrier->messageIsBorrowed = 0;
    return true;
}

// 0x826C0D90
int32_t ForwardNetObjMsg_c::vf1()
{
    return 19;
}

// 0x826C0B10. The message's type, the object's key, the peer, then the message's own fields.
void ForwardNetObjMsg_c::vf20(BitStream* stream)
{
    message->vf1();
    ForwardNetObjMsg_util(message->vf1(), stream);
    NetObjID_WriteBits(&forwardedKey, party, stream);
    BitStream_WriteBits(stream, static_cast<uint32_t>(fromPeer), 16);
    message->vf20(stream);
}

// 0x826C0BB0. The Xbox doesn't check that the type makes a message.
void ForwardNetObjMsg_c::vf21(BitStream* stream)
{
    const int32_t type = Network_util_8269A3A0(stream);
    NetObjID_ReadBits(&forwardedKey, party, stream);
    fromPeer = static_cast<int32_t>(BitStream_ReadBitsOrZero(stream, 16));
    NetMessage* (*const make)() = g_messageCreators[type];
    message = static_cast<PartyMessage*>(make ? make() : nullptr);
    message->vf21(stream);
}

// 0x826C0C60
std::string ForwardNetObjMsg_c::vf24(int32_t)
{
    std::ostringstream text;
    text << "ForwardNetObjMsg_c - ";
    return text.str();
}

// 0x826C0CD8. Hands the message to the object when it's local, else forwards it on to the object's owner. The Xbox
// keeps the message here even then, and the new one is left with a freed one.
bool ForwardNetObjMsg_c::vf27()
{
    MultiplayerObject* const object = Class821638AC_FindNetObj(party->netObjects, &forwardedKey);
    if (!object || !message)
        return true;
    if (NetObj_IsLocal(object))
        return message->vf26(fromPeer, object);
    auto* const forward = new ForwardNetObjMsg_c(message, object, fromPeer);
    forward->messageIsBorrowed = messageIsBorrowed;
    message = nullptr;
    Common_util_823DF0A0(forward, -1);
    SlaveNetParty_util_8269B7F0(party, forward, object);
    return true;
}

// 0x826BF608
NetMessage* ForwardNetObjMsg_c_Create()
{
    return new ForwardNetObjMsg_c;
}

// 0x8267D910. A create message takes every field's value for the peer.
CreateNetObjMsg_c::CreateNetObjMsg_c(MultiplayerObject* object, uint32_t peer, bool create)
    : netObjId(object->key), peerKey(peer), madeHere(1), isCreate(create), netObjSyncNum(object->syncNumber)
{
    if (!create)
        return;
    NetMachine* const machine = Common_util_8268C3F0(object->party, peer);
    auto* const block = reinterpret_cast<NetFieldBlock*>(object->vf2());
    const uint32_t count = block->descs->fieldCount;
    for (uint32_t i = 0; i < count; ++i)
    {
        NetField* const field = i < block->descs->fieldCount ? block->fields[i] : nullptr;
        fieldValues.push_back(SharedVf0_util_82678D40(field, machine, true, true));
    }
}

// 0x8267D740
// 0x82686A78, the deleting destructor
CreateNetObjMsg_c::~CreateNetObjMsg_c()
{
    // The Xbox also builds the text "Create net obj msg destruct" here and drops it.
    if (madeHere)
    {
        MultiplayerObject* const object = Class821638AC_FindNetObj(party->netObjects, &netObjId);
        if (object)
        {
            NetMachine* const machine = Common_util_8268C3F0(object->party, peerKey);
            if (machine)
                object->createAcked[machine->peerSlot] = true;
        }
    }
    for (NetFieldState* value : fieldValues)
        delete value;
    netObjId.unk06 = 0x21;
}

// 0x828B0D88
int32_t CreateNetObjMsg_c::vf1()
{
    return 13;
}

// 0x8267D130
void CreateNetObjMsg_c::vf20(BitStream* stream)
{
    NetObjID_WriteBits(&netObjId, party, stream);
    BitStream_WriteBits(stream, isCreate != 0, 1);
    if (!isCreate)
        return;
    BitStream_WriteBits(stream, netObjSyncNum, 8);
    for (NetFieldState* value : fieldValues)
    {
        BitStream_WriteBits(stream, value != nullptr, 1);
        if (value)
            value->vf1(stream);
    }
}

// 0x8267D278
void CreateNetObjMsg_c::vf21(BitStream* stream)
{
    PartyNetObjects* const objects = party->netObjects;
    NetObjID_ReadBits(&netObjId, party, stream);
    isCreate = BitStream_ReadBitsOrZero(stream, 1) != 0;
    const uint32_t count = objects->classes.at(netObjId.classId).fieldDescs->fieldCount;
    if (!isCreate)
        return;
    netObjSyncNum = static_cast<uint8_t>(BitStream_ReadBitsOrZero(stream, 8));
    fieldValues.reserve(count);
    for (uint32_t i = 0; i < count; ++i)
    {
        NetFieldState* value = nullptr;
        if (BitStream_ReadBitsOrZero(stream, 1))
        {
            NetFieldDesc* desc = nullptr;
            party->objectCodec->vf12(party, netObjId.classId, i, &desc);
            value = new NetFieldState(party, peer, stream, desc);
        }
        fieldValues.push_back(value);
    }
}

// 0x8267D428
std::string CreateNetObjMsg_c::vf24(int32_t html)
{
    std::ostringstream text;
    text << "CreateNetObjMsg_c - about {" << (isCreate ? "Create" : "Delete") << "s}, for NetObj {"
         << NetObjID_ToStringWithMachineName(&netObjId, (html & 0xFF) != 0, party) << "}, ";
    if (!isCreate)
        return text.str();
    text << "sync num {" << static_cast<char>(netObjSyncNum) << "}";
    for (size_t i = 0; i < fieldValues.size(); ++i)
    {
        const NetFieldState* const value = fieldValues[i];
        if (!value)
            continue;
        NetFieldDesc* const desc = value->desc;
        text << "\nDef id " << std::setw(3) << static_cast<unsigned long>(i) << " : \"" << desc->name << "\", "
             << desc->vf3(html, &value->fieldValue);
    }
    return text.str();
}

// 0x8267DA90. A create for an unknown object makes it through its class while the sender's machine is below state
// 2; a delete frees a known one, or remembers the key until its create comes.
bool CreateNetObjMsg_c::vf27()
{
    MultiplayerSession* const party = this->party;
    if (party->state != 5)
    {
        if (party->state < 1 || party->state > 4)
            return true;
        if (netObjId.classId)
            return false;
    }
    MultiplayerObject* const object = Class821638AC_FindNetObj(party->netObjects, &netObjId);
    if (!object)
    {
        if (!isCreate)
        {
            CreateNetObjMsg_c_vf27_helper(party, netObjId);
            return true;
        }
        if (CreateNetObjMsg_shared(party, netObjId))
            return true;
        PartyNetObjects* const objects = party->netObjects;
        NetMachine* const machine = Common_util_8268C338(party, peer)->vf3();
        if (static_cast<uint32_t>(machine->linkState) < 2)
        {
            RemoteObjectParams params{netObjId, machine, &fieldValues};
            objects->classes.at(netObjId.classId).makeRemote(&params);
        }
        return true;
    }
    if (isCreate)
        return true;
    if (!object->key.classId)
    {
        party->mustLeave = 1;
        party->pendingLeaveReason = 14;
        return true;
    }
    if (object->objectClass->destroy)
        object->objectClass->destroy(object);
    else
        object->vf0(1);
    return true;
}

// 0x826BF208
// 0x826BFB38, the default constructor it calls
NetMessage* Class821638B0_Create()
{
    return new CreateNetObjMsg_c;
}

// 0x826C1668
PartyQosMessage::~PartyQosMessage() = default;

// 0x826C11E8
int32_t PartyQosMessage::vf1()
{
    return 22;
}

// 0x826C0EE0. A request carries the match, a result its quality in fifteenths.
void PartyQosMessage::vf20(BitStream* stream)
{
    BitStream_WriteBits(stream, static_cast<uint32_t>(kind), 1);
    if (kind == 0)
    {
        BitStream_WriteBits(stream, matchId, 32);
        BitStream_WriteBytes(stream, hostAddress.bytes, sizeof(hostAddress.bytes));
        BitStream_WriteBytes(stream, sessionId.bytes, sizeof(sessionId.bytes));
        BitStream_WriteBytes(stream, sessionKey.bytes, sizeof(sessionKey.bytes));
    }
    else if (kind == 1)
    {
        BitStream_WriteBits(stream, matchId, 32);
        BitStream_WriteBits(stream, static_cast<uint32_t>(static_cast<int32_t>(quality * 15.0f + 0.5f)), 4);
    }
}

// 0x826C0FC0
void PartyQosMessage::vf21(BitStream* stream)
{
    kind = static_cast<int32_t>(BitStream_ReadBitsOrZero(stream, 1));
    if (kind == 0)
    {
        matchId = BitStream_ReadBitsOrZero(stream, 32);
        BitStream_ReadBytes(stream, hostAddress.bytes, sizeof(hostAddress.bytes));
        BitStream_ReadBytes(stream, sessionId.bytes, sizeof(sessionId.bytes));
        BitStream_ReadBytes(stream, sessionKey.bytes, sizeof(sessionKey.bytes));
    }
    else if (kind == 1)
    {
        matchId = BitStream_ReadBitsOrZero(stream, 32);
        quality = static_cast<float>(BitStream_ReadBitsOrZero(stream, 4)) * (1.0f / 15.0f);
    }
}

// 0x8269BD48
std::string PartyQosMessage::vf24(int32_t)
{
    return "Party QoS message";
}

// 0x826C1148
bool PartyQosMessage::vf27()
{
    NetMachine* const machine = Common_util_8268C338(party, peer);
    if (!machine || machine->linkState != 1)
        return true;
    PartyMatchProbes* const block = party->vf12();
    if (!block)
        return true;
    return FnTable82165218_27_helper(block, machine->key, kind, matchId, quality, &hostAddress, &sessionId, &sessionKey);
}

// 0x826BF850
NetMessage* PartyQosMessage_Create()
{
    return new PartyQosMessage;
}

namespace
{
constexpr int32_t kArbitrationRegister = 0; // Arbitration_Msg_c's types
constexpr int32_t kArbitrationAnswer = 1;
constexpr int32_t kArbitrationDone = 2;

bool IsLocalHost(const MultiplayerSession* party)
{
    return party->localMachine && party->localMachine->isHost;
}
} // namespace

// 0x826C1668, shared
Arbitration_Msg_c::~Arbitration_Msg_c() = default;

// 0x826C3080
int32_t Arbitration_Msg_c::vf1()
{
    return 24;
}

// 0x826C3088. The nonce goes only when all 64 bits fit.
void Arbitration_Msg_c::vf20(BitStream* stream)
{
    BitStream_WriteBits(stream, static_cast<uint32_t>(kind), 2);
    if (kind == kArbitrationRegister)
    {
        if (((stream->bitOffset + 71) >> 3) + stream->byteOffset > stream->size)
            return;
        BitStream_WriteBits(stream, static_cast<uint32_t>(nonce >> 32), 32);
        BitStream_WriteBits(stream, static_cast<uint32_t>(nonce), 32);
    }
    else if (kind == kArbitrationAnswer)
    {
        BitStream_WriteBits(stream, didRegister != 0, 1);
    }
}

// 0x826C3138
void Arbitration_Msg_c::vf21(BitStream* stream)
{
    kind = static_cast<int32_t>(BitStream_ReadBitsOrZero(stream, 2));
    if (kind == kArbitrationRegister)
        nonce = BitStream_ReadBitsChecked(stream, 64);
    else if (kind == kArbitrationAnswer)
        didRegister = BitStream_ReadBool(stream);
}

// 0x826B66D8
std::string Arbitration_Msg_c::vf24(int32_t)
{
    return "Arbitration::Msg_c";
}

// 0x826C31D8. A machine registers with the host's nonce; the host notes each answer; the host's word ends it.
bool Arbitration_Msg_c::vf27()
{
    SessionArbitration* const arbitration = this->party->arbitration;
    if (kind == kArbitrationRegister)
    {
        if (!arbitration || arbitration->state)
            return true;
        MultiplayerSession* const party = arbitration->party;
        if (party->state != 5 || IsLocalHost(party))
            return true;
        LiveSession* const session = party->session;
        session->registrationNonce = nonce;
        session->wantsRegistration = 1;
        session->vf1();
        Arbitration_util(arbitration, 1);
    }
    else if (kind == kArbitrationAnswer)
    {
        if (!arbitration)
            return true;
        NetMachine* const machine = Common_util_8268C338(this->party, peer);
        if (machine && machine->vf5())
            Arbitration_Msg_c_vf27_helper(arbitration, machine->vf3(), didRegister != 0);
    }
    else if (kind == kArbitrationDone && arbitration)
    {
        const int32_t state = arbitration->state;
        if (state == 2 && arbitration->party->state == 5 && !IsLocalHost(arbitration->party))
            Arbitration_util(arbitration, 9);
        else if (state != 9)
            Arbitration_util(arbitration, 10);
    }
    return true;
}

// 0x826BF9D0
NetMessage* Class821666D8_Create()
{
    return new Arbitration_Msg_c;
}

// 0x826C1668, shared with PartyQosMessage's
TalkerMuteMessage::~TalkerMuteMessage() = default;

// 0x826C27C8
int32_t TalkerMuteMessage::vf1()
{
    return 21;
}

// 0x826C27D0
void TalkerMuteMessage::vf20(BitStream* stream)
{
    BitStream_WriteBits(stream, mutes != 0, 1);
    BitStream_WriteZeroFlaggedBytes(stream, &muterXuid, sizeof(muterXuid));
}

// 0x826C2830
void TalkerMuteMessage::vf21(BitStream* stream)
{
    mutes = BitStream_ReadBitsOrZero(stream, 1) != 0;
    uint64_t xuid = 0;
    BitStream_ReadZeroFlaggedBytes(stream, &xuid, sizeof(xuid));
    muterXuid = xuid;
}

// 0x826C28C0
std::string TalkerMuteMessage::vf24(int32_t html)
{
    std::ostringstream text;
    text << "Sending to " << NetObjID_ToStringWithMachineName(&objectKey, (html & 0xFF) != 0, party) << " that " << muterXuid
         << " is " << (mutes ? "MUTING" : "UNMUTING") << " them";
    return text.str();
}

// 0x826C2A00. The local talker of the object's player notes the XUID muted or unmuted it.
bool TalkerMuteMessage::vf27()
{
    MultiplayerObject* const object = Class821638AC_FindNetObj(party->netObjects, &objectKey);
    if (!object || !NetObj_IsLocal(object))
        return true;
    VoiceTalker* const talker = FnTable82166A18_util(Common_util_8226C170(), object);
    if (!talker)
        return true;
    if (VoiceTalker* const local = talker->vf1())
        FnTable82166A18_util_826B8358(local, mutes != 0, &muterXuid);
    return true;
}

// 0x826BF7A0
NetMessage* TalkerMuteMessage_Create()
{
    return new TalkerMuteMessage;
}

namespace
{
const char* const kLeaveTypes[4] = {"MSGTYPE_OWNER_LEAVING", "MSGTYPE_REQUEST_LEAVING", "MSGTYPE_REPLY_ACK",
                                    "MSGTYPE_OWNER_TELL_OF_LEAVE"}; // off_82D892E0
} // namespace

// 0x826AE1C8, the deleting destructor
LeaveGameMsg_c::~LeaveGameMsg_c()
{
    if (party)
        --party->heldLeaveCount;
}

// 0x82616550, shared with the other types that are 10
int32_t LeaveGameMsg_c::vf1()
{
    return 10;
}

// 0x826AE348
void LeaveGameMsg_c::vf20(BitStream* stream)
{
    BitStream_WriteBits(stream, static_cast<uint32_t>(leaveType), 2);
    BitStream_WriteBits(stream, static_cast<uint32_t>(leaveContext), 6);
    BitStream_WriteBits(stream, static_cast<uint32_t>(machineKey), 16);
}

// 0x826AE258
void LeaveGameMsg_c::vf21(BitStream* stream)
{
    leaveType = static_cast<int32_t>(BitStream_ReadBitsOrZero(stream, 2));
    leaveContext = static_cast<int32_t>(BitStream_ReadBitsOrZero(stream, 6));
    machineKey = static_cast<int32_t>(BitStream_ReadBitsOrZero(stream, 16));
}

// 0x826AE3B0
std::string LeaveGameMsg_c::vf24(int32_t)
{
    std::ostringstream text;
    text << "LeaveGameMsg_c - type {" << kLeaveTypes[leaveType] << "}, leave context {" << static_cast<long>(leaveContext)
         << "} about UID {" << static_cast<long>(machineKey) << "}";
    return text.str();
}

// 0x826AE470
bool LeaveGameMsg_c::vf27()
{
    LeaveGameMsg_c_vf27_helper(party, peer, static_cast<uint32_t>(leaveType), machineKey, leaveContext);
    return true;
}

// 0x826AE4A8
void LeaveGameMsg_c::vf31(MultiplayerSession* party)
{
    this->party = party;
    ++party->heldLeaveCount;
}
