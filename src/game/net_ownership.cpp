#include <algorithm>
#include <cstdint>
#include <sstream>
#include <string>
#include <vector>

#include "core/bit_stream.h"
#include "core/memory.h"
#include "core/system_clock.h"
#include "game/entity_math.h"
#include "game/multiplayer.h"
#include "game/net_message.h"

namespace
{
// A net object's ownership.
constexpr int32_t kOwnedElsewhere = 0;
constexpr int32_t kTaken = 1;
constexpr int32_t kAsked = 2;
constexpr int32_t kRefused = 3;
constexpr int32_t kHandedLocal = 4;

// A transfer's refusal reasons that aren't from the object's GetOwnershipPermission.
constexpr int32_t kUnknownObject = 2;
constexpr int32_t kNotOwner = 3;
constexpr int32_t kNotCreatedThere = 4;
constexpr int32_t kRefusedReasonBits = 5; // g_currentNetworkSettings's vf2, 0x826BC6E0

constexpr int32_t kLinkGetsObjects = 1; // a link's linkState while it gets the party's objects
constexpr int32_t kLinkLeft = 2;
constexpr float kWaitForCreate = 2.0f; // seconds a new owner message waits for its object

NetFieldBlock* Block(MultiplayerObject* object)
{
    return object->fields; // what its GetFields gives, but also while it's being made
}

std::string ObjectText(MultiplayerSession* party, const NetObjKey* key, int32_t html)
{
    MultiplayerObject* const object = PartyNetObjects_Find(party->netObjects, key);
    return object ? object->FormatDebugString((html & 0xFF) != 0) : "(null)";
}

// The text the ownership messages give for their values; a value past the class's fields reads its name from null,
// as on the Xbox.
void AppendValues(std::ostringstream& text, const std::vector<NetFieldState*>& values, const NetFieldBlockDesc* descs)
{
    for (size_t i = 0; i < values.size(); ++i)
    {
        text << "\t";
        const NetFieldState* const value = values[i];
        const NetFieldDesc* const desc = descs && i < descs->fieldCount ? descs->fields[i] : nullptr;
        if (value)
        {
            text << "(value set with type " << static_cast<long>(value->fieldValue.kind);
            if (descs)
                text << " for " << desc->name;
            text << ")";
        }
        else if (descs)
        {
            text << "(no value for " << desc->name << ")";
        }
        else
        {
            text << "(no value)";
        }
        text << "\n";
    }
}

const NetFieldBlockDesc* ObjectDescs(MultiplayerSession* party, const NetObjKey* key)
{
    MultiplayerObject* const object = PartyNetObjects_Find(party->netObjects, key);
    return object ? Block(object)->descs : nullptr;
}
} // namespace

// 0x8267F188
void NetObj_RequestOwnership(MultiplayerObject* object)
{
    if (NetObj_IsLocal(object))
    {
        object->ownership = kTaken;
        object->createTime = SystemClock_GetInstance()->GetMilliseconds();
        return;
    }
    if (!object->CanRequestOwnership())
    {
        object->ownership = kRefused;
        return;
    }
    if (object->ownership == kAsked || object->ownership == kHandedLocal)
        return;
    auto* const request = new NetObjOwnershipRequest_c(object);
    NetMessage_SetResendInterval(request, -1);
    MultiplayerSession_SendMessage(object->party, request, object->fields->ownerPeer);
    object->ownership = kAsked;
    object->askTime = SystemClock_GetInstance()->GetSeconds();
    PartyNetObjects_AddSettling(object->party->netObjects, object);
}

