#include "game/vehicle_block_net_object.h"

#include <new>

#include "core/array.h"
#include "core/memory.h"
#include "game/avatar_net_objects.h"
#include "game/avatar_projectile.h"
#include "game/challenges.h"
#include "game/entity.h"
#include "game/net_vehicle_fields.h"
#include "game/network_enum.h"
#include "game/vehicle_block.h"
#include "game/vehicle_block_class.h"
#include "game/vehicle_block_messages.h"
#include "game/vehicle_block_weapons.h"
#include "game/vehicle_editor.h"
#include "game/worlds.h"

namespace
{
constexpr uint16_t kLiveObjectClass = 6;
constexpr uint16_t kBlockObjectClass = 10;
constexpr uint16_t kWeaponObjectClass = 11;
constexpr uint16_t kControlsObjectClass = 16;
constexpr uint8_t kDeadKey = 0x21; // a key's unk06 once its owner is gone

VehicleBlockNetFields* BlockFields(const MultiplayerObject* net)
{
    return static_cast<VehicleBlockNetFields*>(net->fields);
}

// Whether the block fires for as long as its pair says, rather than in steps.
bool HasNetPair(VehicleBlock* block)
{
    const auto* const table = static_cast<const VehicleBlockTable*>(block->objectClass);
    return table->sendsNetPair && table->sendsNetPair(block);
}

// The block has the child: its fields' watcher from now on.
void LinkChild(VehicleBlockNetObject* object, VehicleBlockWeaponNetObjControls* child)
{
    if (child->wasLinked)
        return;
    child->blockNetObject = object;
    MultiplayerObject* const watcher = child;
    static_cast<WeaponControlsNetFields*>(child->fields)->fireSignal.watcher = watcher;
    child->wasLinked = 1;
}

bool HoldsVehicle(const ChallengesSlot& slot, Entity* vehicle)
{
    if (slot.editor->held == vehicle || slot.benchVehicle == vehicle)
        return true;
    Entity* const* const end = reinterpret_cast<Entity* const*>(slot.otherVehicles->end);
    for (Entity* const* it = reinterpret_cast<Entity* const*>(slot.otherVehicles->begin); it < end; ++it)
    {
        if (*it == vehicle)
            return true;
    }
    return false;
}
} // namespace

// 0x82358A90
void LiveNetObject::vf0(int32_t flags)
{
    this->~LiveNetObject();
    if (flags & 1)
        Mem_Free(this);
}

// 0x824B11A0
Object* LiveNetObject::vf1()
{
    return reinterpret_cast<Object*>(fields);
}

// 0x824B11A0
uint8_t* LiveNetObject::vf2()
{
    return reinterpret_cast<uint8_t*>(fields);
}

// 0x826B9BD0
bool LiveNetObject::vf3()
{
    return true;
}

// 0x8267EE90
std::string LiveNetObject::vf4(bool html)
{
    return NetObj_FormatDebugString(this, html);
}

// 0x826B9BC8
bool LiveNetObject::vf5()
{
    return false;
}

// 0x8227F418
float LiveNetObject::vf6()
{
    return 2.0f;
}

// 0x826B9BD0
bool LiveNetObject::vf7()
{
    return true;
}

// 0x82357AB8
MultiplayerObject_vf8 LiveNetObject::vf8()
{
    return {0, 1};
}

// 0x824E3AD0
void LiveNetObject::vf9(NetMachine*) {}

// 0x824E3AD0
void LiveNetObject::vf10(NetPriorityOrigin*) {}

// 0x82357AA8
MultiplayerObject_vf11 LiveNetObject::vf11()
{
    return {0.0f};
}

// 0x826B9BC8
bool LiveNetObject::vf12()
{
    return false;
}

// 0x826B9BD0
bool LiveNetObject::vf13(NetMachine*)
{
    return true;
}

// 0x826BBF00
uint16_t LiveNetObject::vf14()
{
    return kLiveObjectClass;
}

// 0x826B9BC8
bool LiveNetObject::vf15()
{
    return false;
}

// 0x826B9BD0
bool LiveNetObject::vf16()
{
    return true;
}

bool LiveNetObject::vf17()
{
    return false;
}

