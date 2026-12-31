#include "game/vehicle_boat.h"

#include <algorithm>
#include <cmath>

#include "core/frame_timer.h"
#include "core/inline_array.h"
#include "game/actuator.h"
#include "game/entity_math.h"
#include "game/level_shapes.h"
#include "game/multiplayer.h"
#include "game/named_assets.h"
#include "game/vehicle_block.h"
#include "game/vehicle_block_jet.h"
#include "game/vehicle_flight.h"
#include "game/vehicle_spawn.h"

namespace
{
constexpr Vec4 kZero{0.0f, 0.0f, 0.0f, 0.0f};
constexpr Vec4 kUp{0.0f, 1.0f, 0.0f, 0.0f};      // g_axisY
constexpr Vec4 kForward{0.0f, 0.0f, 1.0f, 0.0f}; // g_axisZ
constexpr float kMilesPerHour = 2.2369974f;
constexpr float kPerTurn = 0.15915494f;
constexpr double kTurn = 6.283185482025146;
constexpr float kMostImpulse = 13000.0f;
constexpr uint32_t kJetEngineKind = 8;

Vec4 Add(const Vec4& a, const Vec4& b)
{
    return Vec4{a.x + b.x, a.y + b.y, a.z + b.z, a.w + b.w};
}

Vec4 Sub(const Vec4& a, const Vec4& b)
{
    return Vec4{a.x - b.x, a.y - b.y, a.z - b.z, a.w - b.w};
}

Vec4 Scale(const Vec4& v, float s)
{
    return Vec4{v.x * s, v.y * s, v.z * s, v.w * s};
}

float Dot3(const Vec4& a, const Vec4& b)
{
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

float Length3(const Vec4& v)
{
    return std::sqrt(Dot3(v, v));
}

Vec4 Cross(const Vec4& a, const Vec4& b)
{
    return Vec4{a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x, 0.0f};
}

// The Hamilton product a*b.
Vec4 QuatMul(const Vec4& a, const Vec4& b)
{
    return Vec4{a.w * b.x + b.w * a.x + a.y * b.z - a.z * b.y, a.w * b.y + b.w * a.y + a.z * b.x - a.x * b.z,
                a.w * b.z + b.w * a.z + a.x * b.y - a.y * b.x, a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z};
}

// q * (v.xyz, 0) * conj(q): v turned by q.
Vec4 Sandwich(const Vec4& q, const Vec4& v)
{
    return QuatMul(q, QuatMul(Vec4{v.x, v.y, v.z, 0.0f}, Vec4{-q.x, -q.y, -q.z, q.w}));
}

// 2((w*w - 0.5)v + (q.v)q + w(q x v)): v turned by q too, as the Xbox inlines Havok's.
Vec4 RotateDir(const Vec4& q, const Vec4& v)
{
    const Vec4 r = Add(Scale(Cross(q, v), q.w), Add(Scale(q, Dot3(q, v)), Scale(v, q.w * q.w - 0.5f)));
    return Add(r, r);
}

// value moved by step towards target, without passing it.
float Approach(float value, float target, float step)
{
    return target >= value ? std::min(value + step, target) : std::max(value - step, target);
}

// What's left of a gap after the time, when keep of it is left after a 60th.
float Remaining(double keep, float deltaTime)
{
    return static_cast<float>(std::pow(keep, static_cast<double>(deltaTime * 60.0f)));
}

// Who drives the vehicle; null while its disabledCount, or one of its attached entities', is positive.
const VehicleDriverPad* Driver(const Entity* vehicle)
{
    if (vehicle->disabledCount > 0)
        return nullptr;
    for (Entity* const* other = vehicle->attached; other < vehicle->attachedEnd; ++other)
    {
        if ((*other)->disabledCount > 0)
            return nullptr;
    }
    return Vehicle_GetDriverPad(vehicle, false);
}

// The driver's two triggers' difference, 0 with no driver.
float DriverThrottle(const Entity* vehicle, const VehicleDriverPad* driver)
{
    if (!driver)
        return 0.0f;
    const float on = Vehicle_GetTriggerInput(vehicle, driver, 1);
    return on - Vehicle_GetTriggerInput(vehicle, driver, 0);
}

// v by the body's inertia inverse, as HavokMotion_GetInertiaWorld gives it.
Vec4 ByInertia(void* body, const Vec4& v)
{
    Matrix44 inertia{};
    HavokMotion_GetInertiaWorld(HavokEntity_Motion(body), &inertia);
    Vec4 out;
    hkVector4_setMulMatrix3(&out, &inertia, &v);
    return out;
}

// The index-th of the probe's entries with the id, or null.
const RigidBodyProbeEntry* ProbeEntry(const RigidBodyProbe* probe, int32_t id, int32_t index)
{
    const auto* const end = InlineArray_End<RigidBodyProbeEntry>(probe->shapeEntries);
    for (const auto* entry = InlineArray_Begin<RigidBodyProbeEntry>(probe->shapeEntries); entry < end; ++entry)
    {
        if (entry->id == id && index-- == 0)
            return entry;
    }
    return nullptr;
}

VehicleBoatRow Blend(const VehicleBoatRow& a, const VehicleBoatRow& b, float t)
{
    const float s = 1.0f - t;
    return VehicleBoatRow{0.0f,
                          a.turnPushScale * s + b.turnPushScale * t,
                          a.lowTurnSpeed * s + b.lowTurnSpeed * t,
                          a.lowSpeedTurn * s + b.lowSpeedTurn * t,
                          a.highTurnSpeed * s + b.highTurnSpeed * t,
                          a.highSpeedTurn * s + b.highSpeedTurn * t,
                          a.riseDamping * s + b.riseDamping * t,
                          a.downforce * s + b.downforce * t};
}

// Brings the pitch of v into -15 to 0 degrees, keeping its length.
void ClampPitch(Vec4* v)
{
    constexpr float kLeast = -0.2617994f;
    const float length = Length3(*v);
    float pitch;
    float yaw;
    if (length <= 0.0f || !Vector3_ToPitchYaw(&pitch, &yaw, *v))
        return;
    const float angles[3] = {std::min(std::max(pitch, kLeast), 0.0f), yaw, 0.0f};
    if (angles[0] != pitch)
        *v = Scale(Vector3_RotateByEulerXYZ(angles, kForward), length);
}
} // namespace

// ---- The boat ----

VehicleBoat::VehicleBoat(Entity* vehicle)
{
    this->vehicle = vehicle;
    wasMadeInWater = vehicle->vehicleState & 1;
    NamedAssets_Find("fxBlobsVehicleSplash", &splashEffect);
    NamedAssets_Find("fxBlobsVehicleWake", &wakeEffect);
}

// 0x825DC698. The listener is left to Stop; the Xbox frees the boat here too.
VehicleBoat::~VehicleBoat()
{
    unk134 = 0;
}

// 0x825DC6E8. Makes the listener, then puts it on the vehicle's probe.
void VehicleBoat::Start()
{
    if (!listener)
        listener = new VehicleBoatListener;
    if (listener)
        Vehicle_AddProbeListener(vehicle, listener);
}

// 0x825DC808
void VehicleBoat::SetEnabled(bool on)
{
    if (listener)
        listener->isEnabled = on;
}

// 0x825DC820
void VehicleBoat::Stop()
{
    if (!listener)
        return;
    Vehicle_RemoveProbeListener(vehicle, listener);
    delete listener;
    listener = nullptr;
}

// 0x821D64E8. Counts activity up to 1 while the vehicle's flag 1 is set, only to 0.5 with 8 or 0x40 and not 0x1000,
// and down to 0 without it.
void VehicleBoat::Step(float deltaTime)
{
    const uint32_t flags = vehicle->vehicleState;
    if (!(flags & 1))
    {
        activity = std::max(activity - deltaTime, 0.0f);
    }
    else if (!(flags & 0x1000) && (flags & (8 | 0x40)))
    {
        activity = Approach(activity, 0.5f, deltaTime);
    }
    else if (activity < 0.5f && activity + deltaTime >= 0.5f)
    {
        activity = 1.0f;
    }
    else
    {
        activity = std::min(activity + deltaTime, 1.0f);
    }
}

// 0x821D3528
void VehicleBoat::UpdateControls(float deltaTime)
{
    const Entity* const vehicle = this->vehicle;
    if (vehicle->selfPoweredJetCount || (vehicle->engineJetCount && vehicle->engineCount))
        propulsion = 0;
    else if (vehicle->sailCount)
        propulsion = 1;
    else if (vehicle->engineCount && vehicle->wheelCount)
        propulsion = 2;
    else
        propulsion = 3;

    const VehicleDriverPad* const driver = Driver(vehicle);
    VehicleBoat_UpdateSteering(this, driver, deltaTime);
    VehicleBoat_UpdateStickPitch(this, driver, deltaTime);
    VehicleBoat_UpdateThrottle(this, driver, deltaTime);
}

// 0x821D2110. Reverse starts with the brake full on while it goes backwards, and ends with the throttle full on or
// with any while it goes forwards.
void VehicleBoat_UpdateSteering(VehicleBoat* boat, const VehicleDriverPad* driver, float deltaTime)
{
    float sticks[2] = {};
    if (driver)
        Vehicle_GetStickInput(boat->vehicle, driver, sticks);
    float steer = sticks[0];

    if (const Entity* const vehicle = boat->vehicle)
    {
        const float speed = Length3(vehicle->velocity);
        if (speed > 0.01f)
        {
            const Vec4 direction = Scale(vehicle->velocity, 1.0f / speed);
            const Vec4 forward = Sandwich(vehicle->rotation, kForward);
            const float throttle = DriverThrottle(vehicle, driver);
            const float ahead = Dot3(forward, direction);
            if (boat->isReversing)
            {
                if (throttle >= 0.99f || (ahead > 0.0f && throttle > 0.0f))
                    boat->isReversing = 0;
            }
            else if (throttle < -0.99f && ahead < -0.7071f)
            {
                boat->isReversing = 1;
            }
        }
    }

    if (boat->isReversing)
        steer = -steer;
    const float moved = 1.0f - Remaining(1.0 - 0.075f, deltaTime);
    boat->steering += (steer - boat->steering) * moved;
    if (steer == 0.0f && std::fabs(boat->steering) < 0.05f)
        boat->steering = 0.0f;
    boat->steeringAngle = boat->steering * 6.2831855f;
}

// 0x821D1E90. It only follows the driver while the boat sinks.
void VehicleBoat_UpdateStickPitch(VehicleBoat* boat, const VehicleDriverPad* driver, float deltaTime)
{
    float lost = 0.04f;
    if (boat->isSinking)
    {
        float sticks[2] = {};
        if (driver)
            Vehicle_GetStickInput(boat->vehicle, driver, sticks);
        if (sticks[1] != 0.0f)
        {
            boat->stickPitch += (sticks[1] * 45.0f - boat->stickPitch) * (1.0f - Remaining(1.0 - 0.025f, deltaTime));
            return;
        }
        lost = 0.01f;
    }
    boat->stickPitch -= boat->stickPitch * (1.0f - Remaining(1.0f - lost, deltaTime));
    if (std::fabs(boat->stickPitch) < 1.0f)
        boat->stickPitch = 0.0f;
}

// 0x821D1FC0. It heads for a tenth of itself at least, and falls faster than it rises.
void VehicleBoat_UpdateThrottle(VehicleBoat* boat, const VehicleDriverPad* driver, float deltaTime)
{
    float target = DriverThrottle(boat->vehicle, driver);
    const float current = boat->throttle;
    const float least = std::fabs(current * 0.1f);
    if (target > 0.0f)
        target = std::max(target, least);
    else if (target < 0.0f)
        target = std::min(target, -least);
    else
        target = least;

    const bool rises = current * target < 0.0f || std::fabs(target) >= std::fabs(current);
    const double keep = rises ? 1.0 - 0.025f : 1.0 - 0.062f;
    boat->throttle = (target - current) * (1.0f - Remaining(keep, deltaTime)) + current;
    if (std::fabs(boat->throttle) < 0.01f)
        boat->throttle = 0.0f;
}

// 0x821D96A8. Gives the listener what it steps with and takes back whether the vehicle sinks, which sets its
// vehicleState bit 28.
void VehicleBoat::StepAfterPhysicsWhileActive(float deltaTime)
{
    constexpr uint16_t kBuoyancyKind = 32;
    if (!this->listener)
        return;
    Entity* const vehicle = this->vehicle;
    const VehicleDriverPad* const driver = Driver(vehicle);
    VehicleBoatListener* const listener = this->listener;

    constexpr float kShortestStep = 0.0001f; // a 30th on the Xbox, where no frame is shorter
    surfacingRate = (submergedVolume - listener->submergedVolume) / std::max(deltaTime, kShortestStep);
    submergedVolume = listener->submergedVolume;
    listener->throttle = throttle;
    listener->steeringAngle = steeringAngle;
    listener->stickPitch = stickPitch;
    listener->isReversing = isReversing;
    if (driver)
    {
        Vehicle_GetStickInput(vehicle, driver, listener->sticks);
    }
    else
    {
        listener->sticks[0] = 0.0f;
        listener->sticks[1] = 0.0f;
    }
    listener->hasDriver = Vehicle_CountRiders(vehicle, 2) > 0;
    listener->isLocal = !g_isOnline || (vehicle->netObject ? NetObj_IsLocal(vehicle->netObject) : vehicle->isLocal != 0);
    listener->isOffGround = !(vehicle->vehicleState & (8 | 0x20));
    listener->isInWater = vehicle->vehicleState & 1;
    listener->wheelsTouch = (vehicle->vehicleState >> 3) & 1;
    listener->unk44 = 1;

    int32_t pair[2] = {};
    for (VehicleBlockEntry* entry = vehicle->blocks; entry < vehicle->blocksEnd; ++entry)
    {
        if ((entry->flags & 0x10000) && entry->block->kind == kBuoyancyKind)
        {
            reinterpret_cast<VehicleBlockClass*>(entry->block)->FillNetPair(vehicle, pair);
            break;
        }
    }
    listener->floatLift = pair[0] ? vehicle->buoyancy : 0.0f;
    listener->extraGravity = vehicle->extraWeight;
    listener->steeringIsOff = vehicle->hasGyroscopePower;
    liftScale = listener->liftScale;
    listener->floatCount = floatCount;
    for (int32_t i = 0; i < floatCount; ++i)
        listener->floatIds[i] = static_cast<int32_t>(floatIds[i]);
    listener->heldFloatCount = heldFloatCount;
    for (int32_t i = 0; i < heldFloatCount; ++i)
        listener->heldFloatIds[i] = static_cast<int32_t>(heldFloatIds[i]);

    isSinking = listener->isSinking && listener->isInWater;
    if (isSinking)
        vehicle->vehicleState |= 0x10000000;
}

// 0x825DC878
void VehicleBoat::StepAfterPhysics(float)
{
    if (!listener)
        return;
    listener->strength = activity;
    listener->propulsion = propulsion;
    listener->pushThrottle = throttle;
    if (!hasTuning)
        VehicleBoat_BlendTuning(this);
    listener->tuning = &tuning;
    listener->alignMinSpeed = alignMinSpeed;
}

// 0x825DC8F8. out is a turned by c, moved by d and placed on the vehicle; out2 is b turned the same way. Unless e
// is set b is scaled by the throttle and split, out4 also taking the steering's push.
float VehicleBoat::GetBlockForce(int32_t, const Vec4* a, const Vec4* b, const Vec4* c, const Vec4* d, int32_t e, int32_t,
                           int32_t g, float, Vec4* out, Vec4* out2, Vec4* out3, Vec4* out4)
{
    const Entity* const vehicle = this->vehicle;
    const Vec4 rotation = vehicle->rotation;
    const Vec4 direction = Sandwich(*c, *b);
    float throttle = this->throttle;
    if (!g)
    {
        const float most = vehicle->fuelShare;
        throttle = throttle > 0.0f ? std::min(throttle, most) : std::max(throttle, -most);
    }

    *out = Add(Sandwich(rotation, Add(Sandwich(*c, *a), *d)), vehicle->position);
    if (e)
    {
        *out2 = Sandwich(rotation, direction);
        *out3 = kZero;
        *out4 = kZero;
        return throttle;
    }

    if (!hasTuning)
        VehicleBoat_BlendTuning(this);
    Vec4 push = Scale(direction, throttle);
    Vec4 up;
    Vec4 level;
    Vec4 rest;
    VehicleBoat_SplitPush(&push, &up, &level, &rest);
    VehicleBoat_GetTurnPush(&push, this, &rotation);
    *out2 = Sandwich(rotation, up);
    *out3 = Sandwich(rotation, level);
    *out4 = Add(rest, push);
    VehicleBoat_ClampPushPitches(out2, out3);
    return throttle;
}

// 0x82266748. The Xbox measures the zeroed up as well, which never passes its 0.001.
void VehicleBoat_SplitPush(const Vec4* v, Vec4* up, Vec4* level, Vec4* out)
{
    const Vec4 whole = *v;
    *up = kZero;
    *out = kZero;
    *level = Vec4{whole.x, 0.0f, whole.z, whole.w};
    const float length = Length3(whole);
    const float flat = Length3(*level);
    if (length > 0.001f && flat > 0.001f)
        *level = Scale(*level, length / flat);
}

// 0x821BFA88
Vec4* VehicleBoat_GetTurnPush(Vec4* out, const VehicleBoat* boat, const Vec4* rotation)
{
    const float up = std::max(Sandwich(*rotation, kUp).y, 0.0f);
    const float push = up * up * up * up * boat->vehicle->mass * boat->steering * boat->tuning.turnPushScale;
    *out = Vec4{0.0f, 0.0f, push, 0.0f};
    return out;
}

// 0x821C50D8
void VehicleBoat_ClampPushPitches(Vec4* a, Vec4* b)
{
    ClampPitch(a);
    ClampPitch(b);
}

// 0x825DCFF8. The speed from the most turn: the blended row read the other way round.
float VehicleBoat::GetSpeedForTurn(uint32_t value)
{
    const float x = static_cast<float>(value) * kPerTurn;
    if (!hasTuning)
        VehicleBoat_BlendTuning(this);
    return Math_Remap(x, tuning.lowSpeedTurn, tuning.highSpeedTurn, tuning.lowTurnSpeed, tuning.highTurnSpeed);
}

// 0x825DD068
void VehicleBoat_BlendTuning(VehicleBoat* boat)
{
    float speed = boat->topSpeed;
    if (speed == 0.0f)
    {
        const Vec4 thrust = Vehicle_GetJetEngineThrust(boat->vehicle);
        speed = Length3(thrust) / std::max(boat->vehicle->blockWeight, 1.0f);
    }

    const VehicleBoatRow* const rows = boat->tuningRows;
    if (speed >= rows[4].topSpeed)
    {
        boat->tuning = rows[4];
    }
    else if (speed < rows[0].topSpeed)
    {
        boat->tuning = rows[0];
    }
    else
    {
        int32_t low = 3;
        while (low > 0 && speed < rows[low].topSpeed)
            --low;
        const float t = (speed - rows[low].topSpeed) / (rows[low + 1].topSpeed - rows[low].topSpeed);
        boat->tuning = Blend(rows[low], rows[low + 1], t);
    }
    boat->tuning.topSpeed = speed;
    boat->hasTuning = 1;
}

// 0x825EE3B0. An engine whose entry has a thrustShare takes that share of the vehicle's total instead of its own
// thrust.
Vec4 Vehicle_GetJetEngineThrust(const Entity* vehicle)
{
    Vec4 total = kZero;
    for (const VehicleBlockEntry* entry = vehicle->blocks; entry < vehicle->blocksEnd; ++entry)
    {
        if (entry->block->kind != kJetEngineKind)
            continue;
        const auto* const engine = static_cast<const VehicleBlockJetEngine*>(entry->block);
        const float share = engine->thrusterEntry.thrustShare;
        float thrust = 0.0f;
        if (share == 0.0f)
        {
            thrust = engine->isInWater ? engine->waterThrustScale * engine->fullThrust : engine->fullThrust;
        }
        else if (vehicle->engineCount && vehicle->driveSummary.thrustShareSum > 0.0f)
        {
            const float most = std::min(vehicle->driveSummary.torque * 30.0f, 27000.0f);
            thrust = most * vehicle->driveSummary.thrusterForceShare * (share / vehicle->driveSummary.thrustShareSum);
        }
        Vec4 direction;
        vehicleBlockJetEngine_GetThrustDirection(engine, &direction, static_cast<int32_t>(engine->setting));
        total = Add(Scale(direction, thrust), total);
    }
    return total;
}

// ---- Its listener ----

// 0x825DD240
void VehicleBoatListener::AdjustForces(void* body, const Matrix44* transform, RigidBodyProbe* probe, float deltaTime)
{
    if (!isEnabled)
        return;
    VehicleBoatListener_UpdateDragScales(this, deltaTime);
    VehicleBoatListener_UpdateLiftScale(this, body, probe, deltaTime);
    if (strength >= 0.5f)
    {
        if (!steeringIsOff)
            VehicleBoatListener_Steer(this, body, transform, probe, deltaTime);
        if (isInWater)
        {
            VehicleBoatListener_DampRise(this, body, probe);
        }
        else if (tuning)
        {
            const Vec4 push = Scale(kUp, -(tuning->downforce * hkpRigidBody_getMass(HavokEntity_Motion(body))));
            RigidBodyProbe_AddLinearImpulse(probe, 3, -5, &push);
        }
        VehicleBoatListener_ScaleDrag(this, body, probe);
        if (isLocal)
        {
            probe->dampsSpin = 1;
            probe->spinScale = Vec4{probe->spinScale.x * 0.925f, probe->spinScale.y * 0.96f, probe->spinScale.z * 0.925f, 0.0f};
        }
        if (propulsion == 2 && !wheelsTouch && unk44 > 0)
        {
            const Vec4 push = Scale(RotateDir(HavokRigidBody_Rotation(body), kForward), pushThrottle * 1000.0f);
            RigidBodyProbe_AddLinearImpulse(probe, 3, -5, &push);
        }
    }

    if (liftScale < 1.0f)
    {
        if (InlineArray* const list = probe->GetImpulseList(0))
            ProbeImpulse_ScaleList(list, liftScale);
    }
    VehicleBoatListener_LimitLift(this, body, probe, deltaTime);
    if (extraGravity > 0.0f)
    {
        const Vec4 push = Scale(HavokWorld_Gravity(HavokEntity_World(body)), extraGravity);
        const Vec4 point = HavokEntity_CenterOfMass(body);
        if (InlineArray* const list = probe->GetImpulseList(3))
            ProbeImpulse_AddToList(list, -3, &point, &push, 0);
    }
    submergedVolume = probe->underwaterVolume;
}

// 0x825DD560
void VehicleBoatListener::OnForcesApplied(void* body, RigidBodyProbe*, float deltaTime)
{
    if (isEnabled && strength >= 0.5f && (isOffGround || (isInWater && !wheelsTouch)))
        VehicleBoatListener_AlignVelocity(this, body, deltaTime);
}

// 0x825DD5B0. Driven, the two scales go to their throttle or idle values; without a driver up to 1 and 2.
void VehicleBoatListener_UpdateDragScales(VehicleBoatListener* listener, float deltaTime)
{
    const float step = deltaTime * 3.0f;
    if (listener->hasDriver)
    {
        const bool ahead = listener->throttle > 0.0f;
        listener->forwardDragShare = Approach(listener->forwardDragShare, ahead ? 0.25f : 1.0f, step);
        listener->dragScale = Approach(listener->dragScale, ahead ? 0.2f : 0.5f, step);
        return;
    }
    listener->forwardDragShare = std::min(std::max(listener->forwardDragShare + step, 0.25f), 1.0f);
    listener->dragScale = std::min(std::max(listener->dragScale + step, 0.2f), 2.0f);
}

// 0x825DD6D0. In water, liftScale falls over 3 seconds to the share of the weight the floats hold up, never below 0.05.
// Out of it, it rises to 1 in 1.5.
void VehicleBoatListener_UpdateLiftScale(VehicleBoatListener* listener, void* body, RigidBodyProbe* probe, float deltaTime)
{
    if (!listener->isInWater)
    {
        listener->liftScale = std::min(deltaTime * 0.6666667f + listener->liftScale, 1.0f);
        return;
    }

    float held = listener->floatLift;
    if (held > 0.0f || listener->heldFloatCount > 0)
    {
        float whole = 0.0f;
        float under = 0.0f;
        for (int32_t i = 0; i < listener->floatCount; ++i)
        {
            if (const RigidBodyProbeEntry* const entry = ProbeEntry(probe, listener->floatIds[i], 0))
            {
                whole += entry->volume;
                under += entry->spheres[0].underwaterVolume;
            }
        }
        if (whole > 0.0f)
            held *= under / whole;

        whole = 0.0f;
        under = 0.0f;
        for (int32_t i = 0; i < listener->heldFloatCount; ++i)
        {
            for (int32_t index = 0;; ++index)
            {
                const RigidBodyProbeEntry* const entry = ProbeEntry(probe, listener->heldFloatIds[i], index);
                if (!entry)
                    break;
                whole += entry->volume;
                under += entry->spheres[0].underwaterVolume;
            }
        }
        if (whole > 0.0f && under > 0.0f)
            held += under / whole * static_cast<float>(listener->heldFloatCount) * 800.0f;
    }
    else
    {
        held = 0.0f;
    }

    const float volume = probe->totalVolume;
    const float left = volume - held / hkpRigidBody_getMass(HavokEntity_Motion(body)) * volume;
    float least = 1.0f;
    if (volume > 0.0f)
        least = 1.0f - std::max(left, 0.0f) / volume * 0.95f;
    listener->liftScale = std::max(listener->liftScale - deltaTime * 0.33333334f, least);
}

// 0x825DDB08. Turns the body towards the turn rate the steering asks for at its speed, then brings it upright.
void VehicleBoatListener_Steer(VehicleBoatListener* listener, void* body, const Matrix44* transform, RigidBodyProbe* probe,
                             float deltaTime)
{
    const Vec4 axis = Scale(kUp, -1.0f);
    const float rate = Dot3(HavokRigidBody_AngularVelocity(body), axis);
    const Vec4 velocity = HavokRigidBody_LinearVelocity(body);
    const float speed = Length3(velocity);
    const float flat = std::sqrt(velocity.x * velocity.x + velocity.z * velocity.z);
    const VehicleBoatRow* const row = listener->tuning;
    if (!row)
        return;

    listener->smoothedSpeed +=
        (speed * kMilesPerHour - listener->smoothedSpeed) * Frame_ShareOver(0.1f, deltaTime, kXboxStepRate);
    float turn = Math_Remap(listener->smoothedSpeed, row->lowTurnSpeed, row->highTurnSpeed, row->lowSpeedTurn, row->highSpeedTurn) * listener->steeringAngle;
    if (flat * kMilesPerHour < 8.0f || (listener->propulsion == 2 && listener->wheelsTouch))
        listener->turnStrength = std::max(listener->turnStrength - deltaTime, listener->throttle);
    else
        listener->turnStrength = std::min(deltaTime * 2.0f + listener->turnStrength, 1.0f);

    if (listener->propulsion == 2)
        turn *= 0.5f;
    else if (listener->propulsion == 3)
        turn = 0.0f;
    if (!listener->isInWater)
        turn *= 0.5f;

    if (listener->turnStrength > 0.0f)
    {
        Vec4 impulse = Scale(ByInertia(body, Scale(axis, turn - rate)), listener->turnStrength);
        const float length = Length3(impulse);
        if (length > kMostImpulse)
            impulse = Scale(Scale(impulse, 1.0f / length), kMostImpulse);
        RigidBodyProbe_AddAngularImpulse(probe, -1, &impulse);
    }
    VehicleBoatListener_BringUpright(body, transform, probe, deltaTime);
}

// 0x825DD930. The up it's brought to leans away from the way it goes, 0.4 across at most.
void VehicleBoatListener_BringUpright(void* body, const Matrix44* transform, RigidBodyProbe* probe, float deltaTime)
{
    constexpr float kLean = 0.0089479936f;
    constexpr float kMostLean = 0.4f;
    Vec4 up;
    hkVector4_setRotatedDir(&up, transform, &kUp);
    const Vec4 velocity = HavokRigidBody_LinearVelocity(body);
    Vec4 lean = Scale(Vec4{velocity.x, 0.0f, velocity.z, velocity.w}, kLean);
    const float length = Length3(lean);
    if (length > kMostLean)
        lean = Scale(lean, kMostLean / length);
    const Vec4 target = Sub(kUp, lean);
    const Vec4 turn = Cross(up, Scale(target, 1.0f / Length3(target)));
    if (Length3(turn) <= 0.01f)
        return;
    const Vec4 impulse = Scale(ByInertia(body, turn), deltaTime * 22.0f);
    RigidBodyProbe_AddAngularImpulse(probe, -1, &impulse);
}

// 0x825DDE20. Damps the rise and fall, by its square over 1.
void VehicleBoatListener_DampRise(VehicleBoatListener* listener, void* body, RigidBodyProbe* probe)
{
    if (!listener->tuning)
        return;
    float rise = Dot3(HavokRigidBody_LinearVelocity(body), kUp);
    const float damping = listener->tuning->riseDamping * hkpRigidBody_getMass(HavokEntity_Motion(body));
    if (std::fabs(rise) > 1.0f)
        rise *= std::fabs(rise);
    const Vec4 push = Scale(kUp, -(rise * damping));
    RigidBodyProbe_AddLinearImpulse(probe, 3, -5, &push);
}

// 0x825DDED8. Takes some of the drag against the vehicle's way off list 1, then scales it; a vehicle that isn't
// local has none.
void VehicleBoatListener_ScaleDrag(VehicleBoatListener* listener, void* body, RigidBodyProbe* probe)
{
    const auto* const vehicle = static_cast<const Entity*>(HavokEntity_UserData(body));
    const float drag = !vehicle || listener->isLocal ? listener->dragScale : 0.0f;
    const float scale = (listener->isEnabled ? CountScale_Get(vehicle, listener->isLocal) : 1.0f) * drag;
    if (scale != 0.0f && listener->forwardDragShare != 1.0f)
    {
        const Vec4 forward = Sandwich(HavokRigidBody_Rotation(body), kForward);
        for (int32_t i = 0;; ++i)
        {
            InlineArray* const list = probe->GetImpulseList(1);
            int32_t id;
            float length;
            Vec4 point;
            Vec4 impulse;
            uint32_t flags;
            if (!list || !ProbeImpulse_GetFromList(i, &id, &length, &point, &impulse, &flags, list))
                break;
            if (length <= 0.0f)
                continue;
            const float along = Dot3(forward, impulse);
            if (along >= 0.0f)
                continue;
            impulse = Sub(impulse, Scale(forward, (1.0f - listener->forwardDragShare) * along));
            if (InlineArray* const entries = probe->GetImpulseList(1))
                ProbeImpulse_SetInList(i, id, &point, &impulse, flags, entries);
        }
    }
    if (scale != 1.0f)
    {
        if (InlineArray* const list = probe->GetImpulseList(1))
            ProbeImpulse_ScaleList(list, scale);
    }
}

// 0x825DE160. Keeps the lift from throwing the body out of the water faster than 4.5.
void VehicleBoatListener_LimitLift(VehicleBoatListener* listener, void* body, RigidBodyProbe* probe, float deltaTime)
{
    constexpr float kMostRise = 4.5f;
    listener->isSinking = 0;
    const Vec4 gravity = HavokWorld_Gravity(HavokEntity_World(body));
    const float pull = Length3(gravity);
    if (pull <= 0.0f)
        return;

    Vec4 sum;
    const float lift = RigidBodyProbe_GetBuoyancy(probe, &sum);
    const float mass = hkpRigidBody_getMass(HavokEntity_Motion(body));
    if (lift > 0.0f)
    {
        const float fall = Dot3(HavokRigidBody_LinearVelocity(body), Scale(gravity, 1.0f / pull));
        const float most = (kMostRise + fall) / deltaTime * mass + pull * mass;
        const float share = most > 0.0f ? std::min(most, lift) / lift : 0.0f;
        InlineArray* const list = share < 1.0f ? probe->GetImpulseList(0) : nullptr;
        if (list)
        {
            for (auto* impulse = InlineArray_Begin<ProbeImpulse>(*list);
                 impulse < InlineArray_End<ProbeImpulse>(*list); ++impulse)
            {
                if ((impulse->flags & 2) || impulse->length <= 0.0f)
                    continue;
                impulse->length *= share;
                impulse->impulse = Scale(impulse->impulse, share);
            }
        }
    }
    if (probe->underwaterVolume == probe->totalVolume && lift < mass * pull)
        listener->isSinking = 1;
}

// 0x825DE370. From alignMinSpeed mph up to 60, turns the way the body goes towards the way it faces, backwards in
// reverse.
void VehicleBoatListener_AlignVelocity(VehicleBoatListener* listener, void* body, float deltaTime)
{
    const Vec4 velocity = HavokRigidBody_LinearVelocity(body);
    const float mph = Length3(velocity) * kMilesPerHour;
    const float least = listener->alignMinSpeed > 0.0f ? listener->alignMinSpeed : 20.0f;
    if (mph < least)
        return;

    Vec4 forward = Sandwich(HavokRigidBody_Rotation(body), kForward);
    if (listener->isReversing)
        forward = Scale(forward, -1.0f);
    if (listener->isReversing != listener->wasReversing)
    {
        listener->wasReversing = listener->isReversing;
        listener->reverseChanged = 1;
    }
    if (listener->reverseChanged && Dot3(forward, velocity) <= 0.0f)
        return;
    if (std::fabs(forward.x) <= 0.01f && std::fabs(forward.z) <= 0.01f)
        return;

    const Vec4 flat{velocity.x, 0.0f, velocity.z, 0.0f};
    const float speed = Length3(flat);
    float going;
    float facing;
    if (!Vector3_ToYaw(&going, flat) || !Vector3_ToYaw(&facing, forward))
        return;
    const float share = Math_Remap(mph, least, 60.0f, 0.0f, 1.0f) * std::min(deltaTime * 10.0f, 1.0f);
    const float turns = (facing - going) * kPerTurn;
    const float turn = static_cast<float>((turns - static_cast<float>(std::nearbyint(turns))) * kTurn);
    const float yaw = (share * turn + going) * kPerTurn;
    const double whole = std::nearbyint(static_cast<double>(yaw) - 0.49999999);
    float sine;
    float cosine;
    Math_SinCos(static_cast<float>((yaw - static_cast<float>(whole)) * kTurn), &sine, &cosine);

    const Vec4 wanted{speed * sine, 0.0f, speed * cosine, 0.0f};
    const float perTime = hkpRigidBody_getMass(HavokEntity_Motion(body)) / deltaTime;
    const Vec4 force = Scale(Sub(wanted, flat), perTime);
    HavokRigidBody_ApplyForce(body, deltaTime, &force);
}
