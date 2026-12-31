#pragma once

#include <cstdint>
#include <string>

#include "game/multiplayer.h"
#include "game/net_object_links.h"

// The base of the net objects with an Object of their own in linkedObject (vtable 0x8211A840, 24 slots). Its field 0xB4
// is that one's asset as a network enum, 0xEC its typeBits and 0x124 its run number.
class ObjNetObj : public MultiplayerObject
{
public:
    ObjNetObj(MultiplayerSession* party, uint16_t classId); // 0x8236ABB0
    explicit ObjNetObj(const RemoteObjectParams* params);   // 0x8236AC20, a remote one, counted under its run
    ~ObjNetObj();                                           // 0x8236ACE0

    void Destroy(int32_t flags) override;              // 0x8236AB58
    Object* GetConstFields() override;                        // 0x824B11A0, its fields
    uint8_t* GetFields() override;                       // 0x824B11A0
    bool TryFinishSetup() override;                           // 0x8236ADB0, whether it has its object, made now if it can be
    std::string FormatDebugString(bool html) override;           // 0x8267EE90
    bool CanPassToHost() override;                           // 0x826B9BC8
    float GetDestroyDelay() override;                          // 0x8227F418, 2
    bool CanRequestOwnership() override;                           // 0x826B9BD0
    NetObjOwnershipPermission GetOwnershipPermission() override;          // 0x82357AB8, {0, 1}
    void OnOwnerChanged(NetMachine* oldOwner) override;       // 0x82616A68, tells its object whether it's local
    void FillPriorityOrigin(NetPriorityOrigin* origin) override; // 0x824E3AD0
    NetObjHandoverPriority GetHandoverPriority() override;        // 0x82357AA8, {0}
    bool TakesNearbyObjects() override;                          // 0x826B9BC8
    bool ShouldSendUpdateTo(NetMachine* link) override;          // 0x826B9BD0
    uint16_t GetClassId() override;                      // 0x82353320, 2
    bool CarriesVoice() override;                          // 0x826B9BD0
    virtual bool CanBeSent();                      // 0x826B9BD0, whether its create message may go out
    virtual bool CreateLinkedObject();             // 0x8236AE18, makes its object from empty params
    virtual void DestroyLinkedObject();            // 0x8236AE60, destroys its object
    virtual void OnObjectLinked();                 // 0x8236AE98, sends its object's values, or takes them when remote
    virtual void WriteBlockList();                 // 0x824E3AD0, a vehicle's puts its blocks in its field

    NetObjLinkList links{this}; // 0x68, the links that follow it, over MultiplayerObject's profile
};