intptr_t LiveNetObject::vf18()
{
    return 0;
}

bool LiveNetObject::vf19()
{
    return false;
}

void LiveNetObject::vf20() {}

void LiveNetObject::vf21() {}

void LiveNetObject::vf22() {}

bool LiveNetObject::vf23(int32_t)
{
    return false;
}

int32_t LiveNetObject::vf24()
{
    return 0;
}

uint32_t LiveNetObject::vf25()
{
    return 0;
}

bool LiveNetObject::vf26()
{
    return false;
}

VehicleBlockNetObject::VehicleBlockNetObject(MultiplayerSession* party, uint16_t classId) : ObjNetObj(party, classId)
{
}

VehicleBlockNetObject::VehicleBlockNetObject(const RemoteObjectParams* params) : ObjNetObj(params)
{
}

// 0x826165B0
VehicleBlockNetObject::~VehicleBlockNetObject()
{
    isDestroyed = 1;
    if (aimNetObject)
    {
        if (NetObj_IsLocal(aimNetObject))
        {
            aimNetObject->vf0(1);
            aimNetObject = nullptr;
        }
        else
        {
            aimNetObject->blockNetObject = nullptr;
        }
    }
    isDestroyed = 0;
    VehicleNetObj_util_824DB5A0(&vehicleLink);
    vehicleKey.unk06 = kDeadKey;
}

// 0x82616558
// 0x82617250, from the 0x68 sub-object
void VehicleBlockNetObject::vf0(int32_t flags)
{
    this->~VehicleBlockNetObject();
    if (flags & 1)
        Mem_Free(this);
}

// 0x82616C80
bool VehicleBlockNetObject::vf5()
{
    MultiplayerObject* const vehicle = vehicleLink.Owner();
    return vehicle && vehicle->vf5();
}

// 0x824B1228
MultiplayerObject_vf8 VehicleBlockNetObject::vf8()
{
    return {1, 0};
}

// 0x82616550
uint16_t VehicleBlockNetObject::vf14()
{
    return kBlockObjectClass;
}

// 0x826167A8
bool VehicleBlockNetObject::vf16()
{
    Entity* const vehicle = GetBlock()->vehicle;
    if (!vehicle || !vehicle->world || !vehicle->netObject->tellsLinks)
        return false;
    const Challenges* const garage = vehicle->world->level->challenges;
    if (!garage)
        return true;
    for (const ChallengesSlot& slot : garage->slots)
    {
        if (slot.mode && HoldsVehicle(slot, vehicle))
            return false;
    }
    return true;
}

// 0x826B9BD0
bool VehicleBlockNetObject::vf17()
{
    return true;
}

// 0x824E3AD0
intptr_t VehicleBlockNetObject::vf18()
{
    return 0;
}

// 0x82616668. The Xbox returns whatever its last call left.
bool VehicleBlockNetObject::vf19()
{
    constexpr int32_t kPairSecond = 4;
    ObjNetObj::vf19();
    VehicleBlock* const block = GetBlock();
    Entity* const vehicle = block->vehicle;
    VehicleBlockNetFields* const fields = BlockFields(this);
    MultiplayerObject* const watcher = this;
    fields->activation.watcher = watcher;
    aimNetObject = nullptr;
    isDestroyed = 0;
    const AssetId id = block->assetId;
    aimHasNetObject = g_networkEnumHasControls[NetworkEnum_FindIndex(&id)] ? 1 : 0;
    if (!NetObj_IsLocal(this))
    {
        VehicleBlockNetObject_util_82616E88(this);
        return true;
    }
    if (vehicle && HasNetPair(block))
    {
        int32_t pair[2] = {0, 0};
        static_cast<const VehicleBlockTable*>(block->objectClass)->fillNetPair(block, vehicle, pair);
        NetField_SetUIntInRange(&fields->blockState,
                                static_cast<uint32_t>(pair[1] ? pair[0] | kPairSecond : pair[0]));
    }
    VehicleBlockNetObject_vf19_helper(this);
    return true;
}

// 0x82616AA8
int32_t VehicleBlockNetObject::vf24()
{
    VehicleBlock* const block = GetBlock();
    if (NetObj_IsLocal(this) && block && !HasNetPair(block))
        Common_util_826171E8(&BlockFields(this)->activation);
    return 0;
}

