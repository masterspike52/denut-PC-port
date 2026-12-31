#pragma once

#include <cstdint>
#include <vector>

#include "game/avatar_net_object.h"
#include "game/entity.h"
#include "game/net_message.h"
#include "game/net_object_links.h"

// A block's net object a vehicle's still looks for, 12 bytes on the Xbox.
struct PendingBlockNetObj
{
    NetObjKey key;       // 0x00, its key
    uint32_t blockIndex; // 0x08, the block's index in blocks
};

// A block's net object a vehicle's has found, 20 bytes on the Xbox.
struct FoundBlockNetObj
{
    FoundBlockNetObj(const NetObjKey& key, NetObjLinkList* list) : key(key), link(list) {}
    FoundBlockNetObj(const FoundBlockNetObj& other); // 0x825F3E40
    FoundBlockNetObj& operator=(const FoundBlockNetObj& other) = default;

    NetObjKey key;   // 0x00, its key
    NetObjLink link; // 0x08, in its list
};

// A vehicle's net object (vtable 0x82160CC8, 34 slots), class 9, 560 bytes on the Xbox. MultiplayerObject has the
// rest of its own fields, from 0x1B8.
class VehicleNetObj : public AvatarNetObj
{
public:
    explicit VehicleNetObj(MultiplayerSession* party);        // 0x825EFFD0
    explicit VehicleNetObj(const RemoteObjectParams* params); // 0x825F0130, a remote one
    ~VehicleNetObj(); // 0x825F0238, another machine's leaves an effect where it was

    void Destroy(int32_t flags) override;        // 0x825F00D8
    bool TryFinishSetup() override;                     // 0x825F3018, whether it has its vehicle and every block's object
    bool CanPassToHost() override;                     // 0x825F15E0
    bool CanRequestOwnership() override;                     // 0x825F1318
    NetObjOwnershipPermission GetOwnershipPermission() override;    // 0x825F1330, whether it may change owner, and why not
    void OnOwnerChanged(NetMachine* oldOwner) override; // 0x825F10C0, its blocks' objects follow it to its new owner
    NetObjHandoverPriority GetHandoverPriority() override;  // 0x825F1BE8, 0 with someone in a kind 2 part
    bool TakesNearbyObjects() override;                    // 0x826B9BD0
    uint16_t GetClassId() override;                // 0x826BCC98, its class
    bool CanBeSent() override;               // 0x825F1030
    bool CreateLinkedObject() override;      // 0x825F0368, makes the vehicle from its fields
    void DestroyLinkedObject() override;     // 0x825F0800, has the vehicle destroyed
    void WriteBlockList() override;          // 0x825F1670, sends its blocks
    bool SendsTransform() override;                    // 0x826B9BC8

    std::vector<PendingBlockNetObj> pendingBlocks; // 0x180, over MultiplayerObject's pendingState
    std::vector<FoundBlockNetObj> foundBlocks;     // 0x198
    NetObjKey unk1B0_key = kNoNetObjKey;           // 0x1B0
};

// Whether no key is left to find; its Xbox slot 21.
bool VehicleNetObj_HasAllParts(const VehicleNetObj* net); // 0x825F26C8

void VehicleNetObj_ResetState(VehicleNetObj* net); // 0x825F1AB0
// Links the objects found by now to their blocks; the keys not found stay.
void VehicleNetObj_LinkPendingBlocks(VehicleNetObj* net); // 0x825F2B08
void VehicleNetObj_AddPendingBlock(VehicleNetObj* net, const NetObjKey* key, uint32_t index); // 0x825F3088
void VehicleNetObj_PushBlock(VehicleNetObj* net, VehicleSeat* block);                          // 0x825F3168