// 0x8267F340
void NetObj_HandOver(MultiplayerObject* object, NetMachine* link, bool force)
{
    const NetObjOwnershipPermission allowed = object->GetOwnershipPermission();
    if (!force && !allowed.isAllowed)
        return;
    NetMachine* const oldOwner = object->fields->owner;
    ++object->syncNumber;
    object->ownership = link->IsLocalMachine() ? kHandedLocal : kOwnedElsewhere;
    NetObj_AnnounceNewOwner(object, link, force);
    auto* const transfer = new NetObjOwnershipTransfer_c(object, link, true, 0);
    NetMessage_SetResendInterval(transfer, -1);
    MultiplayerSession_SendMessage(object->party, transfer, NetMachine_GetPeer(link));
    NetObj_SetOwner(object, link);
    NetObj_ClearDefaultOnlyChecks(object);
    object->OnOwnerChanged(oldOwner);
}

// 0x8267F4F0
void NetObj_HandleOwnershipRequest(MultiplayerObject* object, int32_t peer, uint8_t sync)
{
    NetMachine* const machine = MultiplayerSession_FindMachineByPeer(object->party, peer);
    NetMachine* const link = machine->GetLink();
    if (object->fields->owner == machine && !NetObj_IsSyncNumberNewer(object, sync, false))
        return;

    bool grant = false;
    int32_t reason = kNotOwner;
    if (NetObj_IsLocal(object))
    {
        if (object->createAcked[machine->peerSlot])
        {
            const NetObjOwnershipPermission allowed = object->GetOwnershipPermission();
            grant = allowed.isAllowed != 0;
            reason = grant ? 0 : allowed.refusal;
        }
        else
        {
            reason = kNotCreatedThere;
        }
    }
    if (grant)
    {
        NetObj_HandOver(object, link, false);
        return;
    }
    auto* const transfer = new NetObjOwnershipTransfer_c(object, nullptr, false, reason);
    NetMessage_SetResendInterval(transfer, -1);
    MultiplayerSession_SendMessage(object->party, transfer, NetMachine_GetPeer(machine));
}

// 0x8267F678
void NetObj_HandleOwnershipTransfer(MultiplayerObject* object, bool granted, uint32_t sync, int32_t peer,
                                    std::vector<NetFieldState*>* values)
{
    MultiplayerSession* const party = object->party;
    NetMachine* const machine = MultiplayerSession_FindMachineByPeer(party, peer);
    const bool local = machine->IsLocalMachine();
    if (!granted)
    {
        if (NetObj_IsSyncNumberNewer(object, static_cast<uint8_t>(sync), true))
            object->ownership = kRefused;
        return;
    }
    if (!NetObj_IsSyncNumberNewer(object, static_cast<uint8_t>(sync), false) && !local)
        return;
    if (NetObj_IsLocal(object) && !local)
        return;

    object->syncNumber = static_cast<uint8_t>(sync);
    object->ownership = kTaken;
    object->handedTime = SystemClock_GetInstance()->GetSeconds();
    if (!local)
    {
        NetMachine* const oldOwner = object->fields->owner;
        NetObj_SetOwner(object, party->localMachine);
        NetObj_ApplyFieldStates(object, values);
        object->OnOwnerChanged(oldOwner);
        const uint32_t count = Block(object)->descs->fieldCount;
        for (uint32_t i = 0; i < count; ++i)
        {
            NetFieldState* const value = values->at(i);
            NetFieldBlock* const block = Block(object);
            NetField* const field = i < block->descs->fieldCount ? block->fields[i] : nullptr;
            if (!field->desc->bypassesDirtyList)
                NetField_RecordPeerValue(field, machine, value);
        }
        // The Xbox also builds the text "handle ownership transfer" here and drops it.
        if (NetMachine* const known = MultiplayerSession_FindMachineByKey(party, static_cast<uint32_t>(machine->key)))
            object->createAcked[known->peerSlot] = true;
    }
    PartyNetObjects_AddSettling(party->netObjects, object);
}

