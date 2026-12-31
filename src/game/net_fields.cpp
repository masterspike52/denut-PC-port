#include <cstring>

#include "core/caff.h"
#include "core/memory.h"
#include "game/multiplayer.h"
#include "game/net_defs.h"

void* NetFieldBlock::operator new(size_t size) noexcept
{
    return Mem_Alloc(static_cast<uint32_t>(size));
}

void NetFieldBlock::operator delete(void* block)
{
    Mem_Free(block);
}

// 0x8267B268, the deleting destructor
// 0x8267B2D8, its body
NetFieldBlock::~NetFieldBlock()
{
    if (fields)
    {
        Mem_Free(fields);
        fields = nullptr;
    }
}

// 0x82677628
NetField::NetField(uint32_t bytes)
    : current{0, 7, 0, bytes}, scope(nullptr), desc(nullptr), block(nullptr), owner(nullptr), checksDefaultOnly(0), unk25{},
      party(nullptr), skipsDirtyPass(0), unk2D{}, nextDirty(nullptr), previousDirty(nullptr)
{
    if (bytes > 4)
    {
        void* const array = Mem_Alloc(bytes);
        std::memset(array, 0, bytes);
        current.contents = Caff_Address(array);
    }
}

// 0x826775D0 is the deleting form: the destructor and Mem_Free.
// 0x826776D0. Unlike NetField_DeleteOwnerSide, it checks for a party and leaves checksDefaultOnly alone.
NetField::~NetField()
{
    NetFieldOwner* const owner = this->owner;
    if (owner && owner->AsPeers())
    {
        if (party)
        {
            for (const auto& [key, machine] : party->machines)
                NetField_DropQueuedMessageTo(this, machine);
        }
    }
    else if (owner && owner->AsDirect())
    {
        NetField_DropQueuedMessageToOwner(this);
    }
    else if (owner && owner->AsOwnerValues())
    {
        if (party)
        {
            for (const auto& [key, machine] : party->machines)
                NetField_DropQueuedMessageTo(this, machine);
        }
    }
    if (party)
        MultiplayerSession_RemoveDirtyField(party, this);
    delete this->owner;
    this->owner = nullptr;
    NetFieldValue_Destroy(&current);
}

// 0x824BE980
void NetBytesField::CopyByteRangeForMachine(uint8_t* out, uint32_t offset, uint32_t size, const NetMachine* machine)
{
    std::memcpy(out, NetField_GetBytesForMachine(this, machine) + offset, size);
}

// 0x824BEFD8
void NetBytesField::CopyLocalByteRange(uint8_t* out, uint32_t offset, uint32_t size)
{
    std::memcpy(out, NetField_GetBytesForLocalMachine(this) + offset, size);
}

template <uint32_t Bytes>
NetBytesFieldOf<Bytes>::~NetBytesFieldOf() = default;

template <uint32_t Bytes>
void NetBytesFieldOf<Bytes>::CopyBytesForMachine(uint8_t* out, NetMachine* machine)
{
    CopyByteRangeForMachine(out, 0, Bytes, machine);
}

template <uint32_t Bytes>
void NetBytesFieldOf<Bytes>::CopyLocalBytes(void* out)
{
    CopyLocalByteRange(static_cast<uint8_t*>(out), 0, Bytes);
}

template <uint32_t Bytes>
NetBytesMember<Bytes>::~NetBytesMember() = default;

