#pragma once

#include <cstddef>
#include <cstdint>

#include "core/asset_id.h"
#include "core/math.h"
#include "core/memory.h"
#include "game/entity.h"
#include "game/water_query.h"
#include "game/worlds.h"

// A row of "vehicleBoatFixedParams", 32 bytes, or the blend of two for the boat's top speed.
struct VehicleBoatRow
{
    float topSpeed;      // 0x00, the top speed it's for
    float turnPushScale; // 0x04, scales the steering's push out of the turn
    float lowTurnSpeed;  // 0x08, a speed in mph: the most turn is lowSpeedTurn there and highSpeedTurn at highTurnSpeed
    float lowSpeedTurn;  // 0x0C
    float highTurnSpeed; // 0x10
    float highSpeedTurn; // 0x14
    float riseDamping;   // 0x18, how hard its rise and fall is damped in water
    float downforce;     // 0x1C, how hard it's pushed down out of it
};
static_assert(sizeof(VehicleBoatRow) == 0x20);

// The boat's listener on the vehicle's probe (vtable 0x82160A3C), 304 bytes on the Xbox.
class VehicleBoatListener final : public RigidBodyProbeListener
{
public:
    static void* operator new(size_t size) noexcept { return Mem_Alloc(static_cast<uint32_t>(size)); }
    static void operator delete(void* block) { Mem_Free(block); }

    void AdjustForces(void* body, const Matrix44* transform, RigidBodyProbe* probe, float deltaTime) override; // 0x825DD240
    void OnForcesApplied(void* body, RigidBodyProbe* probe, float deltaTime) override;                            // 0x825DD560

    int32_t isEnabled = 1;      // 0x04, it steps only while set
    int32_t isReversing = 0;    // 0x08, set in reverse
    float steeringAngle = 0.0f; // 0x0C, the boat's
    float stickPitch = 0.0f;    // 0x10, likewise
    float throttle = 0.0f;      // 0x14, its throttle
    float sticks[2] = {};       // 0x18, the driver's sticks from Vehicle_GetStickInput; the Xbox leaves them unset
    float strength = 0.0f;      // 0x20, the boat's activity; it does little under 0.5
    int32_t propulsion = 3;     // 0x24, the boat's
    float pushThrottle = 0.0f;  // 0x28, its throttle again
    const VehicleBoatRow* tuning = nullptr; // 0x2C, its
    int32_t hasDriver = 0;         // 0x30, set while someone drives
    int32_t isLocal = 0;           // 0x34, set while the vehicle is local
    int32_t isOffGround = 0;       // 0x38, clear while its vehicleState has 8 or 0x20
    int32_t isInWater = 0;         // 0x3C, its vehicleState bit 0
    int32_t wheelsTouch = 0;       // 0x40, and bit 3
    int32_t unk44 = 0;             // 0x44
    int32_t steeringIsOff = 0;     // 0x48, the vehicle's hasGyroscopePower; no steering while set
    float floatLift = 0.0f;        // 0x4C, what its floatIds blocks hold up when they're all under water
    float extraGravity = 0.0f;     // 0x50, the gravity it adds, per unit
    int32_t isSinking = 0;         // 0x54, set when the lift is under the weight with it all under water
    float submergedVolume = 0.0f;  // 0x58, the probe's underwaterVolume
    float dragScale = 2.0f;        // 0x5C, scales the drag; eases to 2, 0.5 or 0.2
    float forwardDragShare = 1.0f; // 0x60, how much drag along the vehicle's way counts; eases to 1 or 0.25
    float liftScale = 0.0f;        // 0x64, scales the lift
    int32_t floatCount = 0;        // 0x68, the floatIds count
    int32_t floatIds[32] = {};    // 0x6C, the probe entries' ids that count towards floatLift
    int32_t heldFloatCount = 0;   // 0xEC, the heldFloatIds count
    int32_t heldFloatIds[4] = {}; // 0xF0, and the ids each holding up 800
    float alignMinSpeed = 0.0f;   // 0x100, the speed in mph its way starts to turn from; 20 unless positive
    Vec4 unk110{};                // 0x110
    float turnStrength = 0.0f;    // 0x120, eases to 1 with speed and to the throttle without
    float smoothedSpeed = 0.0f;   // 0x124, its speed in mph, smoothed
    int32_t wasReversing = 0;     // 0x128, isReversing as last seen
    int32_t reverseChanged = 0;   // 0x12C, set once isReversing changed
};

// A vehicle's boat (vtable 0x82003548, 480 bytes on the Xbox), its controllers[2].
class VehicleBoat final : public VehicleController
{
public:
    static void* operator new(size_t size) noexcept { return Mem_Alloc(static_cast<uint32_t>(size)); }
    static void operator delete(void* block) { Mem_Free(block); }

    explicit VehicleBoat(Entity* vehicle); // inlined in 0x825DC068
    ~VehicleBoat() override;               // 0x825DC698
    void Start() override;                       // 0x825DC6E8
    void SetEnabled(bool on) override;                // 0x825DC808
    void Stop() override;                       // 0x825DC820
    void Step(float deltaTime) override;        // 0x821D64E8
    void UpdateControls(float deltaTime) override;        // 0x821D3528
    void StepAfterPhysicsWhileActive(float deltaTime) override;        // 0x821D96A8
    void StepAfterPhysics(float deltaTime) override;        // 0x825DC878
    float GetBlockForce(int32_t id, const Vec4* a, const Vec4* b, const Vec4* c, const Vec4* d, int32_t e, int32_t f, int32_t g,
              float h, Vec4* out, Vec4* out2, Vec4* out3, Vec4* out4) override; // 0x825DC8F8
    float GetSpeedForTurn(uint32_t value) override;                                       // 0x825DCFF8

