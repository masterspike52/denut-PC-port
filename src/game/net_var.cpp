#include <cstdint>
#include <cstring>
#include <sstream>
#include <string>

#include "core/bit_stream.h"
#include "core/caff.h"
#include "core/memory.h"
#include "game/multiplayer.h"
#include "game/net_message.h"
#include "game/network.h"

namespace
{
constexpr uint32_t kBytes = 7;    // a value's kind: bytes
constexpr uint32_t kCounted = 8;  // a counted object
constexpr uint32_t kAsMade = 9;   // none yet
constexpr int32_t kNetVarMsgType = 12;
constexpr uint32_t kSendWhole = 3; // a peer's state once the field must be sent whole

// The sync number is ahead of the last one, by less than 128.
bool SyncAhead(uint8_t sync, uint8_t last)
{
    const uint8_t ahead = static_cast<uint8_t>(sync - last);
    return ahead != 0 && ahead < 0x80;
}

const uint8_t* ValueBytes(const NetFieldValue* value)
{
    return value->byteCount > 4 ? Caff_Pointer(value->contents) : reinterpret_cast<const uint8_t*>(&value->contents);
}

const uint8_t* PeerBytes(const NetFieldPeerValues* values, uint32_t peer)
{
    return values->byteCount > 4 ? Caff_Pointer(values->contents[peer])
                             : reinterpret_cast<const uint8_t*>(&values->contents[peer]);
}

// The kinds' comparison: bytes for 0 to 2, a float for 5, the array for 7, else the word.
bool SameValue(uint32_t kind, const uint32_t& left, const uint32_t& right, uint32_t leftCount, uint32_t rightCount,
               const uint8_t* leftBytes, const uint8_t* rightBytes)
{
    switch (kind)
    {
    case 0:
    case 1:
    case 2:
        return *reinterpret_cast<const uint8_t*>(&right) == *reinterpret_cast<const uint8_t*>(&left);
    case 5:
        return *reinterpret_cast<const float*>(&left) == *reinterpret_cast<const float*>(&right);
    case kBytes:
        if (leftCount != rightCount)
            return false;
        if (leftCount <= 4)
            return right == left;
        return std::memcmp(leftBytes, rightBytes, leftCount) == 0;
    default:
        return right == left;
    }
}

NetFieldCodec* Codec(const MultiplayerSession* party, int32_t kind)
{
    if (kind == 0)
        return party->machineCodec;
    return kind == 1 ? party->objectCodec : nullptr;
}

uint8_t* OwnerBits(NetField* field)
{
    NetFieldOwner* const owner = field->owner;
    if (owner && owner->AsPeers())
        return owner->AsPeers()->pendingPeers;
    if (owner && owner->AsOwnerValues())
        return owner->AsOwnerValues()->pendingPeers;
    return nullptr;
}

// The machine's peer's queued NetVarMsg_c for the field.
NetVarMsg_c* FindQueued(NetMachine* machine, const NetField* field)
{
    NetPeerMessageCursor cursor{static_cast<uint32_t>(machine->peerId), nullptr};
    NetPeer* const peer = Network_FindPeer(cursor.peerId);
    cursor.message = peer->sendQueue.first;
    if (!cursor.message)
    {
        cursor.message = peer->resendQueue.first;
        if (!cursor.message)
            return nullptr;
    }
    while (cursor.message->GetType() != kNetVarMsgType || static_cast<NetVarMsg_c*>(cursor.message)->netField != field)
    {
        NetPeerMessageCursor_Advance(&cursor);
        if (!cursor.message)
            return nullptr;
    }
    return static_cast<NetVarMsg_c*>(cursor.message);
}
} // namespace

// 0x8268BB18
void RefPtr_Assign(uint32_t* slot, const uint32_t* source)
{
    RefPtr_AssignRaw(slot, reinterpret_cast<NetFieldCounted*>(Caff_Pointer(*source)));
}

// 0x8267AA50
NetFieldValue* NetFieldValue_InitCopy(NetFieldValue* value, const NetFieldValue* source)
{
    value->kind = source->kind;
    value->contents = 0;
    value->byteCount = source->byteCount;
    if (source->kind == kBytes)
    {
        if (value->byteCount > 4)
        {
            void* const bytes = Mem_Alloc(value->byteCount);
            value->contents = Caff_Address(bytes);
            std::memcpy(bytes, ValueBytes(source), value->byteCount);
            return value;
        }
    }
    else if (source->kind == kCounted)
    {
        RefPtr_Assign(&value->contents, &source->contents);
        return value;
    }
    value->contents = source->contents;
    return value;
}

// 0x8267A7D0
NetFieldValue* NetFieldValue_InitFromPeerValue(NetFieldValue* value, const NetFieldPeerValues* values,
                                                  uint32_t peer)
{
    value->kind = values->kind;
    value->contents = 0;
    value->byteCount = values->byteCount;
    if (value->kind == kBytes)
    {
        if (value->byteCount > 4)
        {
            void* const bytes = Mem_Alloc(value->byteCount);
            value->contents = Caff_Address(bytes);
            std::memcpy(bytes, PeerBytes(values, peer), value->byteCount);
            return value;
        }
    }
    else if (values->kind == kCounted)
    {
        RefPtr_Assign(&value->contents, &values->contents[peer]);
        return value;
    }
    value->contents = values->contents[peer];
    return value;
}

