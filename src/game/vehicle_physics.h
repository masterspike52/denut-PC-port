#pragma once

#include <cstddef>
#include <cstdint>

#include "core/asset_id.h"
#include "core/math.h"
#include "game/entity.h"
#include "libraries/havok.h"

struct Entity;
struct LevelWater;
struct QuadList;
struct GameWorld;
struct LevelTubes;
struct VehiclePhysicsLists;
class VehicleBoat;
class VehicleFlight;
class VehicleInstance;

// What the driver input hands the other parts each step, 14 bytes on the Xbox.
struct VehicleDriverInputOutput
{
    float accelerator;   // 0x00, the accelerator
    float brake;         // 0x04, the brake
    float steering;      // 0x08, the steering
    uint8_t handbrake;   // 0x0C, the handbrake
    uint8_t isReversing; // 0x0D, set while reversing
};

// What the steering hands back, 16 bytes on the Xbox: the main angle and one per wheel.
struct VehicleSteeringOutput
{
    float mainAngle;        // 0x00, the main angle
    HavokArray wheelAngles; // 0x04, floats
};

// What the transmission hands back, 20 bytes on the Xbox.
struct VehicleTransmissionOutput
{
    float rpm;             // 0x00, the rpm
    float mainTorque;      // 0x04, the torque before the wheels' share
    float* wheelTorques;   // 0x08, each wheel's torque
    int8_t wheelCount;     // 0x0C, the wheels
    uint8_t isReversing;   // 0x0D, set while reversing
    int8_t gear;           // 0x0E, the gear
    uint8_t isDelayed;     // 0x0F
    float clutchDelayLeft; // 0x10
};

// What the engine hands back.
struct VehicleEngineOutput
{
    float torque; // 0x00, the torque
    float rpm;    // 0x04, the rpm
};

// What the brake hands back, 28 bytes on the Xbox; its destructor frees its arrays.
struct VehicleBrakeOutput
{
    ~VehicleBrakeOutput(); // 0x8233F068

    HavokArray wheelTorques = {nullptr, 0, kHavokArrayDontDeallocate}; // 0x00, each wheel's braking torque, floats
    HavokArray fixedWheels = {nullptr, 0, kHavokArrayDontDeallocate};  // 0x0C, each wheel's fixed flag, bytes
    float timeSinceMaxPedal = 0.0f; // 0x18
};

// What the wheel collide hands back per wheel, 64 bytes on the Xbox.
struct VehicleWheelContact
{
    Vec4 point;             // 0x00, the contact point
    Vec4 normal;            // 0x10, its normal; w is the distance
    float friction;         // 0x20, the friction there
    void* entity;           // 0x24, the entity touched, null for none
    uint32_t shapeKey;      // 0x28, its shape key, -1 for none
    float suspensionLength; // 0x2C, the suspension's length
    float closingSpeed;     // 0x30, how fast it closes
    float suspensionScale;  // 0x34, the suspension's scale
    uint8_t unk38[8];
};

// The base the game's shared vehicle parts derive from (vtables 0x8214B014, 0x82115AE4, 0x82115B04, 0x82115AF4
// and 0x82115B60), all freed by one deleting destructor.
class VehicleSharedPart : public HavokVehiclePart
{
public:
    ~VehicleSharedPart() override = default; // deleting 0x82532FC0
    static void operator delete(void* p, std::size_t size);
};

// The vehicle's aerodynamics (vtable 0x8214B014, 32 bytes on the Xbox), the lists' aerodynamics.
class VehicleAerodynamics final : public VehicleSharedPart
{
public:
    virtual void Vf3(float deltaTime, VehicleInstance* instance, Vec4* out); // 0x8233D948

    uint8_t unk08[8];
    Vec4 extraGravity; // 0x10, (0, -5, 0) from unk_821688C0
};

// The engine (vtable 0x82115AE4, 52 bytes on the Xbox), the lists' engine; its floats come from the engines' blend.
class VehicleCarEngine final : public VehicleSharedPart
{
public:
    // 0x8233F150
    virtual void CalcEngineInfo(float deltaTime, VehicleInstance* instance,
                                const VehicleDriverInputOutput* input, const VehicleTransmissionOutput* transmission,
                                VehicleEngineOutput* out);

