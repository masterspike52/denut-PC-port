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
// 0x826776D0. Unlike ObjectFieldCodec_shared, it checks for a party and leaves checksDefaultOnly alone.
NetField::~NetField()
{
    NetFieldOwner* const owner = this->owner;
    if (owner && owner->vf1())
    {
        if (party)
        {
            for (const auto& [key, machine] : party->machines)
                ObjectFieldCodec_util_82677FF8(this, machine);
        }
    }
    else if (owner && owner->vf3())
    {
        ObjectFieldCodec_util_826780A8(this);
    }
    else if (owner && owner->vf5())
    {
        if (party)
        {
            for (const auto& [key, machine] : party->machines)
                ObjectFieldCodec_util_82677FF8(this, machine);
        }
    }
    if (party)
        SharedVf0_util_826887B8(party, this);
    delete this->owner;
    this->owner = nullptr;
    Class82116C18_Dtor(&current);
}

// 0x824BE980
void NetBytesField::vf14(uint8_t* out, uint32_t offset, uint32_t size, const NetMachine* machine)
{
    std::memcpy(out, SharedVf14_util_8235EDD8(this, machine) + offset, size);
}

// 0x824BEFD8
void NetBytesField::vf16(uint8_t* out, uint32_t offset, uint32_t size)
{
    std::memcpy(out, SharedVf16_util(this) + offset, size);
}

template <uint32_t Bytes>
NetBytesFieldOf<Bytes>::~NetBytesFieldOf() = default;

template <uint32_t Bytes>
void NetBytesFieldOf<Bytes>::vf13(uint8_t* out, NetMachine* machine)
{
    vf14(out, 0, Bytes, machine);
}

template <uint32_t Bytes>
void NetBytesFieldOf<Bytes>::vf15(void* out)
{
    vf16(static_cast<uint8_t*>(out), 0, Bytes);
}

template <uint32_t Bytes>
NetBytesMember<Bytes>::~NetBytesMember() = default;

// The instances' Xbox functions; a member's destructor thunk from its 0x38 sub-object has its own line.
template NetBytesFieldOf<1>::~NetBytesFieldOf();               // 0x8235EB68
template void NetBytesFieldOf<1>::vf13(uint8_t*, NetMachine*); // 0x82362298
template void NetBytesFieldOf<1>::vf15(void*);                 // 0x824BCA60
// 0x8235FBD8, NetBytesMember<1>'s from its 0x38 sub-object
template NetBytesMember<1>::~NetBytesMember();                  // 0x8235EB00
template NetBytesFieldOf<25>::~NetBytesFieldOf();               // 0x82362328
template void NetBytesFieldOf<25>::vf13(uint8_t*, NetMachine*); // 0x82362380
template void NetBytesFieldOf<25>::vf15(void*);                 // 0x823623A0
// 0x82362320, NetBytesMember<25>'s from its 0x38 sub-object
template NetBytesMember<25>::~NetBytesMember();                 // 0x823622B8
template NetBytesFieldOf<8>::~NetBytesFieldOf();                // 0x823608B0
template void NetBytesFieldOf<8>::vf13(uint8_t*, NetMachine*);  // 0x82360908
template void NetBytesFieldOf<8>::vf15(void*);                  // 0x82360928
template NetBytesFieldOf<16>::~NetBytesFieldOf();               // 0x82360940
template void NetBytesFieldOf<16>::vf13(uint8_t*, NetMachine*); // 0x82360998
template void NetBytesFieldOf<16>::vf15(void*);                 // 0x823609B8
template NetBytesFieldOf<5>::~NetBytesFieldOf();                // 0x824BFC98
template void NetBytesFieldOf<5>::vf13(uint8_t*, NetMachine*);  // 0x824BE9B8
template void NetBytesFieldOf<5>::vf15(void*);                  // 0x824BE968
template NetBytesFieldOf<64>::~NetBytesFieldOf();               // 0x824C0FE0
template void NetBytesFieldOf<64>::vf13(uint8_t*, NetMachine*); // 0x824C1038
template void NetBytesFieldOf<64>::vf15(void*);                 // 0x824C1058
template NetBytesFieldOf<62>::~NetBytesFieldOf();               // 0x8235A308
template void NetBytesFieldOf<62>::vf13(uint8_t*, NetMachine*); // 0x8235C568
template void NetBytesFieldOf<62>::vf15(void*);                 // 0x8235C550
template NetBytesFieldOf<3>::~NetBytesFieldOf();                // 0x8235EA40
template void NetBytesFieldOf<3>::vf13(uint8_t*, NetMachine*);  // 0x8235C588
template void NetBytesFieldOf<3>::vf15(void*);                  // 0x824B4370
// 0x8235E8E0, the rotation field's (vtable 0x821167D0)
// 0x8235FC68, a net object key field's (vtable 0x82116C40)
template NetBytesFieldOf<4>::~NetBytesFieldOf();                // 0x8235E758
template void NetBytesFieldOf<4>::vf13(uint8_t*, NetMachine*);  // 0x8235D028
template void NetBytesFieldOf<4>::vf15(void*);                  // 0x82361568
template NetBytesFieldOf<2>::~NetBytesFieldOf();                // 0x824BFD58
template void NetBytesFieldOf<2>::vf13(uint8_t*, NetMachine*);  // 0x824BD250
template void NetBytesFieldOf<2>::vf15(void*);                  // 0x824BD238
template NetBytesFieldOf<10>::~NetBytesFieldOf();               // 0x824BFB38
template void NetBytesFieldOf<10>::vf13(uint8_t*, NetMachine*); // 0x824BD790
template void NetBytesFieldOf<10>::vf15(void*);                 // 0x824BD778
template NetBytesFieldOf<6>::~NetBytesFieldOf();                // 0x8235E888
template void NetBytesFieldOf<6>::vf13(uint8_t*, NetMachine*);  // 0x8235D1E8
template void NetBytesFieldOf<6>::vf15(void*);                  // 0x8235D1D0
// 0x82361580 is NetBytesFieldOf<16>'s slot 16, a copy of NetBytesField::vf16.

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
int32_t NetByteField::vf13(NetMachine* machine)
{
    NetFieldOwner* const owner = this->owner;
    if (owner && owner->vf4())
        return PeerByte(&owner->vf4()->peerValues, machine->peerSlot);
    if (owner && owner->vf5())
        return PeerByte(&owner->vf5()->peerValues, machine->peerSlot);
    return *reinterpret_cast<const uint8_t*>(&current.contents);
}

