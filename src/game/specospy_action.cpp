#include "game/specospy_action.h"

#include <cmath>
#include <cstring>

#include "core/thread_context.h"
#include "game/actuator.h"
#include "game/avatars_showdown_town_util.h"
#include "game/entity_math.h"

using showdown_town::kUnitY;
using showdown_town::Vec4_Add;
using showdown_town::Vec4_AddScaled;
using showdown_town::Vec4_Dot3;
using showdown_town::Vec4_Length3;
using showdown_town::Vec4_Scaled;
using showdown_town::Vec4_Sub;

namespace
{
constexpr int32_t kActionMemoryClass = 41;
constexpr uint8_t kMotionKeyframed = 6;
constexpr uint8_t kMotionFixed = 7;
constexpr Vec4 kZero = {0.0f, 0.0f, 0.0f, 0.0f};
constexpr float kAirDensity = 1.3f;
constexpr float kWaterDensity = 60.0f;
constexpr float kNoWater = -100000.0f;
constexpr float kFramesPerSecond = 60.0f;
constexpr float kDegrees = 57.29578f;
constexpr float kMostBankRoll = 35.0f; // flt_82DA28A0
constexpr float kLeastTilt = 0.01f;
constexpr float kTwoPi = 6.2831855f;
constexpr float kThirdOfPi = 1.0471976f;
constexpr int32_t kStepsWithoutInput = 4;

float Mass(void* body)
{
    return hkpRigidBody_getMass(HavokEntity_Motion(body));
}

float SignedSquare(float value)
{
    return std::fabs(value) * value;
}
} // namespace

// 0x82339858
void SpecospyParams_InitDefaults(void* params)
{
    auto* const p = static_cast<SpecospyParams*>(params);
    p->forwardForce = 1200.0f;
    p->sideForce = 800.0f;
    p->upForce = 800.0f;
    p->worldUpForce = 80.0f;
    p->liftsAlongWorldUp = 0;
    p->strafesAlongWorldUp = 0;
    p->yawsAroundWorldUp = 0;
    p->pitchesAroundWorldX = 0;
    p->levelsOnlyUnsteered = 1;
    p->yawTorque = 25.0f;
    p->pitchTorque = 25.0f;
    p->bankTorque = 1.0f;
    p->levelTorque = 12.0f;
    p->rollTorque = 80.0f;
    p->worldYawTorque = 0.0f;
    p->linearDrag = 30.0f;
    p->quadraticDrag = 1.0f;
    p->keptSideSpeed = 0.975f;
    p->coastBraking = 1.0f;
    p->fastSpin = 2.1f;
    p->keptSpin = 0.96f;
    p->keptFastSpin = 0.74f;
    p->inertia = 0.0f;
    p->weightsHeld = 1.0f;
    p->keptVerticalSpeed = 1.0f;
    p->scalesByMass = 0;
    p->pitchesByVelocity = 0;
    p->yawsByVelocity = 0;
    p->banksByVelocity = 0;
    p->keptPitchSpeed = 0.96f;
    p->keptYawSpeed = 0.96f;
    p->keptBankSpeed = 0.96f;
    p->dragsQuadraticallyInY = 0;
    p->stillSpeed = 0.5f;
    p->stillSpin = 0.1f;
    p->bobRate = 0.33f;
    p->stillnessRiseRate = 0.5f;
    p->stillnessFallRate = 3.0f;
    p->bobSize = 0.0f;
    p->hoversOnlyOutOfWater = 1;
    p->floatRadius = 0.6205f;
    p->floatMass = 0.0f;
    p->floatsByCentre = 0;
}