    float minRpm;                    // 0x08, the lowest rpm
    float optimalRpm;                // 0x0C, the rpm the torque curves meet at
    float maxRpm;                    // 0x10, the highest rpm
    float maxTorque;                 // 0x14, the torque
    float torqueFactorAtMin;         // 0x18, the torque factor at the lowest rpm
    float torqueFactorAtMax;         // 0x1C, and at the highest
    float resistanceFactorAtMin;     // 0x20, the resistance factor at the lowest rpm
    float resistanceFactorAtOptimal; // 0x24, at optimalRpm
    float resistanceFactorAtMax;     // 0x28, and at the highest
    float clutchSlipRpm;             // 0x2C, the rpm the accelerator adds below the lowest
    uint8_t hasFuel; // 0x30
};

// The driver input (vtable 0x82115B04, 20 bytes on the Xbox), the lists' driverInput.
class VehicleDriverInput final : public VehicleSharedPart
{
public:
    // 0x8233F578
    virtual void CalcDriverInput(float deltaTime, VehicleInstance* instance,
                                 const class VehicleInputStatus* status, VehicleDriverInputOutput* out);
    virtual bool IsReversing() const; // 0x8233F298
    // 0x8233F368 and 0x8233F390
    virtual float CalcAcceleratorInput(float deltaTime, VehicleInstance* instance,
                                       const VehicleInputStatus* status, VehicleDriverInputOutput* out);
    virtual float CalcBrakeInput(float deltaTime, VehicleInstance* instance,
                                 const VehicleInputStatus* status, VehicleDriverInputOutput* out);
    // 0x8233F3C0: whether it's reversing after
    virtual bool UpdateReverseState(float deltaTime, VehicleInstance* instance,
                                    const VehicleInputStatus* status);
    // 0x8233F3B8
    virtual float CalcSteeringInput(float deltaTime, VehicleInstance* instance,
                                    const VehicleInputStatus* status, VehicleDriverInputOutput* out);

    int32_t reverseState;  // 0x08, 0 forward, 1 reversing, 2 and 3 the timed turns from one to the other
    float reverseTimer;    // 0x0C, what's left of that turn
    uint8_t isSlow;        // 0x10, set while slower than 1.6 along the forward axis
    uint8_t movesBackward; // 0x11, set while moving backward
};

// The driver's input status (vtable 0x82115AF4, 28 bytes on the Xbox), the lists' inputStatus.
class VehicleInputStatus final : public VehicleSharedPart
{
public:
    virtual VehicleInputStatus* Clone() const; // 0x8233F2B8

    float steering;         // 0x08, the steering
    float stickY;           // 0x0C
    float brakeInput;       // 0x10, the brake going forward, the accelerator reversing
    float acceleratorInput; // 0x14, the accelerator going forward, the brake reversing
    uint8_t handbrake;      // 0x18, the handbrake
};

// The velocity damper (vtable 0x82115B60, 8 bytes on the Xbox), the lists' velocityDamper; its vf3 is DoNothing.
class VehicleVelocityDamper final : public VehicleSharedPart
{
public:
    virtual void Vf3();
};

// A wheel's steering curve, 72 bytes on the Xbox: an hkInplaceArray of up to five speed, scale and rate samples.
struct VehicleSteeringCurve
{
    float (*samples)[3];      // 0x00, the samples, ownSamples here
    int32_t sampleCount;      // 0x04, how many
    int32_t capacityAndFlags; // 0x08, the capacity and flags
    float ownSamples[5][3];   // 0x0C
};

// A wheel group's steering (vtable 0x82115B2C, 24 bytes on the Xbox), its steering.
class VehicleSteering final : public HavokVehiclePart
{
public:
    ~VehicleSteering() override; // 0x8233F9E8
    static void operator delete(void* p, std::size_t size);
    // 0x8233FA80
    virtual void CalcSteering(float deltaTime, VehicleInstance* instance,
                              const VehicleDriverInputOutput* input, VehicleSteeringOutput* out);