// 0x8267F8C0
void NetObj_HandleVarStateSync(MultiplayerObject* object, bool known, int32_t peer,
                               std::vector<NetFieldState*>* values)
{
    MultiplayerSession* const party = object->party;
    NetMachine* const machine = MultiplayerSession_FindMachineByPeer(party, peer);
    if (!object->fields->owner->IsLocalMachine() || object->createAcked[machine->peerSlot])
        return;

    if (known)
    {
        for (uint32_t i = 0; i < values->size(); ++i)
        {
            NetFieldState* const value = values->at(i);
            if (!value)
                continue;
            NetFieldBlock* const block = Block(object);
            NetField* const field = i < block->descs->fieldCount ? block->fields[i] : nullptr;
            NetField_RecordPeerValue(field, machine, value);
        }
        // The Xbox also builds the text "handle var state sync" here and drops it.
        if (NetMachine* const there = MultiplayerSession_FindMachineByKey(party, static_cast<uint32_t>(machine->key)))
            object->createAcked[there->peerSlot] = true;
        return;
    }

    NetMachine* const link = machine->GetLink();
    if (link->linkState != kLinkGetsObjects)
        return;
    const uint32_t count = object->fields->descs->fieldCount;
    for (uint32_t i = 0; i < count; ++i)
    {
        NetFieldBlock* const block = object->fields;
        if (i >= block->descs->fieldCount)
            continue;
        if (NetField* const field = block->fields[i])
            NetField_ResetPeer(field, link);
    }
    NetObj_SendCreate(object, link);
}

// 0x8267FB00. The owner's link is asked for its state unchecked; a local owner has none.
void NetObj_HandleNewOwner(MultiplayerObject* object, uint32_t sync, uint32_t owner,
                                  std::vector<NetFieldState*>* values)
{
    NetMachine* const machine = MultiplayerSession_FindMachineByKey(object->party, owner);
    const uint8_t ahead = static_cast<uint8_t>(sync - object->syncNumber);
    if (ahead >= 0x80 || !machine || machine->GetLink()->linkState == kLinkLeft)
        return;
    object->syncNumber = static_cast<uint8_t>(sync);
    object->ownership = kOwnedElsewhere;
    NetMachine* const oldOwner = object->fields->owner;
    NetObj_SetOwner(object, machine);
    NetObj_ApplyFieldStates(object, values);
    object->OnOwnerChanged(oldOwner);
    auto* const reply = new NetObjOwnerVarStateSync_c(object, machine);
    NetMessage_SetResendInterval(reply, -1);
    MultiplayerSession_SendMessage(object->party, reply, NetMachine_GetPeer(machine));
}

// 0x8267FC30
bool NetObj_IsSyncNumberNewer(MultiplayerObject* object, uint8_t sync, bool force)
{
    const uint8_t ahead = static_cast<uint8_t>(sync - object->syncNumber);
    if (!ahead && !force)
        return false;
    return ahead < 0x80;
}

// 0x8267FC88. Two seconds after it was handed here, each active link whose create message isn't freed yet gets a
// NetObjNewOwner_c; a request unanswered for two seconds is refused.
bool NetObj_SettleOwnership(MultiplayerObject* object)
{
    constexpr float kSettleSeconds = 2.0f;
    const float now = SystemClock_GetInstance()->GetSeconds();
    switch (object->ownership)
    {
    case kHandedLocal:
        return false;
    case kAsked:
        if (now - object->askTime > kSettleSeconds)
        {
            object->ownership = kRefused;
            return true;
        }
        return false;
    case kRefused:
        return true;
    default:
        break;
    }
    if (now - object->handedTime <= kSettleSeconds)
        return false;
    MultiplayerSession* const party = object->party;
    for (const auto& [key, link] : party->links)
    {
        if (link->linkState != kLinkGetsObjects || object->createAcked[link->peerSlot])
            continue;
        auto* const message = new NetObjNewOwner_c(object, link, object->fields->owner, false);
        NetMessage_SetResendInterval(message, -1);
        MultiplayerSession_SendMessage(party, message, NetMachine_GetPeer(link));
    }
    object->handedTime = 0.0f;
    return true;
}

