#include "physics/constraint_data.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <iterator>
#include <new>
#include <utility>

#include "physics/constraints.h"

namespace
{
using namespace physics;

void Reference(HavokReferencedObject* object)
{
    if (object)
        hkReferencedObject_addReference(object);
}

void Release(HavokReferencedObject* object)
{
    if (object)
        hkReferencedObject_removeReference(object);
}

// A native copy with one reference; what it points to is still the original's.
template <typename T>
T* CopyOf(const T& from)
{
    T* const copy = new T(from);
    copy->referenceCount = 1;
    copy->memSizeAndFlags = static_cast<uint16_t>(sizeof(T));
    return copy;
}

ConstraintMotor* CloneMotor(const ConstraintMotor* motor)
{
    return motor ? motor->Clone() : nullptr;
}

template <typename T>
T* As(void* object)
{
    return static_cast<T*>(static_cast<HavokReferencedObject*>(object));
}

template <typename T>
const T* As(const void* object)
{
    return static_cast<const T*>(static_cast<const HavokReferencedObject*>(object));
}

const FramedData* AsFramed(const void* data)
{
    return dynamic_cast<const FramedData*>(static_cast<const HavokReferencedObject*>(data));
}

Vec4 Direction(const Vec4& v)
{
    const Vec4 unit = Vec3_Normalize(v);
    return Vec4{unit.x, unit.y, unit.z, 0.0f};
}

Vec4 Pivot(const Vec4& v)
{
    return Vec4{v.x, v.y, v.z, 1.0f};
}

// The unit vector square to the axis that the setInBodySpace functions choose.
Vec4 Perpendicular(const Vec4& axis)
{
    const float from[3] = {axis.x, axis.y, axis.z};
    float to[3] = {};
    int32_t i = 1;
    int32_t j = 2;
    int32_t k = 0;
    float least = std::fabs(axis.x);
    if (std::fabs(axis.y) < least)
    {
        i = 0;
        k = 1;
        least = std::fabs(axis.y);
    }
    if (std::fabs(axis.z) < least)
        j = k;
    to[i] = from[j];
    to[j] = -from[i];
    return Direction(Vec4{to[0], to[1], to[2], 0.0f});
}

// The frame of a first and a second axis; the third is their cross.
Matrix44 Frame(const Vec4& first, const Vec4& second, const Vec4& pivot)
{
    const Vec4 x = Direction(first);
    const Vec4 y = Direction(second);
    return Matrix44{{x, y, Vec3_Cross(x, y), Pivot(pivot)}};
}

Matrix44 Frame(const Vec4& first, const Vec4& pivot)
{
    const Vec4 x = Direction(first);
    return Frame(x, Perpendicular(x), pivot);
}

// The new motor may be null. The old one goes last, as they may be the same.
void ReplaceMotor(ConstraintMotor** slot, void* motor)
{
    auto* const to = motor ? As<ConstraintMotor>(motor) : nullptr;
    Reference(to);
    Release(std::exchange(*slot, to));
}

// A motor's switch, with friction while it's off.
template <typename T>
void SwitchMotor(void* data, void* constraint, bool on)
{
    T* const own = As<T>(data);
    own->motorEnabled = on;
    own->frictionEnabled = !on;
    if (float* const results = constraint ? HavokConstraint_Results(As<HavokReferencedObject>(constraint)) : nullptr)
        std::fill_n(results, 4, 0.0f);
}

template <typename T>
HavokReferencedObject* Construct(void* memory)
{
    return new (memory) T();
}

void SetAngles(RagdollAngles* angles, float coneMax, float planeMin, float planeMax, float twistMin, float twistMax,
               float tau)
{
    angles->cone.max = coneMax;
    angles->planes.min = planeMin;
    angles->planes.max = planeMax;
    angles->twist.min = twistMin;
    angles->twist.max = twistMax;
    angles->twist.tau = tau;
    angles->cone.tau = tau;
    angles->planes.tau = tau;
}

float Result(const void* constraint, int32_t index)
{
    const float* const results =
        HavokConstraint_Results(const_cast<HavokReferencedObject*>(As<HavokReferencedObject>(constraint)));
    return results ? results[index] : 0.0f;
}
} // namespace

