#pragma once

#include <cstddef>
#include <cstdint>

#include "core/math.h"
#include "core/memory.h"
#include "game/entity.h"
#include "game/water_query.h"
#include "game/worlds.h"

class VehicleFlight;
class VehicleFlightSurface;

// What the flight's two modes share (vtable 0x82160A58, 0x58 bytes on the Xbox). The controller and the flight call
// them through the vtable; the flight flies in its mode and keeps a helicopter's in otherMode.
class VehicleFlightMode
{
public:
    virtual ~VehicleFlightMode() = default; // 0x825DF720
    virtual void StopFlying() {}                   // DoNothing on the Xbox
    // Picks the surfaces it flies on; 0 when it found what it needs.
    virtual int32_t ChooseSurfaces(void* body, const Matrix44* transform, int32_t unk) = 0;
    virtual float GetMomentumSteerShare() = 0;
    virtual const Vec4* GetForward() = 0;
    virtual int32_t IsGliding() = 0;
    virtual int32_t GetDefaultForward(const Matrix44* transform, Vec4* a, Vec4* b, Vec4* c) = 0;
    virtual int32_t FliesOnSurface(VehicleFlightSurface* surface) = 0;
    virtual int32_t SteersWithSurface(VehicleFlightSurface* surface) = 0;
    virtual void GetTurnLimits(float* a, float* b, float* c, float* d, float* e, float* f, float* g, float* h, float* i,
                     float* j, float* k) = 0;
    virtual int32_t ChooseRollTarget(void* unk, float* a, float* b, float deltaTime) = 0;
    virtual int32_t ChoosePitchTarget(void* unk, float* a, float* b, float deltaTime) = 0;
    virtual float GetMaxRoll() = 0;
    virtual float GetMaxPitch() = 0;
    virtual float GetRollDecay() = 0;
    virtual int32_t GetYawInput(float* out) = 0;
    virtual int32_t YawsWithRoll() = 0;
    virtual int32_t GetTargetHeading(float* a, float* b) = 0;
    // Called with the controller's third turn input and its second.
    virtual void AddRollTurnToYaw(float* c, float b) = 0;
    virtual int32_t PitchesAboutLevelAxis() = 0;
    virtual int32_t vf20() = 0;
    virtual int32_t IsUnderControl() = 0;
    virtual int32_t IsHelicopter() = 0;
    virtual int32_t IsHovering() = 0;
    virtual float GetPushScale(void* body, float deltaTime) = 0;
    // a and b are the flight's wingPush and rotorPush.
    virtual void AdjustProbePushes(void* body, const Matrix44* transform, RigidBodyProbe* probe, Vec4* a, Vec4* b) {}
    // a to c are what VehicleFlightListener_SteerMomentum gave; d to f the flight's rotorPush, wingPush and
    // rotorDirection.
    virtual void UpdateLift(void* body, Vec4* a, Vec4* b, Vec4* c, Vec4* d, Vec4* e, Vec4* f, float deltaTime) {}
    virtual int32_t DampsSidewaysMomentum() = 0;
    virtual float GetTerminalSpeed(RigidBodyProbe* probe, const Vec4* direction) { return 0.0f; } // 0x8267AB60

    VehicleFlight* flight = nullptr; // 0x04, the flight
    float rollRestTime = 0.0f;    // 0x08
    float pitchRestTime = 0.0f;   // 0x0C
    float rollStick = 0.0f;       // 0x10, these to hasControl come from the flight's UpdateControls
    float pitchStick = 0.0f;      // 0x14
    float cameraStickX = 0.0f;    // 0x18
    float cameraStickY = 0.0f;    // 0x1C
    float cameraAheadX = 0.0f;    // 0x20
    float cameraAheadY = 0.0f;    // 0x24
    float brakeInput = 0.0f;      // 0x28
    float throttleInput = 0.0f;   // 0x2C
    int32_t leftShoulderHeld = 0; // 0x30
    int32_t rollsFreely = 0;            // 0x34
    int32_t hasControl = 0;       // 0x38
    float rollDecay = 1.0f;       // 0x3C, these to unk54 come from the params
    float pitchDecay = 1.0f;      // 0x40
    float yawDecay = 1.0f;        // 0x44
    float unk48 = 0.1f;           // 0x48
    float unk4C = 0.1f;           // 0x4C
    float unk50 = 1.0f;           // 0x50
    float unk54 = 1.0f;           // 0x54
};