// 0x8267FE70
void NetObj_AnnounceNewOwner(MultiplayerObject* object, NetMachine* owner, bool force)
{
    MultiplayerSession* const party = object->party;
    for (const auto& [key, link] : party->links)
    {
        if (link == owner || link->linkState == kLinkLeft)
            continue;
        auto* const message = new NetObjNewOwner_c(object, link, owner, force);
        MultiplayerSession_SendMessage(party, message, NetMachine_GetPeer(link));
    }
}

// 0x8267FF88
void NetObj_CollectFieldStates(MultiplayerObject* object, NetMachine* machine,
                                  std::vector<NetFieldState*>* values)
{
    NetFieldBlock* const block = Block(object);
    const uint32_t count = block->descs->fieldCount;
    for (uint32_t i = 0; i < count; ++i)
    {
        NetField* const field = i < block->descs->fieldCount ? block->fields[i] : nullptr;
        if (field->desc->bypassesDirtyList)
            continue;
        values->push_back(NetField_SendOrTakeState(field, machine, true, false));
        NetFieldOwner* const owner = field->owner;
        if ((owner && owner->AsPeers()) || (owner && owner->AsOwnerValues()))
            NetField_DropQueuedMessageTo(field, machine);
        else if (owner && owner->AsDirect())
            NetField_DropQueuedMessageToOwner(field);
    }
}

// 0x826800C8
void NetFieldStates_Write(BitStream* stream, const std::vector<NetFieldState*>* values)
{
    const size_t count = values->size();
    for (size_t i = 0; i < count; ++i)
    {
        NetFieldState* const value = values->at(i);
        BitStream_WriteBits(stream, value != nullptr, 1);
        if (value)
            value->Write(stream);
    }
}

// 0x82680150
void NetFieldStates_Read(MultiplayerSession* party, NetObjKey key, int32_t peer, BitStream* stream,
                          std::vector<NetFieldState*>* values)
{
    const NetFieldBlockDesc* const descs = party->netObjects->classes.at(key.classId).fieldDescs;
    const uint32_t count = descs->fieldCount;
    values->reserve(count);
    for (uint32_t i = 0; i < count; ++i)
    {
        NetFieldState* value = nullptr;
        const NetFieldDesc* const desc = i < descs->fieldCount ? descs->fields[i] : nullptr;
        if (!desc->bypassesDirtyList)
        {
            NetFieldDesc* coded = nullptr;
            party->objectCodec->FindClassFieldDesc(party, key.classId, i, &coded);
            if (BitStream_ReadBool(stream))
                value = new NetFieldState(party, peer, stream, coded);
        }
        values->push_back(value);
    }
}

// 0x8267B860
void NetObj_ApplyFieldStates(MultiplayerObject* object, std::vector<NetFieldState*>* values)
{
    for (uint32_t i = 0; i < Block(object)->descs->fieldCount; ++i)
    {
        NetFieldState* const value = values->at(i);
        if (!value)
            continue;
        NetFieldBlock* const block = Block(object);
        NetField* const field = i < block->descs->fieldCount ? block->fields[i] : nullptr;
        NetMachine* const machine = MultiplayerSession_FindMachineByPeer(field->party, value->peer);
        NetField_ReceiveValue(field, machine, true, 1, &value->fieldValue);
    }
}

