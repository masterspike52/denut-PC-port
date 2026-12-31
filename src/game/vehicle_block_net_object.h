#pragma once

#include <cstdint>
#include <string>

#include "game/multiplayer.h"
#include "game/net_linked_object.h"
#include "game/net_message.h"
#include "game/net_object_links.h"

class VehicleBlockWeaponNetObjControls;
struct VehicleBlock;

// The net object an objective's Live fields are on (vtable 0x821162D0, 17 slots), 104 bytes on the Xbox:
// "liveNetObj_c", class 6. Its fields are a NetObjectFields.
class LiveNetObject : public MultiplayerObject
{
public:
    LiveNetObject(MultiplayerSession* party, uint16_t classId) : MultiplayerObject(party, classId) {} // inlined
    explicit LiveNetObject(const RemoteObjectParams* params) : MultiplayerObject(params) {}           // likewise
    ~LiveNetObject() = default;

    void Destroy(int32_t flags) override;              // 0x82358A90
    Object* GetConstFields() override;                        // 0x824B11A0
    uint8_t* GetFields() override;                       // 0x824B11A0
    bool TryFinishSetup() override;                           // 0x826B9BD0
    std::string FormatDebugString(bool html) override;           // 0x8267EE90
    bool CanPassToHost() override;                           // 0x826B9BC8
    float GetDestroyDelay() override;                          // 0x8227F418, 2
    bool CanRequestOwnership() override;                           // 0x826B9BD0
    NetObjOwnershipPermission GetOwnershipPermission() override;          // 0x82357AB8, {0, 1}
    void OnOwnerChanged(NetMachine* oldOwner) override;       // 0x824E3AD0
    void FillPriorityOrigin(NetPriorityOrigin* origin) override; // 0x824E3AD0
    NetObjHandoverPriority GetHandoverPriority() override;        // 0x82357AA8, {0}
    bool TakesNearbyObjects() override;                          // 0x826B9BC8
    bool ShouldSendUpdateTo(NetMachine* link) override;          // 0x826B9BD0
    uint16_t GetClassId() override;                      // 0x826BBF00, 6
    bool CarriesVoice() override;                          // 0x826B9BC8
};

// A block's net object (vtable 0x82161438, 33 slots), 160 bytes on the Xbox: "vehicleBlockNetObj_c", class 10. Its
// fields are a VehicleBlockNetFields.
class VehicleBlockNetObject : public ObjNetObj
{
public:
    explicit VehicleBlockNetObject(MultiplayerSession* party, uint16_t classId = 10); // inlined in 0x826078D8
    explicit VehicleBlockNetObject(const RemoteObjectParams* params); // a remote one, inlined in 0x824C06A8
    ~VehicleBlockNetObject(); // 0x826165B0, takes its aimNetObject along

    void Destroy(int32_t flags) override;     // 0x82616558
    bool CanPassToHost() override;                  // 0x82616C80, its vehicle's net object's
    NetObjOwnershipPermission GetOwnershipPermission() override; // 0x824B1228, {1, 0}
    uint16_t GetClassId() override;             // 0x82616550, 10
    bool CanBeSent() override;            // 0x826167A8, whether its vehicle is out of every garage
    bool CreateLinkedObject() override;   // 0x826B9BD0
    void DestroyLinkedObject() override;  // 0x824E3AD0
    void OnObjectLinked() override;       // 0x82616668
    // SignalFire and SignalStopFire count a block that fires in steps, SignalPairChange one that sends its pair.
    virtual void SignalFire();       // 0x82616AA8
    virtual void SignalStopFire();   // 0x82616AA8
    virtual void SignalPairChange(); // 0x82616B38
    virtual void RequestAimOwnership();      // 0x82616BC8, asks for its aimNetObject
    virtual bool IsAimLocal();      // 0x82616BE0, whether that one is this machine's, or there's none
    virtual int32_t GetAimOwnership();   // 0x82616BF8, how that one is owned: its ownership, with 4 as 2 and 2 as well
    virtual void GetAimAngles(float* pitch, float* yaw); // 0x82616C68, 0 and 0: the way its block is aimed
    virtual void SetAimAngles(float pitch, float yaw);   // 0x824E3AD0, aims it
    virtual void ApplyActivations(uint32_t count);           // 0x82616CA8, fires its remote block as often as the field counted