    VehicleBoatRow tuningRows[5] = {}; // 0x0C, "vehicleBoatFixedParams", by top speed
    VehicleBoatRow tuning{};           // 0xAC, those blended for its top speed, valid while hasTuning is set
    int32_t hasTuning = 0;             // 0xCC
    float steering = 0.0f;             // 0xD0, the steering, eased
    float throttle = 0.0f;             // 0xD4, the throttle, eased
    VehicleBoatListener* listener = nullptr; // 0xD8, its listener, which Start makes
    int32_t isReversing = 0;            // 0xDC, set in reverse, which turns the steering round
    uint8_t unkE0[4];
    float steeringAngle = 0.0f; // 0xE4, steering as an angle
    float stickPitch = 0.0f;    // 0xE8, 45 at most, eased
    int32_t wasMadeInWater;     // 0xEC, the vehicle's vehicleState bit 0 as it was made
    uint8_t unkF0[4];
    float unkF4 = 0.0f;           // 0xF4
    float submergedVolume = 0.0f; // 0xF8, the listener's as last seen
    float surfacingRate = 0.0f;   // 0xFC, how fast that falls
    int32_t isSinking = 0;        // 0x100, set while it sinks
    float liftScale = 0.0f;       // 0x104, the listener's
    uint8_t unk108[0x18];
    uint8_t unk120 = 0;           // 0x120
    uint8_t unk121[7];
    AssetId splashEffect; // 0x128, "fxBlobsVehicleSplash"
    AssetId wakeEffect;   // 0x12C, "fxBlobsVehicleWake"
    int32_t propulsion = 3;        // 0x130, from the vehicle's counts of what drives it, 0 to 3
    int32_t unk134 = 0;            // 0x134
    int32_t floatCount = 0;        // 0x138, the entries in floatIds
    uint32_t floatIds[32] = {};    // 0x13C, the lists' boatEntries' blockId
    int32_t heldFloatCount = 0;    // 0x1BC, the entries in heldFloatIds
    uint32_t heldFloatIds[4] = {}; // 0x1C0, the lists' aircushionIds
    float topSpeed = 0.0f;         // 0x1D0, its top speed; worked out while 0
    float alignMinSpeed = 0.0f;    // 0x1D4, a driver's strategy sets it to 1
    uint8_t unk1D8[8];
};

// Blends tuning from the rows about its topSpeed, or while that's 0 its engines' thrust over its share of mass.
void VehicleBoat_BlendTuning(VehicleBoat* boat); // 0x825DD068
// The vehicle's jet engines' thrust added up.
Vec4 Vehicle_GetJetEngineThrust(const Entity* vehicle); // 0x825EE3B0

// The steps of UpdateControls: the steering, stickPitch and the throttle, each eased towards what the driver asks for.
void VehicleBoat_UpdateSteering(VehicleBoat* boat, const VehicleDriverPad* driver,
                                       float deltaTime); // 0x821D2110
void VehicleBoat_UpdateStickPitch(VehicleBoat* boat, const VehicleDriverPad* driver, float deltaTime); // 0x821D1E90
void VehicleBoat_UpdateThrottle(VehicleBoat* boat, const VehicleDriverPad* driver,
                                       float deltaTime); // 0x821D1FC0

// Zeroes up and out, and gives level as v made level but as long as it was.
void VehicleBoat_SplitPush(const Vec4* v, Vec4* up, Vec4* level, Vec4* out); // 0x82266748
// The steering's push out of the turn, along z; less the further the vehicle's up leans from the world's.
Vec4* VehicleBoat_GetTurnPush(Vec4* out, const VehicleBoat* boat, const Vec4* rotation); // 0x821BFA88
// Brings the pitch of each into -15 to 0 degrees, keeping its length.
void VehicleBoat_ClampPushPitches(Vec4* a, Vec4* b); // 0x821C50D8

// The steps of the listener's AdjustForces and OnForcesApplied.
void VehicleBoatListener_UpdateDragScales(VehicleBoatListener* listener, float deltaTime); // 0x825DD5B0
void VehicleBoatListener_UpdateLiftScale(VehicleBoatListener* listener, void* body, RigidBodyProbe* probe, float deltaTime); // 0x825DD6D0
void VehicleBoatListener_Steer(VehicleBoatListener* listener, void* body, const Matrix44* transform, RigidBodyProbe* probe,
                             float deltaTime); // 0x825DDB08
void VehicleBoatListener_BringUpright(void* body, const Matrix44* transform, RigidBodyProbe* probe,
                             float deltaTime); // 0x825DD930
void VehicleBoatListener_DampRise(VehicleBoatListener* listener, void* body, RigidBodyProbe* probe); // 0x825DDE20
void VehicleBoatListener_ScaleDrag(VehicleBoatListener* listener, void* body, RigidBodyProbe* probe); // 0x825DDED8
void VehicleBoatListener_LimitLift(VehicleBoatListener* listener, void* body, RigidBodyProbe* probe, float deltaTime); // 0x825DE160
void VehicleBoatListener_AlignVelocity(VehicleBoatListener* listener, void* body, float deltaTime); // 0x825DE370