// 0x82339708
SpecospyAction::SpecospyAction(void* body, GameWorld* world) : SpecospyActionBase(body, 0)
{
    std::memset(specospyParams, 0, sizeof(specospyParams)); // the Xbox leaves ignoresWater unset
    SpecospyParams_InitDefaults(specospyParams);
    firstInertia = Matrix44{};
    HavokMotion_GetInertiaLocal(HavokEntity_Motion(body), &firstInertia);
    gameWorld = world;
    holdsWeight = 1;
    throttle = 0.0f;
    strafe = 0.0f;
    lift = 0.0f;
    yaw = 0.0f;
    pitch = 0.0f;
    roll = 0.0f;
    worldYaw = 0.0f;
    worldLift = 0.0f;
    lastYaw = 0.0f;
    lastPitch = 0.0f;
    lastRoll = 0.0f;
    lastWorldYaw = 0.0f;
    stillness = 0.0f;
    bobPhase = 0.0f;
    pitchSpeed = 0.0f;
    yawSpeed = 0.0f;
    bankSpeed = 0.0f;
    addedAngularVelocity = kZero;
    buoyancyPoint = kZero;
    waterState = 0;
    submergedVolume = 0.0f;
    totalVolume = 1.0f;
    waterHeight = 0.0f;
    waterPlane = kUnitY;
    waterCurrent = kZero;
    density = kAirDensity;
    hasInput = 0;
    stepsWithoutInput = 0;
    startsFlying = 1; // the Xbox sets it only when the fresh memory's isFlying isn't 1
    teleports = 0;
    isFlying = 1;
    name = "Specospy (ACTIVE)";
}

void SpecospyAction::operator delete(void* p, std::size_t size)
{
    hkThreadMemory_deallocateChunk(t_havokThreadMemory, p, static_cast<int32_t>(size), kActionMemoryClass);
}

const SpecospyParams& SpecospyAction::Params() const
{
    return *reinterpret_cast<const SpecospyParams*>(specospyParams);
}

