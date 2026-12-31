#pragma once

#include <cfloat>

#include "physics/objects.h"

#include "libraries/havok.h"

// Havok's constraint data and motors, named after its reflection's members. Offsets in comments are the Xbox's.
namespace physics
{
// What a constraint data's vf4 gives on the Xbox.
enum ConstraintType : int32_t
{
    kConstraintBallSocket = 0,
    kConstraintHinge = 1,
    kConstraintLimitedHinge = 2,
    kConstraintPrismatic = 6,
    kConstraintRagdoll = 7,
    kConstraintStiffSpring = 8,
    kConstraintWheel = 9,
    kConstraintBreakable = 12,
    kConstraintMalleable = 13,
    kConstraintPointToPlane = 14,
    kConstraintRagdollLimits = 19,
    kConstraintAngularDrive = 20, // the game's own class
    kConstraintStiffSpringChain = 100,
    kConstraintBallSocketChain = 101,
    kConstraintPoweredChain = 102,
};

// hkpConstraintMotor's type at +0x08.
enum MotorType : int8_t
{
    kMotorPosition = 1,
    kMotorVelocity = 2,
    kMotorSpringDamper = 3,
};

// What every constraint's runtime has here: a result's impulse, then its second word.
constexpr int32_t kRuntimeFloats = 24;

// Columns, then the pivot.
constexpr Matrix44 kIdentityFrame{{{1.0f, 0.0f, 0.0f, 0.0f},
                                   {0.0f, 1.0f, 0.0f, 0.0f},
                                   {0.0f, 0.0f, 1.0f, 0.0f},
                                   {0.0f, 0.0f, 0.0f, 1.0f}}};

// Every motor the game makes has both forces.
class ConstraintMotor : public HavokObject
{
public:
    explicit ConstraintMotor(MotorType type_, float minForce_ = -1.0e6f, float maxForce_ = 1.0e6f)
        : type(type_), minForce(minForce_), maxForce(maxForce_)
    {
        referenceCount = 1;
    }
    static void* operator new(std::size_t size) { return Allocate(size); }
    static void* operator new(std::size_t, void* memory) { return memory; }
    static void operator delete(void* p) { Free(p); }
    static void operator delete(void*, void*) {}

    virtual ConstraintMotor* Clone() const = 0; // with one reference

    MotorType type;  // 0x08
    float minForce;  // 0x0C
    float maxForce;  // 0x10
};

// hkpPositionConstraintMotor
class PositionMotor final : public ConstraintMotor
{
public:
    PositionMotor() : ConstraintMotor(kMotorPosition) {}
    ConstraintMotor* Clone() const override;

    float tau = 0.8f;                          // 0x14
    float damping = 1.0f;                      // 0x18
    float proportionalRecoveryVelocity = 2.0f; // 0x1C
    float constantRecoveryVelocity = 1.0f;     // 0x20
};

// hkpVelocityConstraintMotor
class VelocityMotor final : public ConstraintMotor
{
public:
    VelocityMotor() : ConstraintMotor(kMotorVelocity) {}
    ConstraintMotor* Clone() const override;

    float tau = 0.0f;                                      // 0x14
    float velocityTarget = 0.0f;                           // 0x18
    bool useVelocityTargetFromConstraintTargets = false;   // 0x1C
};

// hkpSpringDamperConstraintMotor
class SpringDamperMotor final : public ConstraintMotor
{
public:
    SpringDamperMotor() : ConstraintMotor(kMotorSpringDamper) {}
    ConstraintMotor* Clone() const override;

    float springConstant = 0.0f; // 0x14
    float springDamping = 0.0f;  // 0x18
};

// The base of every native data. Its pointers to motors and to other data hold references.
class ConstraintData : public HavokConstraintData
{
public:
    explicit ConstraintData(ConstraintType type_) : type(type_) { referenceCount = 1; }
    static void* operator new(std::size_t size) { return Allocate(size); }
    static void* operator new(std::size_t, void* memory) { return memory; }
    static void operator delete(void* p) { Free(p); }
    static void operator delete(void*, void*) {}