// 0x8267F058
void NetObj_SetOwner(MultiplayerObject* object, NetMachine* owner)
{
    NetMachine* const oldOwner = object->fields->owner;
    const bool wasRemote = !NetObj_IsLocal(object);
    const bool remote = owner->IsRemoteMachine();
    PartyNetObjects* const objects = object->party->netObjects;
    object->createAcked.assign(object->createAcked.size(), false);
    if (remote)
        PartyNetObjects_RemoveSettling(objects, object);
    PartyNetObjects_CancelDestroy(objects, object);
    NetFieldBlock_SetOwner(object->fields, owner);
    NetFieldBlock_MakeOwnerSides(object->fields, false);
    if (wasRemote && !remote)
    {
        PartyNetObjects_AddLocal(objects, object);
        PartyNetObjects_AddStateSender(objects, object);
    }
    else if (!wasRemote && remote)
    {
        PartyNetObjects_RemoveLocal(objects, object);
        PartyNetObjects_RemoveStateSender(objects, object);
    }
    NetPriorityTable_MoveObjectToNewOwner(NetPriorityTable_GetInstance(), object, oldOwner);
    object->createTime = SystemClock_GetInstance()->GetMilliseconds();
}

// 0x8267F490
void NetObj_ClearDefaultOnlyChecks(MultiplayerObject* object)
{
    const uint32_t count = object->fields->descs->fieldCount;
    for (uint32_t i = 0; i < count; ++i)
    {
        NetFieldBlock* const block = object->fields;
        NetField* const field = i < block->descs->fieldCount ? block->fields[i] : nullptr;
        field->checksDefaultOnly = 0;
    }
}

// 0x82680D20
void PartyNetObjects_AddSettling(PartyNetObjects* objects, MultiplayerObject* object)
{
    if (std::find(objects->settlingObjects.begin(), objects->settlingObjects.end(), object) == objects->settlingObjects.end())
        objects->settlingObjects.push_back(object);
}

NetObjOwnershipRequest_c::NetObjOwnershipRequest_c(MultiplayerObject* object)
    : netObjSyncNum(object->syncNumber), netObjId(object->key)
{
}

// 0x826AF538
NetObjOwnershipRequest_c::~NetObjOwnershipRequest_c() = default;

// 0x82A57B08
int32_t NetObjOwnershipRequest_c::GetType()
{
    return 15;
}

// 0x826AF5A0
void NetObjOwnershipRequest_c::WriteFields(BitStream* stream)
{
    BitStream_WriteBits(stream, netObjSyncNum, 8);
    NetObjID_WriteBits(&netObjId, party, stream);
}

// 0x826AF5F8
void NetObjOwnershipRequest_c::ReadFields(BitStream* stream)
{
    netObjSyncNum = BitStream_ReadBitsOrZero(stream, 8);
    NetObjID_ReadBits(&netObjId, party, stream);
}

// 0x826AF678
std::string NetObjOwnershipRequest_c::FormatMessageText(int32_t html)
{
    std::ostringstream text;
    const std::string object = ObjectText(party, &netObjId, html);
    text << "NetObjOwnershipRequest_c - " << "m_netObjID = "
         << NetObjID_ToStringWithMachineName(&netObjId, (html & 0xFF) != 0, party) << " which is object " << object
         << " and m_netObjSyncNum = " << static_cast<unsigned long>(netObjSyncNum);
    return text.str();
}

// 0x826AF830. An unknown object gets the sender a refusal.
bool NetObjOwnershipRequest_c::HandleForParty()
{
    if (MultiplayerObject* const object = PartyNetObjects_Find(party->netObjects, &netObjId))
    {
        NetObj_HandleOwnershipRequest(object, peer, static_cast<uint8_t>(netObjSyncNum));
        return true;
    }
    auto* const transfer = new NetObjOwnershipTransfer_c(netObjId, netObjSyncNum);
    NetMessage_SetResendInterval(transfer, -1);
    MultiplayerSession_SendMessage(party, transfer, peer);
    return true;
}

// 0x826B01B0
NetObjOwnershipTransfer_c::NetObjOwnershipTransfer_c(NetObjKey key, uint32_t sync)
    : netObjId(key), netObjSyncNum(sync), ownershipRefusedReason(kUnknownObject)
{
}

