#include "game/vehicle_engine.h"

#include <algorithm>
#include <cmath>
#include <numeric>

#include "core/frame_timer.h"
#include "core/inline_array.h"
#include "game/actuator.h"
#include "game/entity_math.h"
#include "game/multiplayer.h"
#include "game/player_camera.h"
#include "game/vehicle_block_math.h"
#include "game/vehicle_core.h"
#include "game/vehicle_flight.h"
#include "game/vehicle_spawn.h"

using namespace vehicle_core;

namespace
{
constexpr Vec4 kZero{0.0f, 0.0f, 0.0f, 0.0f};
constexpr uint32_t kFlagWheelsTouch = 0x8; // in the vehicle's vehicleState
constexpr uint32_t kFlagTouchesUnmovable = 0x40;
constexpr uint32_t kFlagFlying = 0x1000;
constexpr uint32_t kFlagSteersInAir = 0x8000000;

// The wheels that touch; -1 stands for a car without any.
int32_t TouchingWheels(const Entity* vehicle)
{
    const int32_t* const counts = vehicle->vehicleParts.touchCounts;
    return std::accumulate(counts + 2, counts + 5, 0,
                           [](int32_t sum, int32_t count) { return count == -1 ? sum : sum + count; });
}

bool IsOffGround(const Entity* vehicle)
{
    return !(vehicle->vehicleState & (kFlagWheelsTouch | kFlagTouchesUnmovable)) && !TouchingWheels(vehicle) &&
           !vehicle->vehicleParts.touchCounts[1];
}

bool IsFrozen(const Entity* vehicle)
{
    return vehicle->disabledCount > 0 || std::any_of(vehicle->attached, vehicle->attachedEnd,
                                               [](const Entity* attached) { return attached->disabledCount > 0; });
}

Vec4 Rotated(const Matrix44* transform, const Vec4& v)
{
    Vec4 out;
    hkVector4_setRotatedDir(&out, transform, &v);
    return out;
}
} // namespace

// 0x825E6670. Makes the listener, then puts it on the vehicle's probe.
void VehicleEngine::Start()
{
    if (!listener)
        listener = new VehicleEngineListener;
    if (listener)
        Vehicle_AddProbeListener(vehicle, listener);
}

// 0x825E6720
void VehicleEngine::SetEnabled(bool on)
{
    if (listener)
        listener->isEnabled = on;
}

// 0x825E6738
void VehicleEngine::Stop()
{
    if (!listener)
        return;
    Vehicle_RemoveProbeListener(vehicle, listener);
    delete listener;
    listener = nullptr;
}

// 0x8224D630. It's on unless the vehicle flies, or is in water and touches nothing.
void VehicleEngine::Step(float)
{
    constexpr uint32_t kFlagIsInWater = 1;
    const uint32_t flags = vehicle->vehicleState;
    const bool off = (flags & kFlagFlying) || ((flags & kFlagIsInWater) && IsOffGround(vehicle));
    activity = off ? 0.0f : 1.0f;
}

// 0x821DCA28
void VehicleEngine::UpdateControls(float)
{
    const VehicleDriverPad* const driver = IsFrozen(vehicle) ? nullptr : Vehicle_GetDriverPad(vehicle, false);
    throttle = 0.0f;
    if (driver)
    {
        const float forward = Vehicle_GetTriggerInput(vehicle, driver, 1);
        throttle = forward - Vehicle_GetTriggerInput(vehicle, driver, 0);
    }
    VehicleEngine_UpdateSteering(this, driver);
}

// 0x821DB9D0
void VehicleEngine_UpdateSteering(VehicleEngine* engine, const VehicleDriverPad* driver)
{
    float stick[2]{};
    if (driver)
        Vehicle_GetStickInput(engine->vehicle, driver, stick);
    engine->steerX = -stick[0];
    engine->steerY = stick[1];
    engine->cameraSteerX = -stick[0];
    engine->cameraSteerZ = stick[1];
    const Entity* const rider = Vehicle_GetDriver(engine->vehicle);
    if (!rider || !rider->camera)
        return;
    Vec4 view;
    Camera_GetRotation(&rider->camera->camera, &view);
    const Vec4 local =
        BlockMath::InverseRotate(engine->vehicle->rotation, Quat_Rotate(view, Vec4{stick[0], 0.0f, -stick[1], 0.0f}));
    engine->cameraSteerX = local.x;
    engine->cameraSteerZ = local.z;
}