    void GetRuntimeInfo(int32_t unk, int32_t* out) override; // the bytes of runtime it has, and how many results they start with
    void IsBuildJacobianCallbackRequired(bool* out) override { *out = true; }
    void GetConstraintInfo(void*) override {}

    virtual ConstraintData* Clone() const { return nullptr; } // what hkpConstraintData_Clone gives

    const ConstraintType type;
};

// One of a frame's axes the bodies turn about or slide along: +0xBC's atoms of a limited hinge, +0xB4's of a slider.
struct AxisLimit
{
    bool enabled = true;
    float min;
    float max;
    float tau;
};

// hkpBallAndSocketConstraintData, 0x50 bytes
class BallSocketData final : public ConstraintData
{
public:
    BallSocketData() : ConstraintData(kConstraintBallSocket) {}
    ConstraintData* Clone() const override;

    Vec4 pivotA{}; // 0x20
    Vec4 pivotB{}; // 0x30
};

// hkpStiffSpringConstraintData, 0x50 bytes
class StiffSpringData final : public ConstraintData
{
public:
    StiffSpringData() : ConstraintData(kConstraintStiffSpring) {}
    ConstraintData* Clone() const override;

    Vec4 pivotA{};       // 0x20
    Vec4 pivotB{};       // 0x30
    float length = 0.0f; // 0x44
};

// What has a whole frame in each body: +0x20 and +0x60.
class FramedData : public ConstraintData
{
public:
    using ConstraintData::ConstraintData;

    Matrix44 frameA = kIdentityFrame;
    Matrix44 frameB = kIdentityFrame;
};

// hkpHingeConstraintData, 0xB0 bytes. It turns about the frames' first axis.
class HingeData final : public FramedData
{
public:
    HingeData() : FramedData(kConstraintHinge) {}
    ConstraintData* Clone() const override;
};

// hkpLimitedHingeConstraintData, 0xE0 bytes. It turns about the frames' first axis.
class LimitedHingeData final : public FramedData
{
public:
    LimitedHingeData() : FramedData(kConstraintLimitedHinge) {}
    ~LimitedHingeData() override;
    ConstraintData* Clone() const override;

    bool motorEnabled = false;                              // 0xA2
    float targetAngle = 0.0f;                               // 0xAC
    ConstraintMotor* motor = nullptr;                       // 0xB0
    bool frictionEnabled = true;                            // 0xB6
    float maxFrictionTorque = 0.0f;                         // 0xBC
    AxisLimit limit{true, -3.1415927f, 3.1415927f, 1.0f};   // 0xC2
};

// hkpPrismaticConstraintData, 0xD0 bytes. It slides along the frames' first axis.
class PrismaticData final : public FramedData
{
public:
    PrismaticData() : FramedData(kConstraintPrismatic) {}
    ~PrismaticData() override;
    ConstraintData* Clone() const override;

    bool motorEnabled = false;                    // 0xA2
    float targetPosition = 0.0f;                  // 0xA8
    ConstraintMotor* motor = nullptr;             // 0xAC
    bool frictionEnabled = true;                  // 0xB2
    float maxFrictionForce = 0.0f;                // 0xB4
    AxisLimit limit{true, -FLT_MAX, FLT_MAX, 1.0f}; // 0xC6; it has no tau
};

// The angular limits of a ragdoll and of a ragdoll limits data; the frames' axes are twist, plane and their cross.
struct RagdollAngles
{
    AxisLimit twist{true, -0.5236f, 0.5236f, 0.8f}; // about the twist axis
    AxisLimit cone{true, -100.0f, 1.0f, 0.8f};      // between the twist axes
    AxisLimit planes{true, -0.025f, 0.025f, 0.8f};  // A's twist axis against B's plane axis
};

// hkpRagdollConstraintData, 0x140 bytes
class RagdollData final : public FramedData
{
public:
    RagdollData() : FramedData(kConstraintRagdoll) {}
    ~RagdollData() override;
    ConstraintData* Clone() const override;

