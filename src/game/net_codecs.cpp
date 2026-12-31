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
bool NetFieldCodec::HandleMessage(NetVarMsg_c* message)
{
    NetField* const field = FindField(message->party, &message->scope, message->desc);
    if (!field)
        return scopeKind != 0;
    NetMachine* const machine = MultiplayerSession_FindMachineByPeer(field->party, message->peer);
    return NetField_ReceiveValue(field, machine, true, message->syncNumber, &message->fieldValue);
}

// 0x826B16A0
void NetFieldCodec::FindClassFieldDesc(MultiplayerSession*, uint32_t, uint32_t, NetFieldDesc** out)
{
    *out = nullptr;
}

// 0x826B0FA0
void MachineFieldCodec::PrepareFieldDescs(MultiplayerSession* party)
{
    party->MakeMachineFieldDescs();
    NetFieldBlockDesc* const descs = party->GetMachineFieldDescs();
    descs->AddFields();
    indexBits = IndexBits(descs->fieldCount);
}

// 0x826B1038
void MachineFieldCodec::RemakeFields(MultiplayerSession* party)
{
    for (const auto& [key, machine] : party->machines)
    {
        if (machine->fields)
            NetFieldBlock_Remake(machine->fields);
    }
}

// 0x826B10E8
void MachineFieldCodec::OnHostActivated(MultiplayerSession* party, NetMachine* machine)
{
    for (const auto& [key, other] : party->machines)
    {
        if (other->fields)
            other->fields->InitOwnerSides(machine);
    }
}

// 0x826B11B0
void MachineFieldCodec::OnHostMigration(MultiplayerSession* party, bool isDone)
{
    for (const auto& [key, machine] : party->machines)
    {
        if (machine->fields)
            machine->fields->OnHostMigration(isDone);
    }
}

// 0x826B1278. Each machine's block resets that machine's own state, whichever one was activated.
void MachineFieldCodec::OnMachineActivated(MultiplayerSession* party, NetMachine*)
{
    for (const auto& [key, machine] : party->machines)
    {
        if (machine->fields)
            NetFieldBlock_ResetForMachine(machine->fields, machine);
    }
}

// 0x826B1328
void MachineFieldCodec::OnMachineDropped(MultiplayerSession* party, NetMachine* machine)
{
    for (const auto& [key, other] : party->machines)
    {
        if (other->fields)
            NetFieldBlock_DropMachine(other->fields, machine);
    }
}

// 0x826B13E0
NetField* MachineFieldCodec::FindField(MultiplayerSession* party, const NetFieldScope* scope, const NetFieldDesc* desc)
{
    NetMachine* const machine = MultiplayerSession_FindMachineBySlot(party, static_cast<uint32_t>(scope->key));
    if (!machine || !machine->fields)
        return nullptr;
    NetFieldBlock* const block = machine->fields;
    if (desc->index >= block->descs->fieldCount)
        return nullptr;
    return block->fields[desc->index];
}

// 0x826B1468
void MachineFieldCodec::WriteFieldId(MultiplayerSession*, BitStream* stream, const NetFieldScope* scope, NetFieldDesc* desc)
{
    if (indexBits > 0)
        BitStream_WriteBits(stream, desc->index, indexBits);
    BitStream_WriteBits(stream, static_cast<uint32_t>(scope->key), 4);
}

// 0x826B14C8
void MachineFieldCodec::ReadFieldId(MultiplayerSession* party, BitStream* stream, NetFieldScope* scope, NetFieldDesc** desc)
{
    const uint32_t index = indexBits > 0 ? BitStream_ReadBitsOrZero(stream, indexBits) : 0;
    const NetFieldBlockDesc* const descs = party->GetMachineFieldDescs();
    *desc = index < descs->fieldCount ? descs->fields[index] : nullptr;
    scope->key = static_cast<int32_t>(BitStream_ReadBitsOrZero(stream, 4));
    scope->kind = 0;
}