// The instances' Xbox functions; a member's destructor thunk from its 0x38 sub-object has its own line.
template NetBytesFieldOf<1>::~NetBytesFieldOf();               // 0x8235EB68
template void NetBytesFieldOf<1>::CopyBytesForMachine(uint8_t*, NetMachine*); // 0x82362298
template void NetBytesFieldOf<1>::CopyLocalBytes(void*);                 // 0x824BCA60
// 0x8235FBD8, NetBytesMember<1>'s from its 0x38 sub-object
template NetBytesMember<1>::~NetBytesMember();                  // 0x8235EB00
template NetBytesFieldOf<25>::~NetBytesFieldOf();               // 0x82362328
template void NetBytesFieldOf<25>::CopyBytesForMachine(uint8_t*, NetMachine*); // 0x82362380
template void NetBytesFieldOf<25>::CopyLocalBytes(void*);                 // 0x823623A0
// 0x82362320, NetBytesMember<25>'s from its 0x38 sub-object
template NetBytesMember<25>::~NetBytesMember();                 // 0x823622B8
template NetBytesFieldOf<8>::~NetBytesFieldOf();                // 0x823608B0
template void NetBytesFieldOf<8>::CopyBytesForMachine(uint8_t*, NetMachine*);  // 0x82360908
template void NetBytesFieldOf<8>::CopyLocalBytes(void*);                  // 0x82360928
template NetBytesFieldOf<16>::~NetBytesFieldOf();               // 0x82360940
template void NetBytesFieldOf<16>::CopyBytesForMachine(uint8_t*, NetMachine*); // 0x82360998
template void NetBytesFieldOf<16>::CopyLocalBytes(void*);                 // 0x823609B8
template NetBytesFieldOf<5>::~NetBytesFieldOf();                // 0x824BFC98
template void NetBytesFieldOf<5>::CopyBytesForMachine(uint8_t*, NetMachine*);  // 0x824BE9B8
template void NetBytesFieldOf<5>::CopyLocalBytes(void*);                  // 0x824BE968
template NetBytesFieldOf<64>::~NetBytesFieldOf();               // 0x824C0FE0
template void NetBytesFieldOf<64>::CopyBytesForMachine(uint8_t*, NetMachine*); // 0x824C1038
template void NetBytesFieldOf<64>::CopyLocalBytes(void*);                 // 0x824C1058
template NetBytesFieldOf<62>::~NetBytesFieldOf();               // 0x8235A308
template void NetBytesFieldOf<62>::CopyBytesForMachine(uint8_t*, NetMachine*); // 0x8235C568
template void NetBytesFieldOf<62>::CopyLocalBytes(void*);                 // 0x8235C550
template NetBytesFieldOf<3>::~NetBytesFieldOf();                // 0x8235EA40
template void NetBytesFieldOf<3>::CopyBytesForMachine(uint8_t*, NetMachine*);  // 0x8235C588
template void NetBytesFieldOf<3>::CopyLocalBytes(void*);                  // 0x824B4370
// 0x8235E8E0, the rotation field's (vtable 0x821167D0)
// 0x8235FC68, a net object key field's (vtable 0x82116C40)
template NetBytesFieldOf<4>::~NetBytesFieldOf();                // 0x8235E758
template void NetBytesFieldOf<4>::CopyBytesForMachine(uint8_t*, NetMachine*);  // 0x8235D028
template void NetBytesFieldOf<4>::CopyLocalBytes(void*);                  // 0x82361568
template NetBytesFieldOf<2>::~NetBytesFieldOf();                // 0x824BFD58
template void NetBytesFieldOf<2>::CopyBytesForMachine(uint8_t*, NetMachine*);  // 0x824BD250
template void NetBytesFieldOf<2>::CopyLocalBytes(void*);                  // 0x824BD238
template NetBytesFieldOf<10>::~NetBytesFieldOf();               // 0x824BFB38
template void NetBytesFieldOf<10>::CopyBytesForMachine(uint8_t*, NetMachine*); // 0x824BD790
template void NetBytesFieldOf<10>::CopyLocalBytes(void*);                 // 0x824BD778
template NetBytesFieldOf<6>::~NetBytesFieldOf();                // 0x8235E888
template void NetBytesFieldOf<6>::CopyBytesForMachine(uint8_t*, NetMachine*);  // 0x8235D1E8
template void NetBytesFieldOf<6>::CopyLocalBytes(void*);                  // 0x8235D1D0
// 0x82361580 is NetBytesFieldOf<16>'s slot 16, a copy of NetBytesField::CopyLocalByteRange.

// 0x82362028
NetByteField::~NetByteField() = default;

namespace
{
uint8_t PeerByte(const NetFieldPeerValues* values, uint32_t peer)
{
    return *reinterpret_cast<const uint8_t*>(&values->contents[peer]);
}
} // namespace

void InstallField(NetFieldBlock* block, NetField* field, NetFieldDesc* desc)
{
    if (desc->index < block->descs->fieldCount)
        block->fields[desc->index] = field;
    field->party = block->party;
    field->desc = desc;
    field->block = block;
    field->scope = block->scope;
}

// 0x8268FB00
int32_t NetByteField::GetValueForMachine(NetMachine* machine)
{
    NetFieldOwner* const owner = this->owner;
    if (owner && owner->AsReceived())
        return PeerByte(&owner->AsReceived()->peerValues, machine->peerSlot);
    if (owner && owner->AsOwnerValues())
        return PeerByte(&owner->AsOwnerValues()->peerValues, machine->peerSlot);
    return *reinterpret_cast<const uint8_t*>(&current.contents);
}

