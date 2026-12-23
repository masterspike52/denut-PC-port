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
    if (owner && owner->vf1())
        return owner->vf1()->pendingPeers;
    if (owner && owner->vf5())
        return owner->vf5()->pendingPeers;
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
    while (cursor.message->vf1() != kNetVarMsgType || static_cast<NetVarMsg_c*>(cursor.message)->netField != field)
    {
        ObjectFieldCodec_shared_8224C6C0(&cursor);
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
NetFieldValue* Class82116C18_CopyCtor(NetFieldValue* value, const NetFieldValue* source)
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
NetFieldValue* Class82116C18_CtorFromArrayElement(NetFieldValue* value, const NetFieldPeerValues* values,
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
void Common_util_8227F428(NetFieldValue* value, const NetFieldValue* source)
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
void SharedVf0_util_helper_8267A338(NetFieldPeerValues* values, uint32_t peer, const NetFieldPeerValues* source,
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
bool Class82116C18_Equals(const NetFieldValue* a, const NetFieldValue* b)
{
    const uint32_t kind = a->kind;
    if (kind != b->kind || kind > kCounted)
        return false;
    return SameValue(kind, a->contents, b->contents, a->byteCount, b->byteCount, ValueBytes(a), ValueBytes(b));
}

// 0x8267A6A8
bool Class82116C18_EqualsArrayElement(const NetFieldValue* value, const NetFieldPeerValues* values, uint32_t peer)
{
    const uint32_t kind = value->kind;
    if (kind != values->kind || kind > kCounted)
        return false;
    return SameValue(kind, value->contents, values->contents[peer], value->byteCount, values->byteCount, ValueBytes(value),
                     PeerBytes(values, peer));
}

// 0x8267AC58
bool Class821635CC_ElementEquals(const NetFieldPeerValues* values, uint32_t peer, const NetFieldValue* value)
{
    const uint32_t kind = values->kind;
    if (kind != value->kind || kind > kCounted)
        return false;
    return SameValue(kind, values->contents[peer], value->contents, values->byteCount, value->byteCount, PeerBytes(values, peer),
                     ValueBytes(value));
}

// 0x8267AE28
// 0x8267ADD0 is its deleting form.
void Class821635CC_Dtor(NetFieldPeerValues* values)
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
                object->vf4(1);
            slot = 0;
        }
    }
}

// 0x8267AEE8
void Class821635CC_SetElement(NetFieldPeerValues* values, uint32_t peer, const NetFieldValue* value)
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
        Class821635CC_SetElement(&peerValues, peer, &desc->defaultValue);
}

// 0x8267AB70
NetFieldPeersWithValues::~NetFieldPeersWithValues()
{
    Class821635CC_Dtor(&peerValues);
}

// 0x8267ABF0
void NetFieldPeersWithValues::vf10(uint32_t peer, const NetFieldValue* value)
{
    Class821635CC_SetElement(&peerValues, peer, value);
}

// 0x8267ABF8, also slots 12 and 13
void NetFieldPeersWithValues::vf11(uint32_t peer, uint8_t value)
{
    *reinterpret_cast<uint8_t*>(&peerValues.contents[peer]) = value;
}

void NetFieldPeersWithValues::vf12(uint32_t peer, uint8_t value)
{
    *reinterpret_cast<uint8_t*>(&peerValues.contents[peer]) = value;
}

void NetFieldPeersWithValues::vf13(uint32_t peer, uint8_t value)
{
    *reinterpret_cast<uint8_t*>(&peerValues.contents[peer]) = value;
}

// 0x8267AC08, also slot 15
void NetFieldPeersWithValues::vf14(uint32_t peer, uint32_t value)
{
    peerValues.contents[peer] = value;
}

void NetFieldPeersWithValues::vf15(uint32_t peer, uint32_t value)
{
    peerValues.contents[peer] = value;
}

// 0x8267AC18
void NetFieldPeersWithValues::vf16(uint32_t peer, float value)
{
    *reinterpret_cast<float*>(&peerValues.contents[peer]) = value;
}

// 0x8267AC28, also slots 18 and 19
uint8_t NetFieldPeersWithValues::vf17(uint32_t peer)
{
    return *reinterpret_cast<const uint8_t*>(&peerValues.contents[peer]);
}

