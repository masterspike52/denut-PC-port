#include "game/vehicle_surfaces.h"

#include <cmath>

#include "game/vehicle_flight.h"

namespace
{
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

Vec4 Abs(const Vec4& v)
{
    return Vec4{std::fabs(v.x), std::fabs(v.y), std::fabs(v.z), std::fabs(v.w)};
}

float Dot3(const Vec4& a, const Vec4& b)
{
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

float Clamp(float v, float lo, float hi)
{
    if (v < lo)
        return lo;
    return v > hi ? hi : v;
}

// The inlined quaternion turn on all four lanes: 2((w*w - 0.5)v + (q.v)q + w(q x v)), the cross product reversed for
// the inverse turn.
Vec4 RotateLanes(const Vec4& q, const Vec4& v, bool inverse)
{
    const float k = q.w * q.w - 0.5f;
    const float d = Dot3(q, v);
    Vec4 cross{q.y * v.z - q.z * v.y, q.z * v.x - q.x * v.z, q.x * v.y - q.y * v.x, 0.0f};
    if (inverse)
        cross = Scale(cross, -1.0f);
    const Vec4 r = Add(Scale(cross, q.w), Add(Scale(q, d), Scale(v, k)));
    return Add(r, r);
}

// How a block surface's turned values spread over its two axes, turned back.
Vec4 Spread(const Vec4& q, const Vec4& values, const Vec4& a, const Vec4& b)
{
    const Vec4 r = RotateLanes(q, values, false);
    return Abs(RotateLanes(q, Add(Abs(Mul(r, a)), Abs(Mul(r, b))), true));
}
} // namespace

// ---- The thrust surface ----

// 0x825E4580
int32_t VehicleThrustSurface::FacesWrongWay(const VehicleFlight* flight)
{
    return Dot3(facing, flight->defaultUp) < -0.9f;
}

// 0x825E45C0
int32_t VehicleThrustSurface::UpdateForwardDirection(const VehicleFlight* flight, void*, const Matrix44*, Vec4*, Vec4*,
                                    float* most)
{
    *most = 1.0f;
    const Vec4 turned = RotateLanes(flight->inverseFrameRotation, facing, false);
    isUsed = std::fabs(turned.y) >= 0.001f;
    return 0;
}

// 0x825E4670
void VehicleThrustSurface::GetLiftDirection(const VehicleFlight* flight, void*, const Matrix44*, const Vec4* direction,
                                 Vec4* out, Vec4* out2, float* best)
{
    if (isUsed && std::fabs(push) > 0.1f)
    {
        const float facing = Clamp(Dot3(pushDirection, *direction), -1.0f, 1.0f);
        *out2 = pushesBackward ? Scale(pushDirection, -1.0f) : pushDirection;
        *out = flight->defaultUp;
        *best = -facing;
        return;
    }
    *out = Vec4{};
    *out2 = Vec4{};
    *best = 0.0f;
}

// 0x825E4740
void VehicleThrustSurface::AddTurnStrengths(void*, const VehicleFlightListener* controller, const Matrix44*, float* a, float* b,
                                 float* c, float* d, float* e)
{
    const float least = controller->flight->isFlying ? 0.1f : 0.0f;
    const float most = least > 1.0f ? least : 1.0f;
    float scale = push / strength * 0.1f;
    scale = scale - least >= 0.0f ? scale : least;
    scale = scale - most >= 0.0f ? most : scale;
    *a += pitchStrength * scale;
    *b += rollStrength * scale;
    *c += yawStrength * scale;
    *d += unk34 * scale;
    *e += unk38 * scale;
}

// 0x825E47F0
void VehicleThrustSurface::UpdateStepPush(float scale, float deltaTime)
{
    const float value = push * deltaTime;
    stepPush = value;
    if (isUsed)
        stepPush = value * scale;
}

// 0x825E4818
void VehicleThrustSurface::AddStepPush(Vec4*, Vec4* b, Vec4* c, float* d)
{
    *d += stepPush;
    Vec4 push = Scale(pushDirection, stepPush);
    if (pushesBackward)
        push = Scale(push, -1.0f);
    *b = Add(*b, push);
    *c = Add(*c, pushDirection);
}

// ---- The wing surface ----

// 0x825E5D18
int32_t VehicleWingSurface::FacesWrongWay(const VehicleFlight* flight)
{
    if (!isUsed)
        return 0;
    return Dot3(facing, flight->defaultForward) < 0.9f;
}

// 0x825E5D68
int32_t VehicleWingSurface::UpdateForwardDirection(const VehicleFlight*, void* body, const Matrix44* transform, Vec4* out,
                                    Vec4* out2, float* most)
{
    isUsed = 0;
    if (!canBeUsed)
        return 0;
    const Matrix44& m = *transform;
    const Vec4 point = Add(Add(Add(Scale(m.r[0], position.x), Scale(m.r[1], position.y)), Scale(m.r[2], position.z)), m.r[3]);
    Vec4 normal;
    hkVector4_setRotatedDir(&normal, transform, &facing);

    const Vec4 angular = HavokRigidBody_AngularVelocity(body);
    const Vec4 offset = Sub(point, HavokEntity_CenterOfMass(body));
    const Vec4 turn{angular.y * offset.z - angular.z * offset.y, angular.z * offset.x - angular.x * offset.z,
                    angular.x * offset.y - angular.y * offset.x, 0.0f};
    Vec4 velocity = Add(turn, HavokRigidBody_LinearVelocity(body));
    velocity.w = 0.0f;

    const float along = std::fabs(Dot3(velocity, normal));
    const float inverseLength = 1.0f / std::sqrt(Dot3(velocity, velocity));
    speedAlong = along - 0.001f >= 0.0f ? along : 0.001f;
    alignment = Clamp(std::fabs(Dot3(Scale(velocity, inverseLength), normal)), -1.0f, 1.0f);
    *out2 = normal;
    *out = facing;
    if (*most < alignment)
        *most = alignment;
    isUsed = 1;
    return 1;
}

// 0x825E5F48
void VehicleWingSurface::GetLiftDirection(const VehicleFlight*, void*, const Matrix44* transform, const Vec4* direction,
                                 Vec4* out, Vec4* out2, float* best)
{
    if (!isUsed)
        return;
    Vec4 world;
    hkVector4_setRotatedDir(&world, transform, &liftDirection);
    const float facing = std::fabs(Dot3(world, *direction));
    float value = Clamp(facing, 0.0f, 1.0f);
    if (facing <= 0.01f)
    {
        value = 0.0f;
        *out = Vec4{};
        *out2 = Vec4{};
        push = 0.0f;
    }
    else
    {
        *out2 = world;
        *out = liftDirection;
    }
    *best = value;
}

// 0x825E60A0
void VehicleWingSurface::AddTurnStrengths(void*, const VehicleFlightListener* controller, const Matrix44*, float* a, float* b,
                                 float* c, float* d, float* e)
{
    const VehicleFlight* const flight = controller->flight;
    if (!isUsed || flight->wingsDisagree)
        return;
    const float speed = speedAlong * 0.02f;
    speedScale = speed;
    const float least = flight->isFlying ? 1.0f : 0.4f;
    float scale = least;
    if (speed >= least)
        scale = speed > 1.0f ? 1.0f : speed;
    speedScale = scale;

    const Vec4 q = flight->frameRotation;
    axisStrength = Spread(q, Vec4{pitchStrength * scale, yawStrength * scale, rollStrength * scale, 0.0f}, facing, spanDirection);
    summedStrength = axisStrength;
    *a += summedStrength.x;
    *b += summedStrength.z;
    *c += summedStrength.y;
    const Vec4 rest = Spread(q, Vec4{unk34 * speedScale, unk38 * speedScale, 0.0f, 0.0f}, facing, spanDirection);
    *d += rest.x;
    *e += rest.y;
}

// 0x825E65A0
void VehicleWingSurface::UpdateStepPush(float scale, float deltaTime)
{
    stepPush = givesNoPush ? 0.0f : push * scale * deltaTime;
}

// 0x825E65D0
void VehicleWingSurface::AddStepPush(Vec4* a, Vec4*, Vec4*, float* d)
{
    *d *= 2.0f;
    *a = Add(Scale(pushDirection, stepPush), *a);
}

// 0x825E63C0
void VehicleWingSurface::UpdateFlapTargets(const VehicleFlightListener* controller, float a, float b, float c, float d)
{
    if (!hasFlaps)
        return;
    const VehicleFlight* const flight = controller->flight;
    if (VehicleFlight_IsFlyingUnderControl(flight))
    {
        secondFlapTarget = axisStrength.x <= 0.0f || b <= 0.0f ? 0.0f : a / b;
        firstFlapTarget = axisStrength.z <= 0.0f || d <= 0.0f ? 0.0f : c / d;
    }
    else
    {
        const VehicleFlightMode* const mode = flight->mode;
        float x = mode->pitchStick;
        if (x >= -0.1f && x <= 0.1f)
            x = 0.0f;
        float y = mode->rollStick;
        if (y >= -0.1f && y <= 0.1f)
            y = 0.0f;
        if (axisStrength.x > 0.0f)
            secondFlapTarget = x;
        else if (axisStrength.y > 0.0f)
            secondFlapTarget = y;
        if (axisStrength.z > 0.0f && axisStrength.y >= -0.1f && axisStrength.y < 0.1f)
            firstFlapTarget = y;
    }
    if (RotateLanes(flight->frameRotation, position, true).x > 0.0f)
        firstFlapTarget = -firstFlapTarget;
}

// 0x825E6610
void VehicleWingSurface::ClearStepState()
{
    push = 0.0f;
    alignment = 0.0f;
    speedAlong = 0.0f;
}