    bool motorsEnabled = false;                              // 0xA2
    Vec4 target[3] = {kIdentityFrame.r[0], kIdentityFrame.r[1], kIdentityFrame.r[2]}; // 0xB0, A's frame in B
    ConstraintMotor* motors[3] = {};                         // 0xE0, twist, plane and cone
    bool frictionEnabled = true;                             // 0xF2
    float maxFrictionTorque = 0.0f;                          // 0xF8
    RagdollAngles angles;                                    // 0xFE, 0x112 and 0x126
};

// hkpRagdollLimitsData, 0xC0 bytes. Its frames, +0x20 and +0x50, have no pivots.
class RagdollLimitsData final : public FramedData
{
public:
    RagdollLimitsData() : FramedData(kConstraintRagdollLimits) {}

    RagdollAngles angles; // 0x82, 0x96 and 0xAA
};

// hkpPointToPlaneConstraintData, 0xB0 bytes
class PointToPlaneData final : public FramedData
{
public:
    PointToPlaneData() : FramedData(kConstraintPointToPlane) {}

    uint8_t axis = 0; // 0xA2, which of frame B's axes is the plane's normal
};

// hkpWheelConstraintData, 0x160 bytes. The frames are its suspension's, whose first axis is the way it travels.
class WheelData final : public FramedData
{
public:
    WheelData() : FramedData(kConstraintWheel) {}

    float suspensionMin = -FLT_MAX;     // 0xA4
    float suspensionMax = FLT_MAX;      // 0xA8
    float suspensionTau = 0.0f;         // 0xB0
    float suspensionDamping = 0.0f;     // 0xB4
    Matrix44 steeringA = kIdentityFrame; // 0xD0, rotations: the axle first
    Matrix44 steeringB = kIdentityFrame; // 0x100, and the steering axis second
    Vec4 initialAxleB = kIdentityFrame.r[0];        // 0x140
    Vec4 initialSteeringAxisB = kIdentityFrame.r[1]; // 0x150
};

// hkpMalleableConstraintData, 0x20 bytes
class MalleableData final : public ConstraintData
{
public:
    MalleableData() : ConstraintData(kConstraintMalleable) {}
    ~MalleableData() override;

    HavokConstraintData* inner = nullptr; // 0x0C
    float strength = 0.01f;               // 0x1C
};

// hkpBreakableConstraintData, 0x2C bytes
class BreakableData final : public ConstraintData
{
public:
    BreakableData() : ConstraintData(kConstraintBreakable) {}
    ~BreakableData() override;
    ConstraintData* Clone() const override;

    HavokConstraintData* inner = nullptr;  // 0x18
    float limit = 10.0f;                   // 0x20, the impulse of one step that breaks it
    bool removeWhenBroken = false;         // 0x24
    bool revertVelocityOnBreak = false;    // 0x25
};

// The game's own data as its class gives it to a joint: everything is about or along the frames' third axis.
struct AngularDrive
{
    Matrix44 frameA;
    Matrix44 frameB;
    bool motorEnabled;
    float targetAngle;
    const ConstraintMotor* motor;
    AxisLimit limit;
};
class AngularDriveData : public HavokConstraintData
{
public:
    virtual AngularDrive Drive() const = 0;
};

struct StiffSpringLink // 48 bytes on the Xbox too
{
    Vec4 pivotA;
    Vec4 pivotB;
    float length; // 0x20
};

// What every chain data starts with. Its links are HavokBallSocketLink, StiffSpringLink or HavokPoweredLink.
class ChainData : public ConstraintData
{
public:
    using ConstraintData::ConstraintData;
    ChainData(const ChainData&) = delete;
    ChainData& operator=(const ChainData&) = delete;
    ~ChainData() override;