uint8_t NetFieldPeersWithValues::vf18(uint32_t peer)
{
    return *reinterpret_cast<const uint8_t*>(&peerValues.contents[peer]);
}

uint8_t NetFieldPeersWithValues::vf19(uint32_t peer)
{
    return *reinterpret_cast<const uint8_t*>(&peerValues.contents[peer]);
}

// 0x8267AC38, also slot 21
uint32_t NetFieldPeersWithValues::vf20(uint32_t peer)
{
    return peerValues.contents[peer];
}

uint32_t NetFieldPeersWithValues::vf21(uint32_t peer)
{
    return peerValues.contents[peer];
}

// 0x8267AC48
float NetFieldPeersWithValues::vf22(uint32_t peer)
{
    return *reinterpret_cast<const float*>(&peerValues.contents[peer]);
}

// 0x8267AD78
bool NetFieldPeersWithValues::vf23(uint32_t peer, const NetFieldValue* value)
{
    return Class821635CC_ElementEquals(&peerValues, peer, value);
}

// 0x8267AD80
void NetFieldPeersWithValues::vf24(uint32_t peer, const NetFieldValue* value)
{
    Class821635CC_SetElement(&peerValues, peer, value);
    ++peerValues.contents[peer];
}

// 0x82678528
NetFieldPending::~NetFieldPending()
{
    Class821635CC_Dtor(&peerValues);
}

// 0x82678718
NetFieldOwnerValues::~NetFieldOwnerValues()
{
    Class821635CC_Dtor(&sentValues);
    Class821635CC_Dtor(&peerValues);
}

// 0x826784C8
NetFieldDirect::~NetFieldDirect()
{
    Class82116C18_Dtor(&sentValue);
}

// 0x82678120
void ObjectFieldCodec_util_helper(NetField* field, NetMachine* machine, bool initial)
{
    switch (field->desc->ownerKind)
    {
    case 1:
        if (initial)
            Common_util_82678268(field, machine->vf4(), machine);
        else
            ObjectFieldCodec_util_helper_82678780(field, machine->vf4(), machine);
        break;
    case 2:
        if (initial)
            ObjectFieldCodec_util_helper_82678360(field, !machine->vf4(), machine);
        else
            ObjectFieldCodec_util_helper_82678878(field, !machine->vf4(), machine);
        break;
    case 3:
        if (initial)
            ObjectFieldCodec_util_helper_82678588(field, machine->vf4(), machine);
        else
            ObjectFieldCodec_util_helper_826789D8(field, machine->vf4(), machine);
        break;
    }
}

namespace
{
// A failed allocation is written through, as on the Xbox.
NetFieldPeersSource* NewClass821633C4(NetMachine* machine)
{
    auto* const owner = new NetFieldPeersSource();
    owner->machine = machine;
    owner->lastSync = 0;
    return owner;
}

NetFieldOwnerValuesSource* NewClass8216343C(NetMachine* machine)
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
    Common_util_8227F428(&owner->sentValue, &field->desc->defaultValue);
    owner->machine = machine;
    return owner;
}
} // namespace

// 0x82678268
void Common_util_82678268(NetField* field, bool local, NetMachine* machine)
{
    Common_util_8227F428(&field->current, &field->desc->defaultValue);
    if (local)
    {
        auto* const owner = new NetFieldPeersWithValues(field->desc);
        field->owner = owner;
    }
    else
    {
        field->owner = NewClass821633C4(machine);
    }
}

// 0x82678360
void ObjectFieldCodec_util_helper_82678360(NetField* field, bool remote, NetMachine* machine)
{
    Common_util_8227F428(&field->current, &field->desc->defaultValue);
    if (remote)
    {
        field->owner = NewNetFieldDirect(field, machine);
        return;
    }
    auto* const owner = new NetFieldPending();
    field->owner = owner;
    for (uint8_t& sync : owner->syncNumbers)
        sync = 0;
    for (uint32_t peer = 0; peer < kNetPeers; ++peer)
        Class821635CC_SetElement(&owner->peerValues, peer, &field->desc->defaultValue);
}