// 0x8227F428
void NetFieldValue_Assign(NetFieldValue* value, const NetFieldValue* source)
{
    if (value->kind == kAsMade && source->kind == kBytes)
    {
        value->kind = kBytes;
        value->byteCount = source->byteCount;
        if (value->byteCount > 4)
        {
            void* const bytes = Mem_Alloc(source->byteCount);
            std::memset(bytes, 0, source->byteCount);
            value->contents = Caff_Address(bytes);
        }
        else
        {
            value->contents = 0;
        }
    }
    else
    {
        value->kind = source->kind;
    }
    if (value->kind == kBytes)
    {
        if (value->byteCount > 4)
        {
            std::memcpy(Caff_Pointer(value->contents), Caff_Pointer(source->contents), value->byteCount);
            return;
        }
    }
    else if (value->kind == kCounted)
    {
        RefPtr_Assign(&value->contents, &source->contents);
        return;
    }
    value->contents = source->contents;
}

// 0x8267A338
void NetFieldPeerValues_CopyPeerValue(NetFieldPeerValues* values, uint32_t peer, const NetFieldPeerValues* source,
                                    uint32_t sourcePeer)
{
    if (values->kind == kAsMade && source->kind == kBytes)
    {
        values->kind = kBytes;
        values->byteCount = source->byteCount;
        for (uint32_t& slot : values->contents)
        {
            if (values->byteCount > 4)
            {
                void* const bytes = Mem_Alloc(source->byteCount);
                std::memset(bytes, 0, source->byteCount);
                slot = Caff_Address(bytes);
            }
            else
            {
                slot = 0;
            }
        }
    }
    else
    {
        values->kind = source->kind;
    }
    if (values->kind == kBytes)
    {
        if (values->byteCount > 4)
        {
            std::memcpy(Caff_Pointer(values->contents[peer]), Caff_Pointer(source->contents[sourcePeer]), values->byteCount);
            return;
        }
        values->contents[peer] = source->contents[sourcePeer];
    }
    else if (values->kind == kCounted)
    {
        RefPtr_Assign(&values->contents[peer], &source->contents[sourcePeer]);
    }
    else
    {
        values->contents[peer] = source->contents[sourcePeer];
    }
}

// 0x8267A5A8
bool NetFieldValue_Equals(const NetFieldValue* a, const NetFieldValue* b)
{
    const uint32_t kind = a->kind;
    if (kind != b->kind || kind > kCounted)
        return false;
    return SameValue(kind, a->contents, b->contents, a->byteCount, b->byteCount, ValueBytes(a), ValueBytes(b));
}

// 0x8267A6A8
bool NetFieldValue_EqualsPeerValue(const NetFieldValue* value, const NetFieldPeerValues* values, uint32_t peer)
{
    const uint32_t kind = value->kind;
    if (kind != values->kind || kind > kCounted)
        return false;
    return SameValue(kind, value->contents, values->contents[peer], value->byteCount, values->byteCount, ValueBytes(value),
                     PeerBytes(values, peer));
}

// 0x8267AC58
bool NetFieldPeerValues_PeerValueEquals(const NetFieldPeerValues* values, uint32_t peer, const NetFieldValue* value)
{
    const uint32_t kind = values->kind;
    if (kind != value->kind || kind > kCounted)
        return false;
    return SameValue(kind, values->contents[peer], value->contents, values->byteCount, value->byteCount, PeerBytes(values, peer),
                     ValueBytes(value));
}

// 0x8267AE28
// 0x8267ADD0 is its deleting form.
void NetFieldPeerValues_Destroy(NetFieldPeerValues* values)
{
    if (values->kind == kBytes)
    {
        for (uint32_t& slot : values->contents)
        {
            if (values->byteCount > 4 && slot)
                Mem_Free(Caff_Pointer(slot));
            slot = 0;
        }
    }
    else if (values->kind == kCounted)
    {
        for (uint32_t& slot : values->contents)
        {
            auto* const object = reinterpret_cast<NetFieldCounted*>(Caff_Pointer(slot));
            if (object && --object->referenceCount == 0)
                object->Destroy(1);
            slot = 0;
        }
    }
}

// 0x8267AEE8
void NetFieldPeerValues_SetPeerValue(NetFieldPeerValues* values, uint32_t peer, const NetFieldValue* value)
{
    if (values->kind == kAsMade && value->kind == kBytes)
    {
        values->kind = kBytes;
        values->byteCount = value->byteCount;
        for (uint32_t& slot : values->contents)
        {
            if (values->byteCount > 4)
            {
                void* const bytes = Mem_Alloc(value->byteCount);
                std::memset(bytes, 0, value->byteCount);
                slot = Caff_Address(bytes);
            }
            else
            {
                slot = 0;
            }
        }
    }
    else
    {
        values->kind = value->kind;
    }
    if (values->kind == kBytes)
    {
        if (values->byteCount > 4)
        {
            std::memcpy(Caff_Pointer(values->contents[peer]), Caff_Pointer(value->contents), values->byteCount);
            return;
        }
        values->contents[peer] = value->contents;
    }
    else if (values->kind == kCounted)
    {
        RefPtr_Assign(&values->contents[peer], &value->contents);
    }
    else
    {
        values->contents[peer] = value->contents;
    }
}

