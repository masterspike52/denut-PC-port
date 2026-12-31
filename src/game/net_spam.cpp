#include <algorithm>
#include <cmath>
#include <cstdint>
#include <sstream>
#include <string>
#include <vector>

#include "core/bit_stream.h"
#include "game/multiplayer.h"
#include "game/net_message.h"

namespace
{
constexpr uint32_t kSpamBytes = 1024;
constexpr uint32_t kSpamSendBytes = 900; // a message goes once it holds more
constexpr uint32_t kSendWhole = 3;       // a NetFieldPeers' updateCounts for a field that must be sent whole
constexpr uint64_t kSentValue = 50;      // what a sent object's value in a NetPriorityTable entry becomes

// unk_82D89220: the first 48 Fibonacci numbers.
constexpr uint32_t kFibonacci[48] = {
    0,         1,         1,         2,         3,         5,          8,          13,
    21,        34,        55,        89,        144,       233,        377,        610,
    987,       1597,      2584,      4181,      6765,      10946,      17711,      28657,
    46368,     75025,     121393,    196418,    317811,    514229,     832040,     1346269,
    2178309,   3524578,   5702887,   9227465,   14930352,  24157817,   39088169,   63245986,
    102334155, 165580141, 267914296, 433494437, 701408733, 1134903170, 1836311903, 2971215073,
};

// Inlined on the Xbox: how many updates the peer skips before its next one; for -1 every peer, and one at 0 is
// marked to get it.
void SetWait(NetFieldBlock* block, int32_t peer, uint32_t wait)
{
    if (peer != -1)
    {
        block->updateWaits[peer] = wait;
        return;
    }
    for (int32_t i = 0; i < kNetPeers; ++i)
    {
        block->updateWaits[i] = wait;
        if (!wait)
            block->peersGetUpdates[i] = 1;
    }
}

NetField* FieldAt(const NetFieldBlock* block, uint32_t index)
{
    return index < block->descs->fieldCount ? block->fields[index] : nullptr;
}

NetFieldPeers* PeersOf(const NetField* field)
{
    return field->owner ? field->owner->AsPeers() : nullptr;
}

uint32_t BitPosition(const BitStream* stream)
{
    return 8 * stream->byteOffset + stream->bitOffset;
}
} // namespace

FWNetObjSpamMessage_Var::FWNetObjSpamMessage_Var(const NetObjKey& key, uint32_t index, const NetFieldValue* value,
                                                 uint32_t bits)
    : key(key), fieldIndex(index), bitCount(bits)
{
    NetFieldValue_InitCopy(&fieldValue, value);
}

FWNetObjSpamMessage_Var::FWNetObjSpamMessage_Var(const FWNetObjSpamMessage_Var& other)
    : key(other.key), fieldIndex(other.fieldIndex), bitCount(other.bitCount)
{
    NetFieldValue_InitCopy(&fieldValue, &other.fieldValue);
}

FWNetObjSpamMessage_Var::~FWNetObjSpamMessage_Var()
{
    NetFieldValue_Destroy(&fieldValue);
}

// 0x826AEB40. n is one when 5n^2 - 4 or 5n^2 + 4 is a square, taken through a float root.
bool Math_IsFibonacci(uint32_t value)
{
    if (!value)
        return false;
    const uint64_t square = 5 * static_cast<uint64_t>(value) * value;
    const auto isSquare = [](uint64_t n) {
        const auto root = static_cast<uint64_t>(static_cast<int64_t>(std::sqrt(static_cast<float>(n))));
        return root * root == n;
    };
    return isSquare(square - 4) || isSquare(square + 4);
}

// 0x82686980
FWNetObjSpamMessage_c::FWNetObjSpamMessage_c(NetMachine* link)
    : link(link), stream{0, 0, updates, kSpamBytes, updates, kSpamBytes}
{
}

// 0x826C1668, shared
FWNetObjSpamMessage_c::~FWNetObjSpamMessage_c() = default;

