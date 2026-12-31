#pragma once

#include "game/multiplayer.h"
#include "game/net_base_fields.h"

// vtable 0x821166BC, 1040 bytes on the Xbox: an entity's fields, which AvatarNetFieldDescs describes. Its net object,
// a AvatarNetObj, watches those that can.
class AvatarNetFields : public ObjNetFields
{
public:
    explicit AvatarNetFields(MultiplayerObject* object); // 0x8235AAA0
    ~AvatarNetFields() override;                         // 0x8235ADF8; 0x8235B050 deletes
    void InstallFields() override;                                 // 0x822B3C98

    NetByteField sceneId{2};          // 0x15C, "SceneID": its world's slot, 2 for none
    PositionNetField position;        // 0x194, "Position"
    RotationNetField rotation;        // 0x1DC, "Rotation"
    VelocityNetField linearVelocity;  // 0x224, "Linear Velocity"
    VelocityNetField angularVelocity; // 0x268, "Angular velocity"
    NetWordField gameRef{4};          // 0x2AC, "Game Ref"
    NetByteField isGlobal{0};         // 0x2E4, "Global"
    NetByteField createdCorrectly{0}; // 0x31C, "Created correctly": each machine's own
    NetWordField creatorPlayerId{3};  // 0x354, "Creator Player ID", -1 for none
    HideNetField hide;                // 0x38C, "Hide": four bits
    WarpSignalField warpSignal{4};    // 0x3D0, "Warp Signal"
};

// vtable 0x82116A38, 1040 bytes on the Xbox: a prop's fields, no more than those.
class PropNetFields : public AvatarNetFields
{
public:
    explicit PropNetFields(MultiplayerObject* object) : AvatarNetFields(object) {} // inlined in 0x8235F808
    ~PropNetFields() override; // 0x8235B750 deletes
};

// vtable 0x82142DEC, 1096 bytes on the Xbox: a ball's and a hoop's fields.
class BallNetFields : public AvatarNetFields
{
public:
    explicit BallNetFields(MultiplayerObject* object) : AvatarNetFields(object) {} // inlined in 0x824C0948
    ~BallNetFields() override; // 0x824B8568; 0x824B8610 deletes
    void InstallFields() override;       // 0x823F32B0

    NetByteField lastContactId{2}; // 0x410, the player value of the last to touch it
};