void* NetFieldOwner::operator new(size_t size) noexcept
{
    return Mem_Alloc(static_cast<uint32_t>(size));
}

void NetFieldOwner::operator delete(void* block)
{
    Mem_Free(block);
}

// 0x8267AFF8
NetFieldPeersWithValues::NetFieldPeersWithValues(const NetFieldDesc* desc)
{
    for (uint32_t peer = 0; peer < kNetPeers; ++peer)
        NetFieldPeerValues_SetPeerValue(&peerValues, peer, &desc->defaultValue);
}

// 0x8267AB70
NetFieldPeersWithValues::~NetFieldPeersWithValues()
{
    NetFieldPeerValues_Destroy(&peerValues);
}

// 0x8267ABF0
void NetFieldPeersWithValues::SetPeerValue(uint32_t peer, const NetFieldValue* value)
{
    NetFieldPeerValues_SetPeerValue(&peerValues, peer, value);
}

// 0x8267ABF8, also slots 12 and 13
void NetFieldPeersWithValues::SetPeerBool(uint32_t peer, uint8_t value)
{
    *reinterpret_cast<uint8_t*>(&peerValues.contents[peer]) = value;
}

void NetFieldPeersWithValues::SetPeerSignedByte(uint32_t peer, uint8_t value)
{
    *reinterpret_cast<uint8_t*>(&peerValues.contents[peer]) = value;
}

void NetFieldPeersWithValues::SetPeerByte(uint32_t peer, uint8_t value)
{
    *reinterpret_cast<uint8_t*>(&peerValues.contents[peer]) = value;
}

// 0x8267AC08, also slot 15
void NetFieldPeersWithValues::SetPeerInt(uint32_t peer, uint32_t value)
{
    peerValues.contents[peer] = value;
}

void NetFieldPeersWithValues::SetPeerUInt(uint32_t peer, uint32_t value)
{
    peerValues.contents[peer] = value;
}

// 0x8267AC18
void NetFieldPeersWithValues::SetPeerFloat(uint32_t peer, float value)
{
    *reinterpret_cast<float*>(&peerValues.contents[peer]) = value;
}

// 0x8267AC28, also slots 18 and 19
uint8_t NetFieldPeersWithValues::GetPeerBool(uint32_t peer)
{
    return *reinterpret_cast<const uint8_t*>(&peerValues.contents[peer]);
}

uint8_t NetFieldPeersWithValues::GetPeerSignedByte(uint32_t peer)
{
    return *reinterpret_cast<const uint8_t*>(&peerValues.contents[peer]);
}

uint8_t NetFieldPeersWithValues::GetPeerByte(uint32_t peer)
{
    return *reinterpret_cast<const uint8_t*>(&peerValues.contents[peer]);
}

// 0x8267AC38, also slot 21
uint32_t NetFieldPeersWithValues::GetPeerInt(uint32_t peer)
{
    return peerValues.contents[peer];
}

uint32_t NetFieldPeersWithValues::GetPeerUInt(uint32_t peer)
{
    return peerValues.contents[peer];
}

// 0x8267AC48
float NetFieldPeersWithValues::GetPeerFloat(uint32_t peer)
{
    return *reinterpret_cast<const float*>(&peerValues.contents[peer]);
}

// 0x8267AD78
bool NetFieldPeersWithValues::PeerValueEquals(uint32_t peer, const NetFieldValue* value)
{
    return NetFieldPeerValues_PeerValueEquals(&peerValues, peer, value);
}

// 0x8267AD80
void NetFieldPeersWithValues::SetAndIncrementPeerValue(uint32_t peer, const NetFieldValue* value)
{
    NetFieldPeerValues_SetPeerValue(&peerValues, peer, value);
    ++peerValues.contents[peer];
}

// 0x82678528
NetFieldReceived::~NetFieldReceived()
{
    NetFieldPeerValues_Destroy(&peerValues);
}

// 0x82678718
NetFieldOwnerValues::~NetFieldOwnerValues()
{
    NetFieldPeerValues_Destroy(&sentValues);
    NetFieldPeerValues_Destroy(&peerValues);
}

// 0x826784C8
NetFieldDirect::~NetFieldDirect()
{
    NetFieldValue_Destroy(&sentValue);
}

// 0x82678120
void NetField_MakeOwnerSide(NetField* field, NetMachine* machine, bool initial)
{
    switch (field->desc->ownerKind)
    {
    case 1:
        if (initial)
            NetField_InitPeersSide(field, machine->IsLocalMachine(), machine);
        else
            NetField_RemakePeersSide(field, machine->IsLocalMachine(), machine);
        break;
    case 2:
        if (initial)
            NetField_InitToOwnerSide(field, !machine->IsLocalMachine(), machine);
        else
            NetField_RemakeToOwnerSide(field, !machine->IsLocalMachine(), machine);
        break;
    case 3:
        if (initial)
            NetField_InitPerPeerSide(field, machine->IsLocalMachine(), machine);
        else
            NetField_RemakePerPeerSide(field, machine->IsLocalMachine(), machine);
        break;
    }
}