// 0x82678588
void ObjectFieldCodec_util_helper_82678588(NetField* field, bool local, NetMachine* machine)
{
    Common_util_8227F428(&field->current, &field->desc->defaultValue);
    if (!local)
    {
        field->owner = NewClass8216343C(machine);
        return;
    }
    auto* const owner = new NetFieldOwnerValues();
    field->owner = owner;
    owner->pendingPeers[0] = 0;
    owner->pendingPeers[1] = 0;
    for (uint8_t& sync : owner->syncNumbers)
        sync = 0;
    for (uint32_t peer = 0; peer < kNetPeers; ++peer)
        Class821635CC_SetElement(&owner->peerValues, peer, &field->desc->defaultValue);
    for (uint32_t peer = 0; peer < kNetPeers; ++peer)
        Class821635CC_SetElement(&owner->sentValues, peer, &field->desc->defaultValue);
}

// 0x82678780
void ObjectFieldCodec_util_helper_82678780(NetField* field, bool local, NetMachine* machine)
{
    ObjectFieldCodec_shared(field);
    if (!local)
    {
        field->owner = NewClass821633C4(machine);
        field->checksDefaultOnly = 1;
        return;
    }
    auto* const owner = new NetFieldPeersWithValues(field->desc);
    field->owner = owner;
    owner->vf10(machine->peerSlot, &field->current);
    if (field->desc->bypassesDirtyList)
    {
        for (uint32_t& state : owner->updateCounts)
            state = 3;
    }
    field->checksDefaultOnly = 0;
}

// 0x82678878
void ObjectFieldCodec_util_helper_82678878(NetField* field, bool remote, NetMachine* machine)
{
    ObjectFieldCodec_shared(field);
    if (remote)
    {
        field->owner = NewNetFieldDirect(field, machine);
        field->checksDefaultOnly = 1;
        return;
    }
    auto* const owner = new NetFieldPending();
    field->owner = owner;
    for (uint32_t peer = 0; peer < kNetPeers; ++peer)
    {
        owner->syncNumbers[peer] = 0;
        Class821635CC_SetElement(&owner->peerValues, peer, peer == machine->peerSlot ? &field->current : &field->desc->defaultValue);
    }
    field->checksDefaultOnly = 0;
}

// 0x826789D8
void ObjectFieldCodec_util_helper_826789D8(NetField* field, bool local, NetMachine* machine)
{
    ObjectFieldCodec_shared(field);
    if (!local)
    {
        field->owner = NewClass8216343C(machine);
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
        Class821635CC_SetElement(&owner->peerValues, peer, value);
        Class821635CC_SetElement(&owner->sentValues, peer, value);
    }
    field->checksDefaultOnly = 0;
}

// 0x82677FF8
void ObjectFieldCodec_util_82677FF8(NetField* field, NetMachine* machine)
{
    NetFieldOwner* const owner = field->owner;
    if (owner && (owner->vf1() || owner->vf5()))
    {
        if (NetVarMsg_c* const message = ObjectFieldCodec_util_82677DA8(field, machine))
            delete message;
    }
}

// 0x826780A8
void ObjectFieldCodec_util_826780A8(NetField* field)
{
    if (field->owner && field->owner->vf3())
    {
        if (NetVarMsg_c* const message = ObjectFieldCodec_util_82677EC8(field))
            delete message;
    }
}

// 0x82678B50
void ObjectFieldCodec_shared(NetField* field)
{
    NetFieldOwner* const owner = field->owner;
    if (owner && owner->vf1())
    {
        for (const auto& [key, machine] : field->party->machines)
            ObjectFieldCodec_util_82677FF8(field, machine);
    }
    else if (owner && owner->vf3())
    {
        ObjectFieldCodec_util_826780A8(field);
    }
    else if (owner && owner->vf5())
    {
        for (const auto& [key, machine] : field->party->machines)
            ObjectFieldCodec_util_82677FF8(field, machine);
    }
    SharedVf0_util_826887B8(field->party, field);
    field->checksDefaultOnly = 0;
    delete field->owner;
    field->owner = nullptr;
}

// 0x826887B8
void SharedVf0_util_826887B8(MultiplayerSession* party, NetField* field)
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
    Class82116C18_CopyCtor(&fieldValue, value);
}

