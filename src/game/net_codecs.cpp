#include <sstream>
#include <vector>

#include "core/bit_stream.h"
#include "core/memory.h"
#include "core/system_clock.h"
#include "game/multiplayer.h"
#include "game/net_message.h"

namespace
{
// The bits a description's index takes among the count; none for one.
int32_t IndexBits(uint32_t count)
{
    int32_t bits = 0;
    for (uint32_t value = count - 1; value; value >>= 1)
        ++bits;
    return bits;
}
} // namespace

uint32_t PackedKey(const NetObjKey& key)
{
    if (key.isValid)
        return ((static_cast<uint32_t>(key.classId) << 4 | key.machineSlot) << 9) | key.index;
    return g_currentNetworkSettings->noClass << 13;
}

void* PartyNetObjects::operator new(size_t size) noexcept
{
    return Mem_Alloc(static_cast<uint32_t>(size));
}

// 0x82680458 is the deleting form of the defaulted destructor, freeing through this.
void PartyNetObjects::operator delete(void* block)
{
    Mem_Free(block);
}

void* NetFieldCodec::operator new(size_t size) noexcept
{
    return Mem_Alloc(static_cast<uint32_t>(size));
}

void NetFieldCodec::operator delete(void* block)
{
    Mem_Free(block);
}

// 0x826C19F8. Without the field, the objects' codec lets the message go and the machines' keeps it.
bool NetFieldCodec::vf8(NetVarMsg_c* message)
{
    NetField* const field = vf9(message->party, &message->scope, message->desc);
    if (!field)
        return scopeKind != 0;
    NetMachine* const machine = Common_util_8268C338(field->party, message->peer);
    return FWNetObjSpamMessage_util_82679CF8(field, machine, true, message->syncNumber, &message->fieldValue);
}

// 0x826B16A0
void NetFieldCodec::vf12(MultiplayerSession*, uint32_t, uint32_t, NetFieldDesc** out)
{
    *out = nullptr;
}

// 0x826B0FA0
void MachineFieldCodec::vf1(MultiplayerSession* party)
{
    party->vf16();
    NetFieldBlockDesc* const descs = party->vf17();
    descs->vf1();
    indexBits = IndexBits(descs->fieldCount);
}

// 0x826B1038
void MachineFieldCodec::vf2(MultiplayerSession* party)
{
    for (const auto& [key, machine] : party->machines)
    {
        if (machine->fields)
            ObjectFieldCodec_util_8267B3C8(machine->fields);
    }
}

// 0x826B10E8
void MachineFieldCodec::vf3(MultiplayerSession* party, NetMachine* machine)
{
    for (const auto& [key, other] : party->machines)
    {
        if (other->fields)
            other->fields->vf3(machine);
    }
}

// 0x826B11B0
void MachineFieldCodec::vf4(MultiplayerSession* party, bool isDone)
{
    for (const auto& [key, machine] : party->machines)
    {
        if (machine->fields)
            machine->fields->vf4(isDone);
    }
}

// 0x826B1278. Each machine's block resets that machine's own state, whichever one was activated.
void MachineFieldCodec::vf6(MultiplayerSession* party, NetMachine*)
{
    for (const auto& [key, machine] : party->machines)
    {
        if (machine->fields)
            ObjectFieldCodec_util_8267B468(machine->fields, machine);
    }
}

// 0x826B1328
void MachineFieldCodec::vf7(MultiplayerSession* party, NetMachine* machine)
{
    for (const auto& [key, other] : party->machines)
    {
        if (other->fields)
            ObjectFieldCodec_util_8267B4D8(other->fields, machine);
    }
}

// 0x826B13E0
NetField* MachineFieldCodec::vf9(MultiplayerSession* party, const NetFieldScope* scope, const NetFieldDesc* desc)
{
    NetMachine* const machine = Common_util_8268C498(party, static_cast<uint32_t>(scope->key));
    if (!machine || !machine->fields)
        return nullptr;
    NetFieldBlock* const block = machine->fields;
    if (desc->index >= block->descs->fieldCount)
        return nullptr;
    return block->fields[desc->index];
}

// 0x826B1468
void MachineFieldCodec::vf10(MultiplayerSession*, BitStream* stream, const NetFieldScope* scope, NetFieldDesc* desc)
{
    if (indexBits > 0)
        BitStream_WriteBits(stream, desc->index, indexBits);
    BitStream_WriteBits(stream, static_cast<uint32_t>(scope->key), 4);
}

// 0x826B14C8
void MachineFieldCodec::vf11(MultiplayerSession* party, BitStream* stream, NetFieldScope* scope, NetFieldDesc** desc)
{
    const uint32_t index = indexBits > 0 ? BitStream_ReadBitsOrZero(stream, indexBits) : 0;
    const NetFieldBlockDesc* const descs = party->vf17();
    *desc = index < descs->fieldCount ? descs->fields[index] : nullptr;
    scope->key = static_cast<int32_t>(BitStream_ReadBitsOrZero(stream, 4));
    scope->kind = 0;
}