// The flight's helicopter mode (vtable 0x82160B10), at its 0xC; 0x154 bytes on the Xbox.
class VehicleFlightHeliMode final : public VehicleFlightMode
{
public:
    void StopFlying() override; // 0x825E0BA0
    int32_t ChooseSurfaces(void* body, const Matrix44* transform, int32_t unk) override; // 0x825E0BB0
    float GetMomentumSteerShare() override { return params[18]; } // 0x825E0CC8
    const Vec4* GetForward() override;                 // 0x825E0CD0
    int32_t IsGliding() override { return 0; }        // ReturnZero on the Xbox
    int32_t GetDefaultForward(const Matrix44* transform, Vec4* a, Vec4* b, Vec4* c) override; // 0x825E0CE0
    int32_t FliesOnSurface(VehicleFlightSurface* surface) override;                      // 0x825E0D20
    int32_t SteersWithSurface(VehicleFlightSurface* surface) override;                      // 0x825E0D78
    void GetTurnLimits(float* a, float* b, float* c, float* d, float* e, float* f, float* g, float* h, float* i, float* j,
             float* k) override; // 0x825E0D90
    int32_t ChooseRollTarget(void* unk, float* a, float* b, float deltaTime) override; // 0x825E0E08
    int32_t ChoosePitchTarget(void* unk, float* a, float* b, float deltaTime) override; // 0x825E1540
    float GetMaxRoll() override;                                                 // 0x825E1678
    float GetMaxPitch() override;                                                 // 0x825E16A8
    float GetRollDecay() override { return params[33]; }                           // 0x825E16D8
    int32_t GetYawInput(float*) override { return 0; }       // ReturnZero on the Xbox
    int32_t YawsWithRoll() override;                          // 0x825E1738
    int32_t GetTargetHeading(float* a, float* b) override;        // 0x825E16E0
    void AddRollTurnToYaw(float*, float) override {}              // DoNothing on the Xbox
    int32_t PitchesAboutLevelAxis() override { return 0; }             // ReturnZero on the Xbox
    int32_t vf20() override { return 0; }             // ReturnZero on the Xbox
    int32_t IsUnderControl() override { return hasControl; }    // 0x82A69488
    int32_t IsHelicopter() override { return 1; }             // ReturnOne on the Xbox
    int32_t IsHovering() override { return isHovering; }    // 0x825E1790
    float GetPushScale(void* body, float deltaTime) override; // 0x825E1798
    void AdjustProbePushes(void* body, const Matrix44* transform, RigidBodyProbe* probe, Vec4* a, Vec4* b) override; // 0x825E17B8
    void UpdateLift(void* body, Vec4* a, Vec4* b, Vec4* c, Vec4* d, Vec4* e, Vec4* f,
              float deltaTime) override;            // 0x825E1918
    int32_t DampsSidewaysMomentum() override { return !isHovering; } // 0x825E1EE8

    int32_t arrestsFall = 0;       // 0x58, UpdateLift holds the lift against a while set
    float params[0x30] = {};       // 0x5C, "vehicleHelicopterFixedParams"
    int32_t isHovering = 0;        // 0x11C
    int32_t wasHovering = 0;       // 0x120, isHovering as UpdateLift last left it
    float hoverHeight = 0.0f;      // 0x124
    float hoverSwitchDelay = 0.0f; // 0x128, UpdateLift's countdown to flipping isHovering
    float speedRampTimer = 0.0f;   // 0x12C
    float stickHoldTime = 0.0f;    // 0x130
    float targetHeading = 0.0f;    // 0x134, a yaw
    int32_t turnsToHeading = 0;    // 0x138
    int32_t holdsHeading = 0;      // 0x13C
    float lastStickYaw = 0.0f;     // 0x140, a yaw
    float cameraYaw = 0.0f;        // 0x144, a yaw
    int32_t followsCamera = 0;     // 0x148
    float unk14C = 0.0f;           // 0x14C
    float liftEaseTime = 0.0f;     // 0x150
};