namespace
{
// A failed allocation is written through, as on the Xbox.
NetFieldPeersSource* NewNetFieldPeersSource(NetMachine* machine)
{
    auto* const owner = new NetFieldPeersSource();
    owner->machine = machine;
    owner->lastSync = 0;
    return owner;
}

NetFieldOwnerValuesSource* NewNetFieldOwnerValuesSource(NetMachine* machine)
{
    auto* const owner = new NetFieldOwnerValuesSource();
    owner->machine = machine;
    owner->lastSync = 0;
    return owner;
}

NetFieldDirect* NewNetFieldDirect(NetField* field, NetMachine* machine)
{
    auto* const owner = new NetFieldDirect();
    owner->isPending = 0;
    owner->syncNumber = 0;
    NetFieldValue_Assign(&owner->sentValue, &field->desc->defaultValue);
    owner->machine = machine;
    return owner;
}
} // namespace

// 0x82678268
void NetField_InitPeersSide(NetField* field, bool local, NetMachine* machine)
{
    NetFieldValue_Assign(&field->current, &field->desc->defaultValue);
    if (local)
    {
        auto* const owner = new NetFieldPeersWithValues(field->desc);
        field->owner = owner;
    }
    else
    {
        field->owner = NewNetFieldPeersSource(machine);
    }
}

// 0x82678360
void NetField_InitToOwnerSide(NetField* field, bool remote, NetMachine* machine)
{
    NetFieldValue_Assign(&field->current, &field->desc->defaultValue);
    if (remote)
    {
        field->owner = NewNetFieldDirect(field, machine);
        return;
    }
    auto* const owner = new NetFieldReceived();
    field->owner = owner;
    for (uint8_t& sync : owner->syncNumbers)
        sync = 0;
    for (uint32_t peer = 0; peer < kNetPeers; ++peer)
        NetFieldPeerValues_SetPeerValue(&owner->peerValues, peer, &field->desc->defaultValue);
}

// 0x82678588
void NetField_InitPerPeerSide(NetField* field, bool local, NetMachine* machine)
{
    NetFieldValue_Assign(&field->current, &field->desc->defaultValue);
    if (!local)
    {
        field->owner = NewNetFieldOwnerValuesSource(machine);
        return;
    }
    auto* const owner = new NetFieldOwnerValues();
    field->owner = owner;
    owner->pendingPeers[0] = 0;
    owner->pendingPeers[1] = 0;
    for (uint8_t& sync : owner->syncNumbers)
        sync = 0;
    for (uint32_t peer = 0; peer < kNetPeers; ++peer)
        NetFieldPeerValues_SetPeerValue(&owner->peerValues, peer, &field->desc->defaultValue);
    for (uint32_t peer = 0; peer < kNetPeers; ++peer)
        NetFieldPeerValues_SetPeerValue(&owner->sentValues, peer, &field->desc->defaultValue);
}

// 0x82678780
void NetField_RemakePeersSide(NetField* field, bool local, NetMachine* machine)
{
    NetField_DeleteOwnerSide(field);
    if (!local)
    {
        field->owner = NewNetFieldPeersSource(machine);
        field->checksDefaultOnly = 1;
        return;
    }
    auto* const owner = new NetFieldPeersWithValues(field->desc);
    field->owner = owner;
    owner->SetPeerValue(machine->peerSlot, &field->current);
    if (field->desc->bypassesDirtyList)
    {
        for (uint32_t& state : owner->updateCounts)
            state = 3;
    }
    field->checksDefaultOnly = 0;
}

// 0x82678878
void NetField_RemakeToOwnerSide(NetField* field, bool remote, NetMachine* machine)
{
    NetField_DeleteOwnerSide(field);
    if (remote)
    {
        field->owner = NewNetFieldDirect(field, machine);
        field->checksDefaultOnly = 1;
        return;
    }
    auto* const owner = new NetFieldReceived();
    field->owner = owner;
    for (uint32_t peer = 0; peer < kNetPeers; ++peer)
    {
        owner->syncNumbers[peer] = 0;
        NetFieldPeerValues_SetPeerValue(&owner->peerValues, peer, peer == machine->peerSlot ? &field->current : &field->desc->defaultValue);
    }
    field->checksDefaultOnly = 0;
}

// 0x826789D8
void NetField_RemakePerPeerSide(NetField* field, bool local, NetMachine* machine)
{
    NetField_DeleteOwnerSide(field);
    if (!local)
    {
        field->owner = NewNetFieldOwnerValuesSource(machine);
        field->checksDefaultOnly = 1;
        return;
    }
    auto* const owner = new NetFieldOwnerValues();
    field->owner = owner;
    owner->pendingPeers[0] = 0;
    owner->pendingPeers[1] = 0;
    for (uint32_t peer = 0; peer < kNetPeers; ++peer)
    {
        owner->syncNumbers[peer] = 0;
        const NetFieldValue* const value = peer == machine->peerSlot ? &field->current : &field->desc->defaultValue;
        NetFieldPeerValues_SetPeerValue(&owner->peerValues, peer, value);
        NetFieldPeerValues_SetPeerValue(&owner->sentValues, peer, value);
    }
    field->checksDefaultOnly = 0;
}