    VehicleBlock* GetBlock() const;

    // On the Xbox 0x80, over MultiplayerObject's entityObject, then 0x84 and 0x85.
    VehicleBlockWeaponNetObjControls* aimNetObject = nullptr; // 0x80
    uint8_t isDestroyed = 0;             // 0x84, set while it's destroyed
    uint8_t aimHasNetObject = 0;             // 0x85, set for a block whose aim has a net object of its own
    NetObjKey vehicleKey = kNoNetObjKey; // 0x86, its vehicle's net object
    NetObjLink vehicleLink;      // 0x90, in that one's list
};

// A weapon block's (vtable 0x82161618, 33 slots), 160 bytes on the Xbox: "vehicleBlockWeaponNetObj_c", class 11. Its
// fields are a WeaponBlockNetFields.
class WeaponBlockNetObject : public VehicleBlockNetObject
{
public:
    explicit WeaponBlockNetObject(MultiplayerSession* party);        // inlined in 0x82625130
    explicit WeaponBlockNetObject(const RemoteObjectParams* params); // a remote one, inlined in 0x824C07B0
    ~WeaponBlockNetObject();

    void Destroy(int32_t flags) override;        // 0x82628248
    void OnOwnerChanged(NetMachine* oldOwner) override; // 0x82628468, ends the flight of its remote projectiles
    uint16_t GetClassId() override;                // 0x826BA128, 11
    void OnObjectLinked() override;          // 0x826282B0
    void SignalFire() override;              // 0x824E3AD0
    void SignalStopFire() override;          // 0x824E3AD0
    void GetAimAngles(float* pitch, float* yaw) override; // 0x82628388
    void SetAimAngles(float pitch, float yaw) override;  // 0x826283B8
    void ApplyActivations(uint32_t count) override;          // 0x826283D0
};

// The net object that sends the way a block is aimed (vtable 0x821616C0, 17 slots), 112 bytes on the Xbox:
// "vehicleBlockWeaponNetObjControls_c", class 16. Its fields are a WeaponControlsNetFields.
class VehicleBlockWeaponNetObjControls : public LiveNetObject
{
public:
    explicit VehicleBlockWeaponNetObjControls(MultiplayerSession* party);        // inlined in 0x82616D88
    explicit VehicleBlockWeaponNetObjControls(const RemoteObjectParams* params); // a remote one, inlined in 0x824C0CE0
    ~VehicleBlockWeaponNetObjControls();

    void Destroy(int32_t flags) override;     // 0x82628500
    bool CanPassToHost() override;                  // 0x826B9BD0
    NetObjOwnershipPermission GetOwnershipPermission() override; // 0x82628BB0, whether it may change owner, and why not
    uint16_t GetClassId() override;             // 0x828B0D90, 16

    VehicleBlockNetObject* blockNetObject = nullptr; // on the Xbox 0x68, over MultiplayerObject's profile
    uint8_t wasLinked = 0;                           // 0x6C, set once it had one
};

MultiplayerObject* VehicleBlockNetObject_New(MultiplayerSession* party); // port-only: a new one, for 0x826078D8
MultiplayerObject* WeaponBlockNetObject_New(MultiplayerSession* party);  // port-only: likewise, for 0x82625130
void VehicleBlockNetObject_CreateAimNetObject(VehicleBlockNetObject* object);   // 0x82616D88, makes its aimNetObject
void VehicleBlockNetObject_FindAimNetObject(VehicleBlockNetObject* object); // 0x82616E88, looks for its aimNetObject