// 0x826B0078
NetObjOwnershipTransfer_c::NetObjOwnershipTransfer_c(MultiplayerObject* object, NetMachine* machine,
                                                     bool granted, int32_t reason)
    : netObjId(object->key), netObjSyncNum(object->syncNumber), ownershipGranted(granted), ownershipRefusedReason(reason)
{
    if (!granted)
        return;
    selfTransfer = machine->IsLocalMachine();
    if (!selfTransfer)
        NetObj_CollectFieldStates(object, machine, &updateVarsMsgs);
}

// 0x826B02A0
// 0x826AF908, the deleting destructor
NetObjOwnershipTransfer_c::~NetObjOwnershipTransfer_c()
{
    for (NetFieldState* value : updateVarsMsgs)
        delete value;
}

// 0x828B0D90
int32_t NetObjOwnershipTransfer_c::GetType()
{
    return 16;
}

// 0x826AF960
void NetObjOwnershipTransfer_c::WriteFields(BitStream* stream)
{
    BitStream_WriteBits(stream, ownershipGranted != 0, 1);
    NetObjID_WriteBits(&netObjId, party, stream);
    BitStream_WriteBits(stream, netObjSyncNum, 8);
    if (!ownershipGranted)
    {
        BitStream_WriteBits(stream, static_cast<uint32_t>(ownershipRefusedReason), kRefusedReasonBits);
        return;
    }
    BitStream_WriteBits(stream, selfTransfer != 0, 1);
    if (!selfTransfer)
        NetFieldStates_Write(stream, &updateVarsMsgs);
}

// 0x826AFA38
void NetObjOwnershipTransfer_c::ReadFields(BitStream* stream)
{
    ownershipGranted = BitStream_ReadBitsOrZero(stream, 1) != 0;
    NetObjID_ReadBits(&netObjId, party, stream);
    netObjSyncNum = BitStream_ReadBitsOrZero(stream, 8);
    if (!ownershipGranted)
    {
        ownershipRefusedReason = static_cast<int32_t>(BitStream_ReadBitsOrZero(stream, kRefusedReasonBits));
        return;
    }
    selfTransfer = BitStream_ReadBitsOrZero(stream, 1) == 1;
    if (!selfTransfer)
        NetFieldStates_Read(party, netObjId, peer, stream, &updateVarsMsgs);
}

// 0x826AFBE8
std::string NetObjOwnershipTransfer_c::FormatMessageText(int32_t html)
{
    std::ostringstream text;
    const NetFieldBlockDesc* const descs = ObjectDescs(party, &netObjId);
    const std::string object = ObjectText(party, &netObjId, html);
    text << "NetObjOwnershipTransfer_c - " << " m_netObjID = "
         << NetObjID_ToStringWithMachineName(&netObjId, (html & 0xFF) != 0, party) << " which is object " << object
         << " and m_netObjSyncNum = " << static_cast<unsigned long>(netObjSyncNum)
         << " and m_ownershipGranted = " << static_cast<unsigned long>(ownershipGranted)
         << " and m_selfTransfer = " << static_cast<unsigned long long>(selfTransfer)
         << " and m_ownershipRefusedReason = " << static_cast<unsigned long>(ownershipRefusedReason)
         << " and m_updateVarsMsgs.size() = " << static_cast<unsigned long>(updateVarsMsgs.size()) << ". Messages = {\n";
    AppendValues(text, updateVarsMsgs, descs);
    text << "}";
    return text.str();
}

// 0x826B0020
bool NetObjOwnershipTransfer_c::HandleForParty()
{
    if (MultiplayerObject* const object = PartyNetObjects_Find(party->netObjects, &netObjId))
        NetObj_HandleOwnershipTransfer(object, ownershipGranted != 0, netObjSyncNum, peer, &updateVarsMsgs);
    return true;
}

// 0x826B0CA0
NetObjNewOwner_c::NetObjNewOwner_c(MultiplayerObject* object, NetMachine* machine, NetMachine* owner,
                                   bool force)
    : netObjId(object->key), netObjSyncNum(object->syncNumber), machineUniqueId(owner->key), isValid(1), forceTransfer(force)
{
    NetObj_CollectFieldStates(object, machine, &updateVarsMsgs);
}