// 0x82616AA8
uint32_t VehicleBlockNetObject::vf25()
{
    VehicleBlockNetObject::vf24();
    return 0;
}

// 0x82616B38
bool VehicleBlockNetObject::vf26()
{
    VehicleBlock* const block = GetBlock();
    if (NetObj_IsLocal(this) && block && HasNetPair(block))
        Common_util_826171E8(&BlockFields(this)->activation);
    return false;
}

// 0x82616BC8
void VehicleBlockNetObject::vf27()
{
    if (aimNetObject)
        Common_util_8267F188(aimNetObject);
}

// 0x82616BE0
bool VehicleBlockNetObject::vf28()
{
    return !aimNetObject || NetObj_IsLocal(aimNetObject);
}

// 0x82616BF8
int32_t VehicleBlockNetObject::vf29()
{
    if (!aimNetObject)
        return 0;
    switch (aimNetObject->ownership)
    {
    case 1:
        return 1;
    case 2:
    case 4:
        return 2;
    case 3:
        return 3;
    default:
        return 0;
    }
}

// 0x82616C68
void VehicleBlockNetObject::vf30(float* pitch, float* yaw)
{
    *pitch = 0.0f;
    *yaw = 0.0f;
}

// 0x824E3AD0
void VehicleBlockNetObject::vf31(float, float) {}

// 0x82616CA8. The counts go on and off in turn from the state its first entry is in.
void VehicleBlockNetObject::vf32(uint32_t count)
{
    VehicleBlock* const block = GetBlock();
    if (NetObj_IsLocal(this) || !block)
        return;
    Entity* const vehicle = block->vehicle;
    if (HasNetPair(block))
    {
        const auto* const table = static_cast<const VehicleBlockTable*>(block->objectClass);
        if (table->fireRemotely)
            table->fireRemotely(block, vehicle);
        return;
    }
    const uint32_t firing = block->buttonEntries[0].isFired == 1 ? 1 : 0;
    for (uint32_t i = 0; i < count; ++i)
    {
        if ((i & 1) == firing)
            Common_util_8260FC20(block, vehicle, 0);
        else
            Vehicle_util_8260FD50(block, vehicle, 0);
    }
}

VehicleBlock* VehicleBlockNetObject::GetBlock() const
{
    return static_cast<VehicleBlock*>(linkedObject);
}

WeaponBlockNetObject::WeaponBlockNetObject(MultiplayerSession* party) : VehicleBlockNetObject(party, kWeaponObjectClass)
{
}

WeaponBlockNetObject::WeaponBlockNetObject(const RemoteObjectParams* params) : VehicleBlockNetObject(params)
{
}

WeaponBlockNetObject::~WeaponBlockNetObject() = default;

// 0x82628248
// 0x826284F8, from the 0x68 sub-object
void WeaponBlockNetObject::vf0(int32_t flags)
{
    this->~WeaponBlockNetObject();
    if (flags & 1)
        Mem_Free(this);
}

// 0x82628468
void WeaponBlockNetObject::vf9(NetMachine*)
{
    VehicleBlock* const block = GetBlock();
    if (!block)
        return;
    block->isLocal = NetObj_IsLocal(this) ? 1 : 0;
    if (!block->hasRemoteProjectiles)
        return;
    for (Entity* const entity : block->remoteProjectiles)
    {
        if (!entity)
            continue;
        WeaponBlockNetObject_vf9_helper(static_cast<AvatarProjectile*>(entity));
        entity->isLocal = NetObj_IsLocal(this) ? 1 : 0;
    }
}

// 0x826BA128
uint16_t WeaponBlockNetObject::vf14()
{
    return kWeaponObjectClass;
}

// 0x826282B0
bool WeaponBlockNetObject::vf19()
{
    return VehicleBlockNetObject::vf19();
}

// 0x824E3AD0
int32_t WeaponBlockNetObject::vf24()
{
    return 0;
}

// 0x824E3AD0
uint32_t WeaponBlockNetObject::vf25()
{
    return 0;
}