// 0x823FDB68
int32_t FWNetObjSpamMessage_c::GetType()
{
    return 14;
}

// 0x8267E860. The byte count in 11 bits, then the bytes.
void FWNetObjSpamMessage_c::WriteFields(BitStream* stream)
{
    byteCount = (this->stream.bitOffset != 0) + this->stream.byteOffset;
    BitStream_WriteBits(stream, byteCount, 11);
    for (uint32_t i = 0; i < byteCount; ++i)
        BitStream_WriteBits(stream, updates[i], 8);
}

// 0x8267EBB0
void FWNetObjSpamMessage_c::ReadFields(BitStream* stream)
{
    byteCount = BitStream_ReadBitsOrZero(stream, 11);
    for (uint32_t i = 0; i < byteCount; ++i)
        BitStream_WriteBits(&this->stream, BitStream_ReadBitsOrZero(stream, 8) & 0xFF, 8);
    this->stream.bitOffset = 0;
    this->stream.byteOffset = 0;
}

// 0x8267E8D8
std::string FWNetObjSpamMessage_c::FormatMessageText(int32_t asHtml)
{
    std::ostringstream text;
    std::vector<FWNetObjSpamMessage_Var> vars;
    PartyNetObjects* const objects = party->netObjects;
    FWNetObjSpamMessage_ReadVars(this, &vars);
    text << "FWNetObjSpamMessage_c - size {" << static_cast<unsigned long>(byteCount) << " bytes}, var updates {"
         << static_cast<unsigned long>(vars.size()) << "}, ";
    for (const FWNetObjSpamMessage_Var& var : vars)
    {
        const NetFieldBlockDesc* const descs = objects->classes.at(var.key.classId).fieldDescs;
        NetFieldDesc* const desc = var.fieldIndex < descs->fieldCount ? descs->fields[var.fieldIndex] : nullptr;
        const std::string value = desc->FormatValue(asHtml, &var.fieldValue);
        const std::string key = NetObjID_ToStringWithMachineName(&var.key, (asHtml & 0xFF) != 0, party);
        text << "\n var - NetObj {" << key << "}, def id {\"" << desc->name << "\", "
             << static_cast<unsigned long>(var.fieldIndex) << "}, value bits {" << static_cast<unsigned long>(var.bitCount)
             << "}, " << value;
    }
    return text.str();
}

// 0x8267EC80
bool FWNetObjSpamMessage_c::HandleForParty()
{
    std::vector<FWNetObjSpamMessage_Var> vars;
    if (NetMachine* const machine = MultiplayerSession_FindMachineByPeer(party, peer))
    {
        FWNetObjSpamMessage_ReadVars(this, &vars);
        FWNetObjSpamMessage_ApplyVars(&vars, machine);
    }
    return true;
}

// 0x826BF250
NetMessage* FWNetObjSpamMessage_c_Create()
{
    return new FWNetObjSpamMessage_c;
}

// 0x8267DF00. Each object's class and machine slot only follow a set bit once one was read.
void FWNetObjSpamMessage_ReadVars(FWNetObjSpamMessage_c* message, std::vector<FWNetObjSpamMessage_Var>* out)
{
    MultiplayerSession* const party = message->party;
    BitStream* const stream = &message->stream;
    stream->bitOffset = 0;
    stream->byteOffset = 0;
    uint32_t classId = 0;
    uint32_t machine = 0;
    uint32_t index = 0;
    do
    {
        if (!index || BitStream_ReadBitsOrZero(stream, 1))
            classId = NetClassId_Read(stream);
        if (!index || BitStream_ReadBitsOrZero(stream, 1))
            machine = BitStream_ReadBitsOrZero(stream, 4);
        const NetObjectClass& objectClass = party->netObjects->classes.at(classId);
        const auto id = static_cast<uint16_t>(BitStream_ReadBitsOrZero(stream, objectClass.idBits));
        const NetObjKey key{static_cast<uint16_t>(machine), static_cast<uint16_t>(classId), id, 0xDE, 1};
        const NetFieldBlockDesc* const descs = objectClass.fieldDescs;
        for (uint32_t i = 0; i < descs->fieldCount; ++i)
        {
            NetFieldDesc* const root = descs->fields[i];
            if (!root->bypassesDirtyList || root->parent || !BitStream_ReadBitsOrZero(stream, 1))
                continue;
            for (NetFieldDesc* desc = root; desc; desc = desc->next)
            {
                NetFieldValue value{0, 9, 0, 0};
                const uint32_t start = BitPosition(stream);
                desc->ReadValue(party, stream, &value);
                out->emplace_back(key, desc->index, &value, BitPosition(stream) - start);
                NetFieldValue_Destroy(&value);
            }
        }
        ++index;
    } while ((stream->bitOffset != 0) + stream->byteOffset != message->byteCount);
    stream->bitOffset = 0;
    stream->byteOffset = 0;
}

