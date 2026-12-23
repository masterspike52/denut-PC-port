#include "game/net_actor_fields.h"

#include "core/system_clock.h"
#include "game/actor_net_object.h"
#include "game/entity.h"

// 0x8235B330, the deleting destructor
// 0x8235B0A8, its body: the members' destructors.
ActorNetFieldDescs::~ActorNetFieldDescs() = default;

// 0x8227F210. An actor's velocities go on their own.
void ActorNetFieldDescs::vf1()
{
    velocitiesFollowPosition = 0;
    AvatarNetFieldDescs::vf1();
    Group8267B128(&state, this, "State");
    SetValueByte(&isTruePlayer.defaultValue, 0);
    Group8267B128(&isTruePlayer, this, "True Player");
    SetValueByte(&isEnabled.defaultValue, 1);
    Group8267B128(&isEnabled, this, "Enabled");
}

// 0x824BFDB0, the deleting destructor
ActorStateField::~ActorStateField() = default;

// 0x8235E618
void ActorStateField::vf1()
{
    if (watcher)
        FnTable82116960_util(static_cast<MultiplayerObject*>(watcher), watchedField, true);
}

// 0x8235E5F8
void ActorStateField::vf3()
{
    if (watcher)
        FnTable82116960_util(static_cast<MultiplayerObject*>(watcher), watchedField, false);
}

// 0x8227EEC8
void FnTable82116960_util(MultiplayerObject* net, NetField* field, bool beforeChange)
{
    constexpr uint64_t kStateHoldMs = 300;
    if (beforeChange || field != &static_cast<ActorNetFields*>(net->fields)->state)
        return;
    auto* const actor = static_cast<ActorNetObj*>(net);
    actor->stateDueTime = SystemClock_GetInstance()->GetMilliseconds() + kStateHoldMs;
    actor->hasNewState = 1;
}

// 0x8235EC18, the deleting destructor
ActorEnabledField::~ActorEnabledField() = default;

// 0x8235E658
void ActorEnabledField::vf1()
{
    if (watcher)
        FnTable8211699C_shared(static_cast<MultiplayerObject*>(watcher), watchedField, true);
}

// 0x8235E638
void ActorEnabledField::vf3()
{
    if (watcher)
        FnTable8211699C_shared(static_cast<MultiplayerObject*>(watcher), watchedField, false);
}

// 0x8227EF48
void FnTable8211699C_shared(MultiplayerObject* net, NetField* field, bool beforeChange)
{
    ActorEnabledField* const enabled = &static_cast<ActorNetFields*>(net->fields)->isEnabled;
    if (beforeChange || field != enabled)
        return;
    if (Entity* const entity = static_cast<AvatarNetObj*>(net)->GetEntity())
        entity->isEnabled = static_cast<uint8_t>(enabled->vf14());
}

// 0x8235B120
ActorNetFields::ActorNetFields(MultiplayerObject* object) : AvatarNetFields(object) {}

// 0x8235B388, the deleting destructor
// 0x8235B2A0, its body: the members' destructors.
ActorNetFields::~ActorNetFields() = default;

// 0x8227F2E8. The fields start at their descriptions' defaults.
void ActorNetFields::vf2()
{
    AvatarNetFields::vf2();
    auto* const descs = static_cast<ActorNetFieldDescs*>(this->descs);
    InstallField(this, &state, &descs->state);
    Common_util_8227F428(&state.current, &descs->state.defaultValue);
    InstallField(this, &isTruePlayer, &descs->isTruePlayer);
    Common_util_8227F428(&isTruePlayer.current, &descs->isTruePlayer.defaultValue);
    InstallField(this, &isEnabled, &descs->isEnabled);
    Common_util_8227F428(&isEnabled.current, &descs->isEnabled.defaultValue);
}

// 0x8235B6F8, the deleting destructor
PropNetFieldDescs::~PropNetFieldDescs() = default;

// 0x823703B0
void PropNetFieldDescs::vf1()
{
    AvatarNetFieldDescs::vf1();
}

// 0x824B7D60, the deleting destructor
// 0x824B7B90, its body: the members' destructors.
BanjoactorNetFieldDescs::~BanjoactorNetFieldDescs() = default;

