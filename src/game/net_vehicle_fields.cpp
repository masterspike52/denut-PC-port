#include "game/net_vehicle_fields.h"

#include <string>

#include "game/entity.h"
#include "game/entity_strategy.h"
#include "game/objects.h"
#include "game/vehicle_block_messages.h"
#include "game/vehicle_block_net_object.h"
#include "game/vehicle_core.h"
#include "game/worlds.h"

namespace
{
constexpr const char* kResourceNames[3] = {"Fuel", "Ammo", "Power"}; // off_82D8B070

MultiplayerObject* Watcher(void* watcher)
{
    return static_cast<MultiplayerObject*>(watcher);
}

// The value the counted fields last saw, once their hooks are done.
template <class Field>
void NoteCount(Field* field)
{
    field->lastCount = static_cast<uint32_t>(field->vf14());
}

// 0x824BF9C0, both of the "Rewinding" field's hooks after a change.
void SetRewinding(void* watcher, const NetField* field)
{
    if (!watcher)
        return;
    MultiplayerObject* const net = Watcher(watcher);
    VehicleRewindingField* const rewinding = &static_cast<VehicleNetFields*>(net->fields)->isRewinding;
    if (field == rewinding && net->linkedObject)
        reinterpret_cast<Entity*>(net->linkedObject)->isRewinding = static_cast<uint8_t>(rewinding->vf14());
}
} // namespace

// 0x824B9E28
VehicleNetFieldDescs::VehicleNetFieldDescs() = default;

// 0x824BA388, the deleting destructor
// 0x824B9ED8, its body: the members' destructors.
VehicleNetFieldDescs::~VehicleNetFieldDescs() = default;

// 0x825F2070
void VehicleNetFieldDescs::vf1()
{
    constexpr uint8_t kMostDamage = 15;
    constexpr uint8_t kMostResource = 25;
    constexpr uint32_t kMostInvulnerableSignal = 8;
    AvatarNetFieldDescs::vf1();
    Group8267B128(&pad, this, "Pad");
    NetDef_SetRange(&damageLevel, kMostDamage, 0, kMostDamage);
    Group8267B128(&damageLevel, this, "Damage level");
    for (int i = 0; i < 3; ++i)
    {
        NetDef_SetRange(&resources[i], kMostResource, 0, kMostResource);
        Group8267B128(&resources[i], this, std::string("Resource {") + kResourceNames[i] + "}");
    }
    pad.bypassesDirtyList = 1;
    pad.blockDescs->clearsPeerStates = 1;
    Group8267B198(&pad, &position);
    SetValueByte(&damagedEffect.defaultValue, 0);
    Group8267B128(&damagedEffect, this, "Damaged Effect");
    Group8267B128(&blockList, this, "Block List");
    SetValueByte(&isRewinding.defaultValue, 0);
    Group8267B128(&isRewinding, this, "Rewinding");
    SetValueByte(&isBlueprintLocked.defaultValue, 0);
    Group8267B128(&isBlueprintLocked, this, "Blueprint Is locked");
    SetValueByte(&removesRustballs.defaultValue, 0);
    Group8267B128(&removesRustballs, this, "Remove rustballs");
    NetDef_SetRange(&invulnerableSignal, 0, 0, kMostInvulnerableSignal);
    Group8267B128(&invulnerableSignal, this, "Invulnerable signal");
}

// 0x8235EC18, the deleting destructor
VehicleRewindingField::~VehicleRewindingField() = default;

// 0x824BE948
void VehicleRewindingField::vf1()
{
    if (watcher)
        Watcher(watcher)->vf2();
}

// 0x824BF9C0
void VehicleRewindingField::vf3()
{
    SetRewinding(watcher, watchedField);
}

// 0x824BE948
void VehicleRewindingField::vf9()
{
    if (watcher)
        Watcher(watcher)->vf2();
}

// 0x824BF9C0
void VehicleRewindingField::vf11()
{
    SetRewinding(watcher, watchedField);
}

// 0x8235EBC0, the deleting destructor
VehicleInvulnerableSignalField::~VehicleInvulnerableSignalField() = default;

