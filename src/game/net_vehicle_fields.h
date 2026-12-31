#pragma once

#include <cstdint>

#include "game/avatar_net_fields.h"
#include "game/net_base_fields.h"

class VehicleBlockWeaponNetObjControls; // 0x821616C0

// The fields of the vehicles', their blocks' and the block controls' net objects, with their descriptions.

// vtable 0x82143090, 2400 bytes on the Xbox: a vehicle's descriptions, made into VehicleNetFields.
struct VehicleNetFieldDescs : AvatarNetFieldDescs
{
    VehicleNetFieldDescs();           // 0x824B9E28
    ~VehicleNetFieldDescs() override; // 0x824B9ED8; 0x824BA388 deletes
    void AddFields() override;              // 0x825F2070

    NetDefU8_c resources[3]; // 0x568, "Resource {Fuel}", "{Ammo}" and "{Power}", 0 to 25, 25 to start
    // 0x688, "Pad": the driver's input, as NetField_WriteQuantizedTriple packs it, sent along with the position.
    NetDefPackedBitsOneToAll_c<3, 2, 2> pad; // 0x688
    NetDefU8_c damageLevel;                  // 0x6E0, "Damage level", 0 to 15, 15 to start
    NetDefBool_c damagedEffect;              // 0x740, "Damaged Effect"
    NetDefVariable_c blockList;              // 0x798, "Block List"
    NetDefBool_c isRewinding;                // 0x7F0, "Rewinding"
    NetDefBool_c isBlueprintLocked;          // 0x848, "Blueprint Is locked"
    NetDefBool_c removesRustballs;           // 0x8A0, "Remove rustballs"
    NetDefU32_c invulnerableSignal;          // 0x8F8, "Invulnerable signal", 0 to 8
};

// vtable 0x82143098: the "Rewinding" field, whose value goes to its watcher's vehicle. Slots 1 and 9 only ask the
// watcher for its fields.
class VehicleRewindingField : public NetWatchedField<NetByteField>
{
public:
    VehicleRewindingField() : NetWatchedField<NetByteField>(0) {}
    ~VehicleRewindingField() override; // 0x8235EC18 deletes
    void OnRemoteChanging() override;               // 0x824BE948
    void OnRemoteChanged() override;               // 0x824BF9C0
    void OnLocalChanging() override;               // 0x824BE948
    void OnLocalChanged() override;              // 0x824BF9C0
};

// vtable 0x82143054: the "Invulnerable signal" field, a count of the times the vehicle turned invulnerable. A new
// one shows the effect on the machines that don't own it.
class VehicleInvulnerableSignalField : public NetWordField
{
public:
    VehicleInvulnerableSignalField() : NetWordField(4) {}
    ~VehicleInvulnerableSignalField() override; // 0x8235EBC0 deletes
    void OnRemoteChanged() override;                        // 0x824BFA60
    void OnLocalChanged() override;                       // 0x824BFA60

    void* watcher = nullptr; // 0x38, the watcher, a MultiplayerObject
    uint32_t lastCount = 0;  // 0x3C, the count last seen
};
void VehicleInvulnerableSignalField_ShowEffect(VehicleInvulnerableSignalField* field); // 0x824C0000

// vtable 0x82143048, 1676 bytes on the Xbox: a vehicle's fields.
class VehicleNetFields : public AvatarNetFields
{
public:
    explicit VehicleNetFields(MultiplayerObject* object); // 0x824B9FA8
    ~VehicleNetFields() override;                         // 0x824BA2A8; 0x824BA3E0 deletes
    void InstallFields() override;                                  // 0x825F2320

    NetByteField resources[3]{NetByteField(2), NetByteField(2), NetByteField(2)}; // 0x410, "Resource {...}"
    NetBytesFieldOf<1> pad;                            // 0x4B8, "Pad"
    NetByteField damageLevel{2};                       // 0x4F0, "Damage level"
    NetByteField damagedEffect{0};                     // 0x528, "Damaged Effect"
    NetWordField blockList{8};                         // 0x560, "Block List", a counted object
    VehicleRewindingField isRewinding;                 // 0x598, "Rewinding"
    NetByteField isBlueprintLocked{0};                 // 0x5DC, "Blueprint Is locked"
    NetByteField removesRustballs{0};                  // 0x614, "Remove rustballs"
    VehicleInvulnerableSignalField invulnerableSignal; // 0x64C, "Invulnerable signal"
};
// Inlined: a vehicle's fields.
inline VehicleNetFields* VehicleFields(const MultiplayerObject* vehicle)
{
    return static_cast<VehicleNetFields*>(vehicle->fields);
}

