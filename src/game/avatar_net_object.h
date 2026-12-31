#pragma once

#include <cstdint>
#include <deque>

#include "core/asset_id.h"
#include "core/math.h"
#include "game/net_linked_object.h"

class AvatarNetFields;
struct Entity;
struct Object;
struct Profile;
struct GameWorld;

// Where another machine's object was, 48 bytes on the Xbox.
struct AvatarNetSample
{
    Vec4 position;     // 0x00, its position
    Vec4 rotation;     // 0x10, its rotation
    uint64_t time;     // 0x20, SystemClock milliseconds then
    uint64_t interval; // 0x28, the milliseconds since the one before
};

// The base of an actor's net objects (vtable 0x82110C08, 34 slots), 384 bytes on the Xbox: "avatarNetObj_c", class 3.
// Its object is an Entity.
class AvatarNetObj : public ObjNetObj
{
public:
    AvatarNetObj(MultiplayerSession* party, uint16_t classId); // 0x822B1070
    explicit AvatarNetObj(const RemoteObjectParams* params);   // 0x822B1160, a remote one
    ~AvatarNetObj();                                           // 0x822B1250

    void Destroy(int32_t flags) override;              // 0x822B1018
    bool CanPassToHost() override;                           // 0x826B9BC8
    bool CanRequestOwnership() override;                           // 0x822B3FD8, whether its second state bit is clear
    NetObjOwnershipPermission GetOwnershipPermission() override;          // 0x822B4028, whether it may change owner, and why not
    void OnOwnerChanged(NetMachine* oldOwner) override;       // 0x822B2EB0
    void FillPriorityOrigin(NetPriorityOrigin* origin) override; // 0x822B30C0, puts its position there
    NetObjHandoverPriority GetHandoverPriority() override;        // 0x822B3480, 0 to 100 by how far the nearest local player is
    bool TakesNearbyObjects() override;                          // 0x826B9BC8
    uint16_t GetClassId() override;                      // 0x826B6478, 3
    bool CanBeSent() override;                     // 0x822B3108, whether its entity is in a world
    bool CreateLinkedObject() override;            // 0x822B1388, makes the entity from its fields
    void DestroyLinkedObject() override;           // 0x822B15B8, takes the entity out of its world
    void OnObjectLinked() override;                // 0x822B15D0
    virtual void OnTouchedByPlayer(Profile* player);            // 0x824E3AD0, the player controlling something that touches it
    virtual bool WarpsOnFarMoves();                          // 0x826B9BD0, true: whether a far move warps it
    virtual void OnWarped();                                 // 0x824E3AD0, called once it has warped
    virtual bool SendsTransform();                           // 0x826B9BD0, true: whether its transform is sent
    virtual bool TakesTransform();                           // 0x826B9BD0, true: whether the fields move the entity
    virtual bool MovesThroughActuator();                           // 0x826B9BD0, true: whether that goes through its actuator
    virtual bool ExtrapolatesFromLastSample();                           // 0x826B9BC8, false
    virtual bool ClaimsWhenTouched();                           // 0x826B9BC8, false: whether it minds what it touches
    virtual bool UsesSentVelocity();                           // 0x826B9BC8, false: whether the velocity field is used
    virtual void MoveEntityTo(const Vec4& position);       // 0x822B4100, moves the entity there

    AvatarNetFields* Fields() const;
    Entity* GetEntity() const { return reinterpret_cast<Entity*>(linkedObject); }