// 0x826B15C0
std::string MachineFieldCodec::vf13(int32_t, const NetFieldScope* scope, MultiplayerSession*)
{
    std::ostringstream text;
    text << "Machine - slot id {" << static_cast<unsigned long>(scope->key) << "}";
    return text.str();
}

// 0x8267C1C8
void ObjectFieldCodec::vf1(MultiplayerSession* party)
{
    for (NetObjectClass& objectClass : party->netObjects->classes)
    {
        objectClass.fieldDescs->vf1();
        const uint32_t count = objectClass.fieldDescs->fieldCount;
        if (count)
        {
            const int32_t bits = IndexBits(count);
            if (bits > indexBits)
                indexBits = bits;
        }
    }
}

// 0x8267C2E0
void ObjectFieldCodec::vf2(MultiplayerSession* party)
{
    for (const auto& [key, object] : party->netObjects->objects)
        ObjectFieldCodec_util_8267B3C8(object->fields);
}

// 0x8267C390. A link that's up also gets the create of each local object that announces itself.
void ObjectFieldCodec::vf6(MultiplayerSession* party, NetMachine* machine)
{
    for (const auto& [key, object] : party->netObjects->objects)
    {
        ObjectFieldCodec_util_8267B468(object->fields, machine);
        if (!machine->vf5())
            continue;
        NetMachine* const link = machine->vf3();
        NetFieldBlock* const block = object->fields;
        const bool local = block && block->owner && block->owner->vf4();
        if (local && object->tellsLinks)
            ObjectFieldCodec_util_8267CDE8(object, link);
    }
}

// 0x8267C4C8. Objects the machine owned pass to the host when it can take them, else they're destroyed.
void ObjectFieldCodec::vf7(MultiplayerSession* party, NetMachine* machine)
{
    PartyNetObjects* const objects = party->netObjects;
    objects->isDroppingMachine = 1;
    std::vector<NetObjKey> doomed;
    for (const auto& [key, object] : objects->objects)
    {
        if (static_cast<int32_t>(machine->peerSlot) >= 0)
            object->createAcked[machine->peerSlot] = false;
        ObjectFieldCodec_util_8267B4D8(object->fields, machine);
        if (machine->key != object->fields->owner->key)
            continue;
        if (!machine->vf5() || ObjectFieldCodec_vf7_helper_8268BC28(party))
        {
            doomed.push_back(object->key);
            continue;
        }
        if (!object->vf5() || !Common_util_8268C768(party))
        {
            doomed.push_back(object->key);
            continue;
        }
        NetMachine* const host = Common_util_8268C6B8(party);
        if (host->key == machine->key)
        {
            doomed.push_back(object->key);
            continue;
        }
        if (host->vf4())
        {
            Common_util_8267F340(object, host, true);
            continue;
        }
        NetMachine* const link = host->vf3();
        if (link->linkState != 1)
        {
            doomed.push_back(object->key);
            continue;
        }
        ObjectFieldCodec_util_8267B5B8(object->fields, link);
        ObjectFieldCodec_util_8267B548(object->fields, false);
        ObjectFieldCodec_util_8267F490(object);
        ObjectFieldCodec_vf7_helper(objects, object);
    }
    party->netObjects->isDroppingMachine = 0;
    for (const NetObjKey& key : doomed)
    {
        MultiplayerObject* const object = Class821638AC_FindNetObj(party->netObjects, &key);
        if (!object)
            continue;
        if (object->objectClass->destroy)
            object->objectClass->destroy(object);
        else
            object->vf0(1);
    }
}

// 0x8267C988
NetField* ObjectFieldCodec::vf9(MultiplayerSession* party, const NetFieldScope* scope, const NetFieldDesc* desc)
{
    NetObjKey key = kNoNetObjKey;
    NetObjID_FromPacked(&key, static_cast<uint32_t>(scope->key));
    MultiplayerObject* const object = Class821638AC_FindNetObj(party->netObjects, &key);
    if (!object)
        return nullptr;
    NetFieldBlock* const block = object->fields;
    if (desc->index >= block->descs->fieldCount)
        return nullptr;
    return block->fields[desc->index];
}

// 0x8267CB40
void ObjectFieldCodec::vf10(MultiplayerSession* party, BitStream* stream, const NetFieldScope* scope, NetFieldDesc* desc)
{
    if (indexBits > 0)
        BitStream_WriteBits(stream, desc->index, indexBits);
    NetObjKey key = kNoNetObjKey;
    NetObjID_FromPacked(&key, static_cast<uint32_t>(scope->key));
    NetObjID_WriteBits(&key, party, stream);
}

