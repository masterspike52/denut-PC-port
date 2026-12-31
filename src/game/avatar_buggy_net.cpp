#include "game/avatar_buggy_net.h"

#include <new>

#include "core/memory.h"
#include "game/avatar_buggy.h"

// 0x824B8728, the deleting destructor
// 0x824B8668, its body: the member's destructor.
BuggyNetFieldDescs::~BuggyNetFieldDescs() = default;

// 0x823FDC60
void BuggyNetFieldDescs::AddFields()
{
    AvatarNetFieldDescs::AddFields();
    NetDef_SetRange(&activation, 0, 0, 15);
    NetDef_AddToBlock(&activation, this, "Activation");
}

// 0x824BE9F8
void BuggyActivationField::OnRemoteChanged()
{
    BuggyActivationField_FireNewShots(this);
}

// 0x824BE9F8
void BuggyActivationField::OnLocalChanged()
{
    BuggyActivationField_FireNewShots(this);
}

// 0x824BFF20. A count a little lower than the last starts over from there; one far lower has wrapped.
void BuggyActivationField_FireNewShots(BuggyActivationField* field)
{
    uint32_t count = static_cast<uint32_t>(field->GetLocalValue());
    if (count < field->lastCount)
    {
        const uint32_t most = field->desc->maxWord;
        if (field->lastCount - count >= (most + 1) >> 1)
            count += most + 1;
        else
            field->lastCount = static_cast<uint32_t>(field->GetLocalValue());
    }
    const uint32_t shots = count - field->lastCount;
    if (field->watcher && field == &EntityAvatarBuggyNetObj_Fields(field->watcher)->activation)
        static_cast<EntityAvatarBuggyNetObj*>(field->watcher)->OnShotsFired(shots);
    field->lastCount = static_cast<uint32_t>(field->GetLocalValue());
}

// 0x824B8780, the deleting destructor
// 0x824B86C8, its body: the member's destructor.
BuggyNetFields::~BuggyNetFields() = default;

// 0x823F32B0, shared
void BuggyNetFields::InstallFields()
{
    AvatarNetFields::InstallFields();
    NetFieldDesc* const desc = &static_cast<BuggyNetFieldDescs*>(descs)->activation;
    InstallField(this, &activation, desc);
    NetFieldValue_Assign(&activation.current, &desc->defaultValue);
}

EntityAvatarBuggyNetObj::EntityAvatarBuggyNetObj(MultiplayerSession* party) : AvatarNetObj(party, 14)
{
}

EntityAvatarBuggyNetObj::EntityAvatarBuggyNetObj(const RemoteObjectParams* params) : AvatarNetObj(params)
{
}

EntityAvatarBuggyNetObj::~EntityAvatarBuggyNetObj() = default;

// 0x823FDB70
// 0x823FDCE8, from the 0x68 sub-object
void EntityAvatarBuggyNetObj::Destroy(int32_t flags)
{
    this->~EntityAvatarBuggyNetObj();
    if (flags & 1)
        Mem_Free(this);
}

// 0x823FDC28
NetObjOwnershipPermission EntityAvatarBuggyNetObj::GetOwnershipPermission()
{
    return {0, 24};
}

// 0x823FDB68
uint16_t EntityAvatarBuggyNetObj::GetClassId()
{
    return 14;
}

// 0x823FDBD8
bool EntityAvatarBuggyNetObj::CreateLinkedObject()
{
    return AvatarNetObj::CreateLinkedObject();
}

// 0x823FDBE0
void EntityAvatarBuggyNetObj::OnObjectLinked()
{
    AvatarNetObj::OnObjectLinked();
    EntityAvatarBuggyNetObj_Fields(this)->activation.watcher = this;
}

// 0x826B9BD0
bool EntityAvatarBuggyNetObj::ClaimsWhenTouched()
{
    return true;
}

// 0x823FDC40
void EntityAvatarBuggyNetObj::OnShotsFired(uint32_t)
{
    Entity* const buggy = GetEntity();
    if (buggy && buggy->driver)
        entityAvatarBuggy_Fire(AsBuggy(buggy));
}

BuggyNetFields* EntityAvatarBuggyNetObj_Fields(const MultiplayerObject* net)
{
    return static_cast<BuggyNetFields*>(net->fields);
}

// 0x824C0B98
NetFieldBlock* BuggyNetFields_Create(MultiplayerObject* object)
{
    return new BuggyNetFields(object);
}

// 0x824C0B20
void EntityAvatarBuggyNetObj_Create(RemoteObjectParams* params)
{
    if (void* const block = Mem_Alloc(sizeof(EntityAvatarBuggyNetObj)))
        new (block) EntityAvatarBuggyNetObj(params);
}