// 0x8267ECF8
void FWNetObjSpamMessage_ApplyVars(const std::vector<FWNetObjSpamMessage_Var>* vars, NetMachine* machine)
{
    for (const FWNetObjSpamMessage_Var& var : *vars)
    {
        MultiplayerObject* const object = PartyNetObjects_Find(machine->party->netObjects, &var.key);
        if (!object)
            continue;
        const auto* const block = reinterpret_cast<NetFieldBlock*>(object->GetFields());
        if (block)
            NetField_ReceiveValue(FieldAt(block, var.fieldIndex), machine, false, 0, &var.fieldValue);
    }
}

// 0x8267CD50. The Xbox reads the field's owner without checking there is a field.
bool NetObj_CanSendFieldToLink(MultiplayerObject* object, NetField* field, NetMachine* link)
{
    if (!NetObj_IsLocal(object))
    {
        NetFieldOwner* const owner = field->owner;
        if (!owner || !owner->AsDirect())
            return false;
    }
    return object->createAcked[link->peerSlot];
}

// 0x8267E328. A root field goes when the count of its updates for the peer, with the ones skipped, is a Fibonacci
// number or a multiple of its period; the peer then skips updates until the nearest next one.
bool FWNetObjSpamMessage_WriteObject(FWNetObjSpamMessage_c* message, MultiplayerSession* party, MultiplayerObject* object)
{
    auto* const block = reinterpret_cast<NetFieldBlock*>(object->GetFields());
    const NetFieldBlockDesc* const descs = block->descs;
    const uint32_t peer = message->link->peerSlot;
    if (!block->peersGetUpdates[peer])
        return false;
    if (block->updateWaits[peer])
    {
        const uint32_t wait = block->updateWaits[peer] - 1;
        ++block->skippedUpdates[peer];
        SetWait(block, static_cast<int32_t>(peer), wait);
        return false;
    }
    BitStream* const stream = &message->stream;
    const uint32_t classId = object->key.classId;
    if (message->objectCount)
    {
        const bool changed = classId != message->lastClass;
        BitStream_WriteBits(stream, changed, 1);
        if (changed)
            NetClassId_Write(classId, stream);
    }
    else
    {
        NetClassId_Write(classId, stream);
    }
    message->lastClass = classId;
    const uint32_t machine = object->key.machineSlot;
    if (message->objectCount)
    {
        const bool changed = machine != message->lastMachine;
        BitStream_WriteBits(stream, changed, 1);
        if (changed)
            BitStream_WriteBits(stream, machine, 4);
    }
    else
    {
        BitStream_WriteBits(stream, machine, 4);
    }
    message->lastMachine = machine;
    BitStream_WriteBits(stream, object->key.index, party->netObjects->classes.at(classId).idBits);
    uint32_t wait = 0xFFFFFFFF;
    const uint32_t skipped = block->skippedUpdates[peer];
    for (uint32_t i = 0; i < descs->fieldCount; ++i)
    {
        NetFieldDesc* const root = descs->fields[i];
        if (!root->bypassesDirtyList || root->parent)
            continue;
        NetFieldPeers* const rootPeers = PeersOf(FieldAt(block, i));
        const uint32_t updates = rootPeers->updateCounts[peer];
        const uint32_t count = (updates == kSendWhole ? 0 : skipped) + updates;
        bool send = false;
        if (count)
            send = root->hasFixedPeriod && count >= root->period ? count % root->period == 0 : Math_IsFibonacci(count);
        BitStream_WriteBits(stream, send, 1);
        for (NetFieldDesc* desc = root; desc; desc = desc->next)
        {
            NetField* const field = FieldAt(block, desc->index);
            if (updates)
                PeersOf(field)->updateCounts[peer] += skipped ? skipped + 1 : 1;
            const uint32_t now = rootPeers->updateCounts[peer];
            if (now)
            {
                if (root->hasFixedPeriod && now >= root->period)
                {
                    wait = root->period - now % root->period;
                }
                else
                {
                    // The Xbox reads past the table for a count over its last number.
                    const uint32_t next = *std::lower_bound(std::begin(kFibonacci), std::end(kFibonacci), now);
                    if (wait >= next - now)
                        wait = next - now;
                }
            }
            if (send)
            {
                desc->WriteValue(party, stream, &field->current);
                PeersOf(field)->SetPeerValue(peer, &field->current);
            }
        }
    }
    message->hasUpdates = 1;
    ++message->objectCount;
    block->skippedUpdates[peer] = 0;
    SetWait(block, static_cast<int32_t>(peer), wait);
    return true;
}