// The flight's plane mode (vtable 0x82004F20), at its 0x160; 0x12C bytes on the Xbox.
class VehicleFlightPlaneMode final : public VehicleFlightMode
{
public:
    int32_t ChooseSurfaces(void* body, const Matrix44* transform, int32_t takesRotation) override; // 0x825E3438
    float GetMomentumSteerShare() override { return params[26]; } // 0x825E3830
    const Vec4* GetForward() override;                 // 0x825E3838
    int32_t IsGliding() override;                     // 0x825E3848
    int32_t GetDefaultForward(const Matrix44*, Vec4*, Vec4*, Vec4*) override { return 0; } // ReturnZero on the Xbox
    int32_t FliesOnSurface(VehicleFlightSurface* surface) override;                    // 0x821D5390
    int32_t SteersWithSurface(VehicleFlightSurface* surface) override;                    // 0x825E3870
    void GetTurnLimits(float* a, float* b, float* c, float* d, float* e, float* f, float* g, float* h, float* i, float* j,
             float* k) override; // 0x825E38A8
    int32_t ChooseRollTarget(void* unk, float* a, float* b, float deltaTime) override; // 0x825E3920
    int32_t ChoosePitchTarget(void* unk, float* a, float* b, float deltaTime) override; // 0x825E3A90
    float GetMaxRoll() override { return params[28] * 0.017453292f; }            // 0x825E3B00
    float GetMaxPitch() override { return 1.5707964f; }                           // 0x825E3B18
    float GetRollDecay() override { return rollsFreely ? params[32] : params[31]; }       // 0x825E3B28
    int32_t GetYawInput(float* out) override;                                     // 0x825E3B58
    int32_t YawsWithRoll() override { return !rollsFreely; }                             // 0x825E3B48
    int32_t GetTargetHeading(float*, float*) override { return 0; }                    // ReturnZero on the Xbox
    void AddRollTurnToYaw(float* c, float b) override;                                 // 0x825E3B98
    int32_t PitchesAboutLevelAxis() override;                                               // 0x825E3BB8
    int32_t vf20() override { return 1; }                                  // ReturnOne on the Xbox
    int32_t IsUnderControl() override;                                               // 0x825E3C18
    int32_t IsHelicopter() override { return 0; }                                  // ReturnZero on the Xbox
    int32_t IsHovering() override { return 0; }                                  // ReturnZero on the Xbox
    float GetPushScale(void* body, float deltaTime) override;                      // 0x825E3C40
    void AdjustProbePushes(void* body, const Matrix44* transform, RigidBodyProbe* probe, Vec4* a, Vec4* b) override; // 0x825E3D10
    void UpdateLift(void* body, Vec4* a, Vec4* b, Vec4* c, Vec4* d, Vec4* e, Vec4* f,
              float deltaTime) override;           // 0x825E4020
    int32_t DampsSidewaysMomentum() override { return 1; }          // ReturnOne on the Xbox
    float GetTerminalSpeed(RigidBodyProbe* probe, const Vec4* direction) override; // 0x825E43F8

    float liftLimit = 0.0f;    // 0x58
    float lastLift = 0.0f;     // 0x5C
    float fastTime = 0.0f;     // 0x60, GetPushScale's time going fast enough
    float params[0x29] = {};   // 0x64, "vehiclePlaneFixedParams"
    float glideParams[8] = {}; // 0x108, "vehicleGlidingFixedParams"
    uint8_t unk128[4];
};

// "vehicleFlightFixedParams", 0x6C bytes.
struct VehicleFlightParams
{
    float tuning[0x18]; // 0x00, [0] scales 825E3358's push; [10] to [21] tune the controller's turns
    uint32_t windCue;   // 0x60, the wind cue
    float climbSpeed;    // 0x64
    uint8_t unk68[4];
};
static_assert(sizeof(VehicleFlightParams) == 0x6C);

// A vehicle's flight (vtable 0x82003518, 1504 bytes on the Xbox), its controllers[1]; Vehicle_SetUpFlight sets
// it up from the flight params.
class VehicleFlight final : public VehicleController
{
public:
    static void* operator new(size_t size) noexcept { return Mem_Alloc(static_cast<uint32_t>(size)); }
    static void operator delete(void* block) { Mem_Free(block); }