namespace physics
{
ConstraintMotor* PositionMotor::Clone() const
{
    return CopyOf(*this);
}

ConstraintMotor* VelocityMotor::Clone() const
{
    return CopyOf(*this);
}

ConstraintMotor* SpringDamperMotor::Clone() const
{
    return CopyOf(*this);
}

void ConstraintData::GetRuntimeInfo(int32_t, int32_t* out)
{
    out[0] = kRuntimeFloats * static_cast<int32_t>(sizeof(float));
    out[1] = kRuntimeFloats / 2;
}

ConstraintData* BallSocketData::Clone() const
{
    return CopyOf(*this);
}

ConstraintData* StiffSpringData::Clone() const
{
    return CopyOf(*this);
}

ConstraintData* HingeData::Clone() const
{
    return CopyOf(*this);
}

LimitedHingeData::~LimitedHingeData()
{
    Release(motor);
}

ConstraintData* LimitedHingeData::Clone() const
{
    LimitedHingeData* const copy = CopyOf(*this);
    copy->motor = CloneMotor(motor);
    return copy;
}

PrismaticData::~PrismaticData()
{
    Release(motor);
}

ConstraintData* PrismaticData::Clone() const
{
    PrismaticData* const copy = CopyOf(*this);
    copy->motor = CloneMotor(motor);
    return copy;
}

RagdollData::~RagdollData()
{
    for (ConstraintMotor* const motor : motors)
        Release(motor);
}

ConstraintData* RagdollData::Clone() const
{
    RagdollData* const copy = CopyOf(*this);
    for (ConstraintMotor*& motor : copy->motors)
        motor = CloneMotor(motor);
    return copy;
}

MalleableData::~MalleableData()
{
    Release(inner);
}

BreakableData::~BreakableData()
{
    Release(inner);
}

// The Xbox goes on with a null inner when that's of a kind it doesn't copy, and crashes.
ConstraintData* BreakableData::Clone() const
{
    const auto* const own = dynamic_cast<const ConstraintData*>(inner);
    ConstraintData* const innerCopy = own ? own->Clone() : nullptr;
    if (!innerCopy)
        return nullptr;
    BreakableData* const copy = CopyOf(*this);
    copy->inner = innerCopy;
    return copy;
}
} // namespace physics

// ---- The motors ----

// 0x82972258. The Xbox leaves the float unused.
HavokReferencedObject* hkpPositionConstraintMotor_ctor(void* motor, float)
{
    return Construct<PositionMotor>(motor);
}

// 0x8296D7C0
HavokReferencedObject* hkpSpringDamperConstraintMotor_ctor(void* motor, float springConstant, float springDamping, float maxForce)
{
    auto* const own = new (motor) SpringDamperMotor();
    own->springConstant = springConstant;
    own->springDamping = springDamping;
    own->minForce = -maxForce;
    own->maxForce = maxForce;
    return own;
}

void* HavokVelocityMotor_New(float minForce, float maxForce, float tau, float velocity)
{
    auto* const motor = new VelocityMotor();
    motor->memSizeAndFlags = sizeof(VelocityMotor);
    motor->minForce = minForce;
    motor->maxForce = maxForce;
    motor->tau = tau;
    motor->velocityTarget = velocity;
    return static_cast<HavokReferencedObject*>(motor);
}

void HavokMotor_SetForceLimits(HavokReferencedObject* motor, float minForce, float maxForce)
{
    auto* const own = static_cast<ConstraintMotor*>(motor);
    own->minForce = minForce;
    own->maxForce = maxForce;
}

void HavokMotor_SetStiffnessAndDamping(HavokReferencedObject* motor, float stiffness, float damping)
{
    if (auto* const spring = dynamic_cast<SpringDamperMotor*>(motor))
    {
        spring->springConstant = stiffness;
        spring->springDamping = damping;
    }
    else if (auto* const position = dynamic_cast<PositionMotor*>(motor))
    {
        position->tau = stiffness;
        position->damping = damping;
    }
    else if (auto* const velocity = dynamic_cast<VelocityMotor*>(motor))
    {
        velocity->tau = stiffness;
        velocity->velocityTarget = damping;
    }
}

