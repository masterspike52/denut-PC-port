#include "game/avatar_net_fields.h"

// 0x822B3930
void AvatarNetFieldDescs::vf1()
{
    constexpr uint8_t kMostWorldSlot = 3;
    constexpr uint8_t kNoWorldSlot = 2;
    constexpr int32_t kNoPlayer = -1;
    constexpr int32_t kLastPlayer = 7;
    constexpr uint32_t kMostWarpSignal = 8;
    ObjNetFieldDescs::vf1();
    NetDef_SetRange(&sceneId, kNoWorldSlot, 0, kMostWorldSlot);
    Group8267B128(&sceneId, this, "SceneID");
    Group8267B128(&position, this, "Position");
    Group8267B128(&rotation, this, "Rotation");
    Group8267B128(&linearVelocity, this, "Linear Velocity");
    Group8267B128(&angularVelocity, this, "Angular velocity");
    position.bypassesDirtyList = 1;
    rotation.bypassesDirtyList = 1;
    linearVelocity.bypassesDirtyList = 1;
    angularVelocity.bypassesDirtyList = 1;
    clearsPeerStates = 1;
    Group8267B198(&rotation, &position);
    if (velocitiesFollowPosition)
    {
        Group8267B198(&linearVelocity, &position);
        Group8267B198(&angularVelocity, &position);
    }
    NetDef_SetRange(&gameRef, 0, 0, 0xFFFFFFFF);
    gameRef.minByte = 0;
    Group8267B128(&gameRef, this, "Game Ref");
    SetValueByte(&isGlobal.defaultValue, 0);
    Group8267B128(&isGlobal, this, "Global");
    SetValueByte(&createdCorrectly.defaultValue, 0);
    Group8267B128(&createdCorrectly, this, "Created correctly");
    NetDef_SetRange(&creatorPlayerId, kNoPlayer, kNoPlayer, kLastPlayer);
    creatorPlayerId.minByte = 0;
    Group8267B128(&creatorPlayerId, this, "Creator Player ID");
    Group8267B128(&hide, this, "Hide");
    NetDef_SetRange(&warpSignal, 0, 0, kMostWarpSignal);
    warpSignal.minByte = 0;
    Group8267B128(&warpSignal, this, "Warp Signal");
    warpSignal.unk54 = 1;
}

// 0x8235AAA0
AvatarNetFields::AvatarNetFields(MultiplayerObject* object) : ObjNetFields(object) {}

// 0x8235ADF8
// 0x8235B050, the deleting destructor
AvatarNetFields::~AvatarNetFields() = default;

// 0x822B3C98. The scalars start at their descriptions' defaults.
// 0x823703B8, from PropNetFields's vtable
void AvatarNetFields::vf2()
{
    ObjNetFields::vf2();
    auto* const descs = static_cast<AvatarNetFieldDescs*>(this->descs);
    InstallField(this, &sceneId, &descs->sceneId);
    Common_util_8227F428(&sceneId.current, &descs->sceneId.defaultValue);
    InstallField(this, &position, &descs->position);
    InstallField(this, &rotation, &descs->rotation);
    InstallField(this, &linearVelocity, &descs->linearVelocity);
    InstallField(this, &angularVelocity, &descs->angularVelocity);
    InstallField(this, &gameRef, &descs->gameRef);
    Common_util_8227F428(&gameRef.current, &descs->gameRef.defaultValue);
    InstallField(this, &isGlobal, &descs->isGlobal);
    Common_util_8227F428(&isGlobal.current, &descs->isGlobal.defaultValue);
    InstallField(this, &createdCorrectly, &descs->createdCorrectly);
    Common_util_8227F428(&createdCorrectly.current, &descs->createdCorrectly.defaultValue);
    InstallField(this, &creatorPlayerId, &descs->creatorPlayerId);
    Common_util_8227F428(&creatorPlayerId.current, &descs->creatorPlayerId.defaultValue);
    InstallField(this, &hide, &descs->hide);
    InstallField(this, &warpSignal, &descs->warpSignal);
    Common_util_8227F428(&warpSignal.current, &descs->warpSignal.defaultValue);
}

// 0x8235B750, the deleting destructor
PropNetFields::~PropNetFields() = default;

// 0x824B8568
// 0x824B8610, the deleting destructor
BallNetFields::~BallNetFields() = default;

// 0x823F32B0
void BallNetFields::vf2()
{
    AvatarNetFields::vf2();
    auto* const descs = static_cast<BallNetFieldDescs*>(this->descs);
    InstallField(this, &lastContactId, &descs->lastContactId);
    Common_util_8227F428(&lastContactId.current, &descs->lastContactId.defaultValue);
}