// 0x8267CBB8
void ObjectFieldCodec::vf11(MultiplayerSession* party, BitStream* stream, NetFieldScope* scope, NetFieldDesc** desc)
{
    const uint32_t index = indexBits > 0 ? BitStream_ReadBitsOrZero(stream, indexBits) : 0;
    NetObjKey key = kNoNetObjKey;
    NetObjID_ReadBits(&key, party, stream);
    scope->key = static_cast<int32_t>(PackedKey(key));
    scope->kind = 1;
    const NetFieldBlockDesc* const descs = party->netObjects->classes.at(key.classId).fieldDescs;
    *desc = index < descs->fieldCount ? descs->fields[index] : nullptr;
}

// 0x8267CCE0
void ObjectFieldCodec::vf12(MultiplayerSession* party, uint32_t type, uint32_t index, NetFieldDesc** out)
{
    const NetFieldBlockDesc* const descs = party->netObjects->classes.at(type).fieldDescs;
    *out = index < descs->fieldCount ? descs->fields[index] : nullptr;
}

// 0x8267CA38
std::string ObjectFieldCodec::vf13(int32_t, const NetFieldScope* scope, MultiplayerSession* party)
{
    NetObjKey key = kNoNetObjKey;
    NetObjID_FromPacked(&key, static_cast<uint32_t>(scope->key));
    const NetObjectClass& objectClass = party->netObjects->classes.at(key.classId);
    std::ostringstream text;
    text << "NetObj - creator {" << static_cast<unsigned long>(key.machineSlot) << "}, type {"
         << static_cast<unsigned long>(key.classId) << "}, " << objectClass.name << "}, id {"
         << static_cast<unsigned long>(key.index) << "}";
    return text.str();
}

// 0x8268EED0
void NetObjID_FromPacked(NetObjKey* key, uint32_t packed)
{
    const auto type = static_cast<uint16_t>((packed >> 13) & 0x1F);
    key->index = static_cast<uint16_t>(packed & 0x1FF);
    key->machineSlot = static_cast<uint16_t>((packed >> 9) & 0xF);
    key->classId = type;
    if (type == g_currentNetworkSettings->noClass)
    {
        key->isValid = 0;
        key->machineSlot = 0x8000;
        key->classId = 0x8000;
        key->index = 0x8000;
    }
    else
    {
        key->isValid = 1;
    }
}

// 0x8267B3C8
void ObjectFieldCodec_util_8267B3C8(NetFieldBlock* block)
{
    if (block->descs)
    {
        const uint32_t count = block->descs->fieldCount;
        for (uint32_t i = 0; i < count; ++i)
        {
            if (i < block->descs->fieldCount && block->fields[i])
            {
                ObjectFieldCodec_shared(block->fields[i]);
                if (i < block->descs->fieldCount)
                    block->fields[i] = nullptr;
            }
        }
    }
    block->vf2();
}

// 0x8267B468
void ObjectFieldCodec_util_8267B468(NetFieldBlock* block, NetMachine* machine)
{
    const uint32_t count = block->descs->fieldCount;
    for (uint32_t i = 0; i < count; ++i)
    {
        if (i < block->descs->fieldCount && block->fields[i])
            ObjectFieldCodec_util_826797F0(block->fields[i], machine);
    }
}

// 0x8267B4D8
void ObjectFieldCodec_util_8267B4D8(NetFieldBlock* block, NetMachine* machine)
{
    const uint32_t count = block->descs->fieldCount;
    for (uint32_t i = 0; i < count; ++i)
    {
        if (i < block->descs->fieldCount && block->fields[i])
            ObjectFieldCodec_util_helper_82679A50(block->fields[i], machine);
    }
}

// 0x82679A50
void ObjectFieldCodec_util_helper_82679A50(NetField* field, NetMachine* machine)
{
    NetFieldOwner* const owner = field->owner;
    if (owner && owner->vf1())
    {
        ObjectFieldCodec_util_82677FF8(field, machine);
        return;
    }
    if (owner && owner->vf3())
    {
        if (machine == owner->vf3()->machine)
        {
            ObjectFieldCodec_util_826780A8(field);
            ObjectFieldCodec_shared(field);
        }
        return;
    }
    if (owner && owner->vf5())
    {
        ObjectFieldCodec_util_82677FF8(field, machine);
        return;
    }
    NetMachine* holder;
    if (owner && owner->vf2())
    {
        holder = owner->vf2()->machine;
    }
    else
    {
        if (!owner || owner->vf4() || !owner->vf6())
            return;
        holder = owner->vf6()->machine;
    }
    if (machine == holder)
        ObjectFieldCodec_shared(field);
}

// 0x82680DB8
void ObjectFieldCodec_vf7_helper(PartyNetObjects* objects, MultiplayerObject* object)
{
    objects->objectsToDestroy[object] = SystemClock_GetInstance()->GetMilliseconds();
}

// 0x8268BC28
bool ObjectFieldCodec_vf7_helper_8268BC28(MultiplayerSession* party)
{
    return party->state == 7 || party->state == 6;
}