    HavokArray curves;      // 0x08, a VehicleSteeringCurve per wheel
    int32_t steersDirectly; // 0x14, set to steer every wheel straight from the input
};

// A wheel's suspension, 48 bytes on the Xbox.
struct VehicleSuspensionWheel
{
    Vec4 hardpoint; // 0x00, its hardpoint
    Vec4 direction; // 0x10, its direction
    float length;   // 0x20, its length
    uint8_t unk24[0xC];
};
// A wheel's spring, 16 bytes on the Xbox.
struct VehicleSuspensionSpring
{
    float strength;           // 0x00, its strength
    float compressionDamping; // 0x04, its damping in compression
    float relaxationDamping;  // 0x08, and in relaxation
    float closingSpeed;       // 0x0C, the last closing speed
};

// A wheel group's suspension (vtable 0x8214B0AC, 32 bytes on the Xbox), its suspension.
class VehicleSuspension final : public HavokVehiclePart
{
public:
    ~VehicleSuspension() override; // 0x825349B0
    static void operator delete(void* p, std::size_t size);
    // 0x8233FCB8
    virtual void CalcSuspension(float deltaTime, VehicleInstance* instance,
                                const VehicleWheelContact* contacts, float* forces);

    HavokArray wheels;  // 0x08, VehicleSuspensionWheel
    HavokArray springs; // 0x14, VehicleSuspensionSpring
};
// Frees the suspension's wheels, 0x82534950.
void VehicleSuspension_FreeWheels(VehicleSuspension* suspension);

// A wheel group's transmission (vtable 0x82115B3C, 56 bytes on the Xbox), its transmission.
class VehicleTransmission final : public HavokVehiclePart
{
public:
    ~VehicleTransmission() override; // 0x8233FDD0
    static void operator delete(void* p, std::size_t size);
    // 0x8233FEE0
    virtual void CalcTransmission(float deltaTime, VehicleInstance* instance, VehicleTransmissionOutput* out);
    // 0x8233FFF8
    virtual float CalcMainTransmittedTorque(VehicleInstance* instance, VehicleTransmissionOutput* out);
    // 0x82340038
    virtual float CalcTransmissionRPM(VehicleInstance* instance, VehicleTransmissionOutput* out);
    // 0x82340120
    virtual bool CalcIsReversing(VehicleInstance* instance, VehicleTransmissionOutput* out);
    // 0x823400C0
    virtual void UpdateCurrentGear(float deltaTime, VehicleInstance* instance, VehicleTransmissionOutput* out);
    // 0x8233FE88
    virtual float GetCurrentRatio(VehicleInstance* instance, VehicleTransmissionOutput* out);

    float downshiftRpm;           // 0x08, the rpm to shift down below
    float upshiftRpm;             // 0x0C, and up above
    float primaryRatio;           // 0x10, the primary ratio
    float clutchDelayTime;        // 0x14
    float reverseRatio;           // 0x18, the reverse ratio
    HavokArray gearRatios;        // 0x1C, the gears' ratios, floats
    HavokArray wheelTorqueShares; // 0x28, each wheel's share of the torque, floats
    uint8_t hasFuel;              // 0x34, set each step while the vehicle has fuel: while clear the output is zeroed
};

// A wheel's brake, 8 bytes on the Xbox.
struct VehicleBrakeWheel
{
    uint8_t handbrakeHolds; // 0x00, the handbrake holds it
    float lastTorque;       // 0x04, its last braking torque
};

// A wheel group's brake (vtable 0x82115B70, 20 bytes on the Xbox), its brake.
class VehicleBrake final : public HavokVehiclePart
{
public:
    ~VehicleBrake() override; // 0x82340148
    static void operator delete(void* p, std::size_t size);
    // 0x823401D8
    virtual void CalcBrakingInfo(float deltaTime, VehicleInstance* instance,
                                 const VehicleDriverInputOutput* input, VehicleBrakeOutput* out);

    HavokArray wheels; // 0x08, VehicleBrakeWheel
};

