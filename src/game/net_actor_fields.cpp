#include "game/net_actor_fields.h"

#include "core/system_clock.h"
#include "game/actor_net_object.h"
#include "game/entity.h"

// 0x8235B330, the deleting destructor
// 0x8235B0A8, its body: the members' destructors.
ActorNetFieldDescs::~ActorNetFieldDescs() = default;

// 0x8227F210. An actor's velocities go on their own.
void ActorNetFieldDescs::AddFields()
{
    velocitiesFollowPosition = 0;
    AvatarNetFieldDescs::AddFields();
    NetDef_AddToBlock(&state, this, "State");
    SetValueByte(&isTruePlayer.defaultValue, 0);
    NetDef_AddToBlock(&isTruePlayer, this, "True Player");
    SetValueByte(&isEnabled.defaultValue, 1);
    NetDef_AddToBlock(&isEnabled, this, "Enabled");
}

// 0x824BFDB0, the deleting destructor
ActorStateField::~ActorStateField() = default;

// 0x8235E618
void ActorStateField::OnRemoteChanging()
{
    if (watcher)
        ActorNetObj_OnStateFieldChanged(static_cast<MultiplayerObject*>(watcher), watchedField, true);
}

// 0x8235E5F8
void ActorStateField::OnRemoteChanged()
{
    if (watcher)
        ActorNetObj_OnStateFieldChanged(static_cast<MultiplayerObject*>(watcher), watchedField, false);
}

// 0x8227EEC8
void ActorNetObj_OnStateFieldChanged(MultiplayerObject* net, NetField* field, bool beforeChange)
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
void ActorEnabledField::OnRemoteChanging()
{
    if (watcher)
        ActorNetObj_OnEnabledFieldChanged(static_cast<MultiplayerObject*>(watcher), watchedField, true);
}

// 0x8235E638
void ActorEnabledField::OnRemoteChanged()
{
    if (watcher)
        ActorNetObj_OnEnabledFieldChanged(static_cast<MultiplayerObject*>(watcher), watchedField, false);
}

// 0x8227EF48
void ActorNetObj_OnEnabledFieldChanged(MultiplayerObject* net, NetField* field, bool beforeChange)
{
    ActorEnabledField* const enabled = &static_cast<ActorNetFields*>(net->fields)->isEnabled;
    if (beforeChange || field != enabled)
        return;
    if (Entity* const entity = static_cast<AvatarNetObj*>(net)->GetEntity())
        entity->isEnabled = static_cast<uint8_t>(enabled->GetLocalValue());
}

// 0x8235B120
ActorNetFields::ActorNetFields(MultiplayerObject* object) : AvatarNetFields(object) {}

// 0x8235B388, the deleting destructor
// 0x8235B2A0, its body: the members' destructors.
ActorNetFields::~ActorNetFields() = default;

// 0x8227F2E8. The fields start at their descriptions' defaults.
void ActorNetFields::InstallFields()
{
    AvatarNetFields::InstallFields();
    auto* const descs = static_cast<ActorNetFieldDescs*>(this->descs);
    InstallField(this, &state, &descs->state);
    NetFieldValue_Assign(&state.current, &descs->state.defaultValue);
    InstallField(this, &isTruePlayer, &descs->isTruePlayer);
    NetFieldValue_Assign(&isTruePlayer.current, &descs->isTruePlayer.defaultValue);
    InstallField(this, &isEnabled, &descs->isEnabled);
    NetFieldValue_Assign(&isEnabled.current, &descs->isEnabled.defaultValue);
}

// 0x8235B6F8, the deleting destructor
PropNetFieldDescs::~PropNetFieldDescs() = default;

// 0x823703B0
void PropNetFieldDescs::AddFields()
{
    AvatarNetFieldDescs::AddFields();
}

// 0x824B7D60, the deleting destructor
// 0x824B7B90, its body: the members' destructors.
BanjoactorNetFieldDescs::~BanjoactorNetFieldDescs() = default;

// 0x823D2DB8
void BanjoactorNetFieldDescs::AddFields()
{
    ActorNetFieldDescs::AddFields();
    NetDef_SetNoKey(&groupUserKey);
    NetDef_AddToBlock(&groupUserKey, this, "Group User NetObjID");
    SetValueByte(&isLiveChallengeParticipant.defaultValue, 1);
    NetDef_AddToBlock(&isLiveChallengeParticipant, this, "Live Challenge Participant");
    NetDef_SetNoKey(&carryAvatarKey);
    NetDef_AddToBlock(&carryAvatarKey, this, "Carry Avatar NetObjID");
    SetValueByte(&isInGarage.defaultValue, 0);
    NetDef_AddToBlock(&isInGarage, this, "Is in garage");
}

