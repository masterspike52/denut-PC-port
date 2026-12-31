#pragma once

#include <cstdint>

#include "game/avatar_net_fields.h"
#include "game/avatar_net_object.h"
#include "game/multiplayer.h"
#include "game/net_defs.h"

// The buggies' net object, class 14 ("entityAvatarBuggyNetObj_c"), with its fields and their descriptions.

// vtable 0x82142E48, 1488 bytes on the Xbox: an entity's descriptions and one more.
struct BuggyNetFieldDescs : AvatarNetFieldDescs
{
    ~BuggyNetFieldDescs() override; // 0x824B8668; 0x824B8728 deletes
    void AddFields() override;            // 0x823FDC60

    NetDefU32_c activation; // 0x568, "Activation", 0 to 15
};

// vtable 0x82142E0C: the "Activation" field, a count of the shots that wraps past its greatest. Its hooks have the
// watcher fire.
class BuggyActivationField : public NetWordField
{
public:
    BuggyActivationField() : NetWordField(4) {}
    void OnRemoteChanged() override;  // 0x824BE9F8
    void OnLocalChanged() override; // 0x824BE9F8

    MultiplayerObject* watcher = nullptr; // 0x38, the watcher
    uint32_t lastCount = 0;               // 0x3C, the count last seen
};
void BuggyActivationField_FireNewShots(BuggyActivationField* field); // 0x824BFF20

// vtable 0x82142E00, 1104 bytes on the Xbox: a buggy's fields.
class BuggyNetFields : public AvatarNetFields
{
public:
    explicit BuggyNetFields(MultiplayerObject* object) : AvatarNetFields(object) {} // inlined in 0x824C0B98
    ~BuggyNetFields() override; // 0x824B86C8; 0x824B8780 deletes
    void InstallFields() override;        // 0x823F32B0

    BuggyActivationField activation; // 0x410, "Activation"
};

// vtable 0x82123138, 35 slots, 384 bytes on the Xbox.
class EntityAvatarBuggyNetObj : public AvatarNetObj
{
public:
    explicit EntityAvatarBuggyNetObj(MultiplayerSession* party);        // inlined in 0x823FD100
    explicit EntityAvatarBuggyNetObj(const RemoteObjectParams* params); // a remote one, inlined in 0x824C0B20
    ~EntityAvatarBuggyNetObj();

    void Destroy(int32_t flags) override;     // 0x823FDB70
    NetObjOwnershipPermission GetOwnershipPermission() override; // 0x823FDC28, {0, 24}: it never changes owner
    uint16_t GetClassId() override;             // 0x823FDB68, 14
    bool CreateLinkedObject() override;   // 0x823FDBD8
    void OnObjectLinked() override;       // 0x823FDBE0, watches its "Activation"
    bool ClaimsWhenTouched() override;                 // 0x826B9BD0, true
    virtual void OnShotsFired(uint32_t shots);    // 0x823FDC40, fires once, however many shots were counted
};

BuggyNetFields* EntityAvatarBuggyNetObj_Fields(const MultiplayerObject* net); // port-only: a buggy net object's fields

// The class's 0x24 and 0x28.
NetFieldBlock* BuggyNetFields_Create(MultiplayerObject* object); // 0x824C0B98
void EntityAvatarBuggyNetObj_Create(RemoteObjectParams* params); // 0x824C0B20