// 0x826B15C0
std::string MachineFieldCodec::FormatScope(int32_t, const NetFieldScope* scope, MultiplayerSession*)
{
    std::ostringstream text;
    text << "Machine - slot id {" << static_cast<unsigned long>(scope->key) << "}";
    return text.str();
}

// 0x8267C1C8
void ObjectFieldCodec::PrepareFieldDescs(MultiplayerSession* party)
{
    for (NetObjectClass& objectClass : party->netObjects->classes)
    {
        objectClass.fieldDescs->AddFields();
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
void ObjectFieldCodec::RemakeFields(MultiplayerSession* party)
{
    for (const auto& [key, object] : party->netObjects->objects)
        NetFieldBlock_Remake(object->fields);
}

// 0x8267C390. A link that's up also gets the create of each local object that announces itself.
void ObjectFieldCodec::OnMachineActivated(MultiplayerSession* party, NetMachine* machine)
{
    for (const auto& [key, object] : party->netObjects->objects)
    {
        NetFieldBlock_ResetForMachine(object->fields, machine);
        if (!machine->IsRemoteMachine())
            continue;
        NetMachine* const link = machine->GetLink();
        NetFieldBlock* const block = object->fields;
        const bool local = block && block->owner && block->owner->IsLocalMachine();
        if (local && object->tellsLinks)
            NetObj_SendCreate(object, link);
    }
}

// 0x8267C4C8. Objects the machine owned pass to the host when it can take them, else they're destroyed.
void ObjectFieldCodec::OnMachineDropped(MultiplayerSession* party, NetMachine* machine)
{
    PartyNetObjects* const objects = party->netObjects;
    objects->isDroppingMachine = 1;
    std::vector<NetObjKey> doomed;
    for (const auto& [key, object] : objects->objects)
    {
        if (static_cast<int32_t>(machine->peerSlot) >= 0)
            object->createAcked[machine->peerSlot] = false;
        NetFieldBlock_DropMachine(object->fields, machine);
        if (machine->key != object->fields->owner->key)
            continue;
        if (!machine->IsRemoteMachine() || MultiplayerSession_IsEnding(party))
        {
            doomed.push_back(object->key);
            continue;
        }
        if (!object->CanPassToHost() || !MultiplayerSession_HasHost(party))
        {
            doomed.push_back(object->key);
            continue;
        }
        NetMachine* const host = MultiplayerSession_FindHost(party);
        if (host->key == machine->key)
        {
            doomed.push_back(object->key);
            continue;
        }
        if (host->IsLocalMachine())
        {
            NetObj_HandOver(object, host, true);
            continue;
        }
        NetMachine* const link = host->GetLink();
        if (link->linkState != 1)
        {
            doomed.push_back(object->key);
            continue;
        }
        NetFieldBlock_SetOwner(object->fields, link);
        NetFieldBlock_MakeOwnerSides(object->fields, false);
        NetObj_ClearDefaultOnlyChecks(object);
        PartyNetObjects_MarkForDestruction(objects, object);
    }
    party->netObjects->isDroppingMachine = 0;
    for (const NetObjKey& key : doomed)
    {
        MultiplayerObject* const object = PartyNetObjects_Find(party->netObjects, &key);
        if (!object)
            continue;
        if (object->objectClass->destroy)
            object->objectClass->destroy(object);
        else
            object->Destroy(1);
    }
}

// 0x8267C988
NetField* ObjectFieldCodec::FindField(MultiplayerSession* party, const NetFieldScope* scope, const NetFieldDesc* desc)
{
    NetObjKey key = kNoNetObjKey;
    NetObjID_FromPacked(&key, static_cast<uint32_t>(scope->key));
    MultiplayerObject* const object = PartyNetObjects_Find(party->netObjects, &key);
    if (!object)
        return nullptr;
    NetFieldBlock* const block = object->fields;
    if (desc->index >= block->descs->fieldCount)
        return nullptr;
    return block->fields[desc->index];
}

// 0x8267CB40
void ObjectFieldCodec::WriteFieldId(MultiplayerSession* party, BitStream* stream, const NetFieldScope* scope, NetFieldDesc* desc)
{
    if (indexBits > 0)
        BitStream_WriteBits(stream, desc->index, indexBits);
    NetObjKey key = kNoNetObjKey;
    NetObjID_FromPacked(&key, static_cast<uint32_t>(scope->key));
    NetObjID_WriteBits(&key, party, stream);
}

// 0x8267CBB8
void ObjectFieldCodec::ReadFieldId(MultiplayerSession* party, BitStream* stream, NetFieldScope* scope, NetFieldDesc** desc)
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
void ObjectFieldCodec::FindClassFieldDesc(MultiplayerSession* party, uint32_t type, uint32_t index, NetFieldDesc** out)
{
    const NetFieldBlockDesc* const descs = party->netObjects->classes.at(type).fieldDescs;
    *out = index < descs->fieldCount ? descs->fields[index] : nullptr;
}

// 0x8267CA38
std::string ObjectFieldCodec::FormatScope(int32_t, const NetFieldScope* scope, MultiplayerSession* party)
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
void NetFieldBlock_Remake(NetFieldBlock* block)
{
    if (block->descs)
    {
        const uint32_t count = block->descs->fieldCount;
        for (uint32_t i = 0; i < count; ++i)
        {
            if (i < block->descs->fieldCount && block->fields[i])
            {
                NetField_DeleteOwnerSide(block->fields[i]);
                if (i < block->descs->fieldCount)
                    block->fields[i] = nullptr;
            }
        }
    }
    block->InstallFields();
}

// 0x8267B468
void NetFieldBlock_ResetForMachine(NetFieldBlock* block, NetMachine* machine)
{
    const uint32_t count = block->descs->fieldCount;
    for (uint32_t i = 0; i < count; ++i)
    {
        if (i < block->descs->fieldCount && block->fields[i])
            NetField_ResetPeer(block->fields[i], machine);
    }
}

// 0x8267B4D8
void NetFieldBlock_DropMachine(NetFieldBlock* block, NetMachine* machine)
{
    const uint32_t count = block->descs->fieldCount;
    for (uint32_t i = 0; i < count; ++i)
    {
        if (i < block->descs->fieldCount && block->fields[i])
            NetField_DropMachine(block->fields[i], machine);
    }
}

// 0x82679A50
void NetField_DropMachine(NetField* field, NetMachine* machine)
{
    NetFieldOwner* const owner = field->owner;
    if (owner && owner->AsPeers())
    {
        NetField_DropQueuedMessageTo(field, machine);
        return;
    }
    if (owner && owner->AsDirect())
    {
        if (machine == owner->AsDirect()->machine)
        {
            NetField_DropQueuedMessageToOwner(field);
            NetField_DeleteOwnerSide(field);
        }
        return;
    }
    if (owner && owner->AsOwnerValues())
    {
        NetField_DropQueuedMessageTo(field, machine);
        return;
    }
    NetMachine* holder;
    if (owner && owner->AsPeersSource())
    {
        holder = owner->AsPeersSource()->machine;
    }
    else
    {
        if (!owner || owner->AsReceived() || !owner->AsOwnerValuesSource())
            return;
        holder = owner->AsOwnerValuesSource()->machine;
    }
    if (machine == holder)
        NetField_DeleteOwnerSide(field);
}

// 0x82680DB8
void PartyNetObjects_MarkForDestruction(PartyNetObjects* objects, MultiplayerObject* object)
{
    objects->objectsToDestroy[object] = SystemClock_GetInstance()->GetMilliseconds();
}

// 0x8268BC28
bool MultiplayerSession_IsEnding(MultiplayerSession* party)
{
    return party->state == 7 || party->state == 6;
}