// A wheel group's vehicle data (vtable 0x82115A90, 416 bytes on the Xbox), its vehicleData.
class VehicleData final : public HavokVehicleData
{
public:
    VehicleData() = default;
    ~VehicleData() override; // 0x8233D968; 0x8233D9F0 deletes
    static void operator delete(void* p, std::size_t size);
};

// A wheel's collision, 40 bytes on the Xbox.
struct VehicleWheelCollideWheel
{
    float radius;   // 0x00, its radius
    float width;    // 0x04, its width
    uint32_t flags; // 0x08, flags: with 1 or 2 it's cast as a cylinder, with 0x10 it grips 0x800 materials
    HavokCollidable* cylinder; // 0x0C, that cylinder
    uint8_t surface;       // 0x10, the material's byte 4, 7 on water
    uint32_t surfaceFlags; // 0x14, the material's flags
    uint32_t shapeKey;     // 0x18, the shape key hit
    void* entity;          // 0x1C, the entity hit
    uint8_t pushedOff;     // 0x20, set once pushed off a lost contact
    float landingPushTime; // 0x24, the time left pushing after landing
};

// The ray collector the wheel collide casts with (vtable 0x82115BA4): the closest hit, as its base finds it.
class VehicleWheelRayCollector final : public HavokClosestRayHitCollector
{
public:
    void AddRayHit(const HavokCdBody* body, const HavokRayHit* hit) override; // 0x82341700
};

// What the wheel collide's phantom listens with (vtable 0x82115BAC): the chassis' own collidables are rejected.
class VehicleWheelCollideListener final : public HavokPhantomOverlapListener
{
public:
    ~VehicleWheelCollideListener() override = default;  // 0x82341708
    void CollidableAddedCallback(HavokCollidableAddedEvent* event) override; // 0x82341750
    void CollidableRemovedCallback(HavokCollidableAddedEvent* event) override; // DoNothing on the Xbox

    void* chassis = nullptr; // 0x04, the chassis
};

// A wheel group's wheel collide (vtable 0x82115B80, 56 bytes on the Xbox), its wheelCollide.
class VehicleWheelCollide final : public HavokVehiclePart
{
public:
    // 0x823404C0; wheels is an hkArray of n VehicleWheelCollideWheel.
    VehicleWheelCollide(const HavokArray* wheels, LevelWater* water);
    ~VehicleWheelCollide() override; // 0x823403B0
    static void operator delete(void* p, std::size_t size);
    // 0x82340CC8
    virtual void CollideWheels(float deltaTime, VehicleInstance* instance, VehicleWheelContact* out);
    virtual void Init(VehicleInstance* instance);       // 0x823408C8
    virtual void GetPhantoms(HavokArray* phantoms);              // 0x82340970
    virtual void* Vf6();                                         // ReturnZero on the Xbox
    virtual void CalcWheelsAabb(VehicleInstance* instance, Vec4* aabb); // 0x823409E0, aabb is {min, max}
    virtual void UpdateBeforeCollisionDetection(VehicleInstance* instance); // 0x82340A98

    // 0x82340AE0
    void GetHitMaterial(const HavokClosestRayHitCollector* hit, float* friction, uint8_t* material, uint32_t* flags,
                        uint32_t* key);

    uint8_t isReady = 0;                 // 0x08, set at the end of the instance's Init
    uint32_t filterInfo = 8;             // 0x0C, the phantom's and cylinders' filter info
    HavokAabbPhantom* phantom = nullptr; // 0x10
    VehicleInstance* instance = nullptr; // 0x14
    VehicleWheelCollideListener listener;  // 0x18
    HavokArray wheels = {nullptr, 0, kHavokArrayDontDeallocate}; // 0x20, VehicleWheelCollideWheel
    LevelWater* water;       // 0x2C, the world's water
    int32_t isTouching = 0;  // 0x30, set while a wheel touches
    int32_t wasTouching = 0; // 0x34, isTouching from the step before
};

