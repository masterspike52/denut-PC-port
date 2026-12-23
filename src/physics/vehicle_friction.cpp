#include <cmath>
#include <cstddef>
#include <initializer_list>

#include "game/vehicle_physics.h"

// The two axles' friction: the description made once from the vehicle's shape, and the solver run on it each step.

namespace
{
constexpr float kTiny = 1.1920929e-7f;                  // flt_82000BC8, 2^-23
constexpr float kLeastSlip = 0.0001f;                   // flt_82000B24
constexpr float kMostBlend = 1.1f;                      // flt_82000B34 and flt_82055480
constexpr float kCurveStart = 0.0625f;                  // flt_82000B1C, 1 / 16
constexpr double kCurveExponent = 0.06666667014360428;  // dbl_82055478, 1 / 15
constexpr int32_t kCurveSize = 16;

// What the game fills, laid out as its own VehicleFrictionCinfo.
struct FrictionCinfo
{
    Vec4 axleCentres[2];    // 0x00, each axle's wheels' centre
    Vec4 centreOfMass;      // 0x20, the centre of mass
    Vec4 spinAxis;          // 0x30, the spin axis
    Vec4 forward;           // 0x40, forward
    Vec4 up;                // 0x50, up
    Vec4 inverseInertia[3]; // 0x60, the inverse inertia's columns
    float inverseMass;      // 0x90, the inverse mass
    float axleMassRadii[2]; // 0x94, per axle its wheels' masses times radii
    float axleRadii[2];     // 0x9C, and their radii
    float loadSharing;      // 0xA4, how much of the axles' load they share by the wheelbase
};
static_assert(offsetof(FrictionCinfo, inverseMass) == 0x90 && offsetof(FrictionCinfo, loadSharing) == 0xA4);

// An axle in the description, 100 bytes as on the Xbox.
struct AxleDescription
{
    float forwardCurve[kCurveSize]; // 0x00, what scales the forward impulse at each point of the curve; the last is 1
    float sideGrowth;       // 0x40, how much the sideways impulse's scale grows from a point to the next
    float sideStart;        // 0x44, that scale at the first point
    float wheelMass;        // 0x48, the wheels' masses times radii over their radius
    float inverseWheelMass; // 0x4C, one over it
    float wheelMassShare;   // 0x50, wheelMass times the chassis' inverse mass as the axle turns it
    float radius;           // 0x54, the radius
    float inverseRadius;    // 0x58, one over it
    float ownLoadShare;     // 0x5C, how much of its own load it bears
    float sharedLoadShare;  // 0x60, and of both axles'
};
static_assert(sizeof(AxleDescription) == 0x64);

struct FrictionDescription
{
    float wheelbase;   // 0x00, the wheelbase
    float inverseMass; // 0x04, the chassis' inverse mass
    AxleDescription axles[2]; // 0x08
    uint8_t unkD0[0xC];
};
static_assert(sizeof(FrictionDescription) == sizeof(HavokVehicleData::frictionDescription));

// The solver's input: VehicleInstance82115AAC from its axles on, member for member.
struct FrictionInput
{
    VehicleAxleFriction axles[2]; // 0x00
    float slipResetSpeed;         // 0xC0, the forward speed past which the slip kept is dropped
    uint8_t unkC4[0xC];
    HavokVelocityAccumulator chassis;      // 0xD0, the chassis', which it writes
    HavokVelocityAccumulator chassisMoved; // 0x150, the chassis' as it moved over the last step
};

// An axle's nine floats of the vehicle's status, kept between steps.
struct AxleStatus
{
    float forwardSlide;      // 0x00, how fast the axle slides forward
    float sideSlide;         // 0x04, and sideways
    float limitLoss;         // 0x08, how much the friction limit took, 0 while it grips
    float sideForce;         // 0x0C, the sideways force
    float forwardImpulse;    // 0x10, the forward impulse, which the next step applies
    float sideSlip;          // 0x14, the sideways slip it still has to take back
    float forwardSlip;       // 0x18, and the forward one
    float sideLimitShare;    // 0x1C, the last sideways impulse over its limit
    float forwardLimitShare; // 0x20, and the forward one
};
static_assert(sizeof(AxleStatus) == 0x24);

// An axle as it's solved, 160 bytes on the Xbox.
struct AxleSolver
{
    Vec4 forward;                   // 0x00, forward
    Vec4 forwardOnChassis;          // 0x10, its angular part on the chassis
    Vec4 forwardOnGround;           // 0x20, and on the ground
    Vec4 side;                      // 0x30, sideways
    Vec4 sideOnChassis;             // 0x40, its angular part on the chassis
    Vec4 sideOnGround;              // 0x50, and on the ground
    float forwardVelocity;          // 0x60, the forward velocity
    float wantedForwardVelocity;    // 0x64, the forward velocity wanted
    float sideVelocity;             // 0x68, the sideways velocity to take away
    float load;                     // 0x6C, the load
    float sideMass;                 // 0x70, the sideways effective mass
    float inverseSideMass;          // 0x74, one over it
    float forwardMass;              // 0x78, the forward effective mass with the wheels'
    float inverseForwardMass;       // 0x7C, one over it
    float forwardImpulse;           // 0x80, the forward impulse
    float sideImpulse;              // 0x84, the sideways impulse
    float maxForwardImpulse;        // 0x88, the most of the forward one
    float maxSideImpulse;           // 0x8C, and of the sideways one
    float inverseMaxForwardImpulse; // 0x90, one over maxForwardImpulse
    float inverseMaxSideImpulse;    // 0x94, one over maxSideImpulse
    float forwardImpulseLost;       // 0x98, how much the limit took off the forward impulse
};

float Dot3(const Vec4& a, const Vec4& b)
{
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

Vec4 Sub(const Vec4& a, const Vec4& b)
{
    return Vec4{a.x - b.x, a.y - b.y, a.z - b.z, 0.0f};
}

// Adds v, scaled lane by lane and then by s, to sum's xyz.
void AddScaled(Vec4& sum, const Vec4& v, const Vec4& scale, float s)
{
    sum.x += v.x * scale.x * s;
    sum.y += v.y * scale.y * s;
    sum.z += v.z * scale.z * s;
}

Vec4 SplatW(const Vec4& v)
{
    return Vec4{v.w, v.w, v.w, v.w};
}

// a, b and the scale multiplied and summed over xyz.
float Dot3Scaled(const Vec4& a, const Vec4& b, const Vec4& scale)
{
    return a.x * b.x * scale.x + a.y * b.y * scale.y + a.z * b.z * scale.z;
}

// A world vector in the accumulator's space.
Vec4 IntoSpace(const HavokVelocityAccumulator& body, const Vec4& v)
{
    if (body.isIdentity)
        return v;
    const Vec4* const m = body.rotation;
    return Vec4{m[0].x * v.x + m[1].x * v.y + m[2].x * v.z, m[0].y * v.x + m[1].y * v.y + m[2].y * v.z,
                m[0].z * v.x + m[1].z * v.y + m[2].z * v.z, 0.0f};
}

// One over the effective mass along a direction whose angular parts are a and b.
float InverseMass(const HavokVelocityAccumulator& chassis, const HavokVelocityAccumulator& ground, const Vec4& a,
                  const Vec4& b)
{
    return Dot3Scaled(a, a, chassis.inverseInertiaAndMass) + Dot3Scaled(b, b, ground.inverseInertiaAndMass) + (chassis.inverseInertiaAndMass.w + ground.inverseInertiaAndMass.w);
}

// How fast the chassis moves along a direction against the ground.
float RelativeVelocity(const HavokVelocityAccumulator& chassis, const HavokVelocityAccumulator& ground,
                       const Vec4& direction, const Vec4& a, const Vec4& b)
{
    return Dot3(chassis.angularVelocity, a) + Dot3(ground.angularVelocity, b) + Dot3(Sub(chassis.linearVelocity, ground.linearVelocity), direction);
}

void ApplyImpulse(HavokVelocityAccumulator& chassis, HavokVelocityAccumulator& ground, const Vec4& direction,
                  const Vec4& a, const Vec4& b, float impulse)
{
    AddScaled(chassis.linearVelocity, direction, SplatW(chassis.inverseInertiaAndMass), impulse);
    AddScaled(chassis.angularVelocity, a, chassis.inverseInertiaAndMass, impulse);
    AddScaled(ground.angularVelocity, b, ground.inverseInertiaAndMass, impulse);
    AddScaled(ground.linearVelocity, direction, SplatW(ground.inverseInertiaAndMass), -impulse);
}

// fsel's way of holding a value in 0 to most, which lets a NaN through.
float HoldPositive(float value, float most)
{
    const float held = value - most >= 0.0f ? most : value;
    return -held >= 0.0f ? 0.0f : held;
}

float HoldBlend(float value)
{
    if (value < -kMostBlend)
        return -kMostBlend;
    return value > kMostBlend ? kMostBlend : value;
}

// How much of a slip the step can take up, at least kLeastSlip; 1 for all of it.
float SlipScale(float slip, float most)
{
    const float positive = slip >= 0.0f ? slip : 0.0f;
    const float scale = most < positive ? most / positive : 1.0f;
    return kLeastSlip - scale >= 0.0f ? kLeastSlip : scale;
}

// 0x8295B458. Brings an axle's impulses back onto its friction curve when they're past it, blending between the two
// points of the curve the limit falls between.
void Class82115AAC_util_helper(AxleSolver& axle, const AxleDescription& description, AxleStatus& status)
{
    const float side = axle.inverseMaxSideImpulse * axle.sideImpulse;
    const float forward = axle.inverseMaxForwardImpulse * axle.forwardImpulse;
    status.sideLimitShare = side;
    status.forwardLimitShare = forward;
    if (forward * forward + side * side < 1.0f)
    {
        axle.forwardImpulseLost = 0.0f;
        return;
    }

    float sideNow = description.sideStart * side;
    float forwardNow = description.forwardCurve[0] * forward;
    float sideLast = 0.0f;
    float forwardLast = 0.0f;
    float lengthLast = 0.0f;
    float lengthNow = forwardNow * forwardNow + sideNow * sideNow;
    for (int32_t i = 1; !(lengthNow > 1.0f) && i < kCurveSize; ++i)
    {
        sideLast = sideNow;
        sideNow = description.sideGrowth * sideNow;
        forwardLast = forwardNow;
        forwardNow = description.forwardCurve[i] * forward;
        lengthLast = lengthNow;
        lengthNow = forwardNow * forwardNow + sideNow * sideNow;
    }

    const float over = std::sqrt(lengthNow) - 1.0f;
    const float under = std::sqrt(lengthLast) - 1.0f;
    float range = over - under;
    if (std::fabs(range) < kTiny)
        range = kTiny;
    const float inverse = 1.0f / range;
    const float shareNow = -(inverse * under);
    const float shareLast = inverse * over;
    const float sideShare = HoldBlend(shareLast * sideLast + shareNow * sideNow);
    const float forwardShare = HoldBlend(shareNow * forwardNow + shareLast * forwardLast);

    const float newForward = axle.maxForwardImpulse * forwardShare;
    const float newSide = axle.maxSideImpulse * sideShare;
    const float forwardLost = axle.forwardImpulse - newForward;
    const float sideLost = axle.sideImpulse - newSide;
    axle.forwardImpulse = newForward;
    axle.sideImpulse = newSide;
    axle.forwardImpulseLost = forwardLost;
    const float forwardWork = axle.inverseForwardMass * forwardLost * axle.maxForwardImpulse;
    const float sideWork = axle.inverseSideMass * axle.maxSideImpulse * sideLost;
    const float speed = axle.forwardVelocity * axle.forwardVelocity + axle.sideVelocity * axle.sideVelocity;
    status.limitLoss = std::sqrt(1.0f / speed * (sideWork * sideWork + forwardWork * forwardWork));
}
} // namespace

// 0x8295B1D0
void hkpVehicleData_util_8295B1D0(const void* cinfo, void* description)
{
    const FrictionCinfo& in = *static_cast<const FrictionCinfo*>(cinfo);
    FrictionDescription& out = *static_cast<FrictionDescription*>(description);
    out.inverseMass = in.inverseMass;
    const float along[2] = {Dot3(in.axleCentres[0], in.forward), Dot3(in.axleCentres[1], in.forward)};
    out.wheelbase = std::fabs(along[0] - along[1]);
    const float inverseBase = 1.0f / out.wheelbase;

    for (int32_t i = 0; i < 2; ++i)
    {
        AxleDescription& axle = out.axles[i];
        axle.radius = in.axleRadii[i];
        axle.inverseRadius = 1.0f / in.axleRadii[i];
        axle.wheelMass = in.axleMassRadii[i] * axle.inverseRadius;
        axle.inverseWheelMass = 1.0f / axle.wheelMass;
        axle.ownLoadShare = 1.0f - in.loadSharing;
        axle.sharedLoadShare = std::fabs(along[1 - i] * inverseBase) * in.loadSharing;

        // The point where the axle's wheels touch the ground, from the centre of mass.
        const float radius = in.axleRadii[i];
        const Vec4 arm{in.up.x * -radius + (in.axleCentres[i].x - in.centreOfMass.x),
                       in.up.y * -radius + (in.axleCentres[i].y - in.centreOfMass.y),
                       in.up.z * -radius + (in.axleCentres[i].z - in.centreOfMass.z), 0.0f};
        const Vec4 turn = Vec3_Cross(arm, in.spinAxis);
        const Vec4 turned{in.inverseInertia[0].x * turn.x + in.inverseInertia[1].x * turn.y + in.inverseInertia[2].x * turn.z,
                          in.inverseInertia[0].y * turn.x + in.inverseInertia[1].y * turn.y + in.inverseInertia[2].y * turn.z,
                          in.inverseInertia[0].z * turn.x + in.inverseInertia[1].z * turn.y + in.inverseInertia[2].z * turn.z, 0.0f};
        const float inverseMass = out.inverseMass + Dot3(turned, turn);

        axle.wheelMassShare = axle.wheelMass * inverseMass;
        float grip = axle.wheelMassShare * kCurveStart;
        axle.sideStart = grip;
        axle.sideGrowth = static_cast<float>(std::pow(static_cast<double>(1.0f / grip), kCurveExponent));
        const double exponent = 1.0f / axle.wheelMassShare;
        for (int32_t k = 0; k < kCurveSize - 1; ++k)
        {
            const float rest = static_cast<float>(std::pow(static_cast<double>(1.0f - grip), exponent));
            grip = axle.sideGrowth * grip;
            axle.forwardCurve[k] = 1.0f - rest;
        }
        axle.forwardCurve[kCurveSize - 1] = 1.0f;
    }
}

// 0x8295B630. The forward impulses it finds are applied by the next step, the sideways ones at once.
void Class82115AAC_util(const float* step, const void* description, void* axles, void* status)
{
    const float deltaTime = step[0];
    const FrictionDescription& data = *static_cast<const FrictionDescription*>(description);
    FrictionInput& input = *static_cast<FrictionInput*>(axles);
    AxleStatus* const kept = static_cast<AxleStatus*>(status);
    HavokVelocityAccumulator& chassis = input.chassis;
    AxleSolver solver[2] = {};

    for (int32_t i = 0; i < 2; ++i)
    {
        const VehicleAxleFriction& in = input.axles[i];
        const HavokVelocityAccumulator& ground = *in.ground;
        AxleSolver& axle = solver[i];
        const Vec4 armA = Sub(in.contactPoint, chassis.centreOfMass);
        const Vec4 armB = Sub(in.contactPoint, ground.centreOfMass);

        axle.forward = in.forwardDirection;
        axle.forwardOnChassis = IntoSpace(chassis, Vec3_Cross(armA, in.forwardDirection));
        axle.forwardOnGround = IntoSpace(ground, Vec3_Cross(in.forwardDirection, armB));
        axle.inverseForwardMass = data.axles[i].inverseWheelMass + (InverseMass(chassis, ground, axle.forwardOnChassis, axle.forwardOnGround) + kTiny);
        axle.forwardMass = 1.0f / axle.inverseForwardMass;

        axle.side = in.sideDirection;
        axle.sideOnChassis = IntoSpace(chassis, Vec3_Cross(armA, in.sideDirection));
        axle.sideOnGround = IntoSpace(ground, Vec3_Cross(in.sideDirection, armB));
        axle.inverseSideMass = InverseMass(chassis, ground, axle.sideOnChassis, axle.sideOnGround) + kTiny;
        axle.sideMass = 1.0f / axle.inverseSideMass;

        // What the last step left of the slip, as the bodies really moved.
        const HavokVelocityAccumulator& groundMoved = *in.movedGround;
        kept[i].sideSlip += RelativeVelocity(input.chassisMoved, groundMoved, axle.side, axle.sideOnChassis, axle.sideOnGround);
        kept[i].forwardSlip += RelativeVelocity(input.chassisMoved, groundMoved, axle.forward, axle.forwardOnChassis, axle.forwardOnGround);
    }

    // How much a sideways impulse at one axle moves the other.
    const HavokVelocityAccumulator* const ground0 = input.axles[0].ground;
    const float across = Dot3(solver[0].side, solver[1].side);
    float coupling = Dot3Scaled(solver[0].sideOnChassis, solver[1].sideOnChassis, chassis.inverseInertiaAndMass) + chassis.inverseInertiaAndMass.w * across;
    if (ground0 == input.axles[1].ground)
        coupling += Dot3Scaled(solver[0].sideOnGround, solver[1].sideOnGround, ground0->inverseInertiaAndMass) + ground0->inverseInertiaAndMass.w * across;

    for (int32_t i = 0; i < 2; ++i)
    {
        const AxleSolver& axle = solver[i];
        if (kept[i].forwardImpulse != 0.0f)
            ApplyImpulse(chassis, *input.axles[i].ground, axle.forward, axle.forwardOnChassis, axle.forwardOnGround, kept[i].forwardImpulse);
    }

    const float loads[2] = {input.axles[0].suspensionForce, input.axles[1].suspensionForce};
    for (int32_t i = 0; i < 2; ++i)
    {
        const VehicleAxleFriction& in = input.axles[i];
        AxleSolver& axle = solver[i];
        AxleStatus& own = kept[i];
        own.limitLoss = 0.0f;
        axle.load = data.axles[i].sharedLoadShare * (loads[1] + loads[0]) + data.axles[i].ownLoadShare * loads[i];

        axle.forwardVelocity = RelativeVelocity(chassis, *in.ground, axle.forward, axle.forwardOnChassis, axle.forwardOnGround);
        axle.sideVelocity = own.sideSlip * 0.25f + RelativeVelocity(chassis, *in.ground, axle.side, axle.sideOnChassis, axle.sideOnGround);
        const float push = std::fabs(axle.load) * deltaTime;

        float torque = in.wheelForce;
        float slide;
        if (in.isFixed)
        {
            // The handbrake holds the wheels: the axle is stopped as far as the friction goes.
            slide = -axle.forwardVelocity;
            const float most = in.friction * axle.inverseForwardMass * push;
            float take = (own.forwardSlip * 0.5f + axle.forwardVelocity) * (axle.sideMass * axle.inverseForwardMass) * 0.5f;
            if (std::fabs(take) > most)
                take = take > 0.0f ? most : -most;
            axle.wantedForwardVelocity = slide - take;
            torque = 0.0f;
        }
        else
        {
            own.forwardSlip = 0.0f;
            slide = own.forwardSlide;
            axle.wantedForwardVelocity = slide;
        }

        float friction = in.friction;
        if (in.viscosity != 0.0f)
        {
            const float slip = std::sqrt(slide * slide + axle.sideVelocity * axle.sideVelocity);
            friction = HoldPositive(slip * in.viscosity + friction, in.maxFriction);
        }
        const float most = friction * push;
        axle.maxForwardImpulse = most;
        axle.maxSideImpulse = most;
        axle.forwardImpulse = axle.forwardMass * axle.wantedForwardVelocity + deltaTime * torque;
        axle.inverseMaxForwardImpulse = 1.0f / (most + kTiny);
        axle.inverseMaxSideImpulse = axle.inverseMaxForwardImpulse;
    }

    // The axles' sideways system, softened by the slip their wheels are given.
    float side0 = solver[0].inverseSideMass;
    float side1 = solver[1].inverseSideMass;
    float coupling01 = coupling;
    float coupling10 = coupling;
    const float slip0 = input.axles[0].slip;
    const float slip1 = input.axles[1].slip;
    if (slip0 + slip1 > 0.0f)
    {
        const float most = deltaTime * ((std::fabs(loads[0]) + std::fabs(loads[1])) * data.inverseMass);
        const float scale0 = SlipScale(slip0, most);
        const float scale1 = SlipScale(slip1, most);
        solver[0].sideMass *= scale0;
        solver[0].inverseSideMass /= scale0;
        solver[1].sideMass *= scale1;
        solver[1].inverseSideMass /= scale1;
        const float both = std::sqrt(scale1 * scale0);
        side0 = scale0 * side0;
        side1 = both * side1;
        coupling10 = scale1 * coupling;
        coupling01 = both * coupling;
    }

    // The Xbox tests the determinant's square for being negative, which it never is.
    const float inverse = 1.0f / (side1 * side0 - coupling10 * coupling01);
    const float error0 = solver[0].sideVelocity;
    const float error1 = solver[1].sideVelocity;
    solver[0].sideImpulse = -(error1 * -(inverse * coupling10) + error0 * (inverse * side1));
    solver[1].sideImpulse = -(inverse * side0 * error1 + -(inverse * coupling01) * error0);

    const auto pastLimit = [](const AxleSolver& axle) {
        const float forward = axle.inverseMaxForwardImpulse * axle.forwardImpulse;
        const float side = axle.inverseMaxSideImpulse * axle.sideImpulse;
        return side * side + forward * forward;
    };
    const float past0 = pastLimit(solver[0]);
    const float past1 = pastLimit(solver[1]);
    if (!(std::fabs(solver[0].forwardVelocity) < input.slipResetSpeed))
    {
        for (int32_t i = 0; i < 2; ++i)
        {
            kept[i].sideSlip = 0.0f;
            kept[i].forwardSlip = 0.0f;
        }
    }

    if (past0 > 1.0f || past1 > 1.0f)
    {
        if (past0 > 1.0f)
        {
            const float scale = 1.0f / past0;
            kept[0].sideSlip *= scale;
            kept[0].forwardSlip *= scale;
        }
        if (past1 > 1.0f)
        {
            const float scale = 1.0f / past1;
            kept[1].sideSlip *= scale;
            kept[1].forwardSlip *= scale;
        }

        // The axle further past its limit goes first; what it can't hold moves the other. The Xbox adds the second's
        // own impulse to the second's velocity as well, which only its status sees.
        const int32_t second = past0 > past1 ? 1 : 0;
        for (const int32_t i : {1 - second, second})
        {
            AxleSolver& axle = solver[i];
            axle.sideImpulse = -(axle.sideMass * axle.sideVelocity);
            Class82115AAC_util_helper(axle, data.axles[i], kept[i]);
            solver[second].sideVelocity += axle.sideImpulse * coupling01;
        }
        for (int32_t i = 0; i < 2; ++i)
        {
            kept[i].forwardSlide = solver[i].inverseForwardMass * solver[i].forwardImpulseLost;
            kept[i].sideSlide = solver[i].sideVelocity;
        }
    }
    else
    {
        for (int32_t i = 0; i < 2; ++i)
        {
            kept[i].forwardSlide = 0.0f;
            kept[i].sideSlide = 0.0f;
        }
    }

    for (int32_t i = 0; i < 2; ++i)
    {
        const AxleSolver& axle = solver[i];
        kept[i].forwardImpulse = axle.forwardImpulse;
        kept[i].sideForce = step[1] * axle.sideImpulse;
        ApplyImpulse(chassis, *input.axles[i].ground, axle.side, axle.sideOnChassis, axle.sideOnGround, axle.sideImpulse);
    }
}
