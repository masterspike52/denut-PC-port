#include "game/avatar_net_fields.h"

// 0x822B3930
void AvatarNetFieldDescs::AddFields()
{
    constexpr uint8_t kMostWorldSlot = 3;
    constexpr uint8_t kNoWorldSlot = 2;
    constexpr int32_t kNoPlayer = -1;
    constexpr int32_t kLastPlayer = 7;
    constexpr uint32_t kMostWarpSignal = 8;
    ObjNetFieldDescs::AddFields();
    NetDef_SetRange(&sceneId, kNoWorldSlot, 0, kMostWorldSlot);
    NetDef_AddToBlock(&sceneId, this, "SceneID");
    NetDef_AddToBlock(&position, this, "Position");
    NetDef_AddToBlock(&rotation, this, "Rotation");
    NetDef_AddToBlock(&linearVelocity, this, "Linear Velocity");
    NetDef_AddToBlock(&angularVelocity, this, "Angular velocity");
    position.bypassesDirtyList = 1;
    rotation.bypassesDirtyList = 1;
    linearVelocity.bypassesDirtyList = 1;
    angularVelocity.bypassesDirtyList = 1;
    clearsPeerStates = 1;
    NetDef_ChainTo(&rotation, &position);
    if (velocitiesFollowPosition)
    {
        NetDef_ChainTo(&linearVelocity, &position);
        NetDef_ChainTo(&angularVelocity, &position);
    }
    NetDef_SetRange(&gameRef, 0, 0, 0xFFFFFFFF);
    gameRef.minByte = 0;
    NetDef_AddToBlock(&gameRef, this, "Game Ref");
    SetValueByte(&isGlobal.defaultValue, 0);
    NetDef_AddToBlock(&isGlobal, this, "Global");
    SetValueByte(&createdCorrectly.defaultValue, 0);
    NetDef_AddToBlock(&createdCorrectly, this, "Created correctly");
    NetDef_SetRange(&creatorPlayerId, kNoPlayer, kNoPlayer, kLastPlayer);
    creatorPlayerId.minByte = 0;
    NetDef_AddToBlock(&creatorPlayerId, this, "Creator Player ID");
    NetDef_AddToBlock(&hide, this, "Hide");
    NetDef_SetRange(&warpSignal, 0, 0, kMostWarpSignal);
    warpSignal.minByte = 0;
    NetDef_AddToBlock(&warpSignal, this, "Warp Signal");
    warpSignal.unk54 = 1;
}

// 0x8235AAA0
AvatarNetFields::AvatarNetFields(MultiplayerObject* object) : ObjNetFields(object) {}

// 0x8235ADF8
// 0x8235B050, the deleting destructor
AvatarNetFields::~AvatarNetFields() = default;

// 0x822B3C98. The scalars start at their descriptions' defaults.
// 0x823703B8, from PropNetFields's vtable
void AvatarNetFields::InstallFields()
{
    ObjNetFields::InstallFields();
    auto* const descs = static_cast<AvatarNetFieldDescs*>(this->descs);
    InstallField(this, &sceneId, &descs->sceneId);
    NetFieldValue_Assign(&sceneId.current, &descs->sceneId.defaultValue);
    InstallField(this, &position, &descs->position);
    InstallField(this, &rotation, &descs->rotation);
    InstallField(this, &linearVelocity, &descs->linearVelocity);
    InstallField(this, &angularVelocity, &descs->angularVelocity);
    InstallField(this, &gameRef, &descs->gameRef);
    NetFieldValue_Assign(&gameRef.current, &descs->gameRef.defaultValue);
    InstallField(this, &isGlobal, &descs->isGlobal);
    NetFieldValue_Assign(&isGlobal.current, &descs->isGlobal.defaultValue);
    InstallField(this, &createdCorrectly, &descs->createdCorrectly);
    NetFieldValue_Assign(&createdCorrectly.current, &descs->createdCorrectly.defaultValue);
    InstallField(this, &creatorPlayerId, &descs->creatorPlayerId);
    NetFieldValue_Assign(&creatorPlayerId.current, &descs->creatorPlayerId.defaultValue);
    InstallField(this, &hide, &descs->hide);
    InstallField(this, &warpSignal, &descs->warpSignal);
    NetFieldValue_Assign(&warpSignal.current, &descs->warpSignal.defaultValue);
}

// 0x8235B750, the deleting destructor
PropNetFields::~PropNetFields() = default;

// 0x824B8568
// 0x824B8610, the deleting destructor
BallNetFields::~BallNetFields() = default;

// 0x823F32B0
void BallNetFields::InstallFields()
{
    AvatarNetFields::InstallFields();
    auto* const descs = static_cast<BallNetFieldDescs*>(this->descs);
    InstallField(this, &lastContactId, &descs->lastContactId);
    NetFieldValue_Assign(&lastContactId.current, &descs->lastContactId.defaultValue);
}