    explicit VehicleFlight(Entity* vehicle); // 0x825DE718
    ~VehicleFlight() override;               // 0x825DEB48
    void Start() override;                         // 0x825DEBE8
    void SetEnabled(bool on) override;                  // 0x825DEC68
    void Stop() override;                         // 0x825DEC80
    void Step(float deltaTime) override;          // 0x821EDE08
    void UpdateControls(float deltaTime) override;          // 0x822562D0
    void StepAfterPhysics(float deltaTime) override;          // 0x82249858
    float GetBlockForce(int32_t id, const Vec4* a, const Vec4* b, const Vec4* c, const Vec4* d, int32_t e, int32_t f, int32_t g,
              float h, Vec4* out, Vec4* out2, Vec4* out3, Vec4* out4) override; // 0x825DED38
    void ClearBlockForce(int32_t id) override;                                            // 0x825DF310

    VehicleFlightHeliMode heliMode;   // 0x0C
    VehicleFlightPlaneMode planeMode; // 0x160
    float steadyFlyingTime = 0.0f;    // 0x288, how long wasFlying has been set
    int32_t flightKind = 0;           // 0x28C, 1 a plane, 2 a helicopter
    VehicleFlightMode* mode = nullptr;      // 0x290, the mode it flies in
    VehicleFlightMode* otherMode = nullptr; // 0x294, the helicopter mode too when a plane has a helicopter's wing
    class VehicleFlightListener* listener = nullptr; // 0x82160B04, 0x298, its controller, which Start makes
    float throttle = 0.0f;       // 0x29C, eases toward throttleTarget
    float throttleTarget = 0.0f; // 0x2A0
    float brakeInput = 0.0f;     // 0x2A4
    int32_t canFly = 0;          // 0x2A8
    int32_t isFlying = 0;        // 0x2AC
    int32_t wasFlying = 0;       // 0x2B0, isFlying as StepAfterPhysics last saw it
    int32_t isOffGround = 0;     // 0x2B4
    int32_t isInWater = 0;       // 0x2B8, the vehicle's vehicleState bit 0
    int32_t steeringIsOff = 0;   // 0x2BC
    int32_t isLocal = 0;         // 0x2C0, set while the vehicle is local
    int32_t wingsDisagree = 0;   // 0x2C4, while set a wing surface's AddTurnStrengths gives nothing
    HavokArray surfaces{nullptr, 0, kHavokArrayDontDeallocate}; // 0x2C8, its surfaces, VehicleFlightSurface pointers
    float flyingTime = 0.0f;    // 0x2D4
    float notFlyingTime = 0.0f; // 0x2D8
    Vec4 defaultForward;       // 0x2E0
    Vec4 defaultUp;            // 0x2F0
    Vec4 defaultRight;         // 0x300
    Vec4 frameRotation;        // 0x310, a rotation
    Vec4 inverseFrameRotation; // 0x320, its inverse
    Vec4 localForward;         // 0x330
    Vec4 localUp;              // 0x340
    Vec4 localRight;           // 0x350
    Vec4 worldForward;         // 0x360
    Vec4 worldUp;              // 0x370
    Vec4 worldRight;           // 0x380
    Vec4 gravity;              // 0x390, the world's gravity
    Vec4 gravityDirection;     // 0x3A0, its direction
    float pitch = 0.0f;   // 0x3B0, an angle
    float roll = 0.0f;    // 0x3B4, an angle
    float heading = 0.0f; // 0x3B8, an angle
    Vec4 modeForward;  // 0x3C0, what its mode's GetForward gives
    Vec4 levelForward; // 0x3D0
    int32_t hasForward = 1;     // 0x3E0
    int32_t hasUp = 1;          // 0x3E4
    int32_t isGliding = 0;      // 0x3E8, its mode's IsGliding, 0 in water
    int32_t lacksWingFrame = 0; // 0x3EC
    float controlStrength = 0.35f; // 0x3F0
    Vec4 unbalancedTurn{};    // 0x400
    int32_t isUnbalanced = 0; // 0x410
    VehicleFlightParams params{}; // 0x414, "vehicleFlightFixedParams"
    int32_t isTooWeakToLift = 0; // 0x480
    float liftFactor = 1.0f;     // 0x484
    float liftToWeight = 1.0f;   // 0x488
    float pushScale = 0.0f;      // 0x48C
    Vec4 wingPush{};             // 0x490
    Vec4 rotorPush{};            // 0x4A0
    Vec4 rotorDirection{};       // 0x4B0
    float rotorPushSum = 0.0f;         // 0x4C0
    float forwardThrust = 0.0f;  // 0x4D0
    float thrust = 0.0f;         // 0x4D4
    float rotorThrust = 0.0f;    // 0x4D8
    Vec4 thrustImpulse{};        // 0x4E0
    float turnState[10] = {}; // 0x500
    Vec4 lastPitchSpin{};         // 0x530
    Vec4 lastRollSpin{};          // 0x540
    Vec4 lastYawSpin{};           // 0x550
    float unk560 = 0.0f;          // 0x560
    float unk564 = 0.0f;          // 0x564
    float unk568 = 0.0f;          // 0x568
    float unk56C = 0.0f;          // 0x56C
    int32_t rollControlKind = 0;  // 0x570
    int32_t pitchControlKind = 0; // 0x574
    Vec4 pitchAxis;               // 0x580
    Vec4 yawAxis;                  // 0x590
    Vec4 rollAxis;                  // 0x5A0
    float headingTurn = 0.0f;     // 0x5B0
    float yawEaseTime = 0.0f;     // 0x5B4
    int32_t easesYaw = 0;         // 0x5B8
    AudioEmitterHandle windSound{nullptr, 0xFFFFFFFF, -1}; // 0x5BC, the wind sound
    int32_t windPlays = 0;       // 0x5C8, set while windSound plays
    float unk5CC = 0.0f;         // 0x5CC
    float unk5D0 = 0.0f;         // 0x5D0
    float lastWindSpeed = 0.0f;  // 0x5D4, the wind speed slider as last set
    float lastBankAngle = 0.0f;  // 0x5D8, the bank angle slider as last set
    float lastPitchAngle = 0.0f; // 0x5DC, the pitch angle slider as last set
};