// 0x82677FF8
void NetField_DropQueuedMessageTo(NetField* field, NetMachine* machine)
{
    NetFieldOwner* const owner = field->owner;
    if (owner && (owner->AsPeers() || owner->AsOwnerValues()))
    {
        if (NetVarMsg_c* const message = NetField_FindQueuedMessageTo(field, machine))
            delete message;
    }
}

// 0x826780A8
void NetField_DropQueuedMessageToOwner(NetField* field)
{
    if (field->owner && field->owner->AsDirect())
    {
        if (NetVarMsg_c* const message = NetField_FindQueuedMessageToOwner(field))
            delete message;
    }
}

// 0x82678B50
void NetField_DeleteOwnerSide(NetField* field)
{
    NetFieldOwner* const owner = field->owner;
    if (owner && owner->AsPeers())
    {
        for (const auto& [key, machine] : field->party->machines)
            NetField_DropQueuedMessageTo(field, machine);
    }
    else if (owner && owner->AsDirect())
    {
        NetField_DropQueuedMessageToOwner(field);
    }
    else if (owner && owner->AsOwnerValues())
    {
        for (const auto& [key, machine] : field->party->machines)
            NetField_DropQueuedMessageTo(field, machine);
    }
    MultiplayerSession_RemoveDirtyField(field->party, field);
    field->checksDefaultOnly = 0;
    delete field->owner;
    field->owner = nullptr;
}

// 0x826887B8
void MultiplayerSession_RemoveDirtyField(MultiplayerSession* party, NetField* field)
{
    NetField* const next = field->nextDirty;
    if (!next && !field->previousDirty && party->dirtyFields != field)
        return;
    if (next)
        next->previousDirty = field->previousDirty;
    if (field->previousDirty)
        field->previousDirty->nextDirty = field->nextDirty;
    field->nextDirty = nullptr;
    field->previousDirty = nullptr;
    if (party->dirtyFields == field)
        party->dirtyFields = next;
}

// 0x8267AAF8
NetFieldState::NetFieldState(MultiplayerSession* party, NetField* field, const NetFieldValue* value)
    : party(party), sourceField(field), desc(field->desc), peer(-1)
{
    NetFieldValue_InitCopy(&fieldValue, value);
}

NetFieldState::NetFieldState(MultiplayerSession* party, NetField* field, const NetFieldPeerValues* values, uint32_t peer)
    : party(party), sourceField(field), desc(field->desc), peer(-1)
{
    NetFieldValue_InitFromPeerValue(&fieldValue, values, peer);
}

// 0x8267A918
NetVarMsg_c::NetVarMsg_c(NetField* field, const NetFieldValue* value, uint8_t sync, int32_t peer)
    : desc(field->desc), netField(field), syncNumber(sync), targetPeer(peer)
{
    NetFieldValue_InitCopy(&fieldValue, value);
    scope.key = field->scope->key;
    scope.kind = field->scope->kind;
}

NetVarMsg_c::NetVarMsg_c(NetField* field, const NetFieldPeerValues* values, uint8_t sync, int32_t peer)
    : desc(field->desc), netField(field), syncNumber(sync), targetPeer(peer)
{
    NetFieldValue_InitFromPeerValue(&fieldValue, values, static_cast<uint32_t>(peer));
    scope.key = field->scope->key;
    scope.kind = field->scope->kind;
}

// 0x826ADDB0
// 0x8267A8C0, the deleting destructor
NetVarMsg_c::~NetVarMsg_c()
{
    if (netField)
        NetField_ClearMessagePending(netField, this);
    NetFieldValue_Destroy(&fieldValue);
}

// 0x82299350
int32_t NetVarMsg_c::GetType()
{
    return kNetVarMsgType;
}

// 0x826ADE28
void NetVarMsg_c::WriteFields(BitStream* stream)
{
    MultiplayerSession* const party = this->party;
    NetFieldDesc* const desc = this->desc;
    BitStream_WriteBits(stream, static_cast<uint32_t>(scope.kind), 2);
    Codec(party, scope.kind)->WriteFieldId(party, stream, &scope, desc);
    BitStream_WriteBits(stream, syncNumber, 8);
    this->desc->WriteValue(this->party, stream, &fieldValue);
}

// 0x826ADED8
void NetVarMsg_c::ReadFields(BitStream* stream)
{
    MultiplayerSession* const party = this->party;
    desc = nullptr;
    const auto kind = static_cast<int32_t>(BitStream_ReadBitsChecked(stream, 2));
    Codec(party, kind)->ReadFieldId(party, stream, &scope, &desc);
    syncNumber = static_cast<uint8_t>(BitStream_ReadBitsChecked(stream, 8));
    desc->ReadValue(this->party, stream, &fieldValue);
}

