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
    field->lastCount = static_cast<uint32_t>(field->GetLocalValue());
}

// 0x824BF9C0, both of the "Rewinding" field's hooks after a change.
void SetRewinding(void* watcher, const NetField* field)
{
    if (!watcher)
        return;
    MultiplayerObject* const net = Watcher(watcher);
    VehicleRewindingField* const rewinding = &static_cast<VehicleNetFields*>(net->fields)->isRewinding;
    if (field == rewinding && net->linkedObject)
        reinterpret_cast<Entity*>(net->linkedObject)->isRewinding = static_cast<uint8_t>(rewinding->GetLocalValue());
}
} // namespace

// 0x824B9E28
VehicleNetFieldDescs::VehicleNetFieldDescs() = default;

// 0x824BA388, the deleting destructor
// 0x824B9ED8, its body: the members' destructors.
VehicleNetFieldDescs::~VehicleNetFieldDescs() = default;

// 0x825F2070
void VehicleNetFieldDescs::AddFields()
{
    constexpr uint8_t kMostDamage = 15;
    constexpr uint8_t kMostResource = 25;
    constexpr uint32_t kMostInvulnerableSignal = 8;
    AvatarNetFieldDescs::AddFields();
    NetDef_AddToBlock(&pad, this, "Pad");
    NetDef_SetRange(&damageLevel, kMostDamage, 0, kMostDamage);
    NetDef_AddToBlock(&damageLevel, this, "Damage level");
    for (int i = 0; i < 3; ++i)
    {
        NetDef_SetRange(&resources[i], kMostResource, 0, kMostResource);
        NetDef_AddToBlock(&resources[i], this, std::string("Resource {") + kResourceNames[i] + "}");
    }
    pad.bypassesDirtyList = 1;
    pad.blockDescs->clearsPeerStates = 1;
    NetDef_ChainTo(&pad, &position);
    SetValueByte(&damagedEffect.defaultValue, 0);
    NetDef_AddToBlock(&damagedEffect, this, "Damaged Effect");
    NetDef_AddToBlock(&blockList, this, "Block List");
    SetValueByte(&isRewinding.defaultValue, 0);
    NetDef_AddToBlock(&isRewinding, this, "Rewinding");
    SetValueByte(&isBlueprintLocked.defaultValue, 0);
    NetDef_AddToBlock(&isBlueprintLocked, this, "Blueprint Is locked");
    SetValueByte(&removesRustballs.defaultValue, 0);
    NetDef_AddToBlock(&removesRustballs, this, "Remove rustballs");
    NetDef_SetRange(&invulnerableSignal, 0, 0, kMostInvulnerableSignal);
    NetDef_AddToBlock(&invulnerableSignal, this, "Invulnerable signal");
}

// 0x8235EC18, the deleting destructor
VehicleRewindingField::~VehicleRewindingField() = default;

// 0x824BE948
void VehicleRewindingField::OnRemoteChanging()
{
    if (watcher)
        Watcher(watcher)->GetFields();
}

// 0x824BF9C0
void VehicleRewindingField::OnRemoteChanged()
{
    SetRewinding(watcher, watchedField);
}

// 0x824BE948
void VehicleRewindingField::OnLocalChanging()
{
    if (watcher)
        Watcher(watcher)->GetFields();
}

// 0x824BF9C0
void VehicleRewindingField::OnLocalChanged()
{
    SetRewinding(watcher, watchedField);
}

// 0x8235EBC0, the deleting destructor
VehicleInvulnerableSignalField::~VehicleInvulnerableSignalField() = default;

// 0x824BFA60
void VehicleInvulnerableSignalField::OnRemoteChanged()
{
    VehicleInvulnerableSignalField_ShowEffect(this);
}

// 0x824BFA60
void VehicleInvulnerableSignalField::OnLocalChanged()
{
    VehicleInvulnerableSignalField_ShowEffect(this);
}

// 0x824C0000
void VehicleInvulnerableSignalField_ShowEffect(VehicleInvulnerableSignalField* field)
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
void VehicleNetFields::InstallFields()
{
    AvatarNetFields::InstallFields();
    auto* const descs = static_cast<VehicleNetFieldDescs*>(this->descs);
    for (int i = 0; i < 3; ++i)
    {
        InstallField(this, &resources[i], &descs->resources[i]);
        NetFieldValue_Assign(&resources[i].current, &descs->resources[i].defaultValue);
    }
    InstallField(this, &pad, &descs->pad);
    InstallField(this, &damageLevel, &descs->damageLevel);
    NetFieldValue_Assign(&damageLevel.current, &descs->damageLevel.defaultValue);
    InstallField(this, &damagedEffect, &descs->damagedEffect);
    NetFieldValue_Assign(&damagedEffect.current, &descs->damagedEffect.defaultValue);
    InstallField(this, &blockList, &descs->blockList);
    NetFieldValue_Assign(&blockList.current, &descs->blockList.defaultValue);
    InstallField(this, &isRewinding, &descs->isRewinding);
    NetFieldValue_Assign(&isRewinding.current, &descs->isRewinding.defaultValue);
    InstallField(this, &isBlueprintLocked, &descs->isBlueprintLocked);
    NetFieldValue_Assign(&isBlueprintLocked.current, &descs->isBlueprintLocked.defaultValue);
    InstallField(this, &removesRustballs, &descs->removesRustballs);
    NetFieldValue_Assign(&removesRustballs.current, &descs->removesRustballs.defaultValue);
    InstallField(this, &invulnerableSignal, &descs->invulnerableSignal);
    NetFieldValue_Assign(&invulnerableSignal.current, &descs->invulnerableSignal.defaultValue);
}