    // On the Xbox 0x80, over MultiplayerObject's entityObject to side, and 0x90.
    Vec4 netPosition{};                            // 0x80
    Vec4 netRotation{0.0f, 0.0f, 0.0f, 1.0f};      // 0x90
    Vec4 easedPosition{};                          // 0xA0, the position eased to
    Vec4 easedRotation{0.0f, 0.0f, 0.0f, 1.0f};    // 0xB0, and the rotation
    Vec4 previousPosition{};                       // 0xC0, the position field's value before the last update
    Vec4 previousRotation{0.0f, 0.0f, 0.0f, 1.0f}; // 0xD0, and the rotation's
    Vec4 velocity{};                               // 0xE0, its velocity
    uint64_t lostOwnershipTime = 0;                // 0xF0, SystemClock milliseconds when it went to another machine
    // MultiplayerObject has isResetting (0xF8) and hasSignalledWarp (0xF9).
    uint64_t warpHoldEndTime = 0; // 0x100, the time until which netPosition and netRotation go before the fields
    // MultiplayerObject has lastTouchTime (0x108), when it last had a contact without record flag 1 that a body's
    // listener made.
    uint64_t lastLocalTouchTime = 0;    // 0x110, when it last touched a local object
    uint8_t wakesBody = 0;              // 0x118, set, avatar_StepAfterPhysics wakes its object's body once
    uint8_t transformChanged = 0;       // 0x119, set when a transform field was sent
    uint8_t positionChanged = 0;        // 0x11A, set when the position changed
    uint8_t positionChangedBefore = 0;  // 0x11B, positionChanged at the update before
    uint64_t lastEaseTime = 0;          // 0x120, when it was last eased
    uint64_t lastSampleTime = 0;        // 0x128, when samples last got one
    uint32_t averageUpdateInterval = 0; // 0x130, the average of updateIntervals
    std::deque<uint64_t> updateIntervals; // 0x134, the last ten milliseconds between updates
    uint8_t easingStarted = 1;            // 0x154, clear, the easing starts over at the next update
    int32_t isEasing = 0;                 // 0x158, 1 while it eases
    std::deque<AvatarNetSample> samples; // 0x15C, where it was the last 300 milliseconds
};

// Whether every link is at 1 and has its "Created correctly" field set.
bool AvatarNetObj_IsCreatedOnAllLinks(AvatarNetObj* net); // 0x822B3120
bool AvatarNetObj_HasAllParts(AvatarNetObj* net); // port-only: 0x826B9BD0, true, or a vehicle's 0x825F26C8

AvatarNetObj* AvatarNetObj_New(MultiplayerSession* party); // 0x822B0F28
void AvatarNetObj_ResetSyncState(AvatarNetObj* net);            // 0x822B2108
// Port-only: OnTouchedByPlayer of an object's net object, in whose place a block's has SignalFire.
void NetObj_OnTouchedByPlayer(MultiplayerObject* object, Profile* player);

// The step of an entity's net object: sends its transform when it's local, or else moves it as the fields say.
void AvatarNetObj_Step(MultiplayerObject* net); // 0x822B1A20
void AvatarNetObj_UpdateTouches(AvatarNetObj* net);             // 0x822B1EB8, looks at what it touches
void AvatarNetObj_ClaimWhenTouched(AvatarNetObj* net);      // 0x822B1F88, asks for or tells the owner of what it touches
void AvatarNetObj_EaseEntity(AvatarNetObj* net);      // 0x822B2420, eases an entity without an actuator along
// Hands a local object to the machine whose vehicle is about to reach it, when only one is.
void AvatarNetObj_HandOverToNearVehicle(AvatarNetObj* net); // 0x822B3608
// Unpacks the 0x38C field's four bits in NetObj_WriteStateBits' order.
void NetObj_ReadStateBits(MultiplayerObject* net, bool* keepsOwner, bool* hidden, bool* vanished, bool* scored); // 0x822B22F8
// Puts the net object's entity at the position and rotation at once, a null one keeping its own; whether it could.
bool AvatarNetObj_WarpEntity(MultiplayerObject* net, Object* object, const Vec4* position,
                                                   const Vec4* rotation); // 0x822B2CC0
// The hooks of its watched fields: setLocally is clear from OnRemoteChanged and set from OnLocalChanged.
void NetObj_OnBaseFieldChanged(MultiplayerObject* net, NetField* field, bool setLocally); // 0x822B3230
// The position and rotation fields' OnReceiving and OnReceived: before set, it keeps the value about to be replaced.
void NetObj_CacheTransformField(MultiplayerObject* net, NetField* field, bool before); // 0x822B3408
void avatar_ApplyNetHiddenState(Entity* entity, bool hidden);                          // 0x822B3370

// Hands a remote entity's actuator where it was, delay milliseconds ago, and how it moves.
void avatar_SetNetTarget(Entity* entity, const Vec4* position, const Vec4* rotation, const Vec4* velocity,
                        const Vec4* turnRate, uint32_t delay); // 0x8229FA68
// Makes the asset's object in the world for the net object, at the place given; null without the asset.
Object* AvatarNetObj_CreateEntity(GameWorld* world, const AssetId* id, MultiplayerObject* net,
                                  const Vec4* position, const Vec4* rotation, int32_t gameRef,
                                  int32_t isGlobal); // 0x82384148