// 0x826AE020
std::string NetVarMsg_c::FormatMessageText(int32_t asHtml)
{
    std::ostringstream text;
    MultiplayerSession* const party = this->party;
    NetFieldCodec* const codec = Codec(party, this->scope.kind);
    NetFieldDesc* const desc = this->desc;
    const uint32_t index = desc->index;
    const std::string value = desc->FormatValue(asHtml, &fieldValue);
    const int32_t sync = syncNumber;
    const std::string scope = codec->FormatScope(asHtml, &this->scope, party);
    text << "NetVarMsg_c - scope {" << scope << "}, def id {\"" << desc->name << "\", "
         << static_cast<unsigned long>(index) << "}, sync num {" << static_cast<long>(sync) << "}, value {" << value
         << "}";
    return text.str();
}

// 0x826ADFE0
bool NetVarMsg_c::HandleForParty()
{
    return Codec(party, scope.kind)->HandleMessage(this);
}

// 0x82677C18
void NetField_SetPeerPending(NetField* field, uint32_t peer, bool set)
{
    uint8_t* const bits = OwnerBits(field);
    if (!bits)
        return;
    const auto bit = static_cast<uint8_t>(1 << (peer % 8));
    if (set)
        bits[peer / 8] |= bit;
    else
        bits[peer / 8] &= static_cast<uint8_t>(~bit);
}

// 0x82677D20
void NetField_SetOwnerPending(NetField* field, bool set)
{
    NetFieldOwner* const owner = field->owner;
    if (owner && owner->AsDirect())
        owner->AsDirect()->isPending = set;
}

// 0x826779E8
bool NetField_IsOwnerPending(const NetField* field)
{
    NetFieldOwner* const owner = field->owner;
    if (!owner || !owner->AsDirect())
        return false;
    return owner->AsDirect()->isPending != 0;
}

// 0x82677A80
bool NetField_IsAnyPending(const NetField* field)
{
    NetFieldOwner* const owner = field->owner;
    if (owner && owner->AsPeers())
    {
        const uint8_t* const bits = owner->AsPeers()->pendingPeers;
        return bits[0] || bits[1];
    }
    if (owner && owner->AsOwnerValues())
    {
        const uint8_t* const bits = owner->AsOwnerValues()->pendingPeers;
        return bits[0] || bits[1];
    }
    if (!owner || !owner->AsDirect())
        return false;
    return owner->AsDirect()->isPending != 0;
}

// 0x82679628
bool NetField_IsOwnerUpToDate(NetField* field)
{
    NetFieldOwner* const owner = field->owner;
    NetFieldDirect* const direct = owner ? owner->AsDirect() : nullptr;
    if (!direct)
        return owner && owner->AsReceived();
    NetMachine* const machine = direct->machine;
    if (!machine)
        return false;
    if (machine->IsLocalMachine())
        return true;
    if (NetField_IsOwnerPending(field))
        return false;
    return NetFieldValue_Equals(&direct->sentValue, &field->current);
}

// 0x82677430
void MultiplayerSession_SendDirtyFields(MultiplayerSession* party, NetMachine* link)
{
    for (NetField* field = party->dirtyFields; field;)
    {
        NetField* const next = field->nextDirty;
        if (!field->skipsDirtyPass)
        {
            NetField_SendOrTakeState(field, link, false, false);
            if (!NetField_IsAnyPending(field))
            {
                NetFieldOwner* const owner = field->owner;
                bool done = true;
                if (owner && (owner->AsPeers() || owner->AsOwnerValues()))
                    done = NetField_HasReachedAll(field);
                else if (owner && owner->AsDirect())
                    done = NetField_IsOwnerUpToDate(field);
                if (done)
                    MultiplayerSession_RemoveDirtyField(party, field);
            }
        }
        field = next;
    }
}

// 0x8224C6C0
void NetPeerMessageCursor_Advance(NetPeerMessageCursor* cursor)
{
    NetPeer* const peer = Network_FindPeer(cursor->peerId);
    NetMessage* const message = cursor->message;
    if (message->next || message->list != &peer->sendQueue)
        cursor->message = message->next;
    else
        cursor->message = peer->resendQueue.first;
}

// 0x82677DA8
NetVarMsg_c* NetField_FindQueuedMessageTo(NetField* field, NetMachine* machine)
{
    NetFieldOwner* const owner = field->owner;
    if (!(owner && owner->AsPeers()) && !(owner && owner->AsOwnerValues()))
        return nullptr;
    if (!NetField_IsSendPending(field, machine) || !machine->IsRemoteMachine())
        return nullptr;
    return FindQueued(machine, field);
}

// 0x82677EC8
NetVarMsg_c* NetField_FindQueuedMessageToOwner(NetField* field)
{
    NetFieldOwner* const owner = field->owner;
    if (!owner || !owner->AsDirect() || !NetField_IsOwnerPending(field))
        return nullptr;
    NetMachine* const machine = owner->AsDirect()->machine;
    if (!machine || !machine->IsRemoteMachine())
        return nullptr;
    return FindQueued(machine, field);
}

// 0x82679C28
void NetField_ClearMessagePending(NetField* field, NetVarMsg_c* message)
{
    NetFieldOwner* const owner = field->owner;
    if (owner && owner->AsPeers())
        NetField_SetPeerPending(field, static_cast<uint32_t>(message->targetPeer), false);
    else if (owner && owner->AsDirect())
        NetField_SetOwnerPending(field, false);
    else if (owner && owner->AsOwnerValues())
        NetField_SetPeerPending(field, static_cast<uint32_t>(message->targetPeer), false);
}

