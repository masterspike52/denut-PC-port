#include "game/net_base_fields.h"

#include "core/system_clock.h"
#include "game/avatar_net_fields.h"
#include "game/avatar_net_object.h"
#include "game/entity.h"
#include "game/objects.h"
#include "game/worlds.h"

namespace
{
constexpr uint64_t kWarpHoldMs = 2000;

MultiplayerObject* Watcher(void* watcher)
{
    return static_cast<MultiplayerObject*>(watcher);
}

// The bodies the watched fields' hooks share, one for each class's two watchers.
template <class Field>
void TellWatcher(Field* field, bool setLocally)
{
    if (field->watcher)
        NetObj_OnBaseFieldChanged(Watcher(field->watcher), field->watchedField, setLocally);
}

template <class Field>
void CacheTransform(Field* field, bool before)
{
    if (field->transformWatcher)
        NetObj_CacheTransformField(Watcher(field->transformWatcher), field, before);
}
} // namespace

// 0x8235AF28, the deleting destructor
// 0x8235FBF0, from the 0x38 sub-object
PositionNetField::~PositionNetField() = default;

// 0x8235D208
void PositionNetField::OnRemoteChanged()
{
    TellWatcher(this, false);
}

// 0x8235A7F0
void PositionNetField::OnReceiving()
{
    CacheTransform(this, true);
}

// 0x8235A810
void PositionNetField::OnReceived()
{
    CacheTransform(this, false);
}

// 0x8235D228
void PositionNetField::OnLocalChanged()
{
    TellWatcher(this, true);
}

// 0x8235AF90, the deleting destructor
// 0x8235FBE8, from the 0x38 sub-object
RotationNetField::~RotationNetField() = default;

// 0x8235D208
void RotationNetField::OnRemoteChanged()
{
    TellWatcher(this, false);
}

// 0x8235A7F0
void RotationNetField::OnReceiving()
{
    CacheTransform(this, true);
}

// 0x8235A810
void RotationNetField::OnReceived()
{
    CacheTransform(this, false);
}

// 0x8235D228
void RotationNetField::OnLocalChanged()
{
    TellWatcher(this, true);
}

// 0x8235EA98, the deleting destructor
// 0x8235FBE0, from the 0x38 sub-object
VelocityNetField::~VelocityNetField() = default;

// 0x8235D208
void VelocityNetField::OnRemoteChanged()
{
    TellWatcher(this, false);
}

// 0x8235D228
void VelocityNetField::OnLocalChanged()
{
    TellWatcher(this, true);
}

// 0x8235EB00, the deleting destructor
// 0x8235FBD8, from the 0x38 sub-object
HideNetField::~HideNetField() = default;

// 0x8235D208
void HideNetField::OnRemoteChanged()
{
    TellWatcher(this, false);
}

// 0x8235D228
void HideNetField::OnLocalChanged()
{
    TellWatcher(this, true);
}

uint32_t NetCounter_Delta(NetField* field, uint32_t* seen)
{
    uint32_t count = static_cast<uint32_t>(field->GetLocalValue());
    if (count < *seen)
    {
        const uint32_t most = field->desc->maxWord;
        if (*seen - count >= (most + 1) >> 1)
            count += most + 1;
        else
            *seen = static_cast<uint32_t>(field->GetLocalValue());
    }
    return count - *seen;
}

// 0x8235EBC0, the deleting destructor
WarpSignalField::~WarpSignalField() = default;

// 0x8235E5F0
void WarpSignalField::OnRemoteChanged()
{
    WarpSignalField_OnChanged(this);
}

// 0x8235E5F0
void WarpSignalField::OnLocalChanged()
{
    WarpSignalField_OnChanged(this);
}

// 0x8235F1F0
void WarpSignalField_OnChanged(WarpSignalField* field)
{
    const uint32_t delta = NetCounter_Delta(field, &field->lastCount);
    auto* const net = static_cast<AvatarNetObj*>(Watcher(field->watcher));
    if (net && field == &net->Fields()->warpSignal && net->linkedObject && delta)
    {
        Entity* const entity = net->GetEntity();
        if (AvatarNetObj_WarpEntity(net, net->linkedObject, &net->netPosition, &net->netRotation))
        {
            net->warpHoldEndTime = SystemClock_GetInstance()->GetMilliseconds() + kWarpHoldMs;
            if (entity->world)
            {
                WorldMessageObject message;
                WorldMessage_Init(&message, kObjMsgAvatarMultiPlayerForceWarped);
                message.object = entity;
                WorldMessages_Post(entity->world, &message);
            }
        }
    }
    field->lastCount = static_cast<uint32_t>(field->GetLocalValue());
}

// 0x8235A740, the deleting destructor
// 0x8235A500, its body: the members' destructors.
ObjNetFieldDescs::~ObjNetFieldDescs() = default;

// 0x8236B090
void ObjNetFieldDescs::AddFields()
{
    NetDef_SetRange(&assetHash, 0, 0, 255);
    NetDef_AddToBlock(&assetHash, this, "Asset hash");
    NetDef_SetRange(&flags, 0, 0, 0xFFFFFFFF);
    NetDef_AddToBlock(&flags, this, "Flags");
    NetDef_SetRange(&criticalId, 0, 0, 31);
    NetDef_AddToBlock(&criticalId, this, "Critical ID");
}

// 0x8235A588
ObjNetFields::ObjNetFields(MultiplayerObject* object) : NetObjectFields(object) {}

// 0x8235A798, the deleting destructor
// 0x8235A6B8, its body: the members' destructors.
ObjNetFields::~ObjNetFields() = default;

// 0x8236B1D0. The fields start at their descriptions' defaults.
void ObjNetFields::InstallFields()
{
    auto* const descs = static_cast<ObjNetFieldDescs*>(this->descs);
    InstallField(this, &assetHash, &descs->assetHash);
    NetFieldValue_Assign(&assetHash.current, &descs->assetHash.defaultValue);
    InstallField(this, &flags, &descs->flags);
    NetFieldValue_Assign(&flags.current, &descs->flags.defaultValue);
    InstallField(this, &criticalId, &descs->criticalId);
    NetFieldValue_Assign(&criticalId.current, &descs->criticalId.defaultValue);
}

// 0x8235A830
AvatarNetFieldDescs::AvatarNetFieldDescs() = default;

// 0x8235AFF8, the deleting destructor
// 0x8235A9B0, its body: the members' destructors.
AvatarNetFieldDescs::~AvatarNetFieldDescs() = default;

// 0x824B85B8, the deleting destructor
// 0x824B8518, its body: the member's destructor.
BallNetFieldDescs::~BallNetFieldDescs() = default;

// 0x823F3230
void BallNetFieldDescs::AddFields()
{
    AvatarNetFieldDescs::AddFields();
    NetDef_SetRange(&lastContactId, 8, 0, 8);
    NetDef_AddToBlock(&lastContactId, this, "Last Contact ID");
}