// 0x8269F678
bool NetPriorityTable_IsChosenToSend(NetPriorityTable* table, MultiplayerObject* object, NetMachine* link)
{
    const auto entry = table->links.find(link);
    if (entry == table->links.end())
        return false;
    const auto found = entry->second.priorities.find(object);
    if (found == entry->second.priorities.end())
        return false;
    if (found->second > entry->second.sendThreshold)
        return true;
    return found->second == entry->second.sendThreshold && entry->second.thresholdCount > 0;
}

// 0x8269F8A0. The Xbox traps when the entry lacks the object.
void NetPriorityTable_ResetObjectPriority(NetPriorityTable* table, MultiplayerObject* object, NetMachine* link, bool sent)
{
    const auto entry = table->links.find(link);
    if (entry == table->links.end())
        return;
    uint64_t& value = entry->second.priorities.at(object);
    if (sent && value == entry->second.sendThreshold)
        --entry->second.thresholdCount;
    value = kSentValue;
}

// 0x8267DCB8
void NetMachine_SendStateUpdates(NetMachine* link)
{
    MultiplayerSession* const party = link->party;
    PartyNetObjects* const objects = party->netObjects;
    NetMachine* const owner = link->GetLink();
    if (objects->stateSenders.empty())
        return;
    auto* message = new FWNetObjSpamMessage_c(link);
    for (const auto& [key, object] : objects->stateSenders)
    {
        if (!object->ShouldSendUpdateTo(link) ||
            !NetPriorityTable_IsChosenToSend(NetPriorityTable_GetInstance(), object, owner))
            continue;
        if (!message)
            message = new FWNetObjSpamMessage_c(link);
        if (NetObj_CanSendFieldToLink(object, nullptr, link))
        {
            const bool sent = FWNetObjSpamMessage_WriteObject(message, party, object);
            NetPriorityTable_ResetObjectPriority(NetPriorityTable_GetInstance(), object, owner, sent);
        }
        if ((message->stream.bitOffset != 0) + message->stream.byteOffset > kSpamSendBytes)
        {
            MultiplayerSession_SendMessage(party, message, NetMachine_GetPeer(link));
            message = nullptr;
        }
    }
    if (!message)
        return;
    if (message->hasUpdates)
        MultiplayerSession_SendMessage(party, message, NetMachine_GetPeer(link));
    else
        delete message;
}