// 0x82628388
void WeaponBlockNetObject::vf30(float* pitch, float* yaw)
{
    const VehicleBlock* const block = GetBlock();
    *pitch = block ? block->aimPitch : 0.0f;
    *yaw = block ? block->aimYaw : 0.0f;
}

// 0x826283B8
void WeaponBlockNetObject::vf31(float pitch, float yaw)
{
    VehicleBlock* const block = GetBlock();
    if (!block)
        return;
    block->aimPitch = pitch;
    block->aimYaw = yaw;
}

// 0x826283D0
void WeaponBlockNetObject::vf32(uint32_t count)
{
    VehicleBlock* const block = GetBlock();
    if (NetObj_IsLocal(this) || !block)
        return;
    for (uint32_t i = 0; i < count; ++i)
    {
        BlockMessageBlockWeaponFire message{};
        WorldMessage_Init(&message, kBlockMsgWeaponFire);
        message.block = block;
        message.vehicle = block->vehicle;
        message.skipsSelfHitTest = 1;
        message.skipsCanFireTest = 1;
        message.hasFired = 0;
        if (message.vehicle)
            block->objectClass->handleMessage(block, &message);
    }
}

VehicleBlockWeaponNetObjControls::VehicleBlockWeaponNetObjControls(MultiplayerSession* party) : LiveNetObject(party, kControlsObjectClass)
{
}

VehicleBlockWeaponNetObjControls::VehicleBlockWeaponNetObjControls(const RemoteObjectParams* params) : LiveNetObject(params)
{
}

VehicleBlockWeaponNetObjControls::~VehicleBlockWeaponNetObjControls()
{
    if (blockNetObject)
        blockNetObject->aimNetObject = nullptr;
    blockNetObject = nullptr;
}

// 0x82628500
void VehicleBlockWeaponNetObjControls::vf0(int32_t flags)
{
    this->~VehicleBlockWeaponNetObjControls();
    if (flags & 1)
        Mem_Free(this);
}

// 0x826B9BD0
bool VehicleBlockWeaponNetObjControls::vf5()
{
    return true;
}

// 0x82628BB0
MultiplayerObject_vf8 VehicleBlockWeaponNetObjControls::vf8()
{
    constexpr uint32_t kBlockFlag100 = 0x100;
    const VehicleBlock* const block = blockNetObject ? blockNetObject->GetBlock() : nullptr;
    if (block && (block->flags & kBlockFlag100))
        return {0, 22};
    return {1, 0};
}

// 0x828B0D90
uint16_t VehicleBlockWeaponNetObjControls::vf14()
{
    return kControlsObjectClass;
}

MultiplayerObject* VehicleBlockNetObject_New(MultiplayerSession* party)
{
    void* const block = Mem_Alloc(sizeof(VehicleBlockNetObject));
    return block ? new (block) VehicleBlockNetObject(party) : nullptr;
}

MultiplayerObject* WeaponBlockNetObject_New(MultiplayerSession* party)
{
    void* const block = Mem_Alloc(sizeof(WeaponBlockNetObject));
    return block ? new (block) WeaponBlockNetObject(party) : nullptr;
}

// 0x82616D88. The Xbox goes on through a null child.
void VehicleBlockNetObject_vf19_helper(VehicleBlockNetObject* object)
{
    if (!object->aimHasNetObject)
        return;
    void* const memory = Mem_Alloc(sizeof(VehicleBlockWeaponNetObjControls));
    VehicleBlockWeaponNetObjControls* const child = memory ? new (memory) VehicleBlockWeaponNetObjControls(object->party) : nullptr;
    object->aimNetObject = child;
    if (!child)
        return;
    LinkChild(object, child);
    const NetObjKey key = child->key;
    Common_util_82356EC0(&BlockFields(object)->controls, &key);
}

// 0x82616E88
void VehicleBlockNetObject_util_82616E88(VehicleBlockNetObject* object)
{
    if (!object->aimHasNetObject)
        return;
    NetObjKey key;
    Common_util_82356E58(&key, &BlockFields(object)->controls);
    if (!key.isValid)
        return;
    object->aimNetObject = static_cast<VehicleBlockWeaponNetObjControls*>(Class821638AC_FindNetObj(g_slaveParty->netObjects, &key));
    if (object->aimNetObject)
        LinkChild(object, object->aimNetObject);
}