// 0x821DCAE0. Gives the listener what it steps by; the byte wheelCount needs a driver, the others don't.
void VehicleEngine::StepAfterPhysicsWhileActive(float deltaTime)
{
    if (listener)
    {
        Entity* const vehicle = this->vehicle;
        if (listener->sinceAirSteer > 1.0f)
            vehicle->vehicleState &= ~kFlagSteersInAir;
        listener->isOffGround = IsOffGround(vehicle);
        listener->sinceAirSteer = listener->steeredInAir ? 0.0f : listener->sinceAirSteer + deltaTime;
        listener->dragScale = CountScale_Get(vehicle, listener->isLocal);
        listener->controlsWork = Vehicle_CanUseControls(vehicle);
        listener->isLocal = !g_isOnline || IsLocal(vehicle);
        if (listener->steeredInAir)
            vehicle->vehicleState |= kFlagSteersInAir;
        cushionCount = vehicle->hoverCushionCount;
        listener->isEnabled = activity >= 0.5f;
        const bool held = vehicle->editorCount > 0 || vehicle->isPickedUp;
        listener->balloonCount = held ? 0 : vehicle->balloonCount;
        listener->cushionCount = held ? 0 : vehicle->hoverCushionCount;
        const bool driven = !IsFrozen(vehicle) && Vehicle_GetDriverPad(vehicle, false) && vehicle->wheelCount;
        listener->dampsTurn =
            driven || listener->balloonCount > 0 || vehicle->selfPoweredJetCount || vehicle->engineJetCount || vehicle->springCount || cushionCount;
        listener->steerX = steerX;
        listener->steerY = steerY;
        listener->cameraSteerX = cameraSteerX;
        listener->cameraSteerZ = cameraSteerZ;
    }
    if (!cushionCount)
        return;
    if (this->vehicle->rigidBody)
        HavokMotion_GetInertiaLocal(HavokEntity_Motion(this->vehicle->rigidBody), &inertia);
    else
        inertia.r[0] = inertia.r[1] = inertia.r[2] = kZero;
}

// 0x821D65A8
void VehicleEngine::StepAfterPhysics(float)
{
    if (listener)
        listener->isEnabled = activity >= 0.5f;
}

// 0x825E6790. out is a turned by c, moved by d and placed on the vehicle, and b turned the same way is its push; a
// vehicle with a part of kind 2 splits that between out2 and out3.
float VehicleEngine::GetBlockForce(int32_t, const Vec4* a, const Vec4* b, const Vec4* c, const Vec4* d, int32_t e,
                             int32_t f, int32_t g, float h, Vec4* out, Vec4* out2, Vec4* out3, Vec4* out4)
{
    constexpr float kShare = 0.1f; // 0x3DCCCCD0
    constexpr float kRest = 0.9f;
    const Vec4 rotation = vehicle->rotation;
    float throttle = this->throttle;
    if (!g)
    {
        const float most = vehicle->fuelShare;
        throttle = throttle > 0.0f ? std::min(throttle, most) : std::max(throttle, -most);
    }
    *out = BlockMath::Add(Quat_Rotate(rotation, BlockMath::Add(Quat_Rotate(*c, *a), *d)), vehicle->position);
    *out3 = kZero;
    *out4 = kZero;
    if (e && f)
    {
        *out2 = Quat_Rotate(rotation, Quat_Rotate(*c, *b));
        return throttle;
    }

    const float strength = !f && h != 0.0f ? std::fabs(throttle) * h : throttle;
    const Vec4 push = Quat_Rotate(rotation, Quat_Rotate(*c, BlockMath::Scale(*b, strength)));
    if (Vehicle_CountPlaces(vehicle, 2, 0, 0))
    {
        *out3 = BlockMath::Scale(push, kRest);
        *out2 = BlockMath::Scale(push, kShare);
    }
    else
    {
        *out2 = push;
    }
    return throttle;
}