// ---- Any data ----

// 0x82351EE8
HavokReferencedObject* hkpConstraintData_Clone(const void*, void* data)
{
    const auto* const own = dynamic_cast<const ConstraintData*>(As<HavokReferencedObject>(data));
    return own ? own->Clone() : nullptr;
}

int32_t HavokConstraintData_Type(void* data)
{
    const auto* const own = dynamic_cast<const ConstraintData*>(As<HavokReferencedObject>(data));
    return own ? own->type : kConstraintAngularDrive;
}

uint32_t HavokConstraintData_UserData(const void* data)
{
    return As<HavokConstraintData>(data)->userData;
}

Matrix44 HavokConstraintData_FrameA(const void* data)
{
    const FramedData* const framed = AsFramed(data);
    return framed ? framed->frameA : kIdentityFrame;
}

Matrix44 HavokConstraintData_FrameB(const void* data)
{
    const FramedData* const framed = AsFramed(data);
    return framed ? framed->frameB : kIdentityFrame;
}

void HavokConstraintData_Pivots(const void* data, Vec4* pivotA, Vec4* pivotB)
{
    const auto* const own = As<ConstraintData>(data);
    if (own->type == kConstraintStiffSpring)
    {
        *pivotA = static_cast<const StiffSpringData*>(own)->pivotA;
        *pivotB = static_cast<const StiffSpringData*>(own)->pivotB;
    }
    else if (own->type == kConstraintBallSocket)
    {
        *pivotA = static_cast<const BallSocketData*>(own)->pivotA;
        *pivotB = static_cast<const BallSocketData*>(own)->pivotB;
    }
}

// 0x829771A0. Adds up what the constraint's atoms, 16-bit types each, take in the solver.
void hkpConstraintData_GetConstraintInfoFromAtoms(const void* atoms, int32_t size, void* info)
{
    struct Info
    {
        int32_t unk00;
        int32_t schemaSize;
        int32_t results;
        int32_t temporaries;
        const void* atoms;
        int32_t atomsSize;
    };
    struct Kind
    {
        int32_t stride; // here, where a motor's pointer takes 8 bytes
        int32_t schemaSize;
        int32_t results;
        int32_t temporaries;
    };
    constexpr uint16_t kAlign = 0;
    constexpr uint16_t kTransforms = 2;
    constexpr uint16_t kLinearSoft = 13;
    constexpr uint16_t kAngular = 17;
    constexpr uintptr_t kAlignment = 16;
    constexpr int32_t kTransformsSize = 128;
    constexpr Kind kKinds[] = {
        {},
        {},
        {},
        {48, 0, 0, 0},
        {112, 0, 0, 0},
        {2, 144, 3, 3},
        {8, 48, 1, 1},
        {4, 48, 1, 1},
        {12, 64, 1, 1},
        {12, 64, 1, 1},
        {8, 64, 1, 2},
        {24, 80, 1, 3},
        {4, 96, 2, 2},
        {4, 48, 1, 1},
        {16, 48, 1, 1},
        {20, 48, 1, 1},
        {20, 48, 1, 1},
        {12, 48, 1, 2},
        {24, 64, 1, 3},
        {96, 192, 3, 9},
        {64, 64, 1, 1},
    };

    auto* const out = static_cast<Info*>(info);
    *out = Info{0, 16, 0, 0, atoms, size};
    auto at = reinterpret_cast<uintptr_t>(atoms);
    const uintptr_t end = at + static_cast<uintptr_t>(size);
    while (at < end)
    {
        uint8_t head[5] = {};
        std::memcpy(head, reinterpret_cast<const void*>(at), std::min<std::size_t>(sizeof(head), end - at));
        uint16_t type;
        std::memcpy(&type, head, sizeof(type));
        if (type == kAlign || type == kTransforms)
        {
            at = (at + kAlignment) & ~(kAlignment - 1);
            if (type == kTransforms)
                at += kTransformsSize;
            continue;
        }
        if (type >= std::size(kKinds) || !kKinds[type].stride)
            return;
        const Kind& kind = kKinds[type];
        const int32_t count = type == kLinearSoft ? head[3] : type == kAngular ? head[4] : 1;
        out->schemaSize += kind.schemaSize * count;
        out->results += kind.results * count;
        out->temporaries += kind.temporaries * count;
        at += static_cast<uintptr_t>(kind.stride);
    }
}