// 0x82339998
// The Xbox wraps this in the Havok monitor's "TtSpec-O-Spy" timer.
void SpecospyAction::ApplyAction(const HavokStepInfo* step)
{
    void* const body = entity;
    const SpecospyParams& p = Params();
    const uint8_t type = HavokEntity_MotionType(body);
    if (startsFlying && type != kMotionFixed && type != kMotionKeyframed)
    {
        hkpRigidBody_setInertiaLocal(body, &firstInertia);
        startsFlying = 0;
    }
    if (!isFlying || type == kMotionKeyframed)
        return;

    if (teleports)
    {
        hkpRigidBody_setPosition(body, &teleportPosition);
        hkpRigidBody_setRotation(body, &teleportRotation);
        hkpRigidBody_setLinearVelocity(body, &kZero);
        hkpRigidBody_setAngularVelocity(body, &kZero);
        teleports = 0;
    }
    const bool byVelocity = p.pitchesByVelocity || p.yawsByVelocity || p.banksByVelocity;
    if (byVelocity)
    {
        const Vec4 rest = Vec4_Sub(HavokRigidBody_AngularVelocity(body), addedAngularVelocity);
        hkpRigidBody_setAngularVelocity(body, &rest);
    }

    const float dt = step->deltaTime;
    const float speed = Vec4_Length3(HavokRigidBody_LinearVelocity(body));
    const float spin = Vec4_Length3(HavokRigidBody_AngularVelocity(body));
    const Matrix44 transform = HavokRigidBody_Transform(body);
    const Vec4 right = transform.r[0];
    const Vec4 up = transform.r[1];
    const Vec4 forward = transform.r[2];

    // Falling to 0 wraps to 1, as the Xbox's does.
    float still;
    if (speed >= p.stillSpeed || spin >= p.stillSpin)
    {
        still = stillness - p.stillnessFallRate * dt;
        if (!(still > 0.0f))
            still = 1.0f;
    }
    else
    {
        still = stillness + p.stillnessRiseRate * dt;
        if (!(still < 1.0f))
            still = 1.0f;
    }
    stillness = still;
    bobPhase += p.bobRate * dt;
    if (bobPhase > 1.0f)
        bobPhase -= 1.0f;

    const float scale = p.scalesByMass ? Mass(body) : 1.0f;
    const auto push = [&](const Vec4& direction, float size)
    {
        const Vec4 force = Vec4_Scaled(direction, size);
        HavokRigidBody_ApplyForce(body, dt, &force);
    };
    const auto turn = [&](const Vec4& axis, float size)
    {
        const Vec4 torque = Vec4_Scaled(axis, size);
        HavokRigidBody_ApplyTorque(body, dt, &torque);
    };
    if (throttle != 0.0f)
        push(forward, p.forwardForce * throttle * scale);
    if (strafe != 0.0f)
        push(p.strafesAlongWorldUp ? g_axisY : right, p.sideForce * strafe * scale);
    if (this->lift != 0.0f)
        push(p.liftsAlongWorldUp ? g_axisY : up, p.upForce * this->lift * scale);
    if (worldLift != 0.0f)
        push(g_axisY, p.worldUpForce * worldLift * scale);

    lastYaw = yaw;
    if (yaw != 0.0f)
    {
        if (!p.yawsByVelocity)
            turn(p.yawsAroundWorldUp ? g_axisY : up, p.yawTorque * yaw * scale);
        if (!p.banksByVelocity)
        {
            float angles[3];
            Entity_GetWorldAngles(static_cast<Entity*>(HavokEntity_UserData(body)), angles);
            if (std::fabs(angles[2] * kDegrees) < kMostBankRoll)
                turn(forward, -(p.bankTorque * yaw * scale));
        }
    }
    lastPitch = pitch;
    if (pitch != 0.0f && !p.pitchesByVelocity)
        turn(p.pitchesAroundWorldX ? g_axisX : right, p.pitchTorque * pitch * scale);
    lastRoll = roll;
    if (roll != 0.0f)
        turn(forward, p.rollTorque * roll * scale);
    lastWorldYaw = worldYaw;
    if (worldYaw != 0.0f)
        turn(g_axisY, p.worldYawTorque * worldYaw * scale);

    Matrix44 inertia = {};
    HavokMotion_GetInertiaLocal(HavokEntity_Motion(body), &inertia);
    inertia.r[0].x = p.inertia;
    inertia.r[1].y = p.inertia;
    inertia.r[2].z = p.inertia;
    if (p.inertia != 0.0f)
        hkpRigidBody_setInertiaLocal(body, &inertia);

    const Vec4 tilt = Vec3_Cross(up, kUnitY);
    const float tiltSize = Vec4_Length3(tilt);
    if ((!p.levelsOnlyUnsteered || (yaw == 0.0f && pitch == 0.0f)) && tiltSize > kLeastTilt)
        turn(tilt, p.levelTorque / tiltSize * scale);

    float density = kAirDensity;
    if (!p.ignoresWater)
        UpdateSubmergedVolume();
    if (submergedVolume > 0.0f)
    {
        const float under = submergedVolume / totalVolume;
        density = this->density * under + (1.0f - under) * kAirDensity;
        if (p.hoversOnlyOutOfWater)
            holdsWeight = 0;
    }
    else if (p.hoversOnlyOutOfWater)
    {
        holdsWeight = 1;
    }

    const float linear = -(p.linearDrag * density);
    const float quadratic = p.quadraticDrag * density * -0.5f;
    const Vec4 velocity = HavokRigidBody_LinearVelocity(body);
    const bool linearWins = std::fabs(linear) > std::fabs(speed * quadratic);
    Vec4 drag = kZero;
    if (p.dragsQuadraticallyInY && throttle == 0.0f && linearWins)
        drag = Vec4{velocity.x * linear, SignedSquare(velocity.y) * quadratic, velocity.z * linear, 0.0f};
    else if (!p.dragsQuadraticallyInY && throttle == 0.0f && strafe == 0.0f && this->lift == 0.0f && linearWins)
        drag = Vec4{velocity.x * linear, velocity.y * linear, velocity.z * linear, 0.0f};
    else
        drag = Vec4{SignedSquare(velocity.x) * quadratic, SignedSquare(velocity.y) * quadratic,
                    SignedSquare(velocity.z) * quadratic, 0.0f};
    HavokRigidBody_ApplyForce(body, dt, &drag);

    const float frames = dt * kFramesPerSecond;
    if (p.keptSideSpeed < 1.0f)
    {
        const Vec4 now = HavokRigidBody_LinearVelocity(body);
        Vec4 side = Vec4_AddScaled(now, forward, -Vec4_Dot3(now, forward));
        if (p.keptVerticalSpeed != 1.0f)
        {
            const Vec4 vertical = {0.0f, side.y, 0.0f, 0.0f};
            push(vertical, -(Mass(body) / dt * (1.0f - std::pow(p.keptVerticalSpeed, frames))));
            side.y = 0.0f;
        }
        push(side, -(Mass(body) / dt * (1.0f - std::pow(p.keptSideSpeed, frames))));
    }
    if (p.coastBraking != 0.0f && throttle == 0.0f)
    {
        const Vec4 along = Vec4_Scaled(forward, Vec4_Dot3(HavokRigidBody_LinearVelocity(body), forward));
        push(along, -(Mass(body) / dt * (1.0f - std::pow(1.0f - p.coastBraking, frames))));
    }
    const float keptSpin = spin >= p.fastSpin ? p.keptFastSpin : p.keptSpin;
    if (keptSpin != 0.0f)
    {
        const Vec4 slowed = Vec4_Scaled(HavokRigidBody_AngularVelocity(body), std::pow(keptSpin, frames));
        hkpRigidBody_setAngularVelocity(body, &slowed);
    }

    if (byVelocity)
    {
        addedAngularVelocity = kZero;
        if (p.pitchesByVelocity)
        {
            pitchSpeed = (pitchSpeed + p.pitchTorque * dt * pitch) * std::pow(p.keptPitchSpeed, frames);
            addedAngularVelocity = Vec4_AddScaled(addedAngularVelocity, p.pitchesAroundWorldX ? g_axisX : right, pitchSpeed);
        }
        if (p.yawsByVelocity)
        {
            yawSpeed = (yawSpeed + p.yawTorque * dt * yaw) * std::pow(p.keptYawSpeed, frames);
            addedAngularVelocity = Vec4_AddScaled(addedAngularVelocity, p.yawsAroundWorldUp ? g_axisY : up, yawSpeed);
        }
        if (p.banksByVelocity)
        {
            bankSpeed = (bankSpeed - p.bankTorque * dt * yaw) * std::pow(p.keptBankSpeed, frames);
            addedAngularVelocity = Vec4_AddScaled(addedAngularVelocity, forward, bankSpeed);
        }
        const Vec4 whole = Vec4_Add(HavokRigidBody_AngularVelocity(body), addedAngularVelocity);
        hkpRigidBody_setAngularVelocity(body, &whole);
    }

    const Vec4 gravity = HavokWorld_Gravity(HavokEntity_World(body));
    if (!holdsWeight && !p.ignoresWater && submergedVolume > 0.0f && p.floatMass > 0.0f)
    {
        const Vec4 impulse = Vec4_Scaled(gravity, -(this->density * submergedVolume * dt));
        if (p.floatsByCentre)
        {
            hkpRigidBody_applyLinearImpulse(body, &impulse);
        }
        else
        {
            hkpEntity_Activate(body);
            HavokMotion_ApplyPointImpulse(HavokEntity_Motion(body), &impulse, &buoyancyPoint);
        }
        const float missing = p.floatMass - Mass(body);
        if (missing != 0.0f)
            push(gravity, missing);
    }
    if (holdsWeight)
    {
        const float lift = (1.0f - p.bobSize * std::sin(bobPhase * kTwoPi)) * p.weightsHeld;
        push(gravity, -(Mass(body) * lift));
    }

    if (!hasInput && ++stepsWithoutInput > kStepsWithoutInput)
    {
        throttle = 0.0f;
        strafe = 0.0f;
        this->lift = 0.0f;
        yaw = 0.0f;
        pitch = 0.0f;
        roll = 0.0f;
        worldYaw = 0.0f;
        worldLift = 0.0f;
    }
    hasInput = 0;
}