// 0x823D2DB8
void BanjoactorNetFieldDescs::vf1()
{
    ActorNetFieldDescs::vf1();
    NetDef_SetNoKey(&groupUserKey);
    Group8267B128(&groupUserKey, this, "Group User NetObjID");
    SetValueByte(&isLiveChallengeParticipant.defaultValue, 1);
    Group8267B128(&isLiveChallengeParticipant, this, "Live Challenge Participant");
    NetDef_SetNoKey(&carryAvatarKey);
    Group8267B128(&carryAvatarKey, this, "Carry Avatar NetObjID");
    SetValueByte(&isInGarage.defaultValue, 0);
    Group8267B128(&isInGarage, this, "Is in garage");
}

// 0x824B7C00
BanjoactorNetFields::BanjoactorNetFields(MultiplayerObject* object) : ActorNetFields(object) {}

// 0x824B7DB8, the deleting destructor
// 0x824B7CF0, its body: the members' destructors.
BanjoactorNetFields::~BanjoactorNetFields() = default;

// 0x823D2EE8
void BanjoactorNetFields::vf2()
{
    ActorNetFields::vf2();
    auto* const descs = static_cast<BanjoactorNetFieldDescs*>(this->descs);
    InstallField(this, &groupUserKey, &descs->groupUserKey);
    InstallField(this, &isLiveChallengeParticipant, &descs->isLiveChallengeParticipant);
    Common_util_8227F428(&isLiveChallengeParticipant.current, &descs->isLiveChallengeParticipant.defaultValue);
    InstallField(this, &carryAvatarKey, &descs->carryAvatarKey);
    InstallField(this, &isInGarage, &descs->isInGarage);
    Common_util_8227F428(&isInGarage.current, &descs->isInGarage.defaultValue);
}

// 0x824B8828, the deleting destructor
// 0x824B87D8, its body: the member's destructor.
HoopNetFieldDescs::~HoopNetFieldDescs() = default;

// 0x82434C50
void HoopNetFieldDescs::vf1()
{
    AvatarNetFieldDescs::vf1();
    NetDef_SetRange(&hoopScore, 0, 0, 127);
    Group8267B128(&hoopScore, this, "Hoop Score");
}

// 0x824B8880
ProjectileNetFieldDescs::ProjectileNetFieldDescs() = default;

// 0x824B8C38, the deleting destructor
// 0x824B8960, its body: the members' destructors.
ProjectileNetFieldDescs::~ProjectileNetFieldDescs() = default;

// 0x82417328
void ProjectileNetFieldDescs::vf1()
{
    AvatarNetFieldDescs::vf1();
    NetDef_SetNoKey(&firingBlockKey);
    Group8267B128(&firingBlockKey, this, "Firing block ID");
    NetDef_SetNoKey(&attachedVehicleKey);
    Group8267B128(&attachedVehicleKey, this, "Attached Vehicle ID");
    SetValueByte(&isExpired.defaultValue, 0);
    Group8267B128(&isExpired, this, "Expired");
    Group8267B128(&explosionPosition, this, "Explosion Location");
    Group8267B128(&relativeExplosionPosition, this, "Relative Explosion Location");
    NetDef_SetNoKey(&hitVehicleKey);
    Group8267B128(&hitVehicleKey, this, "Hit Vehicle ID");
    SetValueByte(&finishedUsing.defaultValue, 0);
    Group8267B128(&finishedUsing, this, "Finished Using");
    NetDef_SetRange(&subState, 0, 0, 3);
    Group8267B128(&subState, this, "Sub State");
}

// 0x824B8A10
ProjectileNetFields::ProjectileNetFields(MultiplayerObject* object) : AvatarNetFields(object) {}

// 0x824B8C90, the deleting destructor
// 0x824B8B88, its body: the members' destructors.
ProjectileNetFields::~ProjectileNetFields() = default;

// 0x82417560
void ProjectileNetFields::vf2()
{
    AvatarNetFields::vf2();
    auto* const descs = static_cast<ProjectileNetFieldDescs*>(this->descs);
    InstallField(this, &firingBlockKey, &descs->firingBlockKey);
    InstallField(this, &attachedVehicleKey, &descs->attachedVehicleKey);
    InstallField(this, &finishedUsing, &descs->finishedUsing);
    Common_util_8227F428(&finishedUsing.current, &descs->finishedUsing.defaultValue);
    InstallField(this, &isExpired, &descs->isExpired);
    Common_util_8227F428(&isExpired.current, &descs->isExpired.defaultValue);
    InstallField(this, &explosionPosition, &descs->explosionPosition);
    InstallField(this, &relativeExplosionPosition, &descs->relativeExplosionPosition);
    InstallField(this, &hitVehicleKey, &descs->hitVehicleKey);
    InstallField(this, &subState, &descs->subState);
    Common_util_8227F428(&subState.current, &descs->subState.defaultValue);
}