// 0x824BA720, the deleting destructor
// 0x824BA528, its body: the members' destructors.
VehicleBlockNetFieldDescs::~VehicleBlockNetFieldDescs() = default;

// 0x82616F40
void VehicleBlockNetFieldDescs::AddFields()
{
    ObjNetFieldDescs::AddFields();
    NetDef_SetRange(&activation, 0, 0, 15);
    NetDef_AddToBlock(&activation, this, "Activation");
    NetDef_SetRange(&blockState, 0, 0, 6);
    NetDef_AddToBlock(&blockState, this, "Block State");
    NetDef_SetNoKey(&controls);
    NetDef_AddToBlock(&controls, this, "Controls");
}

// 0x8235EBC0, the deleting destructor
BlockActivationField::~BlockActivationField() = default;

// 0x824BFA68
void BlockActivationField::OnRemoteChanged()
{
    BlockActivationField_PassOnActivations(this);
}

// 0x824BFA68
void BlockActivationField::OnLocalChanged()
{
    BlockActivationField_PassOnActivations(this);
}

// 0x824C00F0
void BlockActivationField_PassOnActivations(BlockActivationField* field)
{
    const uint32_t delta = NetCounter_Delta(field, &field->lastCount);
    MultiplayerObject* const net = Watcher(field->watcher);
    if (net && field == &static_cast<VehicleBlockNetFields*>(net->fields)->activation)
        static_cast<VehicleBlockNetObject*>(net)->ApplyActivations(delta);
    NoteCount(field);
}

// 0x824BA5A0
VehicleBlockNetFields::VehicleBlockNetFields(MultiplayerObject* object) : ObjNetFields(object) {}

// 0x824BA778, the deleting destructor
// 0x824BA6A8, its body: the members' destructors.
VehicleBlockNetFields::~VehicleBlockNetFields() = default;

// 0x82617080
void VehicleBlockNetFields::InstallFields()
{
    ObjNetFields::InstallFields();
    auto* const descs = static_cast<VehicleBlockNetFieldDescs*>(this->descs);
    InstallField(this, &activation, &descs->activation);
    NetFieldValue_Assign(&activation.current, &descs->activation.defaultValue);
    InstallField(this, &blockState, &descs->blockState);
    NetFieldValue_Assign(&blockState.current, &descs->blockState.defaultValue);
    InstallField(this, &controls, &descs->controls);
}

// 0x824BA7D0, the deleting destructor
WeaponBlockNetFieldDescs::~WeaponBlockNetFieldDescs() = default;

// 0x826284E8
void WeaponBlockNetFieldDescs::AddFields()
{
    VehicleBlockNetFieldDescs::AddFields();
}

// 0x824BA828, the deleting destructor
WeaponBlockNetFields::~WeaponBlockNetFields() = default;

// 0x826284F0
void WeaponBlockNetFields::InstallFields()
{
    VehicleBlockNetFields::InstallFields();
}

// 0x824BAA18, the deleting destructor
// 0x824BA880, its body: the members' destructors.
WeaponControlsNetFieldDescs::~WeaponControlsNetFieldDescs() = default;

// 0x82628CB0
void WeaponControlsNetFieldDescs::AddFields()
{
    NetDef_SetRange(&fireSignal, 0, 0, 31);
    NetDef_AddToBlock(&fireSignal, this, "Fire sig");
    NetDef_AddToBlock(&turretOrientation, this, "Turret orientation");
}

// 0x8235EBC0, the deleting destructor
WeaponFireSignalField::~WeaponFireSignalField() = default;

// 0x824BFA70
void WeaponFireSignalField::OnRemoteChanged()
{
    WeaponFireSignalField_PassOnShots(this);
}

// 0x824BFA70
void WeaponFireSignalField::OnLocalChanged()
{
    WeaponFireSignalField_PassOnShots(this);
}

// 0x824C01D0
void WeaponFireSignalField_PassOnShots(WeaponFireSignalField* field)
{
    const uint32_t delta = NetCounter_Delta(field, &field->lastCount);
    auto* const controls = static_cast<VehicleBlockWeaponNetObjControls*>(Watcher(field->watcher));
    if (controls && controls->blockNetObject)
        VehicleBlockWeaponNetObjControls_FireShots(controls, delta);
    NoteCount(field);
}

// 0x82628BF8
void VehicleBlockWeaponNetObjControls_FireShots(VehicleBlockWeaponNetObjControls* controls, uint32_t count)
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
void WeaponControlsNetFields::InstallFields()
{
    auto* const descs = static_cast<WeaponControlsNetFieldDescs*>(this->descs);
    InstallField(this, &fireSignal, &descs->fireSignal);
    NetFieldValue_Assign(&fireSignal.current, &descs->fireSignal.defaultValue);
    InstallField(this, &turretOrientation, &descs->turretOrientation);
}