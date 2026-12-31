#pragma once

#include <cstdint>

#include "game/multiplayer.h"
#include "game/net_defs.h"

// The fields every object's net object has, an entity's descriptions, and the watched fields an entity's fields use.

// vtable 0x821166D8, 72 bytes on the Xbox: a position field, which tells its two watchers of a change.
class PositionNetField : public NetWatchedField<NetBytesFieldOf<6>>
{
public:
    ~PositionNetField() override; // 0x8235AF28 deletes; 0x8235FBF0 from the 0x38 sub-object
    void OnRemoteChanged() override;          // 0x8235D208, NetObj_OnBaseFieldChanged with 0
    void OnReceiving() override;          // 0x8235A7F0, NetObj_CacheTransformField with 1
    void OnReceived() override;          // 0x8235A810, NetObj_CacheTransformField with 0
    void OnLocalChanged() override;         // 0x8235D228, NetObj_OnBaseFieldChanged with 1

    void* transformWatcher = nullptr; // 0x44, the second, a MultiplayerObject as watcher is
};
// vtable 0x82116788, 72 bytes on the Xbox: a rotation field, likewise.
class RotationNetField : public NetWatchedField<NetBytesFieldOf<4>>
{
public:
    ~RotationNetField() override; // 0x8235AF90 deletes; 0x8235FBE8 from the 0x38 sub-object
    void OnRemoteChanged() override;          // 0x8235D208
    void OnReceiving() override;          // 0x8235A7F0
    void OnReceived() override;          // 0x8235A810
    void OnLocalChanged() override;         // 0x8235D228

    void* transformWatcher = nullptr; // 0x44
};
// vtable 0x82116838, 68 bytes on the Xbox: a packed vector field, with the first watcher only.
class VelocityNetField : public NetWatchedField<NetBytesFieldOf<3>>
{
public:
    ~VelocityNetField() override; // 0x8235EA98 deletes; 0x8235FBE0 from the 0x38 sub-object
    void OnRemoteChanged() override;          // 0x8235D208
    void OnLocalChanged() override;         // 0x8235D228
};
// vtable 0x821168E0, 68 bytes on the Xbox: a one byte field, likewise.
class HideNetField : public NetWatchedField<NetBytesFieldOf<1>>
{
public:
    ~HideNetField() override; // 0x8235EB00 deletes; 0x8235FBD8 from the 0x38 sub-object
    void OnRemoteChanged() override;      // 0x8235D208
    void OnLocalChanged() override;     // 0x8235D228
};

// Inlined in the hooks of the word fields that count up: how far the value is past the last seen one. One far lower
// has wrapped past the field's greatest; one a little lower makes the last seen start over from it.
uint32_t NetCounter_Delta(NetField* field, uint32_t* seen);

// vtable 0x82116890, 64 bytes on the Xbox: a word field that counts up, a new count of which warps its watcher's
// entity.
class WarpSignalField : public NetWordField
{
public:
    explicit WarpSignalField(uint32_t kind) : NetWordField(kind) {}
    ~WarpSignalField() override; // 0x8235EBC0 deletes
    void OnRemoteChanged() override;         // 0x8235E5F0
    void OnLocalChanged() override;        // 0x8235E5F0

    void* watcher = nullptr; // 0x38, the watcher, a AvatarNetObj
    uint32_t lastCount = 0;  // 0x3C, the count last seen
};
// Puts the watcher's entity at its position and rotation, which then go before the fields for two seconds, and tells
// its world.
void WarpSignalField_OnChanged(WarpSignalField* field); // 0x8235F1F0

// vtable 0x821166B4, 356 bytes on the Xbox: the descriptions of the fields every object's net object has.
struct ObjNetFieldDescs : LiveNetFieldDescs
{
    ~ObjNetFieldDescs() override; // 0x8235A500; 0x8235A740 deletes
    void AddFields() override;          // 0x8236B090, AssetNetVars_RegisterFields

    NetDefU32_c assetHash; // 0x34, "Asset hash", 0 to 255
    NetDefU32_c flags;     // 0x9C, "Flags"
    NetDefU8_c criticalId; // 0x104, "Critical ID", 0 to 31
};
// vtable 0x821166A8, 348 bytes on the Xbox: those fields.
class ObjNetFields : public NetObjectFields
{
public:
    explicit ObjNetFields(MultiplayerObject* object); // 0x8235A588
    ~ObjNetFields() override;                         // 0x8235A6B8; 0x8235A798 deletes
    void InstallFields() override;                              // 0x8236B1D0

    NetWordField assetHash{4};  // 0xB4, its object's asset, as its g_networkEnumAssets index
    NetWordField flags{4};      // 0xEC, its object's typeBits
    NetByteField criticalId{2}; // 0x124, the run number it counts under
};

// vtable 0x82116924, 1384 bytes on the Xbox: the descriptions of an entity's fields.
struct AvatarNetFieldDescs : ObjNetFieldDescs
{
    AvatarNetFieldDescs();           // 0x8235A830
    ~AvatarNetFieldDescs() override; // 0x8235A9B0; 0x8235AFF8 deletes
    void AddFields() override;             // 0x822B3930, NetObj_InitBaseFields

    NetDefU8_c sceneId;                          // 0x164, "SceneID"
    NetDefQuantisedVector3OneToAll_c position;   // 0x1C4, "Position"
    NetDefUnitQuat2OneToAll_c rotation;          // 0x21C, "Rotation"
    NetDefVec3Mag7 linearVelocity;               // 0x274, "Linear Velocity"
    NetDefVec3Mag6 angularVelocity;              // 0x2CC, "Angular velocity"
    NetDefU32_c gameRef;                         // 0x324, "Game Ref"
    NetDefBool_c isGlobal;                       // 0x38C, "Global"
    NetDefBool_c createdCorrectly{2};            // 0x3E4, "Created correctly"
    NetDefS32_c creatorPlayerId;                 // 0x43C, "Creator Player ID"
    NetDefPackedBitsOneToAll_c<1, 1, 1, 1> hide; // 0x4A4, "Hide"
    NetDefU32_c warpSignal;                      // 0x4FC, "Warp Signal"
    uint8_t velocitiesFollowPosition = 1; // 0x564, set, the velocities go along with the position
};

// vtable 0x82142DF8, 1480 bytes on the Xbox: the descriptions of a ball's fields.
struct BallNetFieldDescs : AvatarNetFieldDescs
{
    ~BallNetFieldDescs() override; // 0x824B8518; 0x824B85B8 deletes
    void AddFields() override;           // 0x823F3230

    NetDefU8_c lastContactId; // 0x568, "Last Contact ID", 0 to 8, 8 to start
};