// The flight's controller (vtable 0x82160B04, 28 bytes on the Xbox): a listener on the vehicle's probe.
class VehicleFlightListener final : public RigidBodyProbeListener
{
public:
    static void* operator new(size_t size) noexcept { return Mem_Alloc(static_cast<uint32_t>(size)); }
    static void operator delete(void* block) { Mem_Free(block); }

    VehicleFlightListener(void* body, float extraMass, VehicleFlight* flight); // 0x825DF7A0
    virtual ~VehicleFlightListener() = default;                                    // 0x825DF858
    void AdjustForces(void* body, const Matrix44* transform, RigidBodyProbe* probe, float deltaTime) override; // 0x825DF8A0
    void OnForcesApplied(void*, RigidBodyProbe*, float) override {} // DoNothing on the Xbox

    float inertiaX = 0.0f; // 0x04, the body's inertia diagonal
    float inertiaY = 0.0f; // 0x08
    float inertiaZ = 0.0f; // 0x0C
    float mass = 0.0f;     // 0x10, the body's mass plus the extra
    int32_t isEnabled = 1; // 0x14, it steps only while set
    VehicleFlight* flight; // 0x18, the flight
};

// Whether the flight has a controller and its mode's IsUnderControl and isFlying are both set.
int32_t VehicleFlight_IsFlyingUnderControl(const VehicleFlight* flight); // 0x825DF490

// The steps of the controller's AdjustForces.
void VehicleFlightListener_TakeSurfacePushes(VehicleFlightListener* controller, RigidBodyProbe* probe);              // 0x825DF900
void VehicleFlightListener_ApplySurfacePushes(VehicleFlightListener* controller, const Matrix44* transform,
                                       RigidBodyProbe* probe); // 0x825DFB60
void VehicleFlightListener_StepFlight(VehicleFlightListener* controller, void* body, const Matrix44* transform,
                                       RigidBodyProbe* probe, float deltaTime); // 0x825DFCD8
