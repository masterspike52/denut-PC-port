#pragma once

#include <cstdint>

#include "game/avatar_net_fields.h"
#include "game/net_base_fields.h"

// The fields of the actors', players' and avatars' net objects, over an entity's, with their descriptions.

// vtable 0x82116958, 1648 bytes on the Xbox: an actor's descriptions, made into ActorNetFields.
struct ActorNetFieldDescs : AvatarNetFieldDescs
{
    ~ActorNetFieldDescs() override; // 0x8235B0A8; 0x8235B330 deletes
    void AddFields() override;            // 0x8227F210

    NetDefVariable_c state;    // 0x568, "State"
    NetDefBool_c isTruePlayer; // 0x5C0, "True Player"
    NetDefBool_c isEnabled;    // 0x618, "Enabled", set to start
};

// vtable 0x82116960: the "State" field, a new value of which holds its watcher's actor to it a while.
class ActorStateField : public NetWatchedField<NetWordField>
{
public:
    ActorStateField() : NetWatchedField<NetWordField>(8) {}
    ~ActorStateField() override; // 0x824BFDB0 deletes
    void OnRemoteChanging() override;         // 0x8235E618, the hook with 1
    void OnRemoteChanged() override;         // 0x8235E5F8, and with 0
};
// The watcher, an ActorNetObj, takes the time 300 ms from now once its state changed; beforeChange is set before that.
void ActorNetObj_OnStateFieldChanged(MultiplayerObject* net, NetField* field, bool beforeChange); // 0x8227EEC8

// vtable 0x8211699C: the "Enabled" field, whose value goes to its watcher's entity.
class ActorEnabledField : public NetWatchedField<NetByteField>
{
public:
    ActorEnabledField() : NetWatchedField<NetByteField>(0) {}
    ~ActorEnabledField() override; // 0x8235EC18 deletes
    void OnRemoteChanging() override;           // 0x8235E658, the hook with 1
    void OnRemoteChanged() override;           // 0x8235E638, and with 0
};
void ActorNetObj_OnEnabledFieldChanged(MultiplayerObject* net, NetField* field, bool beforeChange); // 0x8227EF48

// vtable 0x8211694C, 1232 bytes on the Xbox: an actor's fields.
class ActorNetFields : public AvatarNetFields
{
public:
    explicit ActorNetFields(MultiplayerObject* object); // 0x8235B120
    ~ActorNetFields() override;                         // 0x8235B2A0; 0x8235B388 deletes
    void InstallFields() override;                                // 0x8227F2E8

    ActorStateField state;        // 0x410, "State"
    NetByteField isTruePlayer{0}; // 0x454, "True Player"
    ActorEnabledField isEnabled;  // 0x48C, "Enabled"
};

// vtable 0x82116A44, 1384 bytes on the Xbox: a prop's descriptions, no more than an entity's.
struct PropNetFieldDescs : AvatarNetFieldDescs
{
    ~PropNetFieldDescs() override; // 0x8235B6F8 deletes
    void AddFields() override;           // 0x823703B0
};

// vtable 0x82142BF4, 2000 bytes on the Xbox: a player's actor's descriptions, made into BanjoactorNetFields.
struct BanjoactorNetFieldDescs : ActorNetFieldDescs
{
    ~BanjoactorNetFieldDescs() override; // 0x824B7B90; 0x824B7D60 deletes
    void AddFields() override;                 // 0x823D2DB8

    NetDefNetObjID_c groupUserKey;           // 0x670, "Group User NetObjID"
    NetDefBool_c isLiveChallengeParticipant; // 0x6C8, "Live Challenge Participant", set to start
    NetDefNetObjID_c carryAvatarKey;         // 0x720, "Carry Avatar NetObjID"
    NetDefBool_c isInGarage;                 // 0x778, "Is in garage"
};

// vtable 0x82142BE8, 1456 bytes on the Xbox: a player's actor's fields.
class BanjoactorNetFields : public ActorNetFields
{
public:
    explicit BanjoactorNetFields(MultiplayerObject* object); // 0x824B7C00
    ~BanjoactorNetFields() override;                         // 0x824B7CF0; 0x824B7DB8 deletes
    void InstallFields() override;                                     // 0x823D2EE8

    NetBytesFieldOf<4> groupUserKey;            // 0x4D0, "Group User NetObjID"
    NetByteField isLiveChallengeParticipant{0}; // 0x508, "Live Challenge Participant"
    NetBytesFieldOf<4> carryAvatarKey;          // 0x540, "Carry Avatar NetObjID"
    NetByteField isInGarage{0};                 // 0x578, "Is in garage"
};

// vtable 0x82142E50, 1480 bytes on the Xbox: a hoop's descriptions, made into BallNetFields.
struct HoopNetFieldDescs : AvatarNetFieldDescs
{
    ~HoopNetFieldDescs() override; // 0x824B87D8; 0x824B8828 deletes
    void AddFields() override;           // 0x82434C50

    NetDefU8_c hoopScore; // 0x568, "Hoop Score", 0 to 127
};

// vtable 0x82142E64, 2104 bytes on the Xbox: a projectile's descriptions, made into ProjectileNetFields.
struct ProjectileNetFieldDescs : AvatarNetFieldDescs
{
    ProjectileNetFieldDescs();           // 0x824B8880
    ~ProjectileNetFieldDescs() override; // 0x824B8960; 0x824B8C38 deletes
    void AddFields() override;                 // 0x82417328

    NetDefNetObjID_c firingBlockKey;                            // 0x568, "Firing block ID"
    NetDefNetObjID_c attachedVehicleKey;                        // 0x5C0, "Attached Vehicle ID"
    NetDefBool_c isExpired;                                     // 0x618, "Expired"
    NetDefQuantisedVector3OneToAll_c explosionPosition;         // 0x670, "Explosion Location"
    NetDefNetObjID_c hitVehicleKey;                             // 0x6C8, "Hit Vehicle ID"
    NetDefQuantisedVector3OneToAll_c relativeExplosionPosition; // 0x720, "Relative Explosion Location"
    NetDefBool_c finishedUsing{2};                              // 0x778, "Finished Using": each machine's own
    NetDefS32_c subState;                                       // 0x7D0, "Sub State", 0 to 3
};

// vtable 0x82142E58, 1488 bytes on the Xbox: a projectile's fields.
class ProjectileNetFields : public AvatarNetFields
{
public:
    explicit ProjectileNetFields(MultiplayerObject* object); // 0x824B8A10
    ~ProjectileNetFields() override;                         // 0x824B8B88; 0x824B8C90 deletes
    void InstallFields() override;                                     // 0x82417560

    NetBytesFieldOf<4> firingBlockKey;            // 0x410, "Firing block ID"
    NetBytesFieldOf<4> attachedVehicleKey;        // 0x448, "Attached Vehicle ID"
    NetByteField isExpired{0};                    // 0x480, "Expired"
    NetBytesFieldOf<6> explosionPosition;         // 0x4B8, "Explosion Location"
    NetBytesFieldOf<4> hitVehicleKey;             // 0x4F0, "Hit Vehicle ID"
    NetBytesFieldOf<6> relativeExplosionPosition; // 0x528, "Relative Explosion Location"
    NetByteField finishedUsing{0};                // 0x560, "Finished Using"
    NetWordField subState{3};                     // 0x598, "Sub State"
};