NetFieldState::NetFieldState(MultiplayerSession* party, NetField* field, const NetFieldPeerValues* values, uint32_t peer)
    : party(party), sourceField(field), desc(field->desc), peer(-1)
{
    Class82116C18_CtorFromArrayElement(&fieldValue, values, peer);
}

// 0x8267A918
NetVarMsg_c::NetVarMsg_c(NetField* field, const NetFieldValue* value, uint8_t sync, int32_t peer)
    : desc(field->desc), netField(field), syncNumber(sync), targetPeer(peer)
{
    Class82116C18_CopyCtor(&fieldValue, value);
    scope.key = field->scope->key;
    scope.kind = field->scope->kind;
}

NetVarMsg_c::NetVarMsg_c(NetField* field, const NetFieldPeerValues* values, uint8_t sync, int32_t peer)
    : desc(field->desc), netField(field), syncNumber(sync), targetPeer(peer)
{
    Class82116C18_CtorFromArrayElement(&fieldValue, values, static_cast<uint32_t>(peer));
    scope.key = field->scope->key;
    scope.kind = field->scope->kind;
}

// 0x826ADDB0
// 0x8267A8C0, the deleting destructor
NetVarMsg_c::~NetVarMsg_c()
{
    if (netField)
        NetVarMsg_c_vf0_helper_82679C28(netField, this);
    Class82116C18_Dtor(&fieldValue);
}

// 0x82299350
int32_t NetVarMsg_c::vf1()
{
    return kNetVarMsgType;
}

// 0x826ADE28
void NetVarMsg_c::vf20(BitStream* stream)
{
    MultiplayerSession* const party = this->party;
    NetFieldDesc* const desc = this->desc;
    BitStream_WriteBits(stream, static_cast<uint32_t>(scope.kind), 2);
    Codec(party, scope.kind)->vf10(party, stream, &scope, desc);
    BitStream_WriteBits(stream, syncNumber, 8);
    this->desc->vf1(this->party, stream, &fieldValue);
}

// 0x826ADED8
void NetVarMsg_c::vf21(BitStream* stream)
{
    MultiplayerSession* const party = this->party;
    desc = nullptr;
    const auto kind = static_cast<int32_t>(BitStream_ReadBitsChecked(stream, 2));
    Codec(party, kind)->vf11(party, stream, &scope, &desc);
    syncNumber = static_cast<uint8_t>(BitStream_ReadBitsChecked(stream, 8));
    desc->vf2(this->party, stream, &fieldValue);
}

// 0x826AE020
std::string NetVarMsg_c::vf24(int32_t asHtml)
{
    std::ostringstream text;
    MultiplayerSession* const party = this->party;
    NetFieldCodec* const codec = Codec(party, this->scope.kind);
    NetFieldDesc* const desc = this->desc;
    const uint32_t index = desc->index;
    const std::string value = desc->vf3(asHtml, &fieldValue);
    const int32_t sync = syncNumber;
    const std::string scope = codec->vf13(asHtml, &this->scope, party);
    text << "NetVarMsg_c - scope {" << scope << "}, def id {\"" << desc->name << "\", "
         << static_cast<unsigned long>(index) << "}, sync num {" << static_cast<long>(sync) << "}, value {" << value
         << "}";
    return text.str();
}

// 0x826ADFE0
bool NetVarMsg_c::vf27()
{
    return Codec(party, scope.kind)->vf8(this);
}

// 0x82677C18
void NetVarMsg_util(NetField* field, uint32_t peer, bool set)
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
void NetVarMsg_util_82677D20(NetField* field, bool set)
{
    NetFieldOwner* const owner = field->owner;
    if (owner && owner->vf3())
        owner->vf3()->isPending = set;
}

// 0x826779E8
bool SharedVf0_util_826779E8(const NetField* field)
{
    NetFieldOwner* const owner = field->owner;
    if (!owner || !owner->vf3())
        return false;
    return owner->vf3()->isPending != 0;
}

// 0x82677A80
bool SharedVf0_util_helper_82677A80(const NetField* field)
{
    NetFieldOwner* const owner = field->owner;
    if (owner && owner->vf1())
    {
        const uint8_t* const bits = owner->vf1()->pendingPeers;
        return bits[0] || bits[1];
    }
    if (owner && owner->vf5())
    {
        const uint8_t* const bits = owner->vf5()->pendingPeers;
        return bits[0] || bits[1];
    }
    if (!owner || !owner->vf3())
        return false;
    return owner->vf3()->isPending != 0;
}