// ---- Ball and socket, stiff spring ----

// 0x829760A0
HavokReferencedObject* hkpBallAndSocketConstraintData_ctor(void* data)
{
    return Construct<BallSocketData>(data);
}

// 0x82976028
void hkpBallAndSocketConstraintData_SetInBodySpace(HavokReferencedObject* data, const Vec4* pivotA, const Vec4* pivotB)
{
    auto* const own = static_cast<BallSocketData*>(data);
    own->pivotA = *pivotA;
    own->pivotB = *pivotB;
}

// 0x82975FE8
void hkpBallAndSocketConstraintData_SetInWorldSpace(HavokReferencedObject* data, const Matrix44* transformA,
                                                    const Matrix44* transformB, const Vec4* pivot)
{
    auto* const own = static_cast<BallSocketData*>(data);
    hkVector4_setTransformedInversePos(&own->pivotA, transformA, pivot);
    hkVector4_setTransformedInversePos(&own->pivotB, transformB, pivot);
}

void HavokStiffSpring_SetPivotB(void* data, const Vec4* pivotB)
{
    As<StiffSpringData>(data)->pivotB = *pivotB;
}

// ---- Hinges ----

// 0x82976E78
void hkpHingeConstraintData_SetInBodySpace(void* data, const Vec4* pivotA, const Vec4* pivotB, const Vec4* axisA,
                                              const Vec4* axisB)
{
    auto* const own = As<HingeData>(data);
    own->frameA = Frame(*axisA, *pivotA);
    own->frameB = Frame(*axisB, *pivotB);
}

// 0x8296E6C8
HavokReferencedObject* hkpLimitedHingeConstraintData_ctor(void* data)
{
    return Construct<LimitedHingeData>(data);
}

// 0x8296E028
void hkpLimitedHingeConstraintData_SetInBodySpace(HavokReferencedObject* data, const Vec4* pivotA, const Vec4* pivotB,
                                                  const Vec4* axisA, const Vec4* axisB, const Vec4* axisAPerp,
                                                  const Vec4* axisBPerp)
{
    auto* const own = static_cast<LimitedHingeData*>(data);
    own->frameA = Frame(*axisA, *axisAPerp, *pivotA);
    own->frameB = Frame(*axisB, *axisBPerp, *pivotB);
}

// 0x8296E1A8
void hkpLimitedHingeConstraintData_SetMotor(void* data, void* motor)
{
    ReplaceMotor(&As<LimitedHingeData>(data)->motor, motor);
}

// 0x8296E678
void hkpLimitedHingeConstraintData_SetMotorEnabled(void* data, void* constraint, bool isEnabled)
{
    SwitchMotor<LimitedHingeData>(data, constraint, isEnabled);
}

bool HavokLimitedHinge_HasMotor(const void* data)
{
    return As<LimitedHingeData>(data)->motor != nullptr;
}

void HavokLimitedHinge_GetAngleLimits(const void* data, float* min, float* max)
{
    const AxisLimit& limit = As<LimitedHingeData>(data)->limit;
    *min = limit.min;
    *max = limit.max;
}

void HavokLimitedHinge_SetAngleLimits(void* data, float min, float max)
{
    AxisLimit& limit = As<LimitedHingeData>(data)->limit;
    limit.min = min;
    limit.max = max;
}

void HavokLimitedHinge_SetMotorTarget(void* data, float target)
{
    if (auto* const motor = dynamic_cast<VelocityMotor*>(As<LimitedHingeData>(data)->motor))
        motor->velocityTarget = target;
}

void HavokLimitedHinge_SetVelocityMotor(void* data, float minForce, float maxForce, float velocity, bool usesConstraintTarget)
{
    auto* const motor = dynamic_cast<VelocityMotor*>(As<LimitedHingeData>(data)->motor);
    if (!motor)
        return;
    motor->minForce = minForce;
    motor->maxForce = maxForce;
    motor->velocityTarget = velocity;
    motor->useVelocityTargetFromConstraintTargets = usesConstraintTarget;
}

