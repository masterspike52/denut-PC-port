#include "game/vehicle_physics.h"

#include <algorithm>
#include <cmath>

#include "physics/bodies.h"

// The vehicle framework the game's cars derive from; vehicle_friction.cpp holds its friction solver.

namespace
{
constexpr int32_t kArrayMemoryClass = 23;
constexpr float kMetresToMiles = 2.2369974f; // flt_82000B00, m/s to mph
constexpr float kMilesToKilometres = 1.605f; // flt_8206148C
constexpr float kKilometresToMetres = 0.27777779f; // flt_82061488, km/h to m/s
constexpr float kOneOverTwoPi = 0.15915494f; // flt_82000AC8

constexpr Vec4 kZero{0.0f, 0.0f, 0.0f, 0.0f};

template <typename T>
T* ArrayData(const HavokArray& array)
{
    return static_cast<T*>(array.data);
}

template <typename T>
void ArrayFree(HavokArray& array)
{
    if (array.capacityAndFlags >= 0)
        hkThreadMemory_deallocateChunk(t_havokThreadMemory, array.data,
                                       (array.capacityAndFlags & kHavokArrayCapacityMask) *
                                           static_cast<int32_t>(sizeof(T)),
                                       kArrayMemoryClass);
}

template <typename T>
void ArrayResize(HavokArray& array, int32_t size)
{
    const int32_t capacity = array.capacityAndFlags & kHavokArrayCapacityMask;
    if (capacity < size)
        hkArrayUtil__reserve(&array, std::max(2 * capacity, size), static_cast<int32_t>(sizeof(T)));
    array.size = size;
}

void Release(HavokReferencedObject* part)
{
    if (part)
        HavokReferencedObject_RemoveReference(part);
}

Vec4 Scale(const Vec4& v, float s)
{
    return Vec4{v.x * s, v.y * s, v.z * s, v.w * s};
}

float Dot3(const Vec4& a, const Vec4& b)
{
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

// What a step's damping leaves of a velocity.
float DampingScale(float damping, float deltaTime)
{
    const float scale = 1.0f - damping * deltaTime;
    return -scale >= 0.0f ? 0.0f : scale;
}

// The Xbox damps the motion's own velocities here, on top of what the world's step does.
void DampVelocities(physics::RigidBody& body, float deltaTime)
{
    const float linear = DampingScale(body.linearDamping, deltaTime);
    const float angular = DampingScale(body.angularDamping, deltaTime);
    if (linear != 1.0f)
        body.SetLinearVelocity(Scale(body.linearVelocity, linear));
    if (angular != 1.0f)
        body.SetAngularVelocity(Scale(body.angularVelocity, angular));
}

void SetIdentity(HavokVelocityAccumulator& out)
{
    out.rotation[0] = Vec4{1.0f, 0.0f, 0.0f, 0.0f};
    out.rotation[1] = Vec4{0.0f, 1.0f, 0.0f, 0.0f};
    out.rotation[2] = Vec4{0.0f, 0.0f, 1.0f, 0.0f};
    out.isIdentity = 1;
}

void SetFixed(HavokVelocityAccumulator& out)
{
    out.type = 1;
    out.isIdentity = 1;
    out.linearVelocity = kZero;
    out.angularVelocity = kZero;
    out.inverseInertiaAndMass = kZero;
    out.centreOfMass = kZero;
    out.rotation[0] = kZero;
    out.rotation[1] = kZero;
    out.rotation[2] = kZero;
}

// A body that moves by its mass. Its centre is the current one, where the Xbox lerps the last step's two to the
// step's start: Jolt's bodies are always there already.
void SetMoving(HavokVelocityAccumulator& out, const physics::Motion& motion)
{
    const physics::RigidBody& body = *motion.body;
    out.deactivationClass = 0; // the motion's deactivation class, which nothing here reads
    out.linearVelocity = body.linearVelocity;
    out.inverseInertiaAndMass = Vec4{motion.inverseInertia.x, motion.inverseInertia.y, motion.inverseInertia.z, motion.inverseMass};
    out.centreOfMass = body.centerOfMass1;
}
} // namespace

// ---- The vehicle's data ----

// 0x829E5748
HavokVehicleData::HavokVehicleData()
    : gravity(kZero), wheelCount(0), up(kZero), forward(kZero), spinAxis(kZero), torqueRollFactor(0.0f), torquePitchFactor(0.0f), torqueYawFactor(1.0f),
      extraTorqueFactor(0.0f), maxPositionalFrictionSpeed(10.0f), chassisInertiaYaw(1.0f), chassisInertiaRoll(1.0f), chassisInertiaPitch(1.0f), frictionEqualizer(0.0f), normalClipCos(0.1f), maxSolverMassRatio(30.0f),
      wheelParams{nullptr, 0, kHavokArrayDontDeallocate}, axleWheels{nullptr, 0, kHavokArrayDontDeallocate}, inverseInertiaScale(kZero)
{
    referenceCount = 1;
}

// 0x829E97E0. The top speed is in miles an hour.
float Vehicle_CalculatePrimaryGearRatio(float topSpeed, float wheelRadius, float maxRpm, float topGearRatio)
{
    const float speed = topSpeed * kMilesToKilometres * kKilometresToMetres;
    const float wheelRpm = speed / wheelRadius * 60.0f * kOneOverTwoPi;
    return maxRpm / wheelRpm / topGearRatio;
}

// ---- The vehicle ----

// 0x829E6170. The Xbox leaves timeSinceMaxPedal and isTryingToReverse to clutchDelayLeft as they come, up to Init.
HavokVehicleInstance::HavokVehicleInstance(void* chassis)
    : HavokUnaryAction(chassis, 0), vehicleData(nullptr), driverInput(nullptr), steering(nullptr), engine(nullptr), transmission(nullptr),
      brake(nullptr), suspension(nullptr), aerodynamics(nullptr), wheelCollide(nullptr), tyreMarks{}, velocityDamper(nullptr),
      wheelInfos{nullptr, 0, kHavokArrayDontDeallocate}, frictionStatus{}, inputStatus(nullptr),
      fixedWheels{nullptr, 0, kHavokArrayDontDeallocate}, timeSinceMaxPedal(0.0f), isTryingToReverse(0), unkB1{}, torque(0.0f), rpm(0.0f),
      mainSteeringAngle(0.0f), wheelSteeringAngles{nullptr, 0, kHavokArrayDontDeallocate}, isReversing(0), gear(0), isDelayed(0), unkCF(0), clutchDelayLeft(0.0f)
{
}

// 0x829E6268
HavokVehicleInstance::~HavokVehicleInstance()
{
    Release(vehicleData);
    Release(driverInput);
    Release(steering);
    Release(engine);
    Release(transmission);
    Release(brake);
    Release(suspension);
    Release(aerodynamics);
    Release(wheelCollide);
    Release(velocityDamper);
    Release(inputStatus);
    ArrayFree<float>(wheelSteeringAngles);
    ArrayFree<uint8_t>(fixedWheels);
    ArrayFree<HavokVehicleWheelInfo>(wheelInfos);
}

// 0x829E6610. The Xbox first fills the vehicle data from the parts when nothing has; the game always fills it itself,
// and its cars override this.
void HavokVehicleInstance::Init()
{
    const int32_t count = vehicleData->wheelCount;
    ArrayResize<HavokVehicleWheelInfo>(wheelInfos, count);
    HavokVehicleWheelInfo* const infos = ArrayData<HavokVehicleWheelInfo>(wheelInfos);
    for (int32_t i = 0; i < count; ++i)
        HavokVehicleWheelInfo_Init(&infos[i]);

    ArrayResize<uint8_t>(fixedWheels, count);
    std::fill_n(ArrayData<uint8_t>(fixedWheels), count, static_cast<uint8_t>(0));
    timeSinceMaxPedal = 0.0f;
    mainSteeringAngle = 0.0f;
    ArrayResize<float>(wheelSteeringAngles, count);
    std::fill_n(ArrayData<float>(wheelSteeringAngles), count, 0.0f);
    torque = 0.0f;
    rpm = 0.0f;
    isReversing = 0;
    gear = 0;
    isDelayed = 0;
    clutchDelayLeft = 0.0f;
    wheelCollide->Init(static_cast<VehicleInstance*>(this));
    wheelCollide->isReady = 1;
}

// 0x829E6120
float HavokVehicleInstance::CalcMPH()
{
    const Vec4& velocity = physics::AsBody(entity)->linearVelocity;
    return std::sqrt(Dot3(velocity, velocity)) * kMetresToMiles;
}

// 0x829E5DF0
void HavokVehicleInstance::HandleFixedGroundAccum(void*, HavokVelocityAccumulator* accumulator)
{
    SetFixed(*accumulator);
}

// 0x829E5E68
void HavokVehicleInstance_PlaceWheelRays(HavokVehicleInstance* instance, const Matrix44* transform)
{
    const HavokVehicleData* const data = instance->vehicleData;
    HavokVehicleWheelInfo* const infos = ArrayData<HavokVehicleWheelInfo>(instance->wheelInfos);
    const VehicleSuspensionWheel* const wheels = ArrayData<VehicleSuspensionWheel>(instance->suspension->wheels);
    const HavokVehicleWheelParams* const params = ArrayData<HavokVehicleWheelParams>(data->wheelParams);
    for (int32_t i = 0; i < data->wheelCount; ++i)
    {
        HavokVehicleWheelInfo& info = infos[i];
        hkVector4_setRotatedDir(&info.suspensionDirection, transform, &wheels[i].direction);
        hkVector4_setTransformedPos(&info.hardpoint, transform, &wheels[i].hardpoint);
        const float length = wheels[i].length + params[i].radius;
        info.rayEnd = Vec4{info.suspensionDirection.x * length + info.hardpoint.x, info.suspensionDirection.y * length + info.hardpoint.y,
                          info.suspensionDirection.z * length + info.hardpoint.z, info.suspensionDirection.w * length + info.hardpoint.w};
    }
}

// 0x829E5D00
void HavokVehicleWheelInfo_Init(HavokVehicleWheelInfo* info)
{
    info->contactPoint = kZero;                         // qword_82DA49A0
    info->contactNormal = Vec4{0.0f, 1.0f, 0.0f, 1.0f}; // unk_8204F910
    info->contactFriction = 0.0f;
    info->contactBody = nullptr;
    info->contactShapeKey = 0xFFFFFFFFu;
    info->hardpoint = kZero;
    info->rayEnd = kZero;
    info->suspensionLength = 0.0f;
    info->suspensionDirection = kZero;
    info->localSpinAxis = Vec4{1.0f, 0.0f, 0.0f, 0.0f}; // unk_821689B0
    info->spinAxis = kZero;
    info->steeringRotation = Vec4{0.0f, 0.0f, 0.0f, 1.0f}; // unk_8204F930
    info->spinVelocity = 0.0f;
    info->spinAngle = 0.0f;
    info->skidEnergy = 0.0f;
    info->sideForce = 0.0f;
    info->forwardSlip = 0.0f;
    info->sideSlip = 0.0f;
}

// 0x8296FBA0. motionOffset is the offset from each handle to its motion.
void HavokMotions_BuildVelocityAccumulators(const HavokStepInfo* step, void* const* motions, int32_t count, int32_t motionOffset,
                          HavokVelocityAccumulator* out)
{
    for (int32_t i = 0; i < count; ++i, ++out)
    {
        const physics::Motion& motion = *physics::AsMotion(static_cast<uint8_t*>(motions[i]) + motionOffset);
        physics::RigidBody& body = *motion.body;
        switch (motion.type)
        {
        case physics::kMotionFixed:
            SetFixed(*out);
            break;
        case physics::kMotionKeyframed:
            out->type = 1;
            out->linearVelocity = body.linearVelocity;
            out->angularVelocity = body.angularVelocity;
            out->inverseInertiaAndMass = kZero;
            out->centreOfMass = body.centerOfMass1;
            SetIdentity(*out);
            break;
        case physics::kMotionSphere:
        case physics::kMotionStabilizedSphere:
        case physics::kMotionCharacter:
            out->type = static_cast<uint8_t>(motion.type == physics::kMotionCharacter ? 2 : 0);
            DampVelocities(body, step->deltaTime);
            SetMoving(*out, motion);
            out->angularVelocity = body.angularVelocity;
            SetIdentity(*out);
            break;
        default: // the boxes, solved in the body's own space
        {
            out->type = 0;
            out->isIdentity = 0;
            DampVelocities(body, step->deltaTime);
            SetMoving(*out, motion);
            const Vec4* const axes = body.transform.r;
            out->rotation[0] = Vec4{axes[0].x, axes[1].x, axes[2].x, 0.0f};
            out->rotation[1] = Vec4{axes[0].y, axes[1].y, axes[2].y, 0.0f};
            out->rotation[2] = Vec4{axes[0].z, axes[1].z, axes[2].z, 0.0f};
            out->angularVelocity = Vec4{Dot3(axes[0], body.angularVelocity), Dot3(axes[1], body.angularVelocity),
                              Dot3(axes[2], body.angularVelocity), 0.0f};
            break;
        }
        }
    }
}