// 0x8233A8C8
void SpecospyAction::UpdateSubmergedVolume()
{
    const Vec4 position = HavokEntity_CenterOfMass(entity);
    Vec4 normal = kUnitY;
    if (!gameWorld || !World_GetWaterAt(gameWorld, &position, &waterHeight, &normal, &waterCurrent, nullptr))
    {
        waterCurrent = kZero;
        waterHeight = kNoWater;
    }
    density = kWaterDensity;
    waterPlane = Vec4{normal.x, normal.y, normal.z, -Vec4_Dot3(normal, position)};
    buoyancyPoint = position;

    const float radius = Params().floatRadius;
    const float bottom = position.y - radius;
    if (bottom >= waterHeight)
    {
        submergedVolume = 0.0f;
        waterState = 0;
        return;
    }
    if (radius + position.y <= waterHeight)
    {
        submergedVolume = totalVolume;
        waterState = 2;
        return;
    }
    // The cap of a ball under a plane, and that cap's centroid.
    const float height = waterHeight - bottom;
    const float rest = radius * 2.0f - height;
    waterState = 1;
    submergedVolume = (height * radius * 3.0f - height * height) * height * kThirdOfPi;
    buoyancyPoint = Vec4_AddScaled(buoyancyPoint, waterPlane, -(rest * rest * 3.0f / ((radius * 3.0f - height) * 4.0f)));
}