// 0x824BFA60
void VehicleInvulnerableSignalField::vf3()
{
    FnTable82143054_3_helper(this);
}

// 0x824BFA60
void VehicleInvulnerableSignalField::vf11()
{
    FnTable82143054_3_helper(this);
}

// 0x824C0000
void FnTable82143054_3_helper(VehicleInvulnerableSignalField* field)
{
    const uint32_t delta = NetCounter_Delta(field, &field->lastCount);
    MultiplayerObject* const net = Watcher(field->watcher);
    if (net && !NetObj_IsLocal(net) && field == &static_cast<VehicleNetFields*>(net->fields)->invulnerableSignal && net->linkedObject && delta)
        Vehicle_SpawnInvulnerableEffect(reinterpret_cast<Entity*>(net->linkedObject));
    NoteCount(field);
}

// 0x824B9FA8
VehicleNetFields::VehicleNetFields(MultiplayerObject* object) : AvatarNetFields(object) {}

// 0x824BA3E0, the deleting destructor
// 0x824BA2A8, its body: the members' destructors.
VehicleNetFields::~VehicleNetFields() = default;

// 0x825F2320
void VehicleNetFields::vf2()
{
    AvatarNetFields::vf2();
    auto* const descs = static_cast<VehicleNetFieldDescs*>(this->descs);
    for (int i = 0; i < 3; ++i)
    {
        InstallField(this, &resources[i], &descs->resources[i]);
        Common_util_8227F428(&resources[i].current, &descs->resources[i].defaultValue);
    }
    InstallField(this, &pad, &descs->pad);
    InstallField(this, &damageLevel, &descs->damageLevel);
    Common_util_8227F428(&damageLevel.current, &descs->damageLevel.defaultValue);
    InstallField(this, &damagedEffect, &descs->damagedEffect);
    Common_util_8227F428(&damagedEffect.current, &descs->damagedEffect.defaultValue);
    InstallField(this, &blockList, &descs->blockList);
    Common_util_8227F428(&blockList.current, &descs->blockList.defaultValue);
    InstallField(this, &isRewinding, &descs->isRewinding);
    Common_util_8227F428(&isRewinding.current, &descs->isRewinding.defaultValue);
    InstallField(this, &isBlueprintLocked, &descs->isBlueprintLocked);
    Common_util_8227F428(&isBlueprintLocked.current, &descs->isBlueprintLocked.defaultValue);
    InstallField(this, &removesRustballs, &descs->removesRustballs);
    Common_util_8227F428(&removesRustballs.current, &descs->removesRustballs.defaultValue);
    InstallField(this, &invulnerableSignal, &descs->invulnerableSignal);
    Common_util_8227F428(&invulnerableSignal.current, &descs->invulnerableSignal.defaultValue);
}

// 0x824BA720, the deleting destructor
// 0x824BA528, its body: the members' destructors.
VehicleBlockNetFieldDescs::~VehicleBlockNetFieldDescs() = default;

// 0x82616F40
void VehicleBlockNetFieldDescs::vf1()
{
    ObjNetFieldDescs::vf1();
    NetDef_SetRange(&activation, 0, 0, 15);
    Group8267B128(&activation, this, "Activation");
    NetDef_SetRange(&blockState, 0, 0, 6);
    Group8267B128(&blockState, this, "Block State");
    NetDef_SetNoKey(&controls);
    Group8267B128(&controls, this, "Controls");
}

// 0x8235EBC0, the deleting destructor
BlockActivationField::~BlockActivationField() = default;

// 0x824BFA68
void BlockActivationField::vf3()
{
    FnTable82143164_3_helper(this);
}

// 0x824BFA68
void BlockActivationField::vf11()
{
    FnTable82143164_3_helper(this);
}

// 0x824C00F0
void FnTable82143164_3_helper(BlockActivationField* field)
{
    const uint32_t delta = NetCounter_Delta(field, &field->lastCount);
    MultiplayerObject* const net = Watcher(field->watcher);
    if (net && field == &static_cast<VehicleBlockNetFields*>(net->fields)->activation)
        static_cast<VehicleBlockNetObject*>(net)->vf32(delta);
    NoteCount(field);
}