// One axle's friction solver input, 96 bytes on the Xbox; ApplyVehicleAction sums its wheels into it.
struct VehicleAxleFriction
{
    Vec4 contactPoint;     // 0x00, the contact point, its wheels' averaged
    Vec4 sideDirection;    // 0x10, the forward direction crossed with the contact normal
    Vec4 forwardDirection; // 0x20, the forward direction
    HavokVelocityAccumulator* ground;      // 0x30, the ground's velocity accumulator, which the solver writes
    HavokVelocityAccumulator* movedGround; // 0x34, the ground's as it moved over the step
    float friction;        // 0x38, the friction
    float viscosity;       // 0x3C, the viscosity
    float maxFriction;     // 0x40, the most friction
    float suspensionForce; // 0x44, its wheels' suspension forces
    float wheelForce;      // 0x48, their brake and drive torques over their radius
    float slip;            // 0x4C, their slip factors times the chassis' speed
    uint8_t isFixed;       // 0x50, set while a wheel is held by the handbrake
    uint8_t unk51[0xF];
};

// The game's own hkpVehicleInstance (vtable 0x82115AAC): it steps the parts itself.
class VehicleInstance : public HavokVehicleInstance
{
public:
    explicit VehicleInstance(void* chassis);
    ~VehicleInstance() override; // deleting 0x8233F648
    static void operator delete(void* p, std::size_t size);
    void ApplyAction(const HavokStepInfo* step) override; // 0x8233DA50

    float leastFriction;      // 0xD4, the least friction while hasLeastFriction is set
    float leastViscosity;     // 0xD8, the least viscosity
    int32_t hasLeastFriction; // 0xDC
    uint8_t unkE0[0xB0];
    VehicleAxleFriction axles[2]; // 0x190
    float maxPositionalFrictionSpeed; // 0x250, the vehicle data's
    uint8_t unk254[0xC];
    HavokVelocityAccumulator chassis;      // 0x260, the chassis'
    HavokVelocityAccumulator movedChassis; // 0x2E0, chassis as the solver takes it
};

// The car each wheel group of a vehicle gets (vtable 0x820037CC, 912 bytes on the Xbox), in its vehicleParts' cars.
class VehicleCar final : public VehicleInstance
{
public:
    // 0x8233F6B8; materials is the world's physics.surfaceMaterials.
    VehicleCar(void* chassis, const struct MeshMaterialPhysics* materials, float topSpeed);
    void ApplyAction(const HavokStepInfo* step) override; // 0x8233F9C0
    void Init() override;                                 // 0x8233F800

    uint8_t isEnabled;  // 0x360, steps only while set; any car with it set sets the vehicle's vehicleState bit 0x20000
    uint8_t unk361[3];
    int32_t pushesWheels; // 0x364
    uint8_t unk368[8];
    Vec4 pushAcceleration; // 0x370, (0, -1, 0)
    float leastPushShare;  // 0x380, 1
    float topSpeed;        // 0x384, the lists' engineBlend's
    const struct MeshMaterialPhysics* materials; // 0x388, the world's materials: each wheel's friction on them
};

// A vehicle spring, 224 bytes on the Xbox.
struct VehicleSpring
{
    struct VehicleBlock* block; // 0x00, the block it's of
    Vec4 localPoint;          // 0x10, its point on the body
    Vec4 localDirection;      // 0x20, its direction there
    float restLength;         // 0x30, its rest length, the ray's
    float strength;           // 0x34, its strength
    float compressionDamping; // 0x38, its damping in compression
    float relaxationDamping;  // 0x3C, and in relaxation
    int32_t actsWhenShorter;  // 0x40, while clear it acts only at its rest length or longer
    int32_t actsWhenLonger;   // 0x44, while clear only at its rest length or shorter
    int32_t isCasting;        // 0x48, set while it casts
    float friction;           // 0x4C, its friction
    Vec4 point;               // 0x50, localPoint in the world
    Vec4 direction;           // 0x60, localDirection in the world
    Vec4 rayEnd;              // 0x70, the ray's end
    Vec4 force;               // 0x80, the last force
    float length;             // 0x90, its length
    void* hitEntity;          // 0x94, the entity hit, null for none
    uint32_t hitShapeKey;     // 0x98, its shape key
    uint8_t unk9C[4];
    Vec4 hitPoint;      // 0xA0, the hit point
    Vec4 hitNormal;     // 0xB0, its normal
    Vec4 pointVelocity; // 0xC0, the body's velocity there
    float closingSpeed; // 0xD0, the closing speed along the spring
    float forceScale;   // 0xD4, the force's scale
    void* pushedEntity; // 0xD8, the entity it last pushed on
    uint8_t unkDC[4];
};

