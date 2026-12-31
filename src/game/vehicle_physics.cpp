#include "game/vehicle_physics.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <new>

#include "core/memory.h"
#include "core/sort.h"
#include "game/actuator.h"
#include "game/entity_math.h"
#include "game/vehicle_block.h"
#include "game/vehicle_block_grid.h"
#include "game/vehicle_block_wheel.h"
#include "game/vehicle_boat.h"
#include "game/vehicle_flight.h"
#include "game/vehicle_surfaces.h"
#include "game/world_effects.h"
#include "game/worlds.h"

namespace
{
constexpr int32_t kPartMemoryClass = 11;
constexpr int32_t kArrayMemoryClass = 23;
constexpr int32_t kShapeMemoryClass = 39;
constexpr int32_t kActionMemoryClass = 41;
constexpr int32_t kPhantomMemoryClass = 49;
constexpr int32_t kPhantomSize = sizeof(HavokAabbPhantom); // 208 on the Xbox
constexpr int32_t kCylinderSize = 96;  // an hkpCylinderShape on the Xbox
constexpr int32_t kMostWheels = 128;   // the vehicle data's wheel count is an int8_t

constexpr float kPi = 3.1415927f;           // flt_82109804
constexpr float kDegrees = 0.017453292f;    // flt_820FF5C0
constexpr float kTiny = 1.1920929e-7f;      // flt_82109800, 2^-23
constexpr float kMaxSteer = 0.87268299f;    // flt_82109DB0
constexpr float kRadiansToRpm = 9.5492964f; // 60 / 2 pi
constexpr float kSteerLeast = 0.0f;         // flt_82D9A11C
constexpr float kSteerMost = 360.0f;        // flt_82D9A120
constexpr float kSteerRate = 60.0f;         // flt_82D9A124
constexpr float kBrakeLeast = 0.0f;         // flt_82D9A0BC
constexpr float kBrakeMost = 20000.0f;      // flt_82D9A0C0
constexpr float kBrakeGain = 100.0f;        // flt_82D9A0C4

constexpr Vec4 kZero{0.0f, 0.0f, 0.0f, 0.0f};

Vec4 Add(const Vec4& a, const Vec4& b)
{
    return Vec4{a.x + b.x, a.y + b.y, a.z + b.z, a.w + b.w};
}

Vec4 Sub(const Vec4& a, const Vec4& b)
{
    return Vec4{a.x - b.x, a.y - b.y, a.z - b.z, a.w - b.w};
}

Vec4 Mul(const Vec4& a, const Vec4& b)
{
    return Vec4{a.x * b.x, a.y * b.y, a.z * b.z, a.w * b.w};
}

Vec4 Scale(const Vec4& v, float s)
{
    return Vec4{v.x * s, v.y * s, v.z * s, v.w * s};
}

Vec4 Neg(const Vec4& v)
{
    return Vec4{-v.x, -v.y, -v.z, -v.w};
}

Vec4 Min(const Vec4& a, const Vec4& b)
{
    return Vec4{std::fmin(a.x, b.x), std::fmin(a.y, b.y), std::fmin(a.z, b.z), std::fmin(a.w, b.w)};
}

Vec4 Max(const Vec4& a, const Vec4& b)
{
    return Vec4{std::fmax(a.x, b.x), std::fmax(a.y, b.y), std::fmax(a.z, b.z), std::fmax(a.w, b.w)};
}

// Each lane held within -bound to bound.
Vec4 Clamp(const Vec4& v, float bound)
{
    return Min(Max(v, Vec4{-bound, -bound, -bound, -bound}), Vec4{bound, bound, bound, bound});
}

float Dot3(const Vec4& a, const Vec4& b)
{
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

Vec4 Xyz(const float* v)
{
    return Vec4{v[0], v[1], v[2], 0.0f};
}

// The xyz of v with w kept from keep, as vrlimi128 with mask 1 leaves it.
Vec4 KeepW(const Vec4& v, const Vec4& keep)
{
    return Vec4{v.x, v.y, v.z, keep.w};
}

// The Xbox's reciprocal square root scale, without a zero check.
Vec4 ScaleToUnit(const Vec4& v)
{
    return Scale(v, 1.0f / std::sqrt(Dot3(v, v)));
}

bool Within3(const Vec4& v, float bound)
{
    return std::fabs(v.x) <= bound && std::fabs(v.y) <= bound && std::fabs(v.z) <= bound;
}

// The velocity of the body's point: its angular velocity crossed with the arm from its centre of mass, plus its linear.
Vec4 PointVelocity(const void* body, const Vec4& point)
{
    return Add(Vec3_Cross(HavokRigidBody_AngularVelocity(body), Sub(point, HavokEntity_CenterOfMass(body))),
               HavokRigidBody_LinearVelocity(body));
}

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

// hkArray::setSize: grows to at least twice the capacity, leaving new elements as they come.
template <typename T>
void ArrayResize(HavokArray& array, int32_t size)
{
    const int32_t capacity = array.capacityAndFlags & kHavokArrayCapacityMask;
    if (capacity < size)
        hkArrayUtil__reserve(&array, std::max(2 * capacity, size), static_cast<int32_t>(sizeof(T)));
    array.size = size;
}

template <typename T>
T* ArrayPush(HavokArray& array)
{
    if (array.size == (array.capacityAndFlags & kHavokArrayCapacityMask))
        hkArrayUtil__reserveMore(&array, static_cast<int32_t>(sizeof(T)));
    return &ArrayData<T>(array)[array.size++];
}

// A temporary array of exactly size elements from the array class, or none.
template <typename T>
HavokArray ArrayMake(int32_t size)
{
    HavokArray array{nullptr, size, size};
    if (size)
        array.data = hkThreadMemory_allocateChunk(t_havokThreadMemory, size * static_cast<int32_t>(sizeof(T)),
                                                  kArrayMemoryClass);
    return array;
}

// A part in the thread memory with one reference, as the Xbox's inlined hkReferencedObject constructor leaves it.
template <typename T, typename... Args>
T* NewHavok(int32_t memoryClass, Args... args)
{
    void* const memory = hkThreadMemory_allocateChunk(t_havokThreadMemory, sizeof(T), memoryClass);
    T* const object = new (memory) T(args...);
    object->memSizeAndFlags = static_cast<uint16_t>(sizeof(T));
    object->referenceCount = 1;
    return object;
}

template <typename T>
T* NewPart()
{
    void* const memory = hkThreadMemory_allocateChunk(t_havokThreadMemory, sizeof(T), kPartMemoryClass);
    T* const object = new (memory) T();
    object->memSizeAndFlags = static_cast<uint16_t>(sizeof(T));
    object->referenceCount = 1;
    return object;
}

void AddReference(HavokReferencedObject* object)
{
    if (object->memSizeAndFlags)
        ++object->referenceCount;
}

VehicleWheelEntry* WheelsBegin(const VehiclePhysicsLists* lists)
{
    return InlineArray_Begin<VehicleWheelEntry>(lists->wheels);
}

VehicleWheelEntry* WheelsEnd(const VehiclePhysicsLists* lists)
{
    return InlineArray_End<VehicleWheelEntry>(lists->wheels);
}

VehicleWheelGroup* Group(const VehiclePhysicsLists* lists, int32_t index)
{
    return InlineArray_Begin<VehicleWheelGroup>(lists->wheelGroups) + index;
}

VehicleWheelEntry* FirstWheel(const VehiclePhysicsLists* lists, int32_t index)
{
    for (VehicleWheelEntry* w = WheelsBegin(lists); w < WheelsEnd(lists); ++w)
    {
        if (w->groupIndex == index)
            return w;
    }
    return nullptr;
}

// The group's centres divided by their wheel counts.
void AverageGroupEnds(VehicleWheelGroup* group)
{
    group->secondEndCenter = Scale(group->secondEndCenter, 1.0f / static_cast<float>(group->secondEndCount));
    group->firstEndCenter = Scale(group->firstEndCenter, 1.0f / static_cast<float>(group->firstEndCount));
}

void ZeroAxle(VehicleAxleFriction& axle)
{
    axle.contactPoint = kZero;
    axle.sideDirection = kZero;
    axle.forwardDirection = kZero;
    axle.friction = 0.0f;
    axle.viscosity = 0.0f;
    axle.maxFriction = 0.0f;
    axle.suspensionForce = 0.0f;
    axle.wheelForce = 0.0f;
    axle.slip = 0.0f;
    axle.isFixed = 0;
}

int32_t CompareDescending(float a, float b)
{
    if (a > b)
        return -1;
    return a < b ? 1 : 0;
}

void SetUpHelicopter(VehicleFlight* flight, const void* params)
{
    VehicleFlightHeliMode& mode = flight->heliMode;
    std::memcpy(mode.params, params, sizeof(mode.params));
    mode.rollDecay = mode.params[33];
    mode.pitchDecay = mode.params[34];
    mode.yawDecay = mode.params[35];
    mode.unk50 = mode.params[36];
    mode.unk48 = mode.params[37];
    mode.unk54 = mode.params[38];
    mode.unk4C = mode.params[39];
}

// hkpVehicleFrictionDescription::Cinfo as Vehicle_CreateHavokVehicleData fills it on its stack.
struct VehicleFrictionCinfo
{
    Vec4 firstAxleCentre;   // 0x00, its wheels' centre at secondAxleCentre
    Vec4 secondAxleCentre;  // 0x10, and at firstAxleCentre
    Vec4 centreOfMass;      // 0x20, the centre of mass
    Vec4 spinAxis;          // 0x30, the spin axis
    Vec4 forward;           // 0x40, forward
    Vec4 up;                // 0x50, up
    Vec4 inverseInertia[3]; // 0x60, the inertia's diagonal
    float inverseMass;      // 0x90, the inverse mass
    float massTimesRadius[2]; // 0x94, per axle its wheels' masses times radii
    float radii[2];           // 0x9C, and their radii
    float frictionEqualizer;   // 0xA4, the data's
};
} // namespace

// 0x825341B0
int32_t VehicleThrusterEntry_CompareTopSpeed(const void* a, const void* b)
{
    return CompareDescending(static_cast<const VehicleThrusterEntry*>(a)->topSpeed,
                             static_cast<const VehicleThrusterEntry*>(b)->topSpeed);
}

// 0x825341E0
int32_t VehicleThrusterEntry_CompareForceShare(const void* a, const void* b)
{
    return CompareDescending(static_cast<const VehicleThrusterEntry*>(a)->forceShares[0],
                             static_cast<const VehicleThrusterEntry*>(b)->forceShares[0]);
}

// 0x82534490
int32_t VehicleEngineEntry_CompareTopSpeed(const void* a, const void* b)
{
    return CompareDescending(static_cast<const VehicleEngineEntry*>(a)->topSpeed,
                             static_cast<const VehicleEngineEntry*>(b)->topSpeed);
}

// ---- The shared parts ----

// The deleting form of 0x82532FC0 frees the chunk by its memSizeAndFlags.
void VehicleSharedPart::operator delete(void* p, std::size_t size)
{
    hkThreadMemory_deallocateChunk(t_havokThreadMemory, p, static_cast<int32_t>(size), kPartMemoryClass);
}

// 0x8233D948
void VehicleAerodynamics::Vf3(float, VehicleInstance*, Vec4* out)
{
    out[0] = kZero;
    out[1] = kZero;
}

// 0x8233F150
void VehicleCarEngine::CalcEngineInfo(float, VehicleInstance*, const VehicleDriverInputOutput* input,
                                           const VehicleTransmissionOutput* transmission, VehicleEngineOutput* out)
{
    const float accelerator = input->accelerator;
    const float rpm = transmission->rpm;
    out->rpm = rpm;
    if (rpm < minRpm)
    {
        const float half = minRpm * 0.5f;
        out->rpm = rpm >= half ? (rpm - half) * (clutchSlipRpm * accelerator) / (minRpm - half) + minRpm
                                 : minRpm + clutchSlipRpm * accelerator;
    }

    const float d = out->rpm - optimalRpm;
    float torque;
    float resistance;
    if (d >= 0.0f)
    {
        if (out->rpm >= maxRpm)
        {
            out->rpm = maxRpm;
            torque = 0.0f;
            resistance = 0.0f;
        }
        else
        {
            const float inverse = 1.0f / (maxRpm - optimalRpm);
            torque = ((torqueFactorAtMax - 1.0f) * inverse * inverse * d * d + 1.0f) * maxTorque;
            resistance = ((resistanceFactorAtMax - resistanceFactorAtOptimal) * inverse * d + resistanceFactorAtOptimal) * maxTorque;
        }
    }
    else
    {
        const float inverse = 1.0f / (minRpm - optimalRpm);
        torque = ((torqueFactorAtMin - 1.0f) * inverse * inverse * d * d + 1.0f) * maxTorque;
        resistance = ((resistanceFactorAtMin - resistanceFactorAtOptimal) * inverse * d + resistanceFactorAtOptimal) * maxTorque;
        if (rpm < minRpm)
            resistance = rpm / minRpm;
    }
    out->torque = torque * accelerator - resistance;
}

// 0x8233F578
void VehicleDriverInput::CalcDriverInput(float deltaTime, VehicleInstance* instance,
                                                 const VehicleInputStatus* status,
                                                 VehicleDriverInputOutput* out)
{
    out->accelerator = CalcAcceleratorInput(deltaTime, instance, status, out);
    out->brake = CalcBrakeInput(deltaTime, instance, status, out);
    out->steering = CalcSteeringInput(deltaTime, instance, status, out);
    out->handbrake = status->handbrake;
    out->isReversing = UpdateReverseState(deltaTime, instance, status);
}

// 0x8233F298
bool VehicleDriverInput::IsReversing() const
{
    return reverseState == 1 || reverseState == 2;
}

// 0x8233F368
float VehicleDriverInput::CalcAcceleratorInput(float, VehicleInstance*,
                                                       const VehicleInputStatus* status,
                                                       VehicleDriverInputOutput*)
{
    return IsReversing() ? status->brakeInput : status->acceleratorInput;
}

// 0x8233F390
float VehicleDriverInput::CalcBrakeInput(float, VehicleInstance*,
                                                 const VehicleInputStatus* status, VehicleDriverInputOutput*)
{
    return IsReversing() ? status->acceleratorInput : status->brakeInput;
}

// 0x8233F3C0. A turn between forward and reversing takes 0.1 seconds once asked for.
bool VehicleDriverInput::UpdateReverseState(float deltaTime, VehicleInstance* instance,
                                                    const VehicleInputStatus* status)
{
    if (reverseState == 2 || reverseState == 3)
    {
        reverseTimer -= deltaTime;
        if (reverseTimer > 0.0f)
            return reverseState == 2;
        reverseState = reverseState != 2 ? 1 : 0;
    }

    void* const chassis = instance->entity;
    const Vec4 forward = Quat_Rotate(HavokRigidBody_Rotation(chassis), instance->vehicleData->forward);
    const float speed = Dot3(HavokRigidBody_LinearVelocity(chassis), forward);
    isSlow = std::fabs(speed) < 1.6f;
    movesBackward = speed < 0.0f;
    if (reverseState == 1)
    {
        if (!((movesBackward || isSlow) && status->brakeInput > status->acceleratorInput))
        {
            reverseState = 2;
            reverseTimer = 0.1f;
        }
    }
    else if ((!movesBackward && !isSlow) || status->brakeInput <= status->acceleratorInput)
    {
        reverseState = 0;
    }
    else
    {
        reverseState = 3;
        reverseTimer = 0.1f;
    }
    return reverseState == 1 || reverseState == 2;
}

// 0x8233F3B8
float VehicleDriverInput::CalcSteeringInput(float, VehicleInstance*,
                                                    const VehicleInputStatus* status,
                                                    VehicleDriverInputOutput*)
{
    return status->steering;
}

// 0x8233F2B8
VehicleInputStatus* VehicleInputStatus::Clone() const
{
    void* const memory = hkThreadMemory_allocateChunk(t_havokThreadMemory, sizeof(*this), kPartMemoryClass);
    return new (memory) VehicleInputStatus(*this);
}

void VehicleVelocityDamper::Vf3()
{
}

// ---- A group's own parts ----

// 0x8233F9E8
VehicleSteering::~VehicleSteering()
{
    ArrayFree<VehicleSteeringCurve>(curves);
}

void VehicleSteering::operator delete(void* p, std::size_t size)
{
    hkThreadMemory_deallocateChunk(t_havokThreadMemory, p, static_cast<int32_t>(size), kPartMemoryClass);
}

// 0x8233FA80. The angles turn about pi by each curve's sample for the speed in mph, blended between samples.
void VehicleSteering::CalcSteering(float deltaTime, VehicleInstance* instance,
                                           const VehicleDriverInputOutput* input, VehicleSteeringOutput* out)
{
    const float speed = instance->CalcMPH();
    out->mainAngle = input->steering;
    const float steer = out->mainAngle;
    const float inverse = 1.0f / deltaTime;
    const float least = kSteerLeast * kDegrees;
    const float most = kSteerMost * kDegrees;
    float* const angles = ArrayData<float>(out->wheelAngles);
    const VehicleSteeringCurve* const curves = ArrayData<VehicleSteeringCurve>(this->curves);
    for (int32_t i = 0; i < this->curves.size; ++i)
    {
        const float (*const c)[3] = curves[i].samples;
        float target;
        float rate;
        if (steersDirectly)
        {
            target = kPi;
            if (c[0][1] > 0.0f)
                target = kPi + steer * kMaxSteer;
            else if (c[0][1] < 0.0f)
                target = kPi - steer * kMaxSteer;
            rate = inverse;
        }
        else if (c[0][1] == 0.0f || steer == 0.0f)
        {
            // The Xbox turns about 0 here, which gives nearly a full turn on the way back from the left.
            // The wheels then kicked for a moment, only on that side.
            angles[i] = Angle_EaseToward(angles[i] + kPi, kPi, least, most, kSteerRate, deltaTime) - kPi;
            continue;
        }
        else if (speed <= c[0][0])
        {
            rate = c[0][2] * inverse;
            target = steer * c[0][1] + kPi;
        }
        else if (speed < c[4][0])
        {
            for (int32_t k = 0; k < 4; ++k)
            {
                if (c[k][0] <= speed && speed < c[k + 1][0])
                {
                    const float scale = Math_Remap(speed, c[k][0], c[k + 1][0], c[k][1], c[k + 1][1]);
                    angles[i] = Angle_EaseToward(angles[i] + kPi, scale * steer + kPi, least, most,
                                                     c[k + 1][2] * inverse, deltaTime) -
                                kPi;
                }
            }
            continue;
        }
        else
        {
            rate = c[4][2] * inverse;
            target = c[4][1] * steer + kPi;
        }
        angles[i] = Angle_EaseToward(angles[i] + kPi, target, least, most, rate, deltaTime) - kPi;
    }
}

// 0x82534950
void VehicleSuspension_FreeWheels(VehicleSuspension* suspension)
{
    ArrayFree<VehicleSuspensionWheel>(suspension->wheels);
}

// 0x825349B0
VehicleSuspension::~VehicleSuspension()
{
    ArrayFree<VehicleSuspensionSpring>(springs);
    VehicleSuspension_FreeWheels(this);
}

void VehicleSuspension::operator delete(void* p, std::size_t size)
{
    hkThreadMemory_deallocateChunk(t_havokThreadMemory, p, static_cast<int32_t>(size), kPartMemoryClass);
}

// 0x8233FCB8. A wheel pushes by its spring's compression less its damping, never pulls.
void VehicleSuspension::CalcSuspension(float, VehicleInstance* instance,
                                               const VehicleWheelContact* contacts, float* forces)
{
    const float mass = hkpRigidBody_getMass(HavokEntity_Motion(instance->entity));
    const VehicleSuspensionWheel* const wheels = ArrayData<VehicleSuspensionWheel>(this->wheels);
    VehicleSuspensionSpring* const springs = ArrayData<VehicleSuspensionSpring>(this->springs);
    for (int32_t i = 0; i < instance->vehicleData->wheelCount; ++i)
    {
        const VehicleWheelContact& contact = contacts[i];
        VehicleSuspensionSpring& spring = springs[i];
        if (!contact.entity)
        {
            forces[i] = 0.0f;
            spring.closingSpeed = 0.0f;
            continue;
        }
        spring.closingSpeed = contact.closingSpeed;
        const float force = (wheels[i].length - contact.suspensionLength) * spring.strength * contact.suspensionScale;
        const float damping = (contact.closingSpeed >= 0.0f ? spring.relaxationDamping : spring.compressionDamping) * contact.closingSpeed;
        forces[i] = force >= damping ? (force - damping) * mass : 0.0f;
    }
}

// 0x8233FDD0
VehicleTransmission::~VehicleTransmission()
{
    ArrayFree<float>(wheelTorqueShares);
    ArrayFree<float>(gearRatios);
}

void VehicleTransmission::operator delete(void* p, std::size_t size)
{
    hkThreadMemory_deallocateChunk(t_havokThreadMemory, p, static_cast<int32_t>(size), kPartMemoryClass);
}

// 0x8233FEE0
void VehicleTransmission::CalcTransmission(float deltaTime, VehicleInstance* instance,
                                                   VehicleTransmissionOutput* out)
{
    out->isReversing = CalcIsReversing(instance, out);
    out->mainTorque = CalcMainTransmittedTorque(instance, out);
    out->rpm = CalcTransmissionRPM(instance, out);
    out->isDelayed = 0;
    if (!hasFuel)
    {
        out->isReversing = 0;
        out->mainTorque = 0.0f;
        out->rpm = 0.0f;
    }
    const float* const shares = ArrayData<float>(wheelTorqueShares);
    for (int32_t i = 0; i < out->wheelCount; ++i)
        out->wheelTorques[i] = shares[i] * out->mainTorque;
    UpdateCurrentGear(deltaTime, instance, out);
}

// 0x8233FFF8
float VehicleTransmission::CalcMainTransmittedTorque(VehicleInstance* instance,
                                                             VehicleTransmissionOutput* out)
{
    return GetCurrentRatio(instance, out) * instance->torque;
}

// 0x82340038
float VehicleTransmission::CalcTransmissionRPM(VehicleInstance* instance,
                                                       VehicleTransmissionOutput* out)
{
    const HavokVehicleWheelInfo* const infos = ArrayData<HavokVehicleWheelInfo>(instance->wheelInfos);
    const float* const shares = ArrayData<float>(wheelTorqueShares);
    float rpm = 0.0f;
    for (int32_t i = 0; i < instance->vehicleData->wheelCount; ++i)
        rpm += infos[i].spinVelocity * kRadiansToRpm * shares[i];
    return rpm * GetCurrentRatio(instance, out);
}

// 0x82340120
bool VehicleTransmission::CalcIsReversing(VehicleInstance* instance, VehicleTransmissionOutput* out)
{
    return instance->isTryingToReverse && out->gear <= 0;
}

// 0x823400C0
void VehicleTransmission::UpdateCurrentGear(float, VehicleInstance*, VehicleTransmissionOutput* out)
{
    if (out->isReversing)
        return;
    if (out->rpm < downshiftRpm && out->gear > 0)
        --out->gear;
    if (out->rpm > upshiftRpm && out->gear + 1 < gearRatios.size)
        ++out->gear;
}

// 0x8233FE88
float VehicleTransmission::GetCurrentRatio(VehicleInstance*, VehicleTransmissionOutput* out)
{
    const int32_t gear = std::min<int32_t>(out->gear, gearRatios.size - 1);
    return primaryRatio * (out->isReversing ? -reverseRatio : ArrayData<float>(gearRatios)[gear]);
}

// 0x82340148
VehicleBrake::~VehicleBrake()
{
    ArrayFree<VehicleBrakeWheel>(wheels);
}

void VehicleBrake::operator delete(void* p, std::size_t size)
{
    hkThreadMemory_deallocateChunk(t_havokThreadMemory, p, static_cast<int32_t>(size), kPartMemoryClass);
}

// 0x823401D8. Each wheel's torque moves toward what stops its spin, by at most 20000 a second, slower while steering.
void VehicleBrake::CalcBrakingInfo(float deltaTime, VehicleInstance* instance,
                                           const VehicleDriverInputOutput* input, VehicleBrakeOutput* out)
{
    const float brake = input->brake;
    bool handbrake = input->handbrake != 0;
    if (!instance->isReversing && brake > 0.98f && instance->driverInput->isSlow)
        handbrake = true;

    const HavokVehicleWheelParams* const params = ArrayData<HavokVehicleWheelParams>(instance->vehicleData->wheelParams);
    const HavokVehicleWheelInfo* const infos = ArrayData<HavokVehicleWheelInfo>(instance->wheelInfos);
    VehicleBrakeWheel* const wheels = ArrayData<VehicleBrakeWheel>(this->wheels);
    float* const torques = ArrayData<float>(out->wheelTorques);
    uint8_t* const fixed = ArrayData<uint8_t>(out->fixedWheels);
    const float steer = instance->inputStatus->steering;
    for (int32_t i = 0; i < instance->vehicleData->wheelCount; ++i)
    {
        torques[i] = 0.0f;
        fixed[i] = wheels[i].handbrakeHolds && handbrake;
        if (fixed[i])
            continue;
        float gain = kBrakeGain;
        if (std::fabs(steer) > 0.1f) // flt_820FF3BC
            gain = kBrakeGain / (steer * steer);
        const float target =
            -((1.0f / deltaTime) * params[i].mass * (infos[i].spinVelocity * params[i].radius)) * params[i].radius * brake;
        const float change = target - wheels[i].lastTorque;
        const float scaled = change * gain;
        const float sign = scaled >= 0.0f ? 1.0f : -1.0f;
        const float step = std::clamp(sign * scaled, kBrakeLeast, kBrakeMost) * deltaTime;
        torques[i] = infos[i].contactBody ? std::fmin(sign * change, step) * sign + wheels[i].lastTorque : 0.0f;
        wheels[i].lastTorque = torques[i];
    }
}

// 0x8233F068
VehicleBrakeOutput::~VehicleBrakeOutput()
{
    ArrayFree<uint8_t>(fixedWheels);
    ArrayFree<float>(wheelTorques);
}

// 0x8233D968
VehicleData::~VehicleData()
{
    ArrayFree<int8_t>(axleWheels);
    ArrayFree<HavokVehicleWheelParams>(wheelParams);
}

// 0x8233D9F0, the deleting form of 0x8233D968
void VehicleData::operator delete(void* p, std::size_t size)
{
    hkThreadMemory_deallocateChunk(t_havokThreadMemory, p, static_cast<int32_t>(size), kPartMemoryClass);
}

// ---- The wheel collide ----

// 0x82341700
void VehicleWheelRayCollector::AddRayHit(const HavokCdBody* body, const HavokRayHit* hit)
{
    HavokClosestRayHitCollector::AddRayHit(body, hit);
}

// 0x82341750
void VehicleWheelCollideListener::CollidableAddedCallback(HavokCollidableAddedEvent* event)
{
    void* const owner = HavokCollidable_Entity(event->collidable);
    if (owner && owner == chassis)
        event->isRejected = 1;
}

void VehicleWheelCollideListener::CollidableRemovedCallback(HavokCollidableAddedEvent*)
{
}

// 0x82340840
void HavokCollidable_Free(HavokCollidable* collidable)
{
    if (collidable)
        hkThreadMemory_deallocateChunk(t_havokThreadMemory, collidable, sizeof(HavokCollidable), kShapeMemoryClass);
}

// 0x823404C0. Wheels with flag 1 or 2 get a cylinder across their width to cast.
VehicleWheelCollide::VehicleWheelCollide(const HavokArray* wheels, LevelWater* water) : water(water)
{
    const int32_t count = wheels->size;
    if ((this->wheels.capacityAndFlags & kHavokArrayCapacityMask) < count)
    {
        ArrayFree<VehicleWheelCollideWheel>(this->wheels);
        this->wheels.data = hkThreadMemory_allocateChunk(
            t_havokThreadMemory, count * static_cast<int32_t>(sizeof(VehicleWheelCollideWheel)), kArrayMemoryClass);
        this->wheels.capacityAndFlags = (this->wheels.capacityAndFlags & kHavokArrayLocked) | count;
    }
    this->wheels.size = count;
    VehicleWheelCollideWheel* const own = ArrayData<VehicleWheelCollideWheel>(this->wheels);
    std::memcpy(own, wheels->data, count * sizeof(VehicleWheelCollideWheel));

    for (int32_t i = 0; i < count; ++i)
    {
        VehicleWheelCollideWheel& wheel = own[i];
        if (!(wheel.flags & 3))
            continue;
        const float half = wheel.width * 0.5f;
        const Vec4 a{-half, 0.0f, 0.0f, 0.0f};
        const Vec4 b{half, 0.0f, 0.0f, 0.0f};
        auto* const transform = static_cast<Matrix44*>(
            hkThreadMemory_allocateChunk(t_havokThreadMemory, sizeof(Matrix44), kShapeMemoryClass));
        *transform = Matrix44{{{1.0f, 0.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 1.0f, 0.0f}, {}}};
        void* const shapeMemory = hkThreadMemory_allocateChunk(t_havokThreadMemory, kCylinderSize, kShapeMemoryClass);
        static_cast<HavokReferencedObject*>(shapeMemory)->memSizeAndFlags = kCylinderSize;
        HavokReferencedObject* const shape = hkpCylinderShape_ctor(shapeMemory, &a, &b, wheel.radius, 0.05f);
        auto* const collidable = static_cast<HavokCollidable*>(
            hkThreadMemory_allocateChunk(t_havokThreadMemory, sizeof(HavokCollidable), kShapeMemoryClass));
        hkpCollidable_Ctor(collidable, shape, transform);
        wheel.cylinder = collidable;
        HavokCollidable_SetFilterInfo(collidable, filterInfo);
        wheel.surface = 0;
        wheel.surfaceFlags = 0;
        wheel.pushedOff = 0;
        wheel.landingPushTime = 0.0f;
    }
    isTouching = 0;
    wasTouching = 0;
}

// 0x823403B0. The cylinders' shapes and transforms aren't freed.
VehicleWheelCollide::~VehicleWheelCollide()
{
    if (phantom)
    {
        if (memSizeAndFlags && phantom->memSizeAndFlags)
            hkpPhantom_removePhantomOverlapListener(phantom, &listener);
        hkReferencedObject_removeReference(phantom);
    }
    VehicleWheelCollideWheel* const wheels = ArrayData<VehicleWheelCollideWheel>(this->wheels);
    for (int32_t i = 0; i < this->wheels.size; ++i)
        HavokCollidable_Free(wheels[i].cylinder);
    ArrayFree<VehicleWheelCollideWheel>(this->wheels);
}

void VehicleWheelCollide::operator delete(void* p, std::size_t size)
{
    hkThreadMemory_deallocateChunk(t_havokThreadMemory, p, static_cast<int32_t>(size), kPartMemoryClass);
}

// 0x823408C8
void VehicleWheelCollide::Init(VehicleInstance* instance)
{
    this->instance = instance;
    Vec4 aabb[2];
    CalcWheelsAabb(instance, aabb);
    listener.chassis = instance->entity;
    void* const memory = hkThreadMemory_allocateChunk(t_havokThreadMemory, kPhantomSize, kPhantomMemoryClass);
    auto* const phantom = new (memory) HavokAabbPhantom(aabb, filterInfo);
    phantom->memSizeAndFlags = kPhantomSize;
    this->phantom = phantom;
    hkpPhantom_addPhantomOverlapListener(phantom, &listener);
}

// 0x82340970
void VehicleWheelCollide::GetPhantoms(HavokArray* phantoms)
{
    *ArrayPush<HavokAabbPhantom*>(*phantoms) = phantom;
}

void* VehicleWheelCollide::Vf6()
{
    return nullptr;
}

// 0x823409E0
void VehicleWheelCollide::CalcWheelsAabb(VehicleInstance* instance, Vec4* aabb)
{
    const HavokVehicleWheelInfo* const infos = ArrayData<HavokVehicleWheelInfo>(instance->wheelInfos);
    aabb[0] = Min(infos[0].hardpoint, infos[0].rayEnd);
    aabb[1] = Max(infos[0].hardpoint, infos[0].rayEnd);
    for (int32_t i = 1; i < instance->vehicleData->wheelCount; ++i)
    {
        aabb[0] = Min(Min(aabb[0], infos[i].rayEnd), infos[i].hardpoint);
        aabb[1] = Max(Max(aabb[1], infos[i].rayEnd), infos[i].hardpoint);
    }
}

// 0x82340A98
void VehicleWheelCollide::UpdateBeforeCollisionDetection(VehicleInstance* instance)
{
    Vec4 aabb[2];
    CalcWheelsAabb(instance, aabb);
    hkpAabbPhantom_SetAabb(phantom, aabb);
}

// 0x82340AE0. The friction comes from the world's materials on an extended mesh; the key is the deepest one a
// triangle, mesh or list shape takes.
void VehicleWheelCollide::GetHitMaterial(const HavokClosestRayHitCollector* hit, float* friction,
                                                 uint8_t* material, uint32_t* flags, uint32_t* key)
{
    const MeshMaterialPhysics* const materials = static_cast<VehicleCar*>(instance)->materials;
    const void* const root = HavokCdBody_Shape(hit->rootCollidable);
    const HavokMeshMaterial* found = nullptr;
    if (materials && HavokShape_Type(root) == 11)
    {
        const void* const mesh = HavokShape_MoppCollection(root);
        if (HavokShape_Type(mesh) == 15)
            found = hkpExtendedMeshShape_getMeshMaterial(mesh, hit->shapeKeys[1]);
    }
    if (found)
    {
        *friction = materials[found->surface].friction;
        *material = found->surface;
        *flags = found->flags;
    }
    else
    {
        *material = 0;
        *flags = 0;
    }

    *key = 0xFFFFFFFFu;
    alignas(16) uint8_t buffers[8][512];
    const void* shape = root;
    for (int32_t i = 0; i < 8 && hit->shapeKeys[i] != 0xFFFFFFFFu && shape; ++i)
    {
        const int32_t type = HavokShape_Type(shape);
        if (type == 15 || type == 4 || type == 10)
        {
            *key = hit->shapeKeys[i];
            break;
        }
        if (type == 11)
        {
            *key = hit->shapeKeys[i + 1];
            break;
        }
        const void* const container = HavokShape_Container(shape);
        shape = container ? HavokShapeContainer_ChildShape(container, hit->shapeKeys[i], buffers[i]) : nullptr;
    }
}

// 0x82340CC8. Wheels flagged 1 or 2 cast their cylinder, after checking the water; the rest cast a ray along their
// suspension. With more than two wheels, landing pushes them down for half a second and lost ones push on.
void VehicleWheelCollide::CollideWheels(float deltaTime, VehicleInstance* instance,
                                                VehicleWheelContact* out)
{
    auto* const car = static_cast<VehicleCar*>(instance);
    wasTouching = isTouching;
    isTouching = 0;
    UpdateBeforeCollisionDetection(instance);

    void* const chassis = instance->entity;
    HavokVehicleWheelInfo* const infos = ArrayData<HavokVehicleWheelInfo>(instance->wheelInfos);
    const VehicleSuspensionWheel* const suspension = ArrayData<VehicleSuspensionWheel>(instance->suspension->wheels);
    VehicleWheelCollideWheel* const wheels = ArrayData<VehicleWheelCollideWheel>(this->wheels);
    const int32_t count = this->wheels.size;
    for (int32_t i = 0; i < count; ++i)
    {
        VehicleWheelCollideWheel& wheel = wheels[i];
        HavokVehicleWheelInfo& info = infos[i];
        VehicleWheelContact& contact = out[i];
        const float length = suspension[i].length;
        bool hit = false;
        if (wheel.flags & 3)
        {
            float height;
            if (LevelWater_GetHeight(water, &info.rayEnd.x, &height, nullptr, 0))
            {
                const float a = info.hardpoint.y + wheel.radius;
                const float b = info.rayEnd.y;
                if (std::fmin(a, b) <= height && height < std::fmax(a, b))
                {
                    wheel.surfaceFlags = 0;
                    wheel.surface = 7;
                    contact.shapeKey = 0xFFFFFFFFu;
                    contact.entity = HavokWorld_FixedBody(HavokPhantom_World(phantom));
                    contact.suspensionLength = std::fmax(info.hardpoint.y - height, 0.0f);
                    // The Xbox writes this into v69, the (0, -1, 0) constant register, keeping its w.
                    contact.normal = Vec4{0.0f, -1.0f, 0.0f, contact.normal.w};
                    contact.point = Vec4{info.rayEnd.x, height, info.rayEnd.z, 0.0f};
                    contact.friction = 0.01f;
                    hit = true;
                }
            }
            if (!hit)
            {
                const Vec4 rotation = Quat_Multiply(HavokRigidBody_Rotation(chassis), info.steeringRotation);
                Matrix44* const transform = HavokCollidable_Transform(wheel.cylinder);
                hkRotation_setFromQuaternion(transform, &rotation);
                transform->r[3] = info.hardpoint;
                HavokLinearCastInput input{};
                input.endPosition = Add(Scale(info.suspensionDirection, -wheel.radius), info.rayEnd);
                input.maxExtraPenetration = kTiny;
                input.startTolerance = kTiny;
                HavokClosestCdPointCollector collector;
                hkpAabbPhantom__linearCast(phantom, wheel.cylinder, &input, &collector, &collector);
                hit = collector.castRoot != nullptr;
                if (hit)
                {
                    wheel.surface = 0;
                    wheel.surfaceFlags = 0;
                    contact.shapeKey = collector.hitShapeKey;
                    contact.entity = collector.hitRoot ? HavokCollidable_Entity(collector.hitRoot) : nullptr;
                    contact.suspensionLength = collector.normal.w;
                    contact.normal = KeepW(collector.normal, contact.normal);
                    contact.point = Add(Scale(info.suspensionDirection, contact.suspensionLength + wheel.radius), info.hardpoint);
                    if (contact.entity)
                    {
                        contact.friction = HavokEntity_Friction(contact.entity);
                        // The Xbox reads the material off the cast's own root collidable and key.
                        const MeshMaterialPhysics* const materials = car->materials;
                        const void* const shape = HavokCdBody_Shape(collector.castRoot);
                        const HavokMeshMaterial* material = nullptr;
                        if (materials && HavokShape_Type(shape) == 11 &&
                            HavokShape_Type(HavokShape_MoppCollection(shape)) == 15)
                            material = hkpExtendedMeshShape_getMeshMaterial(HavokShape_MoppCollection(shape),
                                                                            collector.castShapeKey);
                        if (material)
                        {
                            contact.friction = materials[material->surface].friction;
                            wheel.surface = material->surface;
                            wheel.surfaceFlags = material->flags;
                        }
                        else
                        {
                            wheel.surface = 0;
                            wheel.surfaceFlags = 0;
                        }
                        contact.shapeKey = collector.castShapeKey;
                    }
                }
            }
        }
        else
        {
            VehicleWheelRayCollector collector;
            HavokRayCastInput input{};
            input.from = info.hardpoint;
            input.to = info.rayEnd;
            input.usesFilterInfo = true;
            input.filterInfo = filterInfo;
            hkpAabbPhantom_CastRayWithCollector(phantom, &input, &collector);
            hit = collector.rootCollidable != nullptr;
            if (hit)
            {
                const float fraction = collector.fraction;
                contact.suspensionLength = (wheel.radius + length) * fraction - wheel.radius;
                contact.normal = KeepW(collector.normal, contact.normal);
                contact.point = Add(Scale(info.rayEnd, fraction), Scale(info.hardpoint, 1.0f - fraction));
                contact.entity = HavokCollidable_Entity(collector.rootCollidable);
                if (contact.entity)
                {
                    contact.friction = HavokEntity_Friction(contact.entity);
                    GetHitMaterial(&collector, &contact.friction, &wheel.surface, &wheel.surfaceFlags, &contact.shapeKey);
                }
            }
        }

        if (!hit || !contact.entity)
        {
            contact.normal = KeepW(Neg(info.suspensionDirection), contact.normal);
            contact.shapeKey = 0xFFFFFFFFu;
            contact.suspensionScale = 1.0f;
            contact.entity = nullptr;
            contact.suspensionLength = length;
            contact.closingSpeed = 0.0f;
            contact.friction = 0.0f;
            contact.point = info.rayEnd;
            wheel.shapeKey = 0xFFFFFFFFu;
            wheel.surface = 0;
            wheel.surfaceFlags = 0;
            wheel.entity = nullptr;
            continue;
        }

        if (wheel.surfaceFlags & 0x8000000)
            contact.friction = 0.0f;
        else if (wheel.surfaceFlags & 0x800)
            contact.friction = (wheel.flags & 0x10) ? 1.0f : 0.0f;
        wheel.shapeKey = contact.shapeKey;
        wheel.entity = contact.entity;

        float along = Dot3(contact.normal, info.suspensionDirection);
        if (along > 0.0f)
            along = -along;
        const Vec4 relative = Sub(PointVelocity(chassis, contact.point), PointVelocity(contact.entity, contact.point));
        const float closing = Dot3(contact.normal, relative);
        const float clip = instance->vehicleData->normalClipCos;
        if (along < -clip)
        {
            contact.suspensionScale = -1.0f / along;
            contact.closingSpeed = closing * contact.suspensionScale;
        }
        else
        {
            contact.closingSpeed = 0.0f;
            contact.suspensionScale = 1.0f / clip;
        }
        isTouching = 1;
    }

    if (count <= 2)
        return;
    void* const motion = HavokEntity_Motion(chassis);
    const float share = deltaTime / static_cast<float>(count);
    if (isTouching && car->pushesWheels)
    {
        const Vec4 push = Scale(Scale(car->pushAcceleration, hkpRigidBody_getMass(motion)), share);
        const float strength = std::sqrt(Dot3(push, push));
        const float least = car->leastPushShare;
        for (int32_t i = 0; i < count; ++i)
        {
            Vec4 impulse = Scale(infos[i].suspensionDirection, strength);
            if (least != 1.0f)
                impulse = Scale(impulse, std::fmax(least, -infos[i].suspensionDirection.y));
            hkpEntity_Activate(chassis);
            HavokMotion_ApplyPointImpulse(motion, &impulse, &infos[i].hardpoint);
        }
    }
    if (!wasTouching && isTouching)
    {
        for (int32_t i = 0; i < count; ++i)
            wheels[i].landingPushTime = 0.5f;
    }
    const float down = share * 800.0f; // flt_821089BC
    for (int32_t i = 0; i < count; ++i)
    {
        const Vec4 impulse = Scale(infos[i].suspensionDirection, down);
        if (wheels[i].landingPushTime > 0.0f)
        {
            wheels[i].landingPushTime -= deltaTime;
            hkpEntity_Activate(chassis);
            HavokMotion_ApplyPointImpulse(motion, &impulse, &infos[i].hardpoint);
        }
        else if (out[i].entity)
        {
            hkpEntity_Activate(chassis);
            HavokMotion_ApplyPointImpulse(motion, &impulse, &infos[i].hardpoint);
            wheels[i].pushedOff = 1;
        }
    }
}

// ---- The car ----

VehicleInstance::VehicleInstance(void* chassis) : HavokVehicleInstance(chassis)
{
    for (VehicleAxleFriction& axle : axles)
    {
        ZeroAxle(axle);
        axle.ground = nullptr;
        axle.movedGround = nullptr;
    }
    hasLeastFriction = 0;
}

// 0x8233F648
VehicleInstance::~VehicleInstance()
{
}

void VehicleInstance::operator delete(void* p, std::size_t size)
{
    hkThreadMemory_deallocateChunk(t_havokThreadMemory, p, static_cast<int32_t>(size), kPartMemoryClass);
}

// 0x8233DA50. The parts run in turn on the wheels' contacts, then the friction solver sets the chassis' velocity and
// pulls each axle's ground toward what it solved, by at most ten a second.
void VehicleInstance::ApplyAction(const HavokStepInfo* step)
{
    const float deltaTime = step->deltaTime;
    void* const chassis = entity;
    void* const chassisMotion = HavokEntity_Motion(chassis);
    HavokVehicleData* const data = vehicleData;
    const int32_t count = data->wheelCount;
    const Matrix44 transform = HavokRigidBody_Transform(chassis);
    HavokVehicleInstance_PlaceWheelRays(this, &transform);

    VehicleWheelContact contacts[kMostWheels];
    wheelCollide->CollideWheels(deltaTime, this, contacts);
    HavokVehicleWheelInfo* const infos = ArrayData<HavokVehicleWheelInfo>(wheelInfos);
    for (int32_t i = 0; i < count; ++i)
    {
        infos[i].suspensionLength = contacts[i].suspensionLength;
        infos[i].contactPoint = contacts[i].point;
        infos[i].contactNormal = contacts[i].normal;
        infos[i].contactFriction = contacts[i].friction;
        infos[i].contactBody = contacts[i].entity;
        infos[i].contactShapeKey = contacts[i].shapeKey;
    }

    const VehicleSuspensionWheel* const suspension = ArrayData<VehicleSuspensionWheel>(this->suspension->wheels);
    float* const steerAngles = ArrayData<float>(wheelSteeringAngles);
    for (int32_t i = 0; i < count; ++i)
    {
        const Vec4 axis = Scale(suspension[i].direction, steerAngles[i] * 0.5f);
        const Vec4 rotation = Quat_Normalize(Vec4{axis.x, axis.y, axis.z, 1.0f});
        infos[i].steeringRotation = rotation;
        infos[i].localSpinAxis = data->spinAxis;
        const Vec4 spin = Quat_Rotate(rotation, data->spinAxis);
        hkVector4_setRotatedDir(&infos[i].spinAxis, &transform, &spin);
    }

    VehicleDriverInputOutput driver{};
    driver.isReversing = isTryingToReverse;
    driverInput->CalcDriverInput(deltaTime, this, inputStatus, &driver);
    isTryingToReverse = driver.isReversing;

    VehicleSteeringOutput steering;
    steering.mainAngle = mainSteeringAngle;
    steering.wheelAngles = ArrayMake<float>(wheelSteeringAngles.size);
    std::memcpy(steering.wheelAngles.data, wheelSteeringAngles.data, wheelSteeringAngles.size * sizeof(float));
    this->steering->CalcSteering(deltaTime, this, &driver, &steering);
    mainSteeringAngle = steering.mainAngle;
    std::memcpy(wheelSteeringAngles.data, steering.wheelAngles.data, steering.wheelAngles.size * sizeof(float));

    float wheelTorques[kMostWheels];
    VehicleTransmissionOutput transmission{};
    transmission.wheelTorques = wheelTorques;
    transmission.wheelCount = static_cast<int8_t>(count);
    transmission.isReversing = isReversing;
    transmission.gear = gear;
    transmission.isDelayed = isDelayed;
    transmission.clutchDelayLeft = clutchDelayLeft;
    this->transmission->CalcTransmission(deltaTime, this, &transmission);
    isReversing = transmission.isReversing;
    gear = transmission.gear;
    isDelayed = transmission.isDelayed;
    clutchDelayLeft = transmission.clutchDelayLeft;

    VehicleEngineOutput engine{this->torque, rpm};
    this->engine->CalcEngineInfo(deltaTime, this, &driver, &transmission, &engine);
    this->torque = engine.torque;
    rpm = engine.rpm;

    VehicleBrakeOutput brake;
    brake.wheelTorques = ArrayMake<float>(fixedWheels.size);
    brake.fixedWheels = ArrayMake<uint8_t>(fixedWheels.size);
    std::memcpy(brake.fixedWheels.data, fixedWheels.data, fixedWheels.size);
    brake.timeSinceMaxPedal = timeSinceMaxPedal;
    this->brake->CalcBrakingInfo(deltaTime, this, &driver, &brake);
    std::memcpy(fixedWheels.data, brake.fixedWheels.data, brake.fixedWheels.size);
    timeSinceMaxPedal = brake.timeSinceMaxPedal;

    float forces[kMostWheels];
    this->suspension->CalcSuspension(deltaTime, this, contacts, forces);
    Vec4 aerodynamics[2];
    this->aerodynamics->Vf3(deltaTime, this, aerodynamics);

    ZeroAxle(this->axles[0]);
    ZeroAxle(this->axles[1]);
    const Vec4 chassisVelocity = HavokRigidBody_LinearVelocity(chassis);
    const float speed = std::sqrt(Dot3(chassisVelocity, chassisVelocity));
    void* ground[2] = {};
    const HavokVehicleWheelParams* const params = ArrayData<HavokVehicleWheelParams>(data->wheelParams);
    const int8_t* const axleWheels = ArrayData<int8_t>(data->axleWheels);
    const float* const brakeTorques = ArrayData<float>(brake.wheelTorques);
    const uint8_t* const fixed = ArrayData<uint8_t>(fixedWheels);
    for (int32_t i = 0; i < count; ++i)
    {
        const HavokVehicleWheelParams& param = params[i];
        const int32_t a = param.axle;
        const VehicleWheelContact& contact = contacts[i];
        HavokVehicleWheelInfo& info = infos[i];
        const float force = forces[i];
        const Vec4 impulse = Scale(contact.normal, force * deltaTime);
        if (force > 0.0f)
        {
            hkpEntity_Activate(chassis);
            HavokMotion_ApplyPointImpulse(chassisMotion, &impulse, &info.hardpoint);
        }
        if (void* const body = contact.entity)
        {
            void* const bodyMotion = HavokEntity_Motion(body);
            Vec4 back = Scale(impulse, -param.groundPushShare);
            const float most = param.maxGroundAcceleration * hkpRigidBody_getMass(bodyMotion) * deltaTime;
            if (most * most < Dot3(back, back))
                back = Scale(Vec3_Normalize(back), param.maxGroundAcceleration * hkpRigidBody_getMass(bodyMotion) * deltaTime);
            if (!HavokEntity_HasProperty(body, 0x2019))
                HavokMotion_ApplyPointImpulse(bodyMotion, &back, &info.hardpoint);
            if (!ground[a] || HavokRigidBody_InverseInertiaAndMass(body).w <
                                  HavokRigidBody_InverseInertiaAndMass(ground[a]).w)
                ground[a] = body;
        }

        Vec4 forward = Vec3_Cross(contact.normal, info.spinAxis);
        if (Dot3(forward, forward) < kTiny)
            forward = Vec3_Cross(info.spinAxis, info.suspensionDirection);
        forward = ScaleToUnit(forward);
        const float torque = (brakeTorques[i] + transmission.wheelTorques[i]) / param.radius;
        const float inverse = 1.0f / static_cast<float>(axleWheels[a]);
        const float friction = contact.friction * inverse;
        VehicleAxleFriction& axle = this->axles[a];
        axle.contactPoint = Add(axle.contactPoint, Scale(contact.point, inverse));
        axle.sideDirection = Add(axle.sideDirection, Vec3_Cross(forward, contact.normal));
        axle.forwardDirection = Add(axle.forwardDirection, forward);
        axle.friction += param.friction * friction;
        axle.viscosity += param.viscosity * friction;
        if (hasLeastFriction)
        {
            axle.friction = std::fmax(axle.friction, leastFriction);
            axle.viscosity = std::fmax(axle.viscosity, leastViscosity);
        }
        axle.maxFriction += param.maxFriction * friction;
        axle.suspensionForce += force;
        axle.wheelForce += torque;
        axle.isFixed |= fixed[i];
        axle.slip += param.slipFactor * speed * inverse;
    }
    maxPositionalFrictionSpeed = data->maxPositionalFrictionSpeed;

    const int32_t axles = data->axleWheels.size;
    HavokVelocityAccumulator solved[2];
    HavokVelocityAccumulator moved[2];
    const float chassisInverseMass = HavokRigidBody_InverseInertiaAndMass(chassis).w;
    for (int32_t a = 0; a < axles; ++a)
    {
        VehicleAxleFriction& axle = this->axles[a];
        axle.sideDirection = ScaleToUnit(axle.sideDirection);
        axle.forwardDirection = ScaleToUnit(axle.forwardDirection);
        axle.ground = &solved[a];
        axle.movedGround = &solved[a];
        void* const body = ground[a];
        if (!body)
        {
            solved[a] = HavokVelocityAccumulator{};
            solved[a].type = 1;
            solved[a].isIdentity = 1;
        }
        else if (HavokEntity_MotionType(body) == 7)
        {
            HandleFixedGroundAccum(body, &solved[a]);
        }
        else if (a > 0 && body == ground[0])
        {
            axle.ground = this->axles[0].ground;
            axle.movedGround = this->axles[0].movedGround;
        }
        else
        {
            void* const motions[1] = {HavokEntity_Motion(body)};
            HavokMotions_BuildVelocityAccumulators(step, motions, 1, 0, &solved[a]);
            const float bodyInverseMass = HavokRigidBody_InverseInertiaAndMass(body).w;
            if (data->maxSolverMassRatio * chassisInverseMass < bodyInverseMass)
                solved[a].inverseInertiaAndMass = Scale(solved[a].inverseInertiaAndMass, chassisInverseMass / bodyInverseMass * data->maxSolverMassRatio);
            moved[a] = solved[a];
            const Vec4 centre = HavokEntity_CenterOfMass(body);
            moved[a].linearVelocity = Scale(Sub(centre, HavokRigidBody_PreviousCenterOfMass(body)), centre.w);
            const Vec4 turn = Scale(HavokRigidBody_DeltaAngle(body), centre.w);
            moved[a].angularVelocity = Add(Add(Scale(solved[a].rotation[0], turn.x), Scale(solved[a].rotation[1], turn.y)),
                                 Scale(solved[a].rotation[2], turn.z));
            axle.movedGround = &moved[a];
        }
    }

    void* const chassisMotions[1] = {chassisMotion};
    HavokMotions_BuildVelocityAccumulators(step, chassisMotions, 1, 0, &this->chassis);
    this->chassis.inverseInertiaAndMass = data->inverseInertiaScale;
    movedChassis = this->chassis;
    {
        const Vec4 centre = HavokEntity_CenterOfMass(chassis);
        const Matrix44 basis{{this->chassis.rotation[0], this->chassis.rotation[1], this->chassis.rotation[2], {}}};
        const Vec4 turn = Scale(HavokRigidBody_DeltaAngle(chassis), centre.w);
        hkVector4_setRotatedDir(&movedChassis.angularVelocity, &basis, &turn);
        movedChassis.linearVelocity = Scale(Sub(centre, HavokRigidBody_PreviousCenterOfMass(chassis)), centre.w);
    }
    if (data->extraTorqueFactor != 0.0f)
        this->chassis.angularVelocity = Add(this->chassis.angularVelocity, Mul(Scale(data->up, data->extraTorqueFactor * mainSteeringAngle * deltaTime), data->inverseInertiaScale));

    const float times[2] = {deltaTime, step->inverseDeltaTime};
    hkpVehicleFriction_Solve(times, data->frictionDescription, this->axles, frictionStatus);
    if (std::isnan(frictionStatus[2]))
        std::fill(frictionStatus, frictionStatus + 9, 0.0f);
    if (std::isnan(frictionStatus[11]))
        std::fill(frictionStatus + 9, frictionStatus + 18, 0.0f);

    Vec4 angular;
    hkVector4_setRotatedDir(&angular, &transform, &this->chassis.angularVelocity);
    HavokMotion_SetAngularVelocity(chassisMotion, &angular);
    HavokMotion_SetLinearVelocity(chassisMotion, &this->chassis.linearVelocity);

    for (int32_t a = 0; a < axles; ++a)
    {
        void* const body = ground[a];
        if (!body || HavokEntity_MotionType(body) == 7 || (a > 0 && body == ground[0]))
            continue;
        void* const motion = HavokEntity_Motion(body);
        const HavokVelocityAccumulator& result = *this->axles[a].ground;
        const float most = deltaTime * 10.0f; // flt_821089C0
        const Vec4 worldAngular{Dot3(result.rotation[0], result.angularVelocity), Dot3(result.rotation[1], result.angularVelocity),
                                Dot3(result.rotation[2], result.angularVelocity), 0.0f};
        const Vec4 bodyAngular = HavokRigidBody_AngularVelocity(body);
        const Vec4 bodyLinear = HavokRigidBody_LinearVelocity(body);
        const Vec4 newAngular = Add(bodyAngular, Clamp(Sub(worldAngular, bodyAngular), most));
        const Vec4 newLinear = Add(bodyLinear, Clamp(Sub(result.linearVelocity, bodyLinear), most));
        HavokMotion_SetAngularVelocity(motion, &newAngular);
        HavokMotion_SetLinearVelocity(motion, &newLinear);
    }

    Vec4 forwardWorld;
    hkVector4_setRotatedDir(&forwardWorld, &transform, &data->forward);
    const float forwardSpeed = Dot3(HavokRigidBody_LinearVelocity(chassis), forwardWorld);
    for (int32_t i = 0; i < count; ++i)
    {
        const int32_t a = params[i].axle;
        const float* const status = &frictionStatus[9 * a];
        HavokVehicleWheelInfo& info = infos[i];
        info.skidEnergy = contacts[i].entity ? status[2] : 0.0f;
        info.sideForce = status[3];
        info.sideSlip = status[1];
        info.forwardSlip = status[0];
        if (!fixed[i])
        {
            float velocity = info.forwardSlip + forwardSpeed;
            if (ground[a])
                velocity -= Dot3(this->axles[a].ground->linearVelocity, forwardWorld);
            info.spinVelocity = velocity / params[i].radius;
            info.spinAngle += info.spinVelocity * deltaTime;
        }
        else
        {
            if (ground[a])
            {
                const uint8_t type = HavokEntity_MotionType(ground[a]);
                if (type != 7 && type != 6)
                {
                    info.skidEnergy = 0.0f;
                    info.sideForce = 0.0f;
                    info.sideSlip = 0.0f;
                    info.forwardSlip = 0.0f;
                }
            }
            info.spinVelocity = 0.0f;
        }
    }

    ArrayFree<float>(steering.wheelAngles);
}

// 0x8233F6B8
VehicleCar::VehicleCar(void* chassis, const MeshMaterialPhysics* materials, float topSpeed)
    : VehicleInstance(chassis)
{
    this->materials = materials;
    isEnabled = 1;
    this->topSpeed = topSpeed;
    pushesWheels = 0;
    pushAcceleration = Vec4{0.0f, -1.0f, 0.0f, 0.0f}; // unk_82E1B9A0
    leastPushShare = 1.0f;
    HavokRegisterVtable(this, &g_vehicleInstanceClass);
    name = "Car";
}

// 0x8233F9C0
void VehicleCar::ApplyAction(const HavokStepInfo* step)
{
    if (vehicleData->wheelCount && isEnabled)
        VehicleInstance::ApplyAction(step);
}

// 0x8233F800
void VehicleCar::Init()
{
    const int32_t count = vehicleData->wheelCount;
    ArrayResize<HavokVehicleWheelInfo>(wheelInfos, count);
    HavokVehicleWheelInfo* const infos = ArrayData<HavokVehicleWheelInfo>(wheelInfos);
    for (int32_t i = 0; i < count; ++i)
        HavokVehicleWheelInfo_Init(&infos[i]);
    ArrayResize<uint8_t>(fixedWheels, count);
    std::memset(fixedWheels.data, 0, count);
    ArrayResize<float>(wheelSteeringAngles, count);
    std::fill(ArrayData<float>(wheelSteeringAngles), ArrayData<float>(wheelSteeringAngles) + count, 0.0f);
    timeSinceMaxPedal = 0.0f;
    mainSteeringAngle = 0.0f;
    torque = 0.0f;
    rpm = 0.0f;
    isReversing = 0;
    gear = 0;
    isDelayed = 0;
    clutchDelayLeft = 0.0f;
    wheelCollide->Init(this);
    wheelCollide->isReady = 1;
}

// ---- The springs ----

// 0x8233B3D8. Hits on skippedEntity are skipped; the key kept is the triangle's, or the list or mesh child's above it.
void VehicleSpringRayCollector::AddRayHit(const HavokCdBody* body, const HavokRayHit* hit)
{
    const HavokCdBody* root = body;
    while (const HavokCdBody* const parent = HavokCdBody_Parent(root))
        root = parent;
    void* const entity = HavokCollidable_Entity(root);
    if (entity == skippedEntity)
        return;
    HavokClosestRayHitCollector::AddRayHit(body, hit);
    if (!entity)
        return;

    shapeKey = 0xFFFFFFFFu;
    const int32_t type = HavokShape_Type(HavokCdBody_Shape(body));
    const HavokCdBody* const parent = HavokCdBody_Parent(body);
    if (type == 4)
    {
        shapeKey = HavokCdBody_ShapeKey(body);
        if (parent && HavokShape_Type(HavokCdBody_Shape(parent)) == 15)
        {
            const HavokCdBody* const grandparent = HavokCdBody_Parent(parent);
            if (grandparent && HavokShape_Type(HavokCdBody_Shape(grandparent)) == 10)
                shapeKey = HavokCdBody_ShapeKey(parent);
        }
    }
    else if (type == 7 || type == 12 || type == 13)
    {
        if (!parent)
        {
            shapeKey = 0xFFFFFFFFu;
        }
        else
        {
            const int32_t parentType = HavokShape_Type(HavokCdBody_Shape(parent));
            shapeKey = parentType == 12 || parentType == 13 || parentType == 28 ? HavokCdBody_ShapeKey(parent)
                                                                              : HavokCdBody_ShapeKey(body);
        }
    }
}

// 0x8233B508
VehicleSpringRayCollector::~VehicleSpringRayCollector() = default;

// 0x8233B550
VehicleSpringArray::VehicleSpringArray(GameWorld* world) : HavokUnaryAction(nullptr, 0)
{
    gameWorld = world;
    name = "Spring Array";
    touchingCount = 0;
    Vec4 aabb[2];
    CalcPhantomAabb(aabb);
    void* const memory = hkThreadMemory_allocateChunk(t_havokThreadMemory, kPhantomSize, kPhantomMemoryClass);
    auto* const phantom = new (memory) HavokAabbPhantom(aabb, 0x15);
    phantom->memSizeAndFlags = kPhantomSize;
    this->phantom = phantom;
    isEnabled = 1;
}

// 0x8233B320
VehicleSpringArray::~VehicleSpringArray()
{
    hkReferencedObject_removeReference(phantom);
    phantom = nullptr;
    ArrayFree<VehicleSpring>(springs);
}

void VehicleSpringArray::operator delete(void* p, std::size_t size)
{
    hkThreadMemory_deallocateChunk(t_havokThreadMemory, p, static_cast<int32_t>(size), kActionMemoryClass);
}

// 0x8233B6E8. Places each spring on the body first; the first spring is read even when there are none.
void VehicleSpringArray::CalcPhantomAabb(Vec4* aabb)
{
    void* const entity = this->entity;
    if (!entity)
    {
        aabb[0] = Vec4{-1.0f, -1.0f, -1.0f, -1.0f};
        aabb[1] = Vec4{1.0f, 1.0f, 1.0f, 1.0f};
        return;
    }
    const Matrix44 transform = HavokRigidBody_Transform(entity);
    VehicleSpring* const springs = ArrayData<VehicleSpring>(this->springs);
    for (int32_t i = 0; i < this->springs.size; ++i)
    {
        VehicleSpring& spring = springs[i];
        hkVector4_setTransformedPos(&spring.point, &transform, &spring.localPoint);
        hkVector4_setRotatedDir(&spring.direction, &transform, &spring.localDirection);
        spring.rayEnd = Add(Scale(spring.direction, spring.restLength), spring.point);
    }
    aabb[0] = Min(springs[0].point, springs[0].rayEnd);
    aabb[1] = Max(springs[0].point, springs[0].rayEnd);
    for (int32_t i = 1; i < this->springs.size; ++i)
    {
        aabb[0] = Min(Min(aabb[0], springs[i].point), springs[i].rayEnd);
        aabb[1] = Max(Max(aabb[1], springs[i].point), springs[i].rayEnd);
    }
}

// 0x8233B610
void VehicleSpringArray::ClearMatchingContacts(const BrokenOffPart* part, const BrokenOffPart* end)
{
    if (!part || !end)
        return;
    VehicleSpring* const springs = ArrayData<VehicleSpring>(this->springs);
    for (int32_t i = 0; i < this->springs.size; ++i)
    {
        VehicleSpring& spring = springs[i];
        if (!spring.pushedEntity)
            continue;
        for (const BrokenOffPart* entry = part; entry < end; ++entry)
        {
            if (spring.pushedEntity != entry->body || spring.hitShapeKey != static_cast<uint32_t>(entry->shapeKey))
                continue;
            spring.hitEntity = nullptr;
            spring.hitShapeKey = 0xFFFFFFFFu;
            spring.pushedEntity = nullptr;
        }
    }
}

// 0x8233B858. Each spring casts its ray, pushes along itself while within its limits, and drags the body along the
// ground by its friction; the ground gets the push back. The Xbox times it as "TtSpringArray".
void VehicleSpringArray::ApplyAction(const HavokStepInfo* step)
{
    touchingCount = 0;
    void* const entity = this->entity;
    if (!isEnabled || !entity)
        return;
    const float deltaTime = step->deltaTime;
    Vec4 aabb[2];
    CalcPhantomAabb(aabb);
    hkpAabbPhantom_SetAabb(phantom, aabb);

    VehicleSpring* const springs = ArrayData<VehicleSpring>(this->springs);
    const int32_t count = this->springs.size;
    for (int32_t i = 0; i < count; ++i)
    {
        VehicleSpring& spring = springs[i];
        if (!spring.isCasting)
        {
            spring.hitEntity = nullptr;
            continue;
        }
        VehicleSpringRayCollector collector;
        collector.skippedEntity = entity;
        HavokRayCastInput input{};
        input.from = spring.point;
        input.to = spring.rayEnd;
        hkpAabbPhantom_CastRayWithCollector(phantom, &input, &collector);
        if (collector.rootCollidable)
        {
            const float fraction = collector.fraction;
            spring.hitEntity = HavokCollidable_Entity(collector.rootCollidable);
            spring.hitShapeKey = collector.shapeKey;
            spring.hitPoint = Add(Scale(spring.point, 1.0f - fraction), Scale(spring.rayEnd, fraction));
            spring.length = spring.restLength * fraction;
            spring.hitNormal = collector.normal;
        }
        else
        {
            spring.hitEntity = nullptr;
            spring.length = spring.restLength;
        }
    }

    const float clip = Math_Acos(0.78539819f); // flt_82DA32F4, pi / 4
    for (int32_t i = 0; i < count; ++i)
    {
        VehicleSpring& spring = springs[i];
        if (!spring.hitEntity)
            continue;
        if (!((spring.actsWhenShorter || spring.length >= spring.restLength) && (spring.actsWhenLonger || spring.length <= spring.restLength)))
        {
            spring.hitEntity = nullptr;
            continue;
        }
        spring.pushedEntity = spring.hitEntity;
        spring.pointVelocity = PointVelocity(entity, spring.hitPoint);
        const Vec4 relative = Sub(spring.pointVelocity, PointVelocity(spring.hitEntity, spring.hitPoint));
        const float closing = Dot3(spring.hitNormal, relative);
        const float along = -std::fabs(Dot3(spring.hitNormal, spring.direction));
        if (along < -clip)
        {
            spring.forceScale = -1.0f / along;
            spring.closingSpeed = closing * spring.forceScale;
        }
        else
        {
            spring.closingSpeed = 0.0f;
            spring.forceScale = 1.0f / clip;
        }
        ++touchingCount;
    }

    void* const motion = HavokEntity_Motion(entity);
    for (int32_t i = 0; i < count; ++i)
    {
        VehicleSpring& spring = springs[i];
        if (!spring.hitEntity)
            continue;
        const float mass = hkpRigidBody_getMass(motion);
        const float force = (spring.restLength - spring.length) * spring.forceScale * spring.strength;
        const float damping = (spring.closingSpeed >= 0.0f ? spring.relaxationDamping : spring.compressionDamping) * spring.closingSpeed * mass;
        if (force > damping)
        {
            spring.force = Scale(spring.direction, damping - force);
            hkpEntity_Activate(entity);
            HavokMotion_ApplyPointForce(motion, deltaTime, &spring.force, &spring.point);
            if (void* const otherMotion = HavokEntity_Motion(spring.hitEntity))
            {
                const Vec4 back = Neg(spring.force);
                HavokMotion_ApplyPointForce(otherMotion, deltaTime, &back, &spring.hitPoint);
            }
        }
        if (spring.friction > 0.0f)
        {
            const float friction = HavokEntity_Friction(spring.hitEntity) * spring.friction;
            if (friction > 0.0f)
            {
                Vec4 drag = Sub(spring.pointVelocity, Scale(spring.direction, Dot3(spring.pointVelocity, spring.direction)));
                drag = Scale(drag, -(mass * friction));
                if (std::sqrt(Dot3(drag, drag)) > 0.0f)
                {
                    hkpEntity_Activate(entity);
                    HavokMotion_ApplyPointForce(motion, deltaTime, &drag, &spring.point);
                }
            }
        }
    }
}

// ---- The flight surfaces ----

VehicleFlightSurface::VehicleFlightSurface(int32_t id) : blockId(id), pushAxis(g_axisY), pushDirection(g_axisY)
{
}

// 0x825DF768
void VehicleFlightSurface::SetPosition(const Vec4* position, const Vec4* centred)
{
    this->position = *position;
    centredPosition = *centred;
}

// 0x825DF788
void VehicleFlightSurface::SetTurnStrengths(float a, float b, float c, float d, float e)
{
    rollStrength = a;
    pitchStrength = b;
    yawStrength = c;
    unk34 = d;
    unk38 = e;
}

VehicleThrustSurface::VehicleThrustSurface(int32_t id) : VehicleFlightSurface(id)
{
    facing = g_axisY;
}

VehicleWingSurface::VehicleWingSurface(int32_t id)
    : VehicleFlightSurface(id), spanDirection(g_axisX), liftDirection(g_axisY)
{
    facing = g_axisZ;
    takesProbePushes = 1;
}

// 0x825DF368
VehicleThrustSurface* VehicleFlight_AddThrustSurface(VehicleFlight* flight, int32_t id)
{
    VehicleFlightSurface** const slot = ArrayPush<VehicleFlightSurface*>(flight->surfaces);
    auto* const surface = new VehicleThrustSurface(id);
    *slot = surface;
    return surface;
}

// 0x82533ED0
void VehiclePhysicsLists_AddThrustSurfaces(VehiclePhysicsLists* lists, VehicleFlight* flight, Entity* vehicle)
{
    const Vec4 centre = Vehicle_GetGridCentreOffset(vehicle);
    for (VehicleThrusterEntry* thruster = InlineArray_Begin<VehicleThrusterEntry>(lists->thrusters);
         thruster < InlineArray_End<VehicleThrusterEntry>(lists->thrusters); ++thruster)
    {
        VehicleThrustSurface* const surface = VehicleFlight_AddThrustSurface(flight, thruster->block->id);
        const Vec4 position = Xyz(thruster->position);
        const Vec4 centred = Add(position, centre);
        surface->SetPosition(&position, &centred);
        surface->strength = thruster->strength;
        surface->canSteer = thruster->canSteer != 0;
        surface->takesProbePushes = 0;
        surface->pushesBackward = 0;
        const Vec4 direction = Xyz(thruster->direction);
        surface->facing = direction;
        surface->pushAxis = direction;
        surface->SetTurnStrengths(thruster->surfaceValues[1], thruster->surfaceValues[0], thruster->surfaceValues[2], thruster->surfaceValues[3], thruster->surfaceValues[4]);
    }
}

// 0x82533BC0
void VehiclePhysicsLists_AddWingSurfaces(VehiclePhysicsLists* lists, VehicleFlight* flight, Entity* vehicle)
{
    const Vec4 centre = Vehicle_GetGridCentreOffset(vehicle);
    for (VehicleSurfaceEntry* entry = InlineArray_Begin<VehicleSurfaceEntry>(lists->surfaces);
         entry < InlineArray_End<VehicleSurfaceEntry>(lists->surfaces); ++entry)
    {
        VehicleFlightSurface** const slot = ArrayPush<VehicleFlightSurface*>(flight->surfaces);
        auto* const surface = new VehicleWingSurface(entry->block->id);
        *slot = surface;
        surface->spanDirection = Xyz(entry->across);
        surface->facing = Xyz(entry->along);
        surface->takesProbePushes = 1;
        surface->hasFlaps = (entry->flags >> 1) & 1;
        surface->canBeUsed = entry->flags & 1;
        surface->liftArea = entry->liftArea;
        surface->unkFC = 0.0f;
        surface->liftDirection = Vec3_Cross(surface->spanDirection, surface->facing);
        surface->pushAxis = surface->liftDirection;
        const Vec4 position = Xyz(entry->position);
        const Vec4 centred = Add(position, centre);
        surface->SetPosition(&position, &centred);
        surface->SetTurnStrengths(entry->surfaceValues[1], entry->surfaceValues[0], entry->surfaceValues[2], entry->surfaceValues[3], entry->surfaceValues[4]);
    }
}

// ---- The builder ----

// 0x82534210
Vec4 Vehicle_GetGridCentreOffset(Entity* vehicle)
{
    VehicleBlockGrid* const grid = &vehicle->blockGrid;
    uint32_t size;
    VehicleBlockGrid_GetSizePacked(grid, &size);
    uint32_t extent = PackedGridPos_Sub(size, PackedGridPos_Make(1, 1, 1));
    const uint32_t zero = PackedGridPos_Make(0, 0, 0);
    PackedGridPos_Max(&extent, &extent, &zero);
    const Vec4 half = Scale(PackedGridPos_GetSumVector(&zero, &extent), 0.5f);
    if (grid->centreIsStale)
        VehicleBlockGrid_UpdateWeightedCentroid(grid);
    return Sub(grid->centre, half);
}

// 0x82533B08
void VehiclePhysicsLists_FillBoatFloats(VehiclePhysicsLists* lists, VehicleBoat* boat)
{
    boat->floatCount = 0;
    for (const VehicleBoatEntry* entry = InlineArray_Begin<VehicleBoatEntry>(lists->boatEntries);
         entry < InlineArray_End<VehicleBoatEntry>(lists->boatEntries); ++entry)
    {
        if (boat->floatCount < 32)
            boat->floatIds[boat->floatCount++] = entry->blockId;
    }
    boat->heldFloatCount = 0;
    for (const uint32_t* entry = InlineArray_Begin<uint32_t>(lists->aircushionIds);
         entry < InlineArray_End<uint32_t>(lists->aircushionIds); ++entry)
    {
        if (boat->heldFloatCount < 4)
            boat->heldFloatIds[boat->heldFloatCount++] = *entry;
    }
}

// 0x825338E8. Surface entries make a plane; a thruster pointing straight up makes a helicopter, or both with surfaces.
void Vehicle_SetUpFlight(const LevelTubes* params, VehiclePhysicsLists* lists,
                                  Entity* vehicle)
{
    int32_t both = 0;
    int32_t kind = lists->surfaces.count != 0;
    for (const VehicleThrusterEntry* thruster = InlineArray_Begin<VehicleThrusterEntry>(lists->thrusters);
         thruster < InlineArray_End<VehicleThrusterEntry>(lists->thrusters); ++thruster)
    {
        const float up = thruster->direction[1];
        if (up >= 0.99900001f && up <= 1.001f)
        {
            if (kind == 1)
                both = 1;
            else
                kind = 2;
        }
    }
    lists->driveSummary.flightKind = kind;
    if (!kind)
        return;
    auto* const flight = vehicle ? static_cast<VehicleFlight*>(vehicle->controllers[1]) : nullptr;
    if (!flight)
        return;

    VehicleFlightMode* mode;
    if (kind == 2)
    {
        SetUpHelicopter(flight, params->helicopterFixedParams);
        mode = &flight->heliMode;
        flight->heliMode.flight = flight;
    }
    else
    {
        VehicleFlightPlaneMode& plane = flight->planeMode;
        std::memcpy(plane.params, params->planeFixedParams, sizeof(plane.params));
        std::memcpy(plane.glideParams, params->glidingFixedParams, sizeof(plane.glideParams));
        plane.rollDecay = plane.params[31];
        plane.pitchDecay = plane.params[33];
        plane.yawDecay = plane.params[34];
        plane.unk50 = plane.params[35];
        plane.unk48 = plane.params[36];
        mode = &plane;
        plane.flight = flight;
    }
    flight->mode = mode;
    if (both)
    {
        SetUpHelicopter(flight, params->helicopterFixedParams);
        flight->otherMode = &flight->heliMode;
        flight->heliMode.flight = flight;
    }
    std::memcpy(&flight->params, params->flightFixedParams, sizeof(flight->params));
    flight->flightKind = kind;
    VehiclePhysicsLists_AddThrustSurfaces(lists, flight, vehicle);
    VehiclePhysicsLists_AddWingSurfaces(lists, flight, vehicle);
}

// 0x82534018. The thrusters sorted greatest first, each after the first counting half as much as the one before.
void VehiclePhysicsLists_BlendThrust(VehiclePhysicsLists* lists)
{
    const uint32_t count = lists->thrusters.count;
    VehicleThrusterEntry* const thrusters = InlineArray_Begin<VehicleThrusterEntry>(lists->thrusters);
    VehicleDriveSummary& summary = lists->driveSummary;
    if (count == 1)
    {
        summary.thrusterTopSpeed = thrusters[0].topSpeed;
        summary.thrusterForceShare = thrusters[0].forceShares[0];
        summary.thrustShareSum = thrusters[0].thrustShare;
        return;
    }
    if (count <= 1)
        return;
    Sort_Elements(thrusters, count, sizeof(VehicleThrusterEntry), VehicleThrusterEntry_CompareTopSpeed);
    summary.thrusterTopSpeed = thrusters[0].topSpeed;
    float weight = 0.5f;
    for (uint32_t k = 1; k < count; ++k)
    {
        summary.thrusterTopSpeed += thrusters[k].topSpeed * weight;
        weight *= 0.5f;
    }
    Sort_Elements(thrusters, count, sizeof(VehicleThrusterEntry), VehicleThrusterEntry_CompareForceShare);
    summary.thrusterForceShare = thrusters[0].forceShares[0];
    summary.thrustShareSum = thrusters[0].thrustShare;
    for (uint32_t k = 1; k < count; ++k)
    {
        const float sum = summary.thrusterForceShare + thrusters[k].forceShares[std::min<uint32_t>(k, 2)];
        summary.thrusterForceShare = sum - 1.0f >= 0.0f ? 1.0f : sum;
        summary.thrustShareSum += thrusters[k].thrustShare;
    }
}

// 0x825342E0. The engines sorted by topSpeed, each after the first counting half as much as the one before.
void VehiclePhysicsLists_BlendEngines(VehiclePhysicsLists* lists)
{
    const uint32_t count = lists->engines.count;
    VehicleEngineEntry* const engines = InlineArray_Begin<VehicleEngineEntry>(lists->engines);
    VehicleEngineEntry& blend = lists->engineBlend;
    if (count == 0)
    {
        std::memset(&blend, 0, sizeof(blend));
    }
    else if (count == 1)
    {
        blend = engines[0];
    }
    else
    {
        Sort_Elements(engines, count, sizeof(VehicleEngineEntry), VehicleEngineEntry_CompareTopSpeed);
        blend = engines[0];
        float weight = 0.5f;
        for (uint32_t k = 1; k < count; ++k)
        {
            for (int32_t j = 0; j < 10; ++j)
                blend.engineValues[j] += engines[k].engineValues[j] * weight;
            blend.topSpeed += engines[k].topSpeed * weight;
            weight *= 0.5f;
        }
    }
    lists->driveSummary.minRpm = blend.engineValues[2];
    lists->driveSummary.maxRpm = blend.engineValues[0];
    lists->driveSummary.torque = blend.engineValues[3];
    lists->driveSummary.topSpeed = blend.topSpeed;
}

// 0x82532E70
void Vehicle_CreateHavokSprings(GameWorld* world, VehiclePhysicsLists* lists, Entity* vehicle)
{
    auto* const springs = NewHavok<VehicleSpringArray>(kActionMemoryClass, world);
    vehicle->vehicleParts.springs = springs;
    for (const VehicleSpringEntry* entry = InlineArray_Begin<VehicleSpringEntry>(lists->springs);
         entry < InlineArray_End<VehicleSpringEntry>(lists->springs); ++entry)
    {
        VehicleSpring& spring = *ArrayPush<VehicleSpring>(springs->springs);
        spring.block = entry->block;
        spring.localPoint = entry->position;
        spring.localDirection = entry->direction;
        spring.restLength = entry->length;
        spring.strength = entry->strength;
        spring.compressionDamping = entry->compressionDamping;
        spring.relaxationDamping = entry->relaxationDamping;
        spring.actsWhenShorter = entry->actsWhenShorter;
        spring.actsWhenLonger = entry->actsWhenLonger;
        spring.isCasting = 1;
        spring.friction = entry->friction;
        spring.hitEntity = nullptr;
        spring.hitShapeKey = 0xFFFFFFFFu;
        spring.pushedEntity = nullptr;
    }
}

// 0x82535438. Each group's centre is its wheels' average; two small groups lying crosswise on one axle merge.
void VehiclePhysicsLists_GroupWheels(const VehicleFixedParams* fixed, VehiclePhysicsLists* lists)
{
    VehicleWheelEntry* const begin = WheelsBegin(lists);
    VehicleWheelEntry* const end = WheelsEnd(lists);
    for (VehicleWheelEntry* w = begin; w < end; ++w)
        w->groupIndex = -1;
    VehicleDriveSummary& summary = lists->driveSummary;
    summary.wheelCenter = kZero;
    int32_t index = 0;
    for (VehicleWheelEntry* w = begin; w < end; ++w)
    {
        if (w->groupIndex != -1)
            continue;
        auto* const group = static_cast<VehicleWheelGroup*>(InlineArray_PushZeroed(&lists->wheelGroups));
        w->groupIndex = index;
        group->hasMerged = 0;
        group->hasOneWheel = 1;
        group->index = index;
        group->center = w->position;
        group->wheelCount = 1;
        group->friction = w->baseFriction;
        group->axle = w->axle;
        group->suspensionDirection = w->suspensionDirection;
        group->forward = w->forward;
        ++index;
        uint32_t count = 1;
        for (VehicleWheelEntry* other = w + 1; other < end; ++other)
        {
            if (Dot3(w->suspensionDirection, other->suspensionDirection) > 0.7f && Dot3(w->axle, other->axle) > 0.7f &&
                w->blockGroup == other->blockGroup)
            {
                ++count;
                other->groupIndex = w->groupIndex;
                group->center = Add(group->center, other->position);
                group->hasOneWheel = 0;
                ++group->wheelCount;
                group->friction = std::fmax(group->friction, other->baseFriction);
            }
        }
        group->center = Scale(group->center, 1.0f / static_cast<float>(count));
        summary.wheelCenter = Add(summary.wheelCenter, group->center);
    }

    const uint32_t groups = lists->wheelGroups.count;
    if (groups == 2)
    {
        VehicleWheelGroup* const g0 = Group(lists, 0);
        VehicleWheelGroup* const g1 = Group(lists, 1);
        if (g0->wheelCount < 4 && g1->wheelCount < 4 && Within3(Sub(g0->axle, g1->axle), 1.0e-5f) &&
            std::fabs(Dot3(g0->suspensionDirection, g1->suspensionDirection)) <= 1.0e-5f)
        {
            uint32_t first = 0;
            uint32_t second = 0;
            for (VehicleWheelEntry* w = begin; w < end; ++w)
            {
                if (w->groupIndex == g1->index)
                {
                    w->isInFirstEnd = 1;
                    w->groupIndex = g0->index;
                    ++first;
                }
                else
                {
                    w->isInFirstEnd = 0;
                    ++second;
                }
            }
            g0->secondEndCount = second;
            g0->firstEndCount = first;
            g0->secondEndCenter = g0->center;
            g0->firstEndCenter = g1->center;
            g0->forward = Vec3_Normalize(Add(Scale(Sub(g1->forward, g0->forward), 0.5f), g0->forward));
            g0->suspensionDirection = Vec3_Normalize(Vec3_Cross(g0->forward, g1->axle));
            g0->hasMerged = 1;
            // The Xbox scales the sum by 2.0 (0x820FF0B0), not by a half.
            g0->center = Scale(Add(g0->center, g1->center), 2.0f);
            summary.wheelCenter = g0->center;
            InlineArray_RemoveUnordered(&lists->wheelGroups, g1);
        }
    }
    else if (groups != 0)
    {
        summary.wheelCenter = Scale(summary.wheelCenter, 1.0f / static_cast<float>(groups));
    }

    lists->wheelGroupCount = lists->wheelGroups.count;
    summary.wheelsAligned = 1;
    for (VehicleWheelEntry* w = begin; w < end; ++w)
    {
        const VehicleWheelGroup* const group = Group(lists, w->groupIndex);
        if (group->hasOneWheel)
            summary.wheelsAligned = 0;
        w->friction = (group->friction - w->baseFriction) * fixed->frictionSharing + w->baseFriction;
        w->offsetFromCenter = Sub(w->position, group->center);
        if (std::fabs(w->offsetFromCenter.x) > 1.0e-5f || std::fabs(w->offsetFromCenter.y) > 1.0e-5f)
            summary.wheelsAligned = 0;
    }
}

// 0x82535C40. Wheels at or ahead of the group's centre count toward firstEndCenter, the rest toward secondEndCenter;
// neither end is left empty.
void VehiclePhysicsLists_SplitGroupIntoEnds(VehiclePhysicsLists* lists, int32_t index)
{
    VehicleWheelGroup* const group = Group(lists, index);
    VehicleWheelEntry* first = nullptr;
    for (VehicleWheelEntry* w = WheelsBegin(lists); w < WheelsEnd(lists); ++w)
    {
        if (w->groupIndex != index)
            continue;
        if (!first)
            first = w;
        if (w->offsetFromCenter.z >= 0.0f)
        {
            w->isInFirstEnd = 1;
            ++group->firstEndCount;
            group->firstEndCenter = Add(group->firstEndCenter, w->restPosition);
        }
        else
        {
            w->isInFirstEnd = 0;
            ++group->secondEndCount;
            group->secondEndCenter = Add(group->secondEndCenter, w->restPosition);
        }
    }
    if (!group->secondEndCount)
    {
        first->isInFirstEnd = 0;
        group->firstEndCenter = Sub(group->firstEndCenter, first->restPosition);
        --group->firstEndCount;
        ++group->secondEndCount;
        group->secondEndCenter = Add(group->secondEndCenter, first->restPosition);
        return;
    }
    if (!group->firstEndCount)
    {
        --group->secondEndCount;
        group->secondEndCenter = Sub(group->secondEndCenter, first->restPosition);
        first->isInFirstEnd = 1;
        ++group->firstEndCount;
        group->firstEndCenter = Add(group->firstEndCenter, first->restPosition);
    }
}

// 0x82535930
void VehiclePhysicsLists_SetUpGroupEnds(VehiclePhysicsLists* lists)
{
    for (int32_t i = 0; i < static_cast<int32_t>(lists->wheelGroups.count); ++i)
    {
        VehicleWheelGroup* const group = Group(lists, i);
        uint32_t wheels = 0;
        uint32_t driven = 0;
        uint32_t steers = 0;
        VehiclePhysicsLists_SetWheelRoles(lists, i, &wheels, &driven, &steers);
        group->wheelCount = wheels;
        group->drivenCount = driven;
        group->steeringCount = steers;
        if (group->hasMerged)
            continue;

        if (wheels == 1)
        {
            VehicleWheelEntry* const w = FirstWheel(lists, i);
            w->isInFirstEnd = 0;
            group->secondEndCount = 1;
            group->firstEndCount = 1;
            group->secondEndCenter = w->restPosition;
            group->firstEndCenter = Add(w->restPosition, Scale(group->forward, 0.3f));
        }
        else if (wheels == 2)
        {
            VehicleWheelEntry* a = nullptr;
            VehicleWheelEntry* b = nullptr;
            for (VehicleWheelEntry* w = WheelsBegin(lists); w < WheelsEnd(lists); ++w)
            {
                if (w->groupIndex != i)
                    continue;
                if (!a)
                    a = w;
                else if (!b)
                    b = w;
            }
            if (a->offsetFromCenter.z < b->offsetFromCenter.z)
                std::swap(a, b);
            group->secondEndCenter = b->restPosition;
            b->isInFirstEnd = 0;
            group->firstEndCenter = a->restPosition;
            a->isInFirstEnd = 1;
            group->secondEndCount = 1;
            group->firstEndCount = 1;
        }
        else
        {
            VehiclePhysicsLists_SplitGroupIntoEnds(lists, i);
        }
        AverageGroupEnds(group);

        if (Within3(Sub(group->firstEndCenter, group->secondEndCenter), 0.01f))
        {
            group->firstEndCenter = kZero;
            group->secondEndCenter = kZero;
            group->firstEndCount = 0;
            group->secondEndCount = 0;
            VehiclePhysicsLists_SplitGroupIntoEnds(lists, i);
            AverageGroupEnds(group);
        }
    }
}

// 0x82535DE0. Flag 1 steers and 2 drives: by the side of the group's centre a wheel is on, then by its block's setting.
void VehiclePhysicsLists_SetWheelRoles(VehiclePhysicsLists* lists, int32_t index, uint32_t* wheels,
                                  uint32_t* driven, uint32_t* steers)
{
    if (lists->wheels.count == 1)
    {
        VehicleWheelEntry* const w = WheelsBegin(lists);
        w->flags &= ~3u;
        ++*wheels;
        w->forwardSide = 0.0f;
        return;
    }
    const VehicleWheelGroup* const group = Group(lists, index);
    for (VehicleWheelEntry* w = WheelsBegin(lists); w < WheelsEnd(lists); ++w)
    {
        if (w->groupIndex != index)
            continue;
        w->automaticFlags &= ~3u;
        w->flags &= ~3u;
        if (lists->hasSeat)
        {
            const float side = Dot3(Vec3_Normalize(w->offsetFromCenter), group->forward);
            w->forwardSide = side;
            if (!lists->engines.count)
            {
                if (side >= 0.0f)
                    w->automaticFlags |= 1;
            }
            else
            {
                w->automaticFlags |= side < 0.0f ? 2u : 3u;
            }
        }
        switch (w->block->setting)
        {
        case 0:
            w->flags |= w->automaticFlags & 3;
            break;
        case 2:
            w->flags |= 2;
            break;
        case 3:
            w->flags |= 1;
            break;
        case 4:
            w->flags |= 3;
            break;
        default:
            break;
        }
        if (w->block->vehicle->hasNoDrivenWheels)
        {
            w->flags &= ~2u;
            w->automaticFlags &= ~2u;
        }
        ++*wheels;
        if (w->flags & 2)
            ++*driven;
        if (w->flags & 1)
            ++*steers;
    }
}

// 0x82535168. A one-wheel group collides as two of the lists' first wheel.
void Vehicle_CreateHavokWheelCollide(VehiclePhysicsLists* lists, int32_t index, GameWorld* world)
{
    VehicleWheelGroup* const group = Group(lists, index);
    auto make = [](const VehicleWheelEntry& w) {
        VehicleWheelCollideWheel wheel{};
        wheel.radius = w.radius;
        wheel.width = w.width;
        if (w.flags & 4)
            wheel.flags = (w.flags & 8) ? 2 : 1;
        else
            wheel.flags = (w.flags & 8) ? 8 : 4;
        if (w.flags & 0x10)
            wheel.flags |= 0x10;
        wheel.shapeKey = 0xFFFFFFFFu;
        return wheel;
    };

    const int32_t count = group->wheelCount == 1 ? 2 : static_cast<int32_t>(group->wheelCount);
    HavokArray wheels = ArrayMake<VehicleWheelCollideWheel>(count);
    VehicleWheelCollideWheel* const data = ArrayData<VehicleWheelCollideWheel>(wheels);
    if (group->wheelCount == 1)
    {
        data[0] = make(*WheelsBegin(lists));
        data[1] = make(*WheelsBegin(lists));
    }
    else
    {
        int32_t j = 0;
        for (const VehicleWheelEntry* w = WheelsBegin(lists); w < WheelsEnd(lists); ++w)
        {
            if (w->groupIndex == index)
                data[j++] = make(*w);
        }
    }
    group->wheelCollide = NewHavok<VehicleWheelCollide>(kPartMemoryClass, static_cast<const HavokArray*>(&wheels),
                                                         world->water);
    ArrayFree<VehicleWheelCollideWheel>(wheels);
}

// 0x82533020
void Vehicle_CreateHavokBrake(VehiclePhysicsLists* lists, int32_t index)
{
    VehicleWheelGroup* const group = Group(lists, index);
    auto* const brake = NewPart<VehicleBrake>();
    brake->wheels = HavokArray{nullptr, 0, kHavokArrayDontDeallocate};
    const int32_t count = group->wheelCount == 1 ? 2 : static_cast<int32_t>(group->wheelCount);
    ArrayResize<VehicleBrakeWheel>(brake->wheels, count);
    VehicleBrakeWheel* const wheels = ArrayData<VehicleBrakeWheel>(brake->wheels);
    for (int32_t j = 0; j < count; ++j)
        wheels[j] = VehicleBrakeWheel{1, 0.0f};
    group->brake = brake;
}

// 0x825331A0
void Vehicle_CreateHavokVehicleData(const VehicleFixedParams* fixed, VehiclePhysicsLists* lists, Entity* vehicle,
                                  int32_t index)
{
    const VehicleWheelGroup* const group = Group(lists, index);
    void* const chassis = vehicle->rigidBody;
    auto* const data = NewPart<VehicleData>();
    Matrix44 inertia;
    HavokMotion_GetInverseInertiaLocal(HavokEntity_Motion(chassis), &inertia);
    data->up = group->suspensionDirection;
    data->forward = group->forward;
    data->spinAxis = group->axle;
    data->chassisInertiaPitch = 1.0f;
    data->chassisInertiaYaw = 1.0f;
    data->chassisInertiaRoll = 1.0f;
    data->torquePitchFactor = 1.0f;
    data->torqueYawFactor = 1.0f;
    data->torqueRollFactor = 1.0f;
    const float inverseMass = HavokRigidBody_InverseInertiaAndMass(chassis).w;
    data->inverseInertiaScale = Vec4{inertia.r[0].x / fixed->inertiaDivisors[0], inertia.r[1].y / fixed->inertiaDivisors[1],
                        inertia.r[2].z / fixed->inertiaDivisors[2], inverseMass};
    data->extraTorqueFactor = 0.0f;
    data->frictionEqualizer = fixed->frictionEqualizer;
    data->gravity = kZero;
    data->maxPositionalFrictionSpeed = fixed->maxPositionalFrictionSpeed;
    data->wheelCount = static_cast<int8_t>(group->wheelCount == 1 ? 2 : group->wheelCount);
    data->normalClipCos = Math_Acos(fixed->normalClipAngle * kDegrees);
    ArrayResize<int8_t>(data->axleWheels, 2);
    ArrayData<int8_t>(data->axleWheels)[0] = static_cast<int8_t>(group->secondEndCount);
    ArrayData<int8_t>(data->axleWheels)[1] = static_cast<int8_t>(group->firstEndCount);

    VehicleFrictionCinfo cinfo{};
    const Vec4 centre = HavokRigidBody_CenterOfMassLocal(chassis);
    cinfo.firstAxleCentre = group->secondEndCenter;
    cinfo.secondAxleCentre = group->firstEndCenter;
    cinfo.centreOfMass = Add(Mul(Vec4{fixed->centreShareX, fixed->centreShareY, fixed->centreShareZ, 0.0f}, Sub(group->center, centre)), centre);
    cinfo.spinAxis = group->axle;
    cinfo.forward = group->forward;
    cinfo.up = group->suspensionDirection;
    cinfo.inverseInertia[0] = Vec4{data->inverseInertiaScale.x, 0.0f, 0.0f, 0.0f};
    cinfo.inverseInertia[1] = Vec4{0.0f, data->inverseInertiaScale.y, 0.0f, 0.0f};
    cinfo.inverseInertia[2] = Vec4{0.0f, 0.0f, data->inverseInertiaScale.z, 0.0f};
    cinfo.inverseMass = inverseMass;
    cinfo.frictionEqualizer = data->frictionEqualizer;

    auto param = [](const VehicleWheelEntry& w, int8_t axle) {
        HavokVehicleWheelParams p{};
        p.radius = w.radius;
        p.mass = w.mass;
        p.width = w.width;
        p.friction = w.friction;
        p.viscosity = w.viscosityFriction;
        p.maxFriction = w.maxFriction;
        p.slipFactor = 0.0f;
        p.groundPushShare = w.forceFeedbackScale;
        p.maxGroundAcceleration = w.maxContactAcceleration;
        p.axle = axle;
        return p;
    };
    if (group->wheelCount == 1)
    {
        ArrayResize<HavokVehicleWheelParams>(data->wheelParams, 2);
        HavokVehicleWheelParams* const params = ArrayData<HavokVehicleWheelParams>(data->wheelParams);
        for (const VehicleWheelEntry* w = WheelsBegin(lists); w < WheelsEnd(lists); ++w)
        {
            if (w->groupIndex != index)
                continue;
            params[0] = param(*w, 0);
            cinfo.radii[0] = w->radius;
            cinfo.massTimesRadius[0] += w->mass * w->radius;
        }
        params[1] = params[0];
        params[1].slipFactor = 0.0f;
        params[1].axle = 1;
        cinfo.massTimesRadius[1] = cinfo.massTimesRadius[0];
        cinfo.radii[1] = cinfo.radii[0];
    }
    else
    {
        ArrayResize<HavokVehicleWheelParams>(data->wheelParams, static_cast<int32_t>(group->wheelCount));
        HavokVehicleWheelParams* const params = ArrayData<HavokVehicleWheelParams>(data->wheelParams);
        int32_t j = 0;
        for (const VehicleWheelEntry* w = WheelsBegin(lists); w < WheelsEnd(lists); ++w)
        {
            if (w->groupIndex != index)
                continue;
            params[j++] = param(*w, static_cast<int8_t>(w->isInFirstEnd));
            cinfo.radii[w->isInFirstEnd] += w->radius;
            cinfo.massTimesRadius[w->isInFirstEnd] += w->mass * w->radius;
        }
        cinfo.radii[0] /= static_cast<float>(group->secondEndCount);
        cinfo.massTimesRadius[0] /= static_cast<float>(group->secondEndCount);
        cinfo.radii[1] /= static_cast<float>(group->firstEndCount);
        cinfo.massTimesRadius[1] /= static_cast<float>(group->firstEndCount);
    }

    if (std::fabs(Dot3(cinfo.firstAxleCentre, cinfo.forward) - Dot3(cinfo.secondAxleCentre, cinfo.forward)) < 0.001f) // flt_820FEFEC
        cinfo.secondAxleCentre = Add(Scale(group->forward, 0.3f), cinfo.secondAxleCentre);                         // flt_821003F8
    hkpVehicleFriction_InitDescription(&cinfo, data->frictionDescription);
    Group(lists, index)->vehicleData = data;
}

// 0x82534A48. Past ten wheels the springs weaken by four over the count.
void Vehicle_CreateHavokSuspension(VehiclePhysicsLists* lists, int32_t index)
{
    VehicleWheelGroup* const group = Group(lists, index);
    auto* const suspension = NewPart<VehicleSuspension>();
    suspension->wheels = HavokArray{nullptr, 0, kHavokArrayDontDeallocate};
    suspension->springs = HavokArray{nullptr, 0, kHavokArrayDontDeallocate};
    if (group->wheelCount == 1)
    {
        ArrayResize<VehicleSuspensionWheel>(suspension->wheels, 2);
        ArrayResize<VehicleSuspensionSpring>(suspension->springs, 2);
        VehicleSuspensionWheel* const wheels = ArrayData<VehicleSuspensionWheel>(suspension->wheels);
        VehicleSuspensionSpring* const springs = ArrayData<VehicleSuspensionSpring>(suspension->springs);
        if (const VehicleWheelEntry* const w = FirstWheel(lists, index))
        {
            wheels[0].hardpoint = w->position;
            wheels[0].direction = w->suspensionDirection;
            wheels[0].length = w->suspensionLength;
            springs[0] = VehicleSuspensionSpring{w->springStrength, w->compressionDamping, w->relaxationDamping, 0.0f};
        }
        wheels[1] = wheels[0];
        springs[1] = springs[0];
        wheels[1].hardpoint = Add(Scale(group->forward, 0.3f), wheels[1].hardpoint);
    }
    else
    {
        const int32_t count = static_cast<int32_t>(group->wheelCount);
        ArrayResize<VehicleSuspensionWheel>(suspension->wheels, count);
        ArrayResize<VehicleSuspensionSpring>(suspension->springs, count);
        VehicleSuspensionWheel* const wheels = ArrayData<VehicleSuspensionWheel>(suspension->wheels);
        VehicleSuspensionSpring* const springs = ArrayData<VehicleSuspensionSpring>(suspension->springs);
        const float weaken = 4.0f / static_cast<float>(count);
        int32_t j = 0;
        for (const VehicleWheelEntry* w = WheelsBegin(lists); w < WheelsEnd(lists); ++w)
        {
            if (w->groupIndex != index)
                continue;
            springs[j] = VehicleSuspensionSpring{count <= 10 ? w->springStrength : w->springStrength * weaken,
                                                 count <= 10 ? w->compressionDamping : w->compressionDamping * weaken, w->relaxationDamping, 0.0f};
            wheels[j].hardpoint = w->position;
            wheels[j].direction = w->suspensionDirection;
            wheels[j].length = w->suspensionLength;
            ++j;
        }
    }
    group->suspension = suspension;
}

// 0x825344C0. Each curve keeps its five samples inline; steering wheels on the far side of the centre turn the other
// way.
void Vehicle_CreateHavokSteering(VehiclePhysicsLists* lists, int32_t index, float* steerAngles, float* steerSpeeds,
                                  int32_t* count)
{
    VehicleWheelGroup* const group = Group(lists, index);
    auto* const steering = NewPart<VehicleSteering>();
    steering->steersDirectly = 0;
    steering->curves = HavokArray{nullptr, 0, kHavokArrayDontDeallocate};
    auto initCurve = [](VehicleSteeringCurve& curve) {
        curve.samples = curve.ownSamples;
        curve.sampleCount = 5;
        curve.capacityAndFlags = static_cast<int32_t>(0x80000005u);
        std::memset(curve.ownSamples, 0, sizeof(curve.ownSamples));
    };
    if (group->wheelCount == 1)
    {
        ArrayResize<VehicleSteeringCurve>(steering->curves, 2);
        VehicleSteeringCurve* const curves = ArrayData<VehicleSteeringCurve>(steering->curves);
        initCurve(curves[0]);
        initCurve(curves[1]);
        for (const VehicleWheelEntry* w = WheelsBegin(lists); w < WheelsEnd(lists); ++w)
        {
            if (w->groupIndex != index)
                continue;
            if (w->flags & 1)
            {
                for (int32_t k = 0; k < 5; ++k)
                {
                    curves[0].ownSamples[k][0] = w->steerSpeeds[k];
                    curves[0].ownSamples[k][1] = w->steerAngles[k];
                    steerAngles[k] += w->steerAngles[k];
                    steerSpeeds[k] += w->steerSpeeds[k];
                }
                ++*count;
            }
            else
            {
                for (int32_t k = 0; k < 5; ++k)
                {
                    curves[0].ownSamples[k][0] = 0.0f;
                    curves[0].ownSamples[k][1] = 0.0f;
                }
            }
        }
        curves[1].sampleCount = curves[0].sampleCount;
        std::memcpy(curves[1].ownSamples, curves[0].ownSamples, sizeof(curves[0].ownSamples));
    }
    else
    {
        ArrayResize<VehicleSteeringCurve>(steering->curves, static_cast<int32_t>(group->wheelCount));
        VehicleSteeringCurve* const curves = ArrayData<VehicleSteeringCurve>(steering->curves);
        int32_t j = 0;
        for (const VehicleWheelEntry* w = WheelsBegin(lists); w < WheelsEnd(lists); ++w)
        {
            if (w->groupIndex != index)
                continue;
            VehicleSteeringCurve& curve = curves[j++];
            initCurve(curve);
            if (w->flags & 1)
            {
                for (int32_t k = 0; k < 5; ++k)
                {
                    curve.ownSamples[k][0] = w->steerSpeeds[k];
                    curve.ownSamples[k][1] = w->forwardSide >= 0.0f ? w->steerAngles[k] : -w->steerAngles[k];
                    curve.ownSamples[k][2] = w->steerRates[k];
                    steerAngles[k] += w->steerAngles[k];
                    steerSpeeds[k] += w->steerSpeeds[k];
                }
                ++*count;
            }
        }
    }
    group->steering = steering;
}

// 0x82534DF8. Each lower gear's ratio is 1.25 times the next; driven wheels share the torque evenly.
void Vehicle_CreateHavokTransmission(VehiclePhysicsLists* lists, int32_t index)
{
    VehicleWheelGroup* const group = Group(lists, index);
    const VehicleEngineEntry& engine = lists->engineBlend;
    auto* const transmission = NewPart<VehicleTransmission>();
    transmission->gearRatios = HavokArray{nullptr, 0, kHavokArrayDontDeallocate};
    transmission->wheelTorqueShares = HavokArray{nullptr, 0, kHavokArrayDontDeallocate};
    transmission->downshiftRpm = engine.downshiftRpm;
    transmission->upshiftRpm = engine.upshiftRpm;
    transmission->clutchDelayTime = engine.clutchDelay;
    transmission->reverseRatio = engine.reverseGearRatio;

    const int32_t gears = engine.gearCount;
    if (gears > 0)
    {
        ArrayResize<float>(transmission->gearRatios, gears);
        float* const ratios = ArrayData<float>(transmission->gearRatios);
        ratios[gears - 1] = 1.0f;
        for (int32_t k = gears - 2; k >= 0; --k)
            ratios[k] = ratios[k + 1] * 1.25f;
    }
    else
    {
        ArrayResize<float>(transmission->gearRatios, 1);
        ArrayData<float>(transmission->gearRatios)[0] = 1.0f;
    }

    float radius = 0.0f;
    if (group->wheelCount == 1)
    {
        ArrayResize<float>(transmission->wheelTorqueShares, 2);
        float* const shares = ArrayData<float>(transmission->wheelTorqueShares);
        shares[0] = 0.0f;
        if (const VehicleWheelEntry* const w = FirstWheel(lists, index))
            radius = w->radius;
        shares[1] = shares[0];
    }
    else
    {
        ArrayResize<float>(transmission->wheelTorqueShares, static_cast<int32_t>(group->wheelCount));
        float* const shares = ArrayData<float>(transmission->wheelTorqueShares);
        const float share = group->drivenCount ? 1.0f / static_cast<float>(group->drivenCount) : 0.0f;
        int32_t j = 0;
        for (const VehicleWheelEntry* w = WheelsBegin(lists); w < WheelsEnd(lists); ++w)
        {
            if (w->groupIndex != index)
                continue;
            shares[j++] = (w->flags & 2) ? share : 0.0f;
            radius += w->radius;
        }
        radius /= static_cast<float>(group->wheelCount);
    }
    transmission->primaryRatio =
        gears ? Vehicle_CalculatePrimaryGearRatio(engine.topSpeed, radius, engine.engineValues[0],
                                      ArrayData<float>(transmission->gearRatios)[gears - 1])
              : 1.0f;
    group->transmission = transmission;
}

// 0x82532950. Steering wheels' samples are averaged into the vehicle's steeringAngles and steeringSpeeds.
void Vehicle_CreateHavokParts(const VehicleFixedParams* fixed, VehiclePhysicsLists* lists, Entity* vehicle)
{
    auto* const aerodynamics = NewPart<VehicleAerodynamics>();
    aerodynamics->extraGravity = Vec4{0.0f, -5.0f, 0.0f, 0.0f}; // unk_821688C0
    lists->aerodynamics = aerodynamics;

    const float* const blend = lists->engineBlend.engineValues;
    auto* const engine = NewPart<VehicleCarEngine>();
    engine->hasFuel = 1;
    engine->minRpm = blend[2];
    engine->maxRpm = blend[0];
    engine->optimalRpm = blend[1];
    engine->clutchSlipRpm = blend[9];
    engine->resistanceFactorAtMin = blend[8];
    engine->resistanceFactorAtMax = blend[6];
    engine->resistanceFactorAtOptimal = blend[7];
    engine->maxTorque = blend[3];
    engine->torqueFactorAtMax = blend[4];
    engine->torqueFactorAtMin = blend[5];
    lists->engine = engine;

    auto* const driver = NewPart<VehicleDriverInput>();
    driver->reverseState = 0;
    driver->movesBackward = 0;
    driver->isSlow = 1;
    lists->driverInput = driver;

    auto* const status = NewPart<VehicleInputStatus>();
    status->steering = 0.0f;
    status->stickY = 0.0f;
    status->brakeInput = 0.0f;
    status->acceleratorInput = 0.0f;
    status->handbrake = 1;
    lists->inputStatus = status;

    lists->velocityDamper = NewPart<VehicleVelocityDamper>();

    GameWorld* const world = vehicle->world;
    float steerAngles[5] = {};
    float steerSpeeds[5] = {};
    int32_t count = 0;
    for (int32_t i = 0; i < static_cast<int32_t>(lists->wheelGroupCount); ++i)
    {
        Vehicle_CreateHavokWheelCollide(lists, i, world);
        Vehicle_CreateHavokBrake(lists, i);
        Vehicle_CreateHavokVehicleData(fixed, lists, vehicle, i);
        Vehicle_CreateHavokSuspension(lists, i);
        Vehicle_CreateHavokSteering(lists, i, steerAngles, steerSpeeds, &count);
        Vehicle_CreateHavokTransmission(lists, i);
    }
    for (int32_t k = 0; k < 5; ++k)
    {
        if (count > 0)
        {
            steerAngles[k] /= static_cast<float>(count);
            steerSpeeds[k] /= static_cast<float>(count);
        }
        else
        {
            steerAngles[k] = 0.0f;
            steerSpeeds[k] = 0.0f;
        }
    }
    std::memcpy(vehicle->steeringAngles, steerAngles, sizeof(steerAngles));
    std::memcpy(vehicle->steeringSpeeds, steerSpeeds, sizeof(steerSpeeds));
}

// 0x82532C30. The cars share the lists' five parts, each after the first adding a reference to them.
void Vehicle_CreateHavokCars(GameWorld* world, VehiclePhysicsLists* lists, Entity* vehicle)
{
    for (int32_t k = 0; k < static_cast<int32_t>(lists->wheelGroups.count); ++k)
    {
        VehicleWheelGroup* const group = Group(lists, k);
        auto* const car = NewHavok<VehicleCar>(kPartMemoryClass, vehicle->rigidBody, world->physics.surfaceMaterials,
                                                       lists->engineBlend.topSpeed);
        car->aerodynamics = lists->aerodynamics;
        car->inputStatus = lists->inputStatus;
        car->driverInput = lists->driverInput;
        car->engine = lists->engine;
        car->velocityDamper = lists->velocityDamper;
        car->brake = group->brake;
        car->vehicleData = group->vehicleData;
        car->suspension = group->suspension;
        car->steering = group->steering;
        car->transmission = group->transmission;
        car->wheelCollide = group->wheelCollide;
        if (k)
        {
            AddReference(car->aerodynamics);
            AddReference(car->inputStatus);
            AddReference(car->driverInput);
            AddReference(car->engine);
            AddReference(car->velocityDamper);
        }
        car->Init();

        int32_t wheel = 0;
        for (const VehicleWheelEntry* w = WheelsBegin(lists); w < WheelsEnd(lists); ++w)
        {
            if (w->groupIndex != group->index)
                continue;
            VehicleRegisterWheelMessage message;
            WorldMessage_Init(&message, kObjMsgBanjoVehicleSampleRegisterWheel);
            message.car = car;
            message.wheelIndex = wheel;
            reinterpret_cast<WorldActorObject*>(w->block)->HandleMessage(&message);

            auto* const block = static_cast<VehicleBlockWheel*>(w->block);
            const VehicleWheelEntry& own = block->wheelEntry;
            QuadList* list = world->quadLists->quadLists;
            while (list && list->kind != own.quadKind)
                list = list->next;
            block->trackQuads = list;
            if (!list)
                block->trackQuads = DecalBatch_CreateAppend(&world->quadLists->quadLists, own.quadKind, 1000, &own.quadAssetIds[0],
                                                        &own.quadAssetIds[1], &own.quadAssetIds[2], &own.quadAssetIds[3], &own.quadAssetIds[4]);
            ++wheel;
        }
        vehicle->vehicleParts.cars[k] = car;
    }
}

// 0x825326C0. Blocks with entry flag 0x1000 fill the lists, those with 0x2000 read them once the parts are made.
int32_t Vehicle_BuildPhysicsFromBlocks(GameWorld* world, LevelTubes* params, Entity* vehicle)
{
    const auto* const fixed = static_cast<const VehicleFixedParams*>(params->fixedParams);
    VehiclePhysicsLists* const lists = params->physicsLists;
    std::memset(&lists->driveSummary, 0, sizeof(lists->driveSummary));
    lists->wheelGroupCount = 0;
    lists->mass = 0.0f;
    lists->aerodynamics = nullptr;
    lists->engine = nullptr;
    lists->driverInput = nullptr;
    lists->inputStatus = nullptr;
    lists->velocityDamper = nullptr;
    std::memset(&lists->engineBlend, 0, sizeof(lists->engineBlend));
    for (InlineArray* list : {&lists->wheels, &lists->engines, &lists->thrusters, &lists->surfaces, &lists->boatEntries,
                              &lists->aircushionIds, &lists->wheelGroups, &lists->springs})
    {
        list->end = list->data;
        list->count = 0;
    }
    lists->driveSummary.wheelsAligned = 0;

    for (VehicleBlockEntry* entry = vehicle->blocks; entry < vehicle->blocksEnd; ++entry)
    {
        if (entry->flags & 0x1000)
            reinterpret_cast<VehicleBlockClass*>(entry->block)->AddToPhysicsLists(lists);
    }
    lists->mass = vehicle->mass;
    if (auto* const boat = static_cast<VehicleBoat*>(vehicle->controllers[2]))
    {
        std::memcpy(boat->tuningRows, params->boatFixedParams, sizeof(boat->tuningRows));
        boat->hasTuning = 0;
        VehiclePhysicsLists_FillBoatFloats(lists, boat);
    }
    Vehicle_SetUpFlight(params, lists, vehicle);
    VehiclePhysicsLists_BlendThrust(lists);
    lists->driveSummary.topAngularSpeed = fixed->maxSpinSpeed;
    VehiclePhysicsLists_BlendEngines(lists);
    if (lists->springs.count)
        Vehicle_CreateHavokSprings(world, lists, vehicle);
    if (lists->wheels.count)
    {
        VehiclePhysicsLists_GroupWheels(fixed, lists);
        VehiclePhysicsLists_SetUpGroupEnds(lists);
        Vehicle_CreateHavokParts(fixed, lists, vehicle);
        Vehicle_CreateHavokCars(world, lists, vehicle);
        WorldQuadLists* const quads = params->quadLists;
        QuadList* list = quads->quadLists;
        while (list && list->kind != 4)
            list = list->next;
        if (!list)
            list = DecalBatch_CreateAppend(&quads->quadLists, 4, 5000, &fixed->wheelQuadAssets[0], &fixed->wheelQuadAssets[1],
                                           &fixed->wheelQuadAssets[2], &fixed->wheelQuadAssets[3], nullptr);
        vehicle->quads = list;
    }
    std::memcpy(&vehicle->driveSummary, &lists->driveSummary, sizeof(VehicleDriveSummary));
    for (VehicleBlockEntry* entry = vehicle->blocks; entry < vehicle->blocksEnd; ++entry)
    {
        if (entry->flags & 0x2000)
            reinterpret_cast<VehicleBlockClass*>(entry->block)->ReadPhysicsLists(lists);
    }
    return static_cast<int32_t>(lists->wheelGroupCount);
}