// 0x82679628
bool SharedVf0_util_helper_82679628(NetField* field)
{
    NetFieldOwner* const owner = field->owner;
    NetFieldDirect* const direct = owner ? owner->vf3() : nullptr;
    if (!direct)
        return owner && owner->vf4();
    NetMachine* const machine = direct->machine;
    if (!machine)
        return false;
    if (machine->vf4())
        return true;
    if (SharedVf0_util_826779E8(field))
        return false;
    return Class82116C18_Equals(&direct->sentValue, &field->current);
}

// 0x82677430
void SharedVf0_util_helper_82677430(MultiplayerSession* party, NetMachine* link)
{
    for (NetField* field = party->dirtyFields; field;)
    {
        NetField* const next = field->nextDirty;
        if (!field->skipsDirtyPass)
        {
            SharedVf0_util_82678D40(field, link, false, false);
            if (!SharedVf0_util_helper_82677A80(field))
            {
                NetFieldOwner* const owner = field->owner;
                bool done = true;
                if (owner && (owner->vf1() || owner->vf5()))
                    done = Common_util_82679718(field);
                else if (owner && owner->vf3())
                    done = SharedVf0_util_helper_82679628(field);
                if (done)
                    SharedVf0_util_826887B8(party, field);
            }
        }
        field = next;
    }
}

// 0x8224C6C0
void ObjectFieldCodec_shared_8224C6C0(NetPeerMessageCursor* cursor)
{
    NetPeer* const peer = Network_FindPeer(cursor->peerId);
    NetMessage* const message = cursor->message;
    if (message->next || message->list != &peer->sendQueue)
        cursor->message = message->next;
    else
        cursor->message = peer->resendQueue.first;
}

// 0x82677DA8
NetVarMsg_c* ObjectFieldCodec_util_82677DA8(NetField* field, NetMachine* machine)
{
    NetFieldOwner* const owner = field->owner;
    if (!(owner && owner->vf1()) && !(owner && owner->vf5()))
        return nullptr;
    if (!WorldHook4_util_826778E0(field, machine) || !machine->vf5())
        return nullptr;
    return FindQueued(machine, field);
}

// 0x82677EC8
NetVarMsg_c* ObjectFieldCodec_util_82677EC8(NetField* field)
{
    NetFieldOwner* const owner = field->owner;
    if (!owner || !owner->vf3() || !SharedVf0_util_826779E8(field))
        return nullptr;
    NetMachine* const machine = owner->vf3()->machine;
    if (!machine || !machine->vf5())
        return nullptr;
    return FindQueued(machine, field);
}

// 0x82679C28
void NetVarMsg_c_vf0_helper_82679C28(NetField* field, NetVarMsg_c* message)
{
    NetFieldOwner* const owner = field->owner;
    if (owner && owner->vf1())
        NetVarMsg_util(field, static_cast<uint32_t>(message->targetPeer), false);
    else if (owner && owner->vf3())
        NetVarMsg_util_82677D20(field, false);
    else if (owner && owner->vf5())
        NetVarMsg_util(field, static_cast<uint32_t>(message->targetPeer), false);
}