// The ray collector the springs cast with (vtable 0x82115A14): the closest hit not on skippedEntity, and its shape key.
class VehicleSpringRayCollector final : public HavokClosestRayHitCollector
{
public:
    ~VehicleSpringRayCollector() override; // 0x8233B508, shared with the wheels' collector
    void AddRayHit(const HavokCdBody* body, const HavokRayHit* hit) override; // 0x8233B3D8

    uint32_t shapeKey = 0xFFFFFFFFu; // 0x70, the shape key
    void* skippedEntity = nullptr;   // 0x74, the entity skipped
};

struct BrokenOffPart; // game/worlds.h

// A vehicle's springs (vtable 0x821159F4, 56 bytes on the Xbox), its vehicleParts' springs: an action on its body.
class VehicleSpringArray final : public HavokUnaryAction
{
public:
    explicit VehicleSpringArray(GameWorld* world); // 0x8233B550
    ~VehicleSpringArray() override;                          // deleting 0x8233B320
    static void operator delete(void* p, std::size_t size);
    void ApplyAction(const HavokStepInfo* step) override; // 0x8233B858

    // 0x8233B6E8; aabb is {min, max}, -1 to 1 without an entity.
    void CalcPhantomAabb(Vec4* aabb);
    // Makes the springs pushing on any of the broken off parts, from part to end, let go of it.
    void ClearMatchingContacts(const BrokenOffPart* part, const BrokenOffPart* end); // 0x8233B610

    HavokAabbPhantom* phantom = nullptr; // 0x1C
    HavokArray springs = {nullptr, 0, kHavokArrayDontDeallocate}; // 0x20, VehicleSpring
    GameWorld* gameWorld;      // 0x2C, the world
    int32_t isEnabled = 0;     // 0x30, set once its phantom is made
    int32_t touchingCount = 0; // 0x34, the springs touching, last step
};

// "vehicleFixedParams", the level's params' fixedParams.
struct VehicleFixedParams
{
    float inertiaDivisors[3];         // 0x00, the chassis' inertia is divided by these
    float centreShareZ;               // 0x0C, how far a group's centre of mass moves to its wheels' centre in z
    float centreShareY;               // 0x10, in y
    float centreShareX;               // 0x14, and in x
    float frictionSharing;            // 0x18, how far a wheel's baseFriction moves toward its group's
    float frictionEqualizer;          // 0x1C, the vehicle data's
    float maxPositionalFrictionSpeed; // 0x20, likewise
    float normalClipAngle;            // 0x24, in degrees; the data's normalClipCos is Math_Acos of it in radians
    uint8_t unk28[0x2C];
    float maxSpinSpeed;         // 0x54, the lists' driveSummary.topAngularSpeed
    AssetId wheelQuadAssets[4]; // 0x58, the wheel quads' shaders and textures
};

// What the world's physics.surfaceMaterials holds per mesh material, 8 bytes on the Xbox.
struct MeshMaterialPhysics
{
    float friction;    // 0x00, the friction a wheel gets on it; SurfaceContactListener gives it contact points
    float restitution; // 0x04, what SurfaceContactListener gives contact points as their restitution
};

// objMsgId_Banjo_VehicleSample_RegisterWheel, 12 bytes on the Xbox: the car a wheel block's wheel is in.
struct VehicleRegisterWheelMessage : WorldMessage
{
    VehicleCar* car; // 0x04, the car
    int32_t wheelIndex;      // 0x08, the wheel's index in it
};

// Builds the vehicle's physics from what its blocks add to the params' lists; gives how many cars it made.
int32_t Vehicle_BuildPhysicsFromBlocks(GameWorld* world, LevelTubes* params,
                                     Entity* vehicle); // 0x825326C0