void HavokLimitedHinge_SetTargetAngle(void* data, float value)
{
    As<LimitedHingeData>(data)->targetAngle = value;
}

void HavokLimitedHinge_SetMaxFrictionTorque(void* data, float value)
{
    As<LimitedHingeData>(data)->maxFrictionTorque = value;
}

float HavokLimitedHinge_Angle(const void* constraint)
{
    return Result(constraint, 5);
}

// ---- Prismatic ----

// 0x8296DC58
HavokReferencedObject* hkpPrismaticConstraintData_ctor(void* data)
{
    return Construct<PrismaticData>(data);
}

// 0x8296D8A0
void hkpPrismaticConstraintData_SetInBodySpace(HavokReferencedObject* data, const Vec4* pivotA, const Vec4* pivotB,
                                          const Vec4* axisA, const Vec4* axisB, const Vec4* axisAPerp,
                                          const Vec4* axisBPerp)
{
    auto* const own = static_cast<PrismaticData*>(data);
    own->frameA = Frame(*axisA, *axisAPerp, *pivotA);
    own->frameB = Frame(*axisB, *axisBPerp, *pivotB);
}

// 0x8296DA10
void hkpPrismaticConstraintData_SetMotor(void* data, void* motor)
{
    ReplaceMotor(&As<PrismaticData>(data)->motor, motor);
}

// 0x8296DC08
void hkpPrismaticConstraintData_SetMotorEnabled(void* data, void* constraint, bool on)
{
    SwitchMotor<PrismaticData>(data, constraint, on);
}

void HavokPrismatic_SetMotorTarget(void* data, float target)
{
    As<PrismaticData>(data)->targetPosition = target;
}

void HavokPrismatic_SetLimits(void* data, float min, float max)
{
    AxisLimit& limit = As<PrismaticData>(data)->limit;
    limit.min = min;
    limit.max = max;
}

void HavokPrismatic_SetMaxFrictionForce(void* data, float value)
{
    As<PrismaticData>(data)->maxFrictionForce = value;
}

float HavokPrismatic_Position(const void* constraint)
{
    return Result(constraint, 15);
}

// ---- Ragdoll and ragdoll limits ----

// 0x82975740
HavokReferencedObject* hkpRagdollConstraintData_ctor(void* data)
{
    return Construct<RagdollData>(data);
}

// 0x82974EB8. The motors' target becomes where the frames meet.
void hkpRagdollConstraintData_SetInBodySpace(HavokReferencedObject* data, const Vec4* pivotA, const Vec4* pivotB,
                                             const Vec4* planeA, const Vec4* planeB, const Vec4* twistA,
                                             const Vec4* twistB)
{
    auto* const own = static_cast<RagdollData*>(data);
    own->frameA = Frame(*twistA, *planeA, *pivotA);
    own->frameB = Frame(*twistB, *planeB, *pivotB);
    std::copy_n(own->frameB.r, 3, own->target);
}

// 0x82975070
void hkpRagdollConstraintData_SetMaxFrictionTorque(HavokReferencedObject* data, float value)
{
    static_cast<RagdollData*>(data)->maxFrictionTorque = value;
}

void HavokRagdoll_SetLimits(HavokReferencedObject* data, float coneMax, float planeMin, float planeMax, float twistMin,
                            float twistMax, float tau)
{
    SetAngles(&static_cast<RagdollData*>(data)->angles, coneMax, planeMin, planeMax, twistMin, twistMax, tau);
}

// 0x82975C90
HavokReferencedObject* hkpRagdollLimitsData_ctor(void* data)
{
    return Construct<RagdollLimitsData>(data);
}

// 0x82975920
void hkpRagdollLimitsData_SetInBodySpace(HavokReferencedObject* data, const Vec4* planeA, const Vec4* planeB,
                                         const Vec4* twistA, const Vec4* twistB)
{
    auto* const own = static_cast<RagdollLimitsData*>(data);
    own->frameA = Frame(*twistA, *planeA, Vec4{});
    own->frameB = Frame(*twistB, *planeB, Vec4{});
}