    HavokArray links{nullptr, 0, kHavokArrayDontDeallocate}; // 0x18
    float tau = 0.6f;                                        // 0x24
    float damping = 1.0f;                                    // 0x28
};

// hkpBallSocketChainData, 0x34 bytes
class BallSocketChainData final : public ChainData
{
public:
    BallSocketChainData() : ChainData(kConstraintBallSocketChain) {}

    float cfm = 1.1920929e-8f;     // 0x2C
    float maxErrorDistance = 0.1f; // 0x30
};

// hkpStiffSpringChainData, 0x30 bytes
class StiffSpringChainData final : public ChainData
{
public:
    StiffSpringChainData() : ChainData(kConstraintStiffSpringChain) {}

    float cfm = 1.1920929e-8f; // 0x2C
};

// hkpPoweredChainData, 0x40 bytes
class PoweredChainData final : public ChainData
{
public:
    PoweredChainData() : ChainData(kConstraintPoweredChain) {}
    ~PoweredChainData() override;

    float cfmLinAdd = 1.1920929e-8f; // 0x2C
    float cfmLinMul = 1.0f;          // 0x30
    float cfmAngAdd = 1.1920929e-8f; // 0x34
    float cfmAngMul = 1.0f;          // 0x38
    float maxErrorDistance = 0.1f;   // 0x3C
};

// hkpPoweredChainMapper, 0x2C bytes. Its chains and limit constraints hold references.
class PoweredChainMapper final : public HavokObject
{
public:
    struct Link
    {
        int32_t firstTarget;
        int32_t numTargets;
        HavokReferencedObject* limitConstraint; // null for none
    };
    struct Target
    {
        PoweredChainData* chainData;
        int32_t infoIndex; // its link in the chain
    };

    PoweredChainMapper() { referenceCount = 1; }
    PoweredChainMapper(const PoweredChainMapper&) = delete;
    PoweredChainMapper& operator=(const PoweredChainMapper&) = delete;
    ~PoweredChainMapper() override;
    static void* operator new(std::size_t size) { return Allocate(size); }
    static void* operator new(std::size_t, void* memory) { return memory; }
    static void operator delete(void* p) { Free(p); }
    static void operator delete(void*, void*) {}

    HavokArray links{nullptr, 0, kHavokArrayDontDeallocate};   // 0x08, of Link
    HavokArray targets{nullptr, 0, kHavokArrayDontDeallocate}; // 0x14, of Target
    HavokArray chains{nullptr, 0, kHavokArrayDontDeallocate};  // 0x20, of HavokConstraintChainInstance*
};

// The game allocates these by their Xbox sizes, which hkThreadMemory_allocateChunk doubles and adds 64 to.
template <typename T, std::size_t kXboxSize>
constexpr bool kFitsChunk = sizeof(T) <= kXboxSize * 2 + 64;
static_assert(kFitsChunk<BallSocketData, 0x50>);
static_assert(kFitsChunk<LimitedHingeData, 0xE0>);
static_assert(kFitsChunk<PrismaticData, 0xD0>);
static_assert(kFitsChunk<RagdollData, 0x140>);
static_assert(kFitsChunk<RagdollLimitsData, 0xC0>);
static_assert(kFitsChunk<MalleableData, 0x20>);
static_assert(kFitsChunk<BreakableData, 0x2C>);
static_assert(kFitsChunk<BallSocketChainData, 0x34>);
static_assert(kFitsChunk<StiffSpringChainData, 0x30>);
static_assert(kFitsChunk<PoweredChainData, 0x40>);
static_assert(kFitsChunk<PositionMotor, 0x24>);
static_assert(kFitsChunk<SpringDamperMotor, 0x1C>);
} // namespace physics