// 0x826B0DA8
// 0x826B0C48, the deleting destructor
NetObjNewOwner_c::~NetObjNewOwner_c()
{
    for (NetFieldState* value : updateVarsMsgs)
        delete value;
}

// 0x826B0B70
int32_t NetObjNewOwner_c::GetType()
{
    return 17;
}

// 0x826B0380
void NetObjNewOwner_c::WriteFields(BitStream* stream)
{
    NetObjID_WriteBits(&netObjId, party, stream);
    BitStream_WriteBits(stream, forceTransfer != 0, 1);
    BitStream_WriteBits(stream, netObjSyncNum, 8);
    BitStream_WriteBits(stream, static_cast<uint32_t>(machineUniqueId), 16);
    NetFieldStates_Write(stream, &updateVarsMsgs);
}

// 0x826B0408
void NetObjNewOwner_c::ReadFields(BitStream* stream)
{
    NetObjID_ReadBits(&netObjId, party, stream);
    forceTransfer = BitStream_ReadBool(stream);
    netObjSyncNum = BitStream_ReadBitsOrZero(stream, 8);
    machineUniqueId = static_cast<int32_t>(BitStream_ReadBitsOrZero(stream, 16));
    NetMachine* const owner = MultiplayerSession_FindMachineByKey(party, static_cast<uint32_t>(machineUniqueId));
    isValid = owner != nullptr;
    const int32_t peer = owner ? NetMachine_GetPeer(owner) : -1;
    NetFieldStates_Read(party, netObjId, peer, stream, &updateVarsMsgs);
}

// 0x826B0550
std::string NetObjNewOwner_c::FormatMessageText(int32_t html)
{
    const NetFieldBlockDesc* const descs = ObjectDescs(party, &netObjId);
    std::ostringstream text;
    const std::string object = ObjectText(party, &netObjId, html);
    text << "NetObjNewOwner_c - " << " m_netObjID = "
         << NetObjID_ToStringWithMachineName(&netObjId, (html & 0xFF) != 0, party) << " which is object " << object
         << " m_netObjSyncNum = " << static_cast<unsigned long>(netObjSyncNum)
         << " m_machineUniqueId = " << static_cast<long>(machineUniqueId)
         << " m_waitForCreateTime " << static_cast<double>(waitForCreateTime)
         << " m_isValid = " << (isValid ? "true" : "false")
         << " m_forceTransfer = " << (forceTransfer ? "true" : "false")
         << " and m_updateVarsMsgs.size() = " << static_cast<unsigned long>(updateVarsMsgs.size()) << ". Messages = {\n";
    AppendValues(text, updateVarsMsgs, descs);
    text << "}";
    return text.str();
}

// 0x826B09D8. Waits up to 2 seconds for the object's create, then tells the new owner it isn't known here.
bool NetObjNewOwner_c::HandleForParty()
{
    isValid = isValid && MultiplayerSession_FindMachineByKey(party, static_cast<uint32_t>(machineUniqueId));
    if (!isValid)
        return true;
    if (MultiplayerObject* const object = PartyNetObjects_Find(party->netObjects, &netObjId))
    {
        NetObj_HandleNewOwner(object, netObjSyncNum, static_cast<uint32_t>(machineUniqueId), &updateVarsMsgs);
        return true;
    }
    if (Float_IsNearZero(waitForCreateTime))
        waitForCreateTime = SystemClock_GetInstance()->GetSeconds();
    if (SystemClock_GetInstance()->GetSeconds() - waitForCreateTime <= kWaitForCreate)
        return false;
    if (NetMachine* const owner = MultiplayerSession_FindMachineByKey(party, static_cast<uint32_t>(machineUniqueId)))
    {
        auto* const reply = new NetObjOwnerVarStateSync_c(netObjId);
        NetMessage_SetResendInterval(reply, -1);
        MultiplayerSession_SendMessage(party, reply, NetMachine_GetPeer(owner));
    }
    return true;
}