// 0x825E6E68
void VehicleEngineListener::AdjustForces(void* body, const Matrix44* transform, RigidBodyProbe* probe, float deltaTime)
{
    constexpr float kKept = 0.9f; // unk_821688E0
    steeredInAir = 0;
    if (!isEnabled)
        return;
    const float scale = dragScale;
    if (InlineArray* const list = probe->GetImpulseList(1))
        ProbeImpulse_ScaleList(list, scale);
    if (cushionCount > 0)
        VehicleEngineListener_TurnWithHoverCushions(this, body, transform, probe, deltaTime);
    if (!isOffGround)
        return;
    if (dampsTurn)
    {
        probe->dampsSpin = 1;
        const float kept = Frame_KeepOver(kKept, deltaTime, kXboxStepRate);
        probe->spinScale = Vec4{probe->spinScale.x * kept, probe->spinScale.y * kept, probe->spinScale.z * kept, 0.0f};
    }
    if (balloonCount > 0)
        VehicleEngineListener_SteerWithBalloons(this, body, transform, probe, deltaTime);
}

// 0x825E6FA8. Pushes it along the way steered below 8 mph, turns its up to the world's, and turns it about it.
void VehicleEngineListener_SteerWithBalloons(VehicleEngineListener* listener, void* body, const Matrix44* transform, RigidBodyProbe* probe,
                                float deltaTime)
{
    constexpr float kPush = 500.0f;
    constexpr float kMostPushedSpeed = 8.0f;
    constexpr float kLeastTilt = 0.01f;
    constexpr float kUprightTurn = 7.0f;
    constexpr float kSteerTurn = 14.0f;
    if (!body)
        return;
    const float scale = Math_Remap(static_cast<float>(listener->balloonCount), 1.0f, 4.0f, 0.5f, 1.0f);
    const Vec4 steer{listener->cameraSteerX * scale * kPush, 0.0f, listener->cameraSteerZ * scale * kPush, 0.0f};
    const float length = BlockMath::Length3(steer);
    if (length > 0.0f)
    {
        const Vec4 way = Rotated(transform, Vec3_Normalize(steer));
        const float speed = BlockMath::Dot3(way, HavokRigidBody_LinearVelocity(body)) * kMphPerSpeed;
        if (speed < kMostPushedSpeed && listener->controlsWork)
        {
            const Vec4 push = BlockMath::Scale(way, length);
            RigidBodyProbe_AddLinearImpulse(probe, 3, -5, &push);
        }
    }

    const Vec4 axis = Vec3_Cross(Rotated(transform, g_axisY), g_axisY);
    const float tilt = BlockMath::Length3(axis);
    if (tilt > kLeastTilt)
    {
        const float mass = hkpRigidBody_getMass(HavokEntity_Motion(body));
        const Vec4 turn = BlockMath::Scale(axis, mass * kUprightTurn * deltaTime / tilt);
        RigidBodyProbe_AddAngularImpulse(probe, -1, &turn);
    }

    Matrix44 inertia{};
    HavokMotion_GetInertiaLocal(HavokEntity_Motion(body), &inertia);
    const Vec4 about{0.0f, listener->cameraSteerX * inertia.r[1].y * scale * kSteerTurn, 0.0f, 0.0f};
    const Vec4 turn = BlockMath::Scale(Rotated(transform, about), deltaTime);
    RigidBodyProbe_AddAngularImpulse(probe, -1, &turn);
    listener->steeredInAir = 1;
}

// 0x825E7308
void VehicleEngineListener_TurnWithHoverCushions(VehicleEngineListener* listener, void* body, const Matrix44* transform,
                                         RigidBodyProbe* probe, float deltaTime)
{
    constexpr float kTurn = 3.0f;
    constexpr float kMostTurn = 10000.0f;
    if (!body || listener->cushionCount <= 0)
        return;
    Matrix44 inertia{};
    HavokMotion_GetInertiaLocal(HavokEntity_Motion(body), &inertia);
    const Vec4 about{0.0f, std::min(listener->steerX * inertia.r[1].y * kTurn, kMostTurn), 0.0f, 0.0f};
    const Vec4 turn = BlockMath::Scale(Rotated(transform, about), deltaTime);
    RigidBodyProbe_AddAngularImpulse(probe, -1, &turn);
}