// 0x824B7C00
BanjoactorNetFields::BanjoactorNetFields(MultiplayerObject* object) : ActorNetFields(object) {}

// 0x824B7DB8, the deleting destructor
// 0x824B7CF0, its body: the members' destructors.
BanjoactorNetFields::~BanjoactorNetFields() = default;

// 0x823D2EE8
void BanjoactorNetFields::InstallFields()
{
    ActorNetFields::InstallFields();
    auto* const descs = static_cast<BanjoactorNetFieldDescs*>(this->descs);
    InstallField(this, &groupUserKey, &descs->groupUserKey);
    InstallField(this, &isLiveChallengeParticipant, &descs->isLiveChallengeParticipant);
    NetFieldValue_Assign(&isLiveChallengeParticipant.current, &descs->isLiveChallengeParticipant.defaultValue);
    InstallField(this, &carryAvatarKey, &descs->carryAvatarKey);
    InstallField(this, &isInGarage, &descs->isInGarage);
    NetFieldValue_Assign(&isInGarage.current, &descs->isInGarage.defaultValue);
}

// 0x824B8828, the deleting destructor
// 0x824B87D8, its body: the member's destructor.
HoopNetFieldDescs::~HoopNetFieldDescs() = default;

// 0x82434C50
void HoopNetFieldDescs::AddFields()
{
    AvatarNetFieldDescs::AddFields();
    NetDef_SetRange(&hoopScore, 0, 0, 127);
    NetDef_AddToBlock(&hoopScore, this, "Hoop Score");
}

// 0x824B8880
ProjectileNetFieldDescs::ProjectileNetFieldDescs() = default;

// 0x824B8C38, the deleting destructor
// 0x824B8960, its body: the members' destructors.
ProjectileNetFieldDescs::~ProjectileNetFieldDescs() = default;

// 0x82417328
void ProjectileNetFieldDescs::AddFields()
{
    AvatarNetFieldDescs::AddFields();
    NetDef_SetNoKey(&firingBlockKey);
    NetDef_AddToBlock(&firingBlockKey, this, "Firing block ID");
    NetDef_SetNoKey(&attachedVehicleKey);
    NetDef_AddToBlock(&attachedVehicleKey, this, "Attached Vehicle ID");
    SetValueByte(&isExpired.defaultValue, 0);
    NetDef_AddToBlock(&isExpired, this, "Expired");
    NetDef_AddToBlock(&explosionPosition, this, "Explosion Location");
    NetDef_AddToBlock(&relativeExplosionPosition, this, "Relative Explosion Location");
    NetDef_SetNoKey(&hitVehicleKey);
    NetDef_AddToBlock(&hitVehicleKey, this, "Hit Vehicle ID");
    SetValueByte(&finishedUsing.defaultValue, 0);
    NetDef_AddToBlock(&finishedUsing, this, "Finished Using");
    NetDef_SetRange(&subState, 0, 0, 3);
    NetDef_AddToBlock(&subState, this, "Sub State");
}

// 0x824B8A10
ProjectileNetFields::ProjectileNetFields(MultiplayerObject* object) : AvatarNetFields(object) {}

// 0x824B8C90, the deleting destructor
// 0x824B8B88, its body: the members' destructors.
ProjectileNetFields::~ProjectileNetFields() = default;

// 0x82417560
void ProjectileNetFields::InstallFields()
{
    AvatarNetFields::InstallFields();
    auto* const descs = static_cast<ProjectileNetFieldDescs*>(this->descs);
    InstallField(this, &firingBlockKey, &descs->firingBlockKey);
    InstallField(this, &attachedVehicleKey, &descs->attachedVehicleKey);
    InstallField(this, &finishedUsing, &descs->finishedUsing);
    NetFieldValue_Assign(&finishedUsing.current, &descs->finishedUsing.defaultValue);
    InstallField(this, &isExpired, &descs->isExpired);
    NetFieldValue_Assign(&isExpired.current, &descs->isExpired.defaultValue);
    InstallField(this, &explosionPosition, &descs->explosionPosition);
    InstallField(this, &relativeExplosionPosition, &descs->relativeExplosionPosition);
    InstallField(this, &hitVehicleKey, &descs->hitVehicleKey);
    InstallField(this, &subState, &descs->subState);
    NetFieldValue_Assign(&subState.current, &descs->subState.defaultValue);
}