// 0x8268FA50
int32_t NetByteField::GetLocalValue()
{
    NetFieldOwner* const owner = this->owner;
    if ((owner && owner->AsReceived()) || (owner && owner->AsOwnerValues()))
        return GetValueForMachine(party->localMachine);
    return *reinterpret_cast<const uint8_t*>(&current.contents);
}

// 0x8235EBC0
// 0x82361BC8, the signed one's (vtable 0x82116BA0)
NetWordField::~NetWordField() = default;

// 0x82686D40
int32_t NetWordField::GetValueForMachine(NetMachine* machine)
{
    NetFieldOwner* const owner = this->owner;
    if (owner && owner->AsReceived())
        return static_cast<int32_t>(owner->AsReceived()->peerValues.contents[machine->peerSlot]);
    if (owner && owner->AsOwnerValues())
        return static_cast<int32_t>(owner->AsOwnerValues()->peerValues.contents[machine->peerSlot]);
    return static_cast<int32_t>(current.contents);
}

// 0x8268FE98
int32_t NetWordField::GetLocalValue()
{
    NetFieldOwner* const owner = this->owner;
    if ((owner && owner->AsReceived()) || (owner && owner->AsOwnerValues()))
        return GetValueForMachine(party->localMachine);
    return static_cast<int32_t>(current.contents);
}

// 0x8235A460
NetObjectFields::~NetObjectFields() = default;

// 0x8267D128
bool NetObjectFields::CanSendField(NetField* field, NetMachine* machine)
{
    return NetObj_CanSendFieldToLink(object, field, machine);
}

// 0x8235F328
NetFieldBlock* NetObjectFields_Create(MultiplayerObject* object)
{
    return new NetObjectFields(object);
}

// 0x823609D0
PlayerNetFields::PlayerNetFields(MultiplayerObject* object) : NetObjectFields(object) {}

// 0x82360788
// 0x82360858, the deleting destructor
PlayerNetFields::~PlayerNetFields() = default;

// 0x82692FF8. The scalars start at their descriptions' defaults.
void PlayerNetFields::InstallFields()
{
    auto* const descs = static_cast<PlayerNetFieldDescs*>(this->descs);
    InstallField(this, &xuidField, &descs->xuid);
    InstallField(this, &gamerTagField, &descs->gamerTag);
    InstallField(this, &userIndexField, &descs->userIndex);
    NetFieldValue_Assign(&userIndexField.current, &descs->userIndex.defaultValue);
    InstallField(this, &headsetField, &descs->hasHeadset);
    NetFieldValue_Assign(&headsetField.current, &descs->hasHeadset.defaultValue);
    InstallField(this, &privateSlotField, &descs->usesPrivateSlot);
    NetFieldValue_Assign(&privateSlotField.current, &descs->usesPrivateSlot.defaultValue);
    InstallField(this, &aiField, &descs->isAi);
    NetFieldValue_Assign(&aiField.current, &descs->isAi.defaultValue);
    InstallField(this, &gamercardField, &descs->hasValidGamercard);
    NetFieldValue_Assign(&gamercardField.current, &descs->hasValidGamercard.defaultValue);
    InstallField(this, &guestField, &descs->isGuest);
    NetFieldValue_Assign(&guestField.current, &descs->isGuest.defaultValue);
}

// 0x8235F440
NetFieldBlock* PlayerNetFields_Create(MultiplayerObject* object)
{
    return new PlayerNetFields(object);
}

// 0x823623B8
NetMachineFields::NetMachineFields(MultiplayerSession* party)
    : NetFieldBlock(party), migrationStateField(this), migrationSessionField(this)
{
}

// 0x82362080
// 0x82362100, the deleting destructor
NetMachineFields::~NetMachineFields() = default;

// 0x82362158. The descriptions are the party's machine fields, whose first two are the base party's.
void NetMachineFields::InstallFields()
{
    auto* const descs = static_cast<MachineNetFieldDescs*>(party->GetMachineFieldDescs());
    InstallField(this, &migrationStateField, &descs->migrationState);
    InstallField(this, &migrationSessionField, &descs->migrationNewSession);
}

// 0x82362218
void NetMachineFields::InitOwnerSides(NetMachine*)
{
    NetField_InitPeersSide(&migrationStateField, machine->IsLocalMachine(), machine);
    NetField_InitPeersSide(&migrationSessionField, machine->IsLocalMachine(), machine);
}