void HavokRagdollLimits_SetLimits(HavokReferencedObject* data, float coneMax, float planeMin, float planeMax, float twistMin,
                                  float twistMax, float tau)
{
    SetAngles(&static_cast<RagdollLimitsData*>(data)->angles, coneMax, planeMin, planeMax, twistMin, twistMax, tau);
}

// ---- Point to plane, wheel ----

// 0x829786D8
void hkpPointToPlaneConstraintData_SetInBodySpace(void* data, const Vec4* pivotA, const Vec4* pivotB, const Vec4* planeB)
{
    auto* const own = As<PointToPlaneData>(data);
    own->frameA = kIdentityFrame;
    own->frameA.r[3] = Pivot(*pivotA);
    const Matrix44 plane = Frame(*planeB, *pivotB);
    for (int32_t i = 0; i < 3; ++i)
        own->frameB.r[(own->axis + i) % 3] = plane.r[i];
    own->frameB.r[3] = plane.r[3];
}

int32_t HavokPointToPlane_Axis(const void* data)
{
    return As<PointToPlaneData>(data)->axis;
}

// 0x82979070
void hkpWheelConstraintData_SetInBodySpace(void* data, const Vec4* pivotA, const Vec4* pivotB, const Vec4* axleA,
                                              const Vec4* axleB, const Vec4* suspensionB, const Vec4* steeringB)
{
    auto* const own = As<WheelData>(data);
    own->frameA = kIdentityFrame;
    own->frameA.r[3] = Pivot(*pivotA);
    own->frameB = Frame(*suspensionB, *pivotB);
    own->steeringA = Frame(*axleA, Vec4{});
    own->steeringB = Frame(*axleB, *steeringB, Vec4{});
    own->initialAxleB = *axleB;
    own->initialSteeringAxisB = *steeringB;
}

void HavokWheel_Axes(const void* data, Vec4* axleA, Vec4* axleB, Vec4* steeringB)
{
    const auto* const own = As<WheelData>(data);
    *axleA = own->steeringA.r[0];
    *axleB = own->steeringB.r[0];
    *steeringB = own->steeringB.r[1];
}

// ---- Malleable and breakable ----

// 0x829761C8
HavokReferencedObject* hkpMalleableConstraintData_ctor(void* data, HavokReferencedObject* inner)
{
    auto* const own = new (data) MalleableData();
    own->inner = static_cast<HavokConstraintData*>(inner);
    Reference(inner);
    return own;
}

// 0x82976160
void hkpMalleableConstraintData_SetStrength(HavokReferencedObject* data, float value)
{
    static_cast<MalleableData*>(data)->strength = value;
}

// 0x829761B8
void* hkpMalleableConstraintData_GetInnerData(void* data)
{
    return static_cast<HavokReferencedObject*>(As<MalleableData>(data)->inner);
}

// 0x82976528
HavokReferencedObject* hkpBreakableConstraintData_ctor(void* data, HavokReferencedObject* constraintData)
{
    auto* const own = new (data) BreakableData();
    own->inner = static_cast<HavokConstraintData*>(constraintData);
    Reference(constraintData);
    return own;
}

void* HavokBreakableData_Inner(void* data)
{
    return static_cast<HavokReferencedObject*>(As<BreakableData>(data)->inner);
}

void HavokBreakableData_SetLimit(HavokReferencedObject* data, float limit, uint8_t removesWhenBroken,
                                 uint8_t revertsVelocity)
{
    auto* const own = static_cast<BreakableData*>(data);
    own->limit = limit;
    own->removeWhenBroken = removesWhenBroken != 0;
    own->revertVelocityOnBreak = revertsVelocity != 0;
}

void HavokBreakableData_SetLimit(HavokReferencedObject* data, float limit)
{
    static_cast<BreakableData*>(data)->limit = limit;
}

void HavokBreakableData_SetRemovesWhenBroken(HavokReferencedObject* data, uint8_t removesWhenBroken)
{
    static_cast<BreakableData*>(data)->removeWhenBroken = removesWhenBroken != 0;
}