// Where the vehicle's block grid centre lies from its first cell's corner.
Vec4 Vehicle_GetGridCentreOffset(Entity* vehicle); // 0x82534210

// The builder's steps; index is a wheel group's.
int32_t VehicleThrusterEntry_CompareTopSpeed(const void* a, const void* b); // 0x825341B0, greatest topSpeed first
int32_t VehicleThrusterEntry_CompareForceShare(const void* a, const void* b); // 0x825341E0, by forceShares[0]
int32_t VehicleEngineEntry_CompareTopSpeed(const void* a, const void* b); // 0x82534490, the engines by topSpeed
void VehiclePhysicsLists_FillBoatFloats(VehiclePhysicsLists* lists, VehicleBoat* boat); // 0x82533B08
// The Xbox passes &params->flightFixedParams; 0x825338E8.
void Vehicle_SetUpFlight(const LevelTubes* params, VehiclePhysicsLists* lists,
                                  Entity* vehicle);
void VehiclePhysicsLists_AddThrustSurfaces(VehiclePhysicsLists* lists, VehicleFlight* flight,
                                  Entity* vehicle); // 0x82533ED0, the jet, lift and sail blocks' surfaces
void VehiclePhysicsLists_AddWingSurfaces(VehiclePhysicsLists* lists, VehicleFlight* flight,
                                  Entity* vehicle); // 0x82533BC0, the wing blocks' surfaces
void VehiclePhysicsLists_BlendThrust(VehiclePhysicsLists* lists); // 0x82534018, blends the thrusters
void VehiclePhysicsLists_BlendEngines(VehiclePhysicsLists* lists); // 0x825342E0, blends the engines
// The vehicle's springs, from the lists' springs; 0x82532E70.
void Vehicle_CreateHavokSprings(GameWorld* world, VehiclePhysicsLists* lists, Entity* vehicle);
// Groups the wheels lying alike; 0x82535438.
void VehiclePhysicsLists_GroupWheels(const VehicleFixedParams* fixed, VehiclePhysicsLists* lists);
void VehiclePhysicsLists_SetUpGroupEnds(VehiclePhysicsLists* lists); // 0x82535930, each group's ends
void VehiclePhysicsLists_SplitGroupIntoEnds(VehiclePhysicsLists* lists, int32_t index); // 0x82535C40, by side
// The group's wheels' steering and driving flags, counted; 0x82535DE0.
void VehiclePhysicsLists_SetWheelRoles(VehiclePhysicsLists* lists, int32_t index, uint32_t* wheels,
                                  uint32_t* driven, uint32_t* steers);
// The shared parts, then each group's own; 0x82532950.
void Vehicle_CreateHavokParts(const VehicleFixedParams* fixed, VehiclePhysicsLists* lists, Entity* vehicle);
// A car per group, its wheels registered with their blocks; 0x82532C30.
void Vehicle_CreateHavokCars(GameWorld* world, VehiclePhysicsLists* lists, Entity* vehicle);
void Vehicle_CreateHavokWheelCollide(VehiclePhysicsLists* lists, int32_t index,
                                  GameWorld* world); // 0x82535168, the wheel collide
void Vehicle_CreateHavokBrake(VehiclePhysicsLists* lists, int32_t index); // 0x82533020, the brake
void Vehicle_CreateHavokVehicleData(const VehicleFixedParams* fixed, VehiclePhysicsLists* lists, Entity* vehicle,
                                  int32_t index); // 0x825331A0, the vehicle data
void Vehicle_CreateHavokSuspension(VehiclePhysicsLists* lists, int32_t index); // 0x82534A48, the suspension
// The steering, 0x825344C0; steering wheels add their samples' second and first values to a3 and a4.
void Vehicle_CreateHavokSteering(VehiclePhysicsLists* lists, int32_t index, float* steerAngles, float* steerSpeeds,
                                  int32_t* count);
void Vehicle_CreateHavokTransmission(VehiclePhysicsLists* lists, int32_t index); // 0x82534DF8
// Frees a wheel's cylinder collidable, 0x82340840.
void HavokCollidable_Free(HavokCollidable* collidable);