// 0x82678D40. Owner calls the Xbox makes twice to cast the result are made once.
NetFieldState* SharedVf0_util_82678D40(NetField* field, NetMachine* machine, bool create, bool includesAll)
{
    const bool wanted = field->block->vf1(field, machine);
    NetFieldOwner* const owner = field->owner;
    NetFieldDesc* const desc = field->desc;
    if (field->checksDefaultOnly)
    {
        field->checksDefaultOnly = 0;
        bool leaveOut = false;
        if (owner && owner->vf2())
            leaveOut = desc->leftOutOfCreate != 0;
        else if (owner && owner->vf3())
            leaveOut = false;
        else if (owner && owner->vf6())
            leaveOut = desc->leftOutOfCreate != 0;
        if (Class82116C18_Equals(&field->current, &desc->defaultValue) || leaveOut)
            return nullptr;
        return new NetFieldState(field->party, field, &field->current);
    }
    if (!wanted && !create)
        return nullptr;
    const uint32_t peer = machine->peerSlot;
    const bool leaveOut = !includesAll && desc->leftOutOfCreate;

    if (owner && owner->vf1())
    {
        NetFieldPeers* const peers = owner->vf1();
        if (NetVarMsg_c* const queued = ObjectFieldCodec_util_82677DA8(field, machine))
        {
            if (Class82116C18_Equals(&queued->fieldValue, &field->current))
                return nullptr;
            delete queued;
        }
        else if (peers->vf23(peer, &field->current))
        {
            return nullptr;
        }
        peers->vf9(peer);
        peers->vf10(peer, &field->current);
        if (create)
            return leaveOut ? nullptr : new NetFieldState(field->party, field, &field->current);
        auto* const message = new NetVarMsg_c(field, &field->current, peers->vf7(peer), static_cast<int32_t>(peer));
        Common_util_823DF0A0(message, -1);
        NetVarMsg_util(field, peer, true);
        Common_util_8269B890(field->party, message, Common_util_8268C608(machine));
        return nullptr;
    }

    if (owner && owner->vf3())
    {
        NetFieldDirect* const direct = owner->vf3();
        if (machine != direct->machine)
            return nullptr;
        if (NetVarMsg_c* const queued = ObjectFieldCodec_util_82677EC8(field))
        {
            if (Class82116C18_Equals(&queued->fieldValue, &field->current))
                return nullptr;
            delete queued;
        }
        else if (Class82116C18_Equals(&direct->sentValue, &field->current))
        {
            return nullptr;
        }
        direct->vf7();
        Common_util_8227F428(&direct->sentValue, &field->current);
        if (create)
            return new NetFieldState(field->party, field, &field->current);
        auto* const message = new NetVarMsg_c(field, &field->current, direct->syncNumber, static_cast<int32_t>(peer));
        Common_util_823DF0A0(message, -1);
        NetVarMsg_util_82677D20(field, true);
        Common_util_8269B890(field->party, message, Common_util_8268C608(machine));
        return nullptr;
    }

    NetFieldOwnerValues* const values = owner ? owner->vf5() : nullptr;
    if (!values)
        return nullptr;
    if (NetVarMsg_c* const queued = ObjectFieldCodec_util_82677DA8(field, machine))
    {
        if (Class82116C18_EqualsArrayElement(&queued->fieldValue, &values->peerValues, peer))
            return nullptr;
        delete queued;
    }
    else if (WorldHook4_util_8267A460(&values->sentValues, peer, &values->peerValues, peer))
    {
        return nullptr;
    }
    values->vf7(peer);
    SharedVf0_util_helper_8267A338(&values->sentValues, peer, &values->peerValues, peer);
    if (create)
        return leaveOut ? nullptr : new NetFieldState(field->party, field, &values->peerValues, peer);
    auto* const message = new NetVarMsg_c(field, &values->peerValues, values->syncNumbers[peer], static_cast<int32_t>(peer));
    Common_util_823DF0A0(message, -1);
    NetVarMsg_util(field, peer, true);
    Common_util_8269B890(field->party, message, Common_util_8268C608(machine));
    return nullptr;
}

// 0x82679FD8
void Group82679FD8(NetField* field, NetMachine* machine, NetFieldState* value)
{
    NetFieldOwner* const owner = field->owner;
    const NetFieldValue* const source = value ? &value->fieldValue : &field->current;
    const uint32_t peer = machine->peerSlot;
    NetFieldValue copy{0, kAsMade, 0, 0};
    if (owner && owner->vf1())
    {
        NetFieldPeers* const peers = owner->vf1();
        Class82116C18_CopyCtor(&copy, source);
        peers->vf10(peer, &copy);
        if (!peers->vf23(peer, &field->current))
        {
            if (field->desc->bypassesDirtyList)
            {
                NetFieldBlock* const block = field->block;
                for (int i = 0; i < kNetPeers; ++i)
                {
                    block->updateWaits[i] = 0;
                    block->peersGetUpdates[i] = 1;
                }
                Group82679FD8_8267A238(field, static_cast<int32_t>(peer));
            }
            else
            {
                WorldHook4_util_82688688(field->party, field);
            }
        }
        Class82116C18_Dtor(&copy);
        return;
    }
    if (owner && owner->vf4())
    {
        Class82116C18_CopyCtor(&copy, source);
        Class821635CC_SetElement(&owner->vf4()->peerValues, peer, &copy);
        Class82116C18_Dtor(&copy);
        return;
    }
    if (owner && owner->vf5())
    {
        NetFieldOwnerValues* const values = owner->vf5();
        Class82116C18_CopyCtor(&copy, source);
        Class821635CC_SetElement(&values->sentValues, peer, &copy);
        Class821635CC_SetElement(&values->peerValues, peer, &copy);
        Class82116C18_Dtor(&copy);
    }
}