void VehicleFlightListener_UpdateAxes(VehicleFlightListener* controller, void* body, const Matrix44* transform,
                                       float deltaTime); // 0x825E0090
void VehicleFlightListener_UpdateAngles(VehicleFlightListener* controller, const Vec4* a, const Vec4* b,
                                       const Vec4* c); // 0x825E0818
void VehicleFlightListener_ApplyFlightPushes(VehicleFlightListener* controller, void* body, RigidBodyProbe* probe,
                                       float deltaTime); // 0x825E1EF8
void VehicleFlightListener_SumThrust(VehicleFlightListener* controller, float deltaTime); // 0x825E20A0
void VehicleFlightListener_UpdateWingAndRotorPush(VehicleFlightListener* controller, void* body, const Matrix44* transform,
                                       RigidBodyProbe* probe, float deltaTime); // 0x825E2250
void VehicleFlightListener_StepSurfacesAndBalance(VehicleFlightListener* controller, void* body, float deltaTime); // 0x825E2460
int32_t VehicleFlightListener_UpdateLiftToWeight(VehicleFlightListener* controller, void* body, float deltaTime); // 0x825E2DA0
void VehicleFlightListener_SteerMomentum(VehicleFlightListener* controller, void* body, RigidBodyProbe* probe, Vec4* a,
                                       Vec4* b, Vec4* c, float deltaTime); // 0x825E2FA0
void VehicleFlightListener_DampSidewaysMomentum(VehicleFlightListener* controller, RigidBodyProbe* probe, const Vec4* push,
                                       int32_t levelOnly, float deltaTime); // 0x825E3358
float VehicleFlightListener_UpdateRollTurn(VehicleFlightListener* controller, float b, float torque,
                                        float deltaTime); // 0x825E4D78
float VehicleFlightListener_UpdatePitchTurn(VehicleFlightListener* controller, float a, float c, float torque,
                                        float deltaTime); // 0x825E4FD8
float VehicleFlightListener_UpdateYawTurn(VehicleFlightListener* controller, float k, float c, float e, float torque,
                                        float deltaTime); // 0x825E5378
void VehicleFlightListener_ApplyTurnImpulse(VehicleFlightListener* controller, void* body, const Matrix44* transform,
                                       RigidBodyProbe* probe, float deltaTime); // 0x825E5898
void VehicleFlightListener_UpdateTurns(VehicleFlightListener* controller, void* body, const Matrix44* transform,
                                       RigidBodyProbe* probe, float deltaTime); // 0x825E4890

// The flight's own steps.
void VehicleFlight_ResetState(VehicleFlight* flight);   // 0x825DF4F8
void VehicleFlight_FreeSurfaces(VehicleFlight* flight);  // 0x825DF680
// The surface for the block id; with onlyWings set only a wing surface.
VehicleFlightSurface* VehicleFlight_FindSurface(const VehicleFlight* flight, int32_t id,
                                                    int32_t onlyWings); // 0x82272E40

// A probe entry's fields, and setting them; 0 when index is past its count.
int32_t ProbeImpulse_GetFromList(int32_t index, int32_t* id, float* length, Vec4* point, Vec4* impulse, uint32_t* flags,
                             InlineArray* list); // 0x8234C330
void ProbeImpulse_SetInList(int32_t index, int32_t id, const Vec4* point, const Vec4* impulse, uint32_t flags,
                          InlineArray* list); // 0x8234C3A8
// Speed in mph along direction (or all of it) mapped from 1 at 83% of the larger of a and b down to 0 at it.
float RigidBody_GetTopSpeedFade(void* body, const Vec4* direction, float a, float b); // 0x8224A180
// The steering entry's trigger for which; 0 while the level's playerControlsLocked byte for the player is set.
float Vehicle_GetTriggerInput(const Entity* vehicle, const VehicleDriverPad* entry, int32_t which); // 0x825DC468
float Math_AcosClamped(float x);                             // 0x821F5068
int32_t Vehicle_IsDriverInputBlocked(const Entity* vehicle);        // 0x822497B8
float CountScale_Get(const Entity* entity, int32_t isLocal); // 0x825EC650