// 0x82678D40. Owner calls the Xbox makes twice to cast the result are made once.
NetFieldState* NetField_SendOrTakeState(NetField* field, NetMachine* machine, bool create, bool includesAll)
{
    const bool wanted = field->block->CanSendField(field, machine);
    NetFieldOwner* const owner = field->owner;
    NetFieldDesc* const desc = field->desc;
    if (field->checksDefaultOnly)
    {
        field->checksDefaultOnly = 0;
        bool leaveOut = false;
        if (owner && owner->AsPeersSource())
            leaveOut = desc->leftOutOfCreate != 0;
        else if (owner && owner->AsDirect())
            leaveOut = false;
        else if (owner && owner->AsOwnerValuesSource())
            leaveOut = desc->leftOutOfCreate != 0;
        if (NetFieldValue_Equals(&field->current, &desc->defaultValue) || leaveOut)
            return nullptr;
        return new NetFieldState(field->party, field, &field->current);
    }
    if (!wanted && !create)
        return nullptr;
    const uint32_t peer = machine->peerSlot;
    const bool leaveOut = !includesAll && desc->leftOutOfCreate;

    if (owner && owner->AsPeers())
    {
        NetFieldPeers* const peers = owner->AsPeers();
        if (NetVarMsg_c* const queued = NetField_FindQueuedMessageTo(field, machine))
        {
            if (NetFieldValue_Equals(&queued->fieldValue, &field->current))
                return nullptr;
            delete queued;
        }
        else if (peers->PeerValueEquals(peer, &field->current))
        {
            return nullptr;
        }
        peers->IncrementSyncNumber(peer);
        peers->SetPeerValue(peer, &field->current);
        if (create)
            return leaveOut ? nullptr : new NetFieldState(field->party, field, &field->current);
        auto* const message = new NetVarMsg_c(field, &field->current, peers->GetSyncNumber(peer), static_cast<int32_t>(peer));
        NetMessage_SetResendInterval(message, -1);
        NetField_SetPeerPending(field, peer, true);
        MultiplayerSession_SendMessage(field->party, message, NetMachine_GetPeer(machine));
        return nullptr;
    }

    if (owner && owner->AsDirect())
    {
        NetFieldDirect* const direct = owner->AsDirect();
        if (machine != direct->machine)
            return nullptr;
        if (NetVarMsg_c* const queued = NetField_FindQueuedMessageToOwner(field))
        {
            if (NetFieldValue_Equals(&queued->fieldValue, &field->current))
                return nullptr;
            delete queued;
        }
        else if (NetFieldValue_Equals(&direct->sentValue, &field->current))
        {
            return nullptr;
        }
        direct->IncrementSyncNumber();
        NetFieldValue_Assign(&direct->sentValue, &field->current);
        if (create)
            return new NetFieldState(field->party, field, &field->current);
        auto* const message = new NetVarMsg_c(field, &field->current, direct->syncNumber, static_cast<int32_t>(peer));
        NetMessage_SetResendInterval(message, -1);
        NetField_SetOwnerPending(field, true);
        MultiplayerSession_SendMessage(field->party, message, NetMachine_GetPeer(machine));
        return nullptr;
    }

    NetFieldOwnerValues* const values = owner ? owner->AsOwnerValues() : nullptr;
    if (!values)
        return nullptr;
    if (NetVarMsg_c* const queued = NetField_FindQueuedMessageTo(field, machine))
    {
        if (NetFieldValue_EqualsPeerValue(&queued->fieldValue, &values->peerValues, peer))
            return nullptr;
        delete queued;
    }
    else if (NetFieldPeerValues_SlotsEqual(&values->sentValues, peer, &values->peerValues, peer))
    {
        return nullptr;
    }
    values->IncrementSyncNumber(peer);
    NetFieldPeerValues_CopyPeerValue(&values->sentValues, peer, &values->peerValues, peer);
    if (create)
        return leaveOut ? nullptr : new NetFieldState(field->party, field, &values->peerValues, peer);
    auto* const message = new NetVarMsg_c(field, &values->peerValues, values->syncNumbers[peer], static_cast<int32_t>(peer));
    NetMessage_SetResendInterval(message, -1);
    NetField_SetPeerPending(field, peer, true);
    MultiplayerSession_SendMessage(field->party, message, NetMachine_GetPeer(machine));
    return nullptr;
}