// 0x8267A238
void Group82679FD8_8267A238(NetField* field, int32_t peer)
{
    const NetFieldDesc* desc = field->desc;
    while (desc->parent)
        desc = desc->parent;
    for (; desc; desc = desc->next)
    {
        NetFieldBlock* const block = field->block;
        NetField* const sibling = desc->index < block->descs->fieldCount ? block->fields[desc->index] : nullptr;
        NetFieldOwner* const owner = sibling->owner;
        NetFieldPeers* const peers = owner ? owner->vf1() : nullptr;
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
void ObjectFieldCodec_util_826797F0(NetField* field, NetMachine* machine)
{
    NetFieldOwner* const owner = field->owner;
    const NetFieldValue* const initial = &field->desc->defaultValue;
    const uint32_t peer = machine->peerSlot;
    if (owner && owner->vf1())
    {
        NetFieldPeers* const peers = owner->vf1();
        if (peer >= kNetPeers)
            return;
        peers->vf8(peer);
        peers->vf10(peer, initial);
        peers->pendingPeers[peer / 8] &= static_cast<uint8_t>(~(1 << peer % 8));
        if (!Class82116C18_Equals(&field->current, initial))
            WorldHook4_util_82688688(field->party, field);
        return;
    }
    if (owner && owner->vf4())
    {
        NetFieldPending* const pending = owner->vf4();
        if (peer >= kNetPeers)
            return;
        pending->syncNumbers[peer] = 0;
        Class821635CC_SetElement(&pending->peerValues, peer, initial);
        return;
    }
    if (owner && owner->vf5())
    {
        NetFieldOwnerValues* const values = owner->vf5();
        if (peer >= kNetPeers)
            return;
        Class821635CC_SetElement(&values->peerValues, peer, initial);
        Class821635CC_SetElement(&values->sentValues, peer, initial);
        values->syncNumbers[peer] = 0;
        values->pendingPeers[peer / 8] &= static_cast<uint8_t>(~(1 << peer % 8));
    }
}

// 0x82679CF8
bool FWNetObjSpamMessage_util_82679CF8(NetField* field, NetMachine* machine, bool checkSync, uint8_t sync,
                                       const NetFieldValue* value)
{
    NetFieldOwner* const owner = field->owner;
    NetMachine* from = nullptr;
    uint8_t* last = nullptr;
    if (owner && owner->vf2())
    {
        from = owner->vf2()->machine;
        last = &owner->vf2()->lastSync;
    }
    else if (owner && owner->vf4())
    {
        NetFieldPending* const pending = owner->vf4();
        const uint32_t peer = machine->peerSlot;
        if (checkSync)
        {
            if (!SyncAhead(sync, pending->syncNumbers[peer]))
                return true;
            pending->syncNumbers[peer] = sync;
        }
        field->vf6(machine);
        if (!Class821635CC_ElementEquals(&pending->peerValues, peer, value))
        {
            field->vf2(machine);
            Class821635CC_SetElement(&pending->peerValues, peer, value);
            field->vf4(machine);
        }
        field->vf8(machine);
        return true;
    }
    else if (owner && owner->vf6())
    {
        from = owner->vf6()->machine;
        last = &owner->vf6()->lastSync;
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
    field->vf5();
    if (!Class82116C18_Equals(&field->current, value))
    {
        field->vf1();
        Common_util_8227F428(&field->current, value);
        field->vf3();
    }
    field->vf7();
    return true;
}