// 0x8268FA50
int32_t NetByteField::vf14()
{
    NetFieldOwner* const owner = this->owner;
    if ((owner && owner->vf4()) || (owner && owner->vf5()))
        return vf13(party->localMachine);
    return *reinterpret_cast<const uint8_t*>(&current.contents);
}

// 0x8235EBC0
// 0x82361BC8, the signed one's (vtable 0x82116BA0)
NetWordField::~NetWordField() = default;

// 0x82686D40
int32_t NetWordField::vf13(NetMachine* machine)
{
    NetFieldOwner* const owner = this->owner;
    if (owner && owner->vf4())
        return static_cast<int32_t>(owner->vf4()->peerValues.contents[machine->peerSlot]);
    if (owner && owner->vf5())
        return static_cast<int32_t>(owner->vf5()->peerValues.contents[machine->peerSlot]);
    return static_cast<int32_t>(current.contents);
}

// 0x8268FE98
int32_t NetWordField::vf14()
{
    NetFieldOwner* const owner = this->owner;
    if ((owner && owner->vf4()) || (owner && owner->vf5()))
        return vf13(party->localMachine);
    return static_cast<int32_t>(current.contents);
}

// 0x8235A460
NetObjectFields::~NetObjectFields() = default;

// 0x8267D128
bool NetObjectFields::vf1(NetField* field, NetMachine* machine)
{
    return SharedVf1_util_8267CD50(object, field, machine);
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
void PlayerNetFields::vf2()
{
    auto* const descs = static_cast<PlayerNetFieldDescs*>(this->descs);
    InstallField(this, &xuidField, &descs->xuid);
    InstallField(this, &gamerTagField, &descs->gamerTag);
    InstallField(this, &userIndexField, &descs->userIndex);
    Common_util_8227F428(&userIndexField.current, &descs->userIndex.defaultValue);
    InstallField(this, &headsetField, &descs->hasHeadset);
    Common_util_8227F428(&headsetField.current, &descs->hasHeadset.defaultValue);
    InstallField(this, &privateSlotField, &descs->usesPrivateSlot);
    Common_util_8227F428(&privateSlotField.current, &descs->usesPrivateSlot.defaultValue);
    InstallField(this, &aiField, &descs->isAi);
    Common_util_8227F428(&aiField.current, &descs->isAi.defaultValue);
    InstallField(this, &gamercardField, &descs->hasValidGamercard);
    Common_util_8227F428(&gamercardField.current, &descs->hasValidGamercard.defaultValue);
    InstallField(this, &guestField, &descs->isGuest);
    Common_util_8227F428(&guestField.current, &descs->isGuest.defaultValue);
}

// 0x8235F440
NetFieldBlock* StatsNetParty_vf20_callback_8235F440(MultiplayerObject* object)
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
void NetMachineFields::vf2()
{
    auto* const descs = static_cast<MachineNetFieldDescs*>(party->vf17());
    InstallField(this, &migrationStateField, &descs->migrationState);
    InstallField(this, &migrationSessionField, &descs->migrationNewSession);
}

// 0x82362218
void NetMachineFields::vf3(NetMachine*)
{
    Common_util_82678268(&migrationStateField, machine->vf4(), machine);
    Common_util_82678268(&migrationSessionField, machine->vf4(), machine);
}