// 0x824BA5A0
VehicleBlockNetFields::VehicleBlockNetFields(MultiplayerObject* object) : ObjNetFields(object) {}

// 0x824BA778, the deleting destructor
// 0x824BA6A8, its body: the members' destructors.
VehicleBlockNetFields::~VehicleBlockNetFields() = default;

// 0x82617080
void VehicleBlockNetFields::vf2()
{
    ObjNetFields::vf2();
    auto* const descs = static_cast<VehicleBlockNetFieldDescs*>(this->descs);
    InstallField(this, &activation, &descs->activation);
    Common_util_8227F428(&activation.current, &descs->activation.defaultValue);
    InstallField(this, &blockState, &descs->blockState);
    Common_util_8227F428(&blockState.current, &descs->blockState.defaultValue);
    InstallField(this, &controls, &descs->controls);
}

// 0x824BA7D0, the deleting destructor
WeaponBlockNetFieldDescs::~WeaponBlockNetFieldDescs() = default;

// 0x826284E8
void WeaponBlockNetFieldDescs::vf1()
{
    VehicleBlockNetFieldDescs::vf1();
}

// 0x824BA828, the deleting destructor
WeaponBlockNetFields::~WeaponBlockNetFields() = default;

// 0x826284F0
void WeaponBlockNetFields::vf2()
{
    VehicleBlockNetFields::vf2();
}

// 0x824BAA18, the deleting destructor
// 0x824BA880, its body: the members' destructors.
WeaponControlsNetFieldDescs::~WeaponControlsNetFieldDescs() = default;

// 0x82628CB0
void WeaponControlsNetFieldDescs::vf1()
{
    NetDef_SetRange(&fireSignal, 0, 0, 31);
    Group8267B128(&fireSignal, this, "Fire sig");
    Group8267B128(&turretOrientation, this, "Turret orientation");
}

// 0x8235EBC0, the deleting destructor
WeaponFireSignalField::~WeaponFireSignalField() = default;

// 0x824BFA70
void WeaponFireSignalField::vf3()
{
    FnTable821431C8_3_helper(this);
}

// 0x824BFA70
void WeaponFireSignalField::vf11()
{
    FnTable821431C8_3_helper(this);
}

// 0x824C01D0
void FnTable821431C8_3_helper(WeaponFireSignalField* field)
{
    const uint32_t delta = NetCounter_Delta(field, &field->lastCount);
    auto* const controls = static_cast<VehicleBlockWeaponNetObjControls*>(Watcher(field->watcher));
    if (controls && controls->blockNetObject)
        FnTable821431C8_3_helper_82628BF8(controls, delta);
    NoteCount(field);
}

// 0x82628BF8
void FnTable821431C8_3_helper_82628BF8(VehicleBlockWeaponNetObjControls* controls, uint32_t count)
{
    auto* const block = static_cast<VehicleBlock*>(controls->blockNetObject->linkedObject);
    if (!block || NetObj_IsLocal(controls))
        return;
    for (; count; --count)
    {
        BlockMessageBlockWeaponFire message;
        WorldMessage_Init(&message, kBlockMsgWeaponFire);
        message.block = block;
        message.vehicle = block->vehicle;
        message.skipsSelfHitTest = 1;
        message.skipsCanFireTest = NetObj_IsLocal(controls->blockNetObject) ? 0 : 1;
        message.hasFired = 0;
        if (message.vehicle)
            entity_strategy::Send(block, &message);
    }
}

// 0x824BA8F0
WeaponControlsNetFields::WeaponControlsNetFields(MultiplayerObject* object) : NetObjectFields(object) {}

// 0x824BAA70, the deleting destructor
// 0x824BA9A8, its body: the members' destructors.
WeaponControlsNetFields::~WeaponControlsNetFields() = default;

// 0x82628D60
void WeaponControlsNetFields::vf2()
{
    auto* const descs = static_cast<WeaponControlsNetFieldDescs*>(this->descs);
    InstallField(this, &fireSignal, &descs->fireSignal);
    Common_util_8227F428(&fireSignal.current, &descs->fireSignal.defaultValue);
    InstallField(this, &turretOrientation, &descs->turretOrientation);
}