// vtable 0x821431A0, 652 bytes on the Xbox: a vehicle block's descriptions, made into VehicleBlockNetFields.
struct VehicleBlockNetFieldDescs : ObjNetFieldDescs
{
    ~VehicleBlockNetFieldDescs() override; // 0x824BA528; 0x824BA720 deletes
    void AddFields() override;                   // 0x82616F40

    NetDefNetObjID_c controls; // 0x164, "Controls"
    NetDefU32_c activation;    // 0x1BC, "Activation", 0 to 15
    NetDefU32_c blockState;    // 0x224, "Block State", 0 to 6
};

// vtable 0x82143164: the "Activation" field, a count of the times the block was used, which its watcher is told of.
class BlockActivationField : public NetWordField
{
public:
    BlockActivationField() : NetWordField(4) {}
    ~BlockActivationField() override; // 0x8235EBC0 deletes
    void OnRemoteChanged() override;              // 0x824BFA68
    void OnLocalChanged() override;             // 0x824BFA68

    void* watcher = nullptr; // 0x38, the watcher, a VehicleBlockNetObject
    uint32_t lastCount = 0;  // 0x3C, the count last seen
};
void BlockActivationField_PassOnActivations(BlockActivationField* field); // 0x824C00F0

// vtable 0x82143158, 524 bytes on the Xbox: a vehicle block's fields.
class VehicleBlockNetFields : public ObjNetFields
{
public:
    explicit VehicleBlockNetFields(MultiplayerObject* object); // 0x824BA5A0
    ~VehicleBlockNetFields() override;                         // 0x824BA6A8; 0x824BA778 deletes
    void InstallFields() override;                                       // 0x82617080

    NetBytesFieldOf<4> controls;     // 0x15C, "Controls", the key of the object that aims it
    BlockActivationField activation; // 0x194, "Activation"
    NetWordField blockState{4};      // 0x1D4, "Block State"
};

// vtable 0x821431B4, 652 bytes on the Xbox: a weapon block's descriptions, no more than those.
struct WeaponBlockNetFieldDescs : VehicleBlockNetFieldDescs
{
    ~WeaponBlockNetFieldDescs() override; // 0x824BA7D0 deletes
    void AddFields() override;                  // 0x826284E8
};

// vtable 0x821431A8, 524 bytes on the Xbox: a weapon block's fields, likewise.
class WeaponBlockNetFields : public VehicleBlockNetFields
{
public:
    explicit WeaponBlockNetFields(MultiplayerObject* object) : VehicleBlockNetFields(object) {} // inlined in 0x824C0868
    ~WeaponBlockNetFields() override; // 0x824BA828 deletes
    void InstallFields() override;              // 0x826284F0
};

// vtable 0x82143204, 244 bytes on the Xbox: a weapon block's controls' descriptions, made into WeaponControlsNetFields.
struct WeaponControlsNetFieldDescs : LiveNetFieldDescs
{
    ~WeaponControlsNetFieldDescs() override; // 0x824BA880; 0x824BAA18 deletes
    void AddFields() override;                     // 0x82628CB0

    NetDefU32_c fireSignal;                      // 0x34, "Fire sig", 0 to 31
    NetDefUnitQuat2OneToAll_c turretOrientation; // 0x9C, "Turret orientation"
};

// vtable 0x821431C8: the "Fire sig" field, a count of the shots, which its watcher's block fires.
class WeaponFireSignalField : public NetWordField
{
public:
    WeaponFireSignalField() : NetWordField(4) {}
    ~WeaponFireSignalField() override; // 0x8235EBC0 deletes
    void OnRemoteChanged() override;               // 0x824BFA70
    void OnLocalChanged() override;              // 0x824BFA70

    void* watcher = nullptr; // 0x38, the watcher, a VehicleBlockWeaponNetObjControls
    uint32_t lastCount = 0;  // 0x3C, the count last seen
};
void WeaponFireSignalField_PassOnShots(WeaponFireSignalField* field); // 0x824C01D0
// Has the controls' block fire count times on the machines that don't own the controls.
void VehicleBlockWeaponNetObjControls_FireShots(VehicleBlockWeaponNetObjControls* controls, uint32_t count); // 0x82628BF8

// vtable 0x821431BC, 300 bytes on the Xbox: a weapon block's controls' fields.
class WeaponControlsNetFields : public NetObjectFields
{
public:
    explicit WeaponControlsNetFields(MultiplayerObject* object); // 0x824BA8F0
    ~WeaponControlsNetFields() override;                         // 0x824BA9A8; 0x824BAA70 deletes
    void InstallFields() override;                                         // 0x82628D60

    WeaponFireSignalField fireSignal;     // 0xB4, "Fire sig"
    NetBytesFieldOf<4> turretOrientation; // 0xF4, "Turret orientation"
};