// 0x82679FD8
void NetField_RecordPeerValue(NetField* field, NetMachine* machine, NetFieldState* value)
{
    NetFieldOwner* const owner = field->owner;
    const NetFieldValue* const source = value ? &value->fieldValue : &field->current;
    const uint32_t peer = machine->peerSlot;
    NetFieldValue copy{0, kAsMade, 0, 0};
    if (owner && owner->AsPeers())
    {
        NetFieldPeers* const peers = owner->AsPeers();
        NetFieldValue_InitCopy(&copy, source);
        peers->SetPeerValue(peer, &copy);
        if (!peers->PeerValueEquals(peer, &field->current))
        {
            if (field->desc->bypassesDirtyList)
            {
                NetFieldBlock* const block = field->block;
                for (int i = 0; i < kNetPeers; ++i)
                {
                    block->updateWaits[i] = 0;
                    block->peersGetUpdates[i] = 1;
                }
                NetField_MarkToSendWhole(field, static_cast<int32_t>(peer));
            }
            else
            {
                MultiplayerSession_AddDirtyField(field->party, field);
            }
        }
        NetFieldValue_Destroy(&copy);
        return;
    }
    if (owner && owner->AsReceived())
    {
        NetFieldValue_InitCopy(&copy, source);
        NetFieldPeerValues_SetPeerValue(&owner->AsReceived()->peerValues, peer, &copy);
        NetFieldValue_Destroy(&copy);
        return;
    }
    if (owner && owner->AsOwnerValues())
    {
        NetFieldOwnerValues* const values = owner->AsOwnerValues();
        NetFieldValue_InitCopy(&copy, source);
        NetFieldPeerValues_SetPeerValue(&values->sentValues, peer, &copy);
        NetFieldPeerValues_SetPeerValue(&values->peerValues, peer, &copy);
        NetFieldValue_Destroy(&copy);
    }
}

// 0x8267A238
void NetField_MarkToSendWhole(NetField* field, int32_t peer)
{
    const NetFieldDesc* desc = field->desc;
    while (desc->parent)
        desc = desc->parent;
    for (; desc; desc = desc->next)
    {
        NetFieldBlock* const block = field->block;
        NetField* const sibling = desc->index < block->descs->fieldCount ? block->fields[desc->index] : nullptr;
        NetFieldOwner* const owner = sibling->owner;
        NetFieldPeers* const peers = owner ? owner->AsPeers() : nullptr;
        if (peer == -1)
        {
            for (uint32_t& state : peers->updateCounts)
                state = kSendWhole;
        }
        else
        {
            peers->updateCounts[peer] = kSendWhole;
        }
    }
}

// 0x826797F0
void NetField_ResetPeer(NetField* field, NetMachine* machine)
{
    NetFieldOwner* const owner = field->owner;
    const NetFieldValue* const initial = &field->desc->defaultValue;
    const uint32_t peer = machine->peerSlot;
    if (owner && owner->AsPeers())
    {
        NetFieldPeers* const peers = owner->AsPeers();
        if (peer >= kNetPeers)
            return;
        peers->ResetSyncNumber(peer);
        peers->SetPeerValue(peer, initial);
        peers->pendingPeers[peer / 8] &= static_cast<uint8_t>(~(1 << peer % 8));
        if (!NetFieldValue_Equals(&field->current, initial))
            MultiplayerSession_AddDirtyField(field->party, field);
        return;
    }
    if (owner && owner->AsReceived())
    {
        NetFieldReceived* const pending = owner->AsReceived();
        if (peer >= kNetPeers)
            return;
        pending->syncNumbers[peer] = 0;
        NetFieldPeerValues_SetPeerValue(&pending->peerValues, peer, initial);
        return;
    }
    if (owner && owner->AsOwnerValues())
    {
        NetFieldOwnerValues* const values = owner->AsOwnerValues();
        if (peer >= kNetPeers)
            return;
        NetFieldPeerValues_SetPeerValue(&values->peerValues, peer, initial);
        NetFieldPeerValues_SetPeerValue(&values->sentValues, peer, initial);
        values->syncNumbers[peer] = 0;
        values->pendingPeers[peer / 8] &= static_cast<uint8_t>(~(1 << peer % 8));
    }
}

// 0x82679CF8
bool NetField_ReceiveValue(NetField* field, NetMachine* machine, bool checkSync, uint8_t sync,
                                       const NetFieldValue* value)
{
    NetFieldOwner* const owner = field->owner;
    NetMachine* from = nullptr;
    uint8_t* last = nullptr;
    if (owner && owner->AsPeersSource())
    {
        from = owner->AsPeersSource()->machine;
        last = &owner->AsPeersSource()->lastSync;
    }
    else if (owner && owner->AsReceived())
    {
        NetFieldReceived* const pending = owner->AsReceived();
        const uint32_t peer = machine->peerSlot;
        if (checkSync)
        {
            if (!SyncAhead(sync, pending->syncNumbers[peer]))
                return true;
            pending->syncNumbers[peer] = sync;
        }
        field->OnPeerValueReceiving(machine);
        if (!NetFieldPeerValues_PeerValueEquals(&pending->peerValues, peer, value))
        {
            field->OnPeerValueChanging(machine);
            NetFieldPeerValues_SetPeerValue(&pending->peerValues, peer, value);
            field->OnPeerValueChanged(machine);
        }
        field->OnPeerValueReceived(machine);
        return true;
    }
    else if (owner && owner->AsOwnerValuesSource())
    {
        from = owner->AsOwnerValuesSource()->machine;
        last = &owner->AsOwnerValuesSource()->lastSync;
    }
    else
    {
        return true;
    }

    if (machine != from)
        return true;
    if (checkSync)
    {
        if (!SyncAhead(sync, *last))
            return true;
        *last = sync;
    }
    field->OnReceiving();
    if (!NetFieldValue_Equals(&field->current, value))
    {
        field->OnRemoteChanging();
        NetFieldValue_Assign(&field->current, value);
        field->OnRemoteChanged();
    }
    field->OnReceived();
    return true;
}