// 0x826AF240
NetObjOwnerVarStateSync_c::NetObjOwnerVarStateSync_c(NetObjKey key) : netObjId(key)
{
}

// 0x826AF310
NetObjOwnerVarStateSync_c::NetObjOwnerVarStateSync_c(MultiplayerObject* object, NetMachine* machine)
    : netObjId(object->key), netObjKnown(1), newOwnerMachineUniqueId(static_cast<uint32_t>(machine->key))
{
    NetObj_CollectFieldStates(object, machine, &syncVarsMsgs);
}

// 0x826AF3F8
// 0x826AEC10, the deleting destructor
NetObjOwnerVarStateSync_c::~NetObjOwnerVarStateSync_c()
{
    for (NetFieldState* value : syncVarsMsgs)
        delete value;
    // The Xbox also builds the text "owner var state sync msg destruct" here and drops it.
    if (MultiplayerObject* const object = PartyNetObjects_Find(party->netObjects, &netObjId))
    {
        if (NetMachine* const machine = MultiplayerSession_FindMachineByKey(object->party, newOwnerMachineUniqueId))
            object->createAcked[machine->peerSlot] = true;
    }
}

int32_t NetObjOwnerVarStateSync_c::GetType()
{
    return 18;
}

// 0x826AEC68
void NetObjOwnerVarStateSync_c::WriteFields(BitStream* stream)
{
    BitStream_WriteBits(stream, netObjKnown != 0, 1);
    NetObjID_WriteBits(&netObjId, party, stream);
    if (netObjKnown)
        NetFieldStates_Write(stream, &syncVarsMsgs);
}

// 0x826AECE0
void NetObjOwnerVarStateSync_c::ReadFields(BitStream* stream)
{
    netObjKnown = BitStream_ReadBitsOrZero(stream, 1) != 0;
    NetObjID_ReadBits(&netObjId, party, stream);
    if (netObjKnown)
        NetFieldStates_Read(party, netObjId, peer, stream, &syncVarsMsgs);
}

// 0x826AEDA0
std::string NetObjOwnerVarStateSync_c::FormatMessageText(int32_t html)
{
    const NetFieldBlockDesc* const descs = ObjectDescs(party, &netObjId);
    std::ostringstream text;
    const std::string object = ObjectText(party, &netObjId, html);
    text << "NetObjOwnerVarStateSync_c - " << " m_netObjID = "
         << NetObjID_ToStringWithMachineName(&netObjId, (html & 0xFF) != 0, party) << " which is object " << object
         << " and m_netObjKnown = " << static_cast<unsigned long long>(netObjKnown)
         << " and m_newOwnerMachineUniqueId = " << static_cast<unsigned long>(newOwnerMachineUniqueId)
         << " and m_syncVarsMsgs.size() = " << static_cast<unsigned long>(syncVarsMsgs.size()) << ". Messages = {\n";
    AppendValues(text, syncVarsMsgs, descs);
    text << "}";
    return text.str();
}

// 0x826AF1A8. Waits while the object's own request is out or it was handed to a local machine.
bool NetObjOwnerVarStateSync_c::HandleForParty()
{
    if (MultiplayerObject* const object = PartyNetObjects_Find(party->netObjects, &netObjId))
    {
        if (object->ownership == kAsked || object->ownership == kHandedLocal)
            return false;
        NetObj_HandleVarStateSync(object, netObjKnown != 0, peer, &syncVarsMsgs);
    }
    return true;
}

// 0x826AEC08
std::vector<NetFieldState*>* NetObjOwnerVarStateSync_c::GetFieldStates()
{
    return &syncVarsMsgs;
}
