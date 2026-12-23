#include "physics/constraints.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <new>

#include "core/frame_timer.h"
#include "physics/world.h"

#pragma warning(push, 0)
#include <Jolt/Physics/Constraints/DistanceConstraint.h>
#include <Jolt/Physics/Constraints/HingeConstraint.h>
#include <Jolt/Physics/Constraints/PointConstraint.h>
#include <Jolt/Physics/Constraints/SixDOFConstraint.h>
#include <Jolt/Physics/Constraints/SliderConstraint.h>
#pragma warning(pop)

namespace physics
{
namespace
{
using JPH::EMotorState;
using Turn = JPH::SixDOFConstraintSettings;

constexpr float kPi = JPH::JPH_PI;
constexpr float kNoLimit = 1.0e10f; // limits this far off are none
// Havok's solver: how much of a joint's error and of its velocity each of its iterations takes away.
constexpr float kSolverTau = 0.6f;
constexpr float kSolverDamping = 1.0f;
constexpr int32_t kSolverIterations = 4;

// Solves the constraint as if its bodies' inverse masses and inertias were scaled.
class ScaledConstraint final : public JPH::TwoBodyConstraint
{
public:
    JPH_OVERRIDE_NEW_DELETE

    ScaledConstraint(JPH::TwoBodyConstraint* inner, float factor1, float factor2)
        : JPH::TwoBodyConstraint(*inner->GetBody1(), *inner->GetBody2(), JPH::PointConstraintSettings()),
          m_inner(inner), m_factor1(factor1), m_factor2(factor2)
    {
    }

    JPH::EConstraintSubType GetSubType() const override { return JPH::EConstraintSubType::User1; }
    void NotifyShapeChanged(const JPH::BodyID& id, JPH::Vec3Arg moved) override
    {
        m_inner->NotifyShapeChanged(id, moved);
    }
    void ResetWarmStart() override { m_inner->ResetWarmStart(); }
    void SetupVelocityConstraint(float length) override
    {
        const Scale scale1(mBody1, m_factor1);
        const Scale scale2(mBody2, m_factor2);
        m_inner->SetupVelocityConstraint(length);
    }
    void WarmStartVelocityConstraint(float ratio) override
    {
        const Scale scale1(mBody1, m_factor1);
        const Scale scale2(mBody2, m_factor2);
        m_inner->WarmStartVelocityConstraint(ratio);
    }
    bool SolveVelocityConstraint(float length) override
    {
        const Scale scale1(mBody1, m_factor1);
        const Scale scale2(mBody2, m_factor2);
        return m_inner->SolveVelocityConstraint(length);
    }
    bool SolvePositionConstraint(float length, float baumgarte) override
    {
        const Scale scale1(mBody1, m_factor1);
        const Scale scale2(mBody2, m_factor2);
        return m_inner->SolvePositionConstraint(length, baumgarte);
    }
    JPH::Ref<JPH::ConstraintSettings> GetConstraintSettings() const override
    {
        return m_inner->GetConstraintSettings();
    }
    JPH::Mat44 GetConstraintToBody1Matrix() const override { return m_inner->GetConstraintToBody1Matrix(); }
    JPH::Mat44 GetConstraintToBody2Matrix() const override { return m_inner->GetConstraintToBody2Matrix(); }

private:
    // The body's inverse mass and inertia scaled for as long as it lives.
    class Scale
    {
    public:
        Scale(JPH::Body* body, float factor)
            : m_motion(body->IsDynamic() && factor != 1.0f ? body->GetMotionProperties() : nullptr)
        {
            if (!m_motion)
                return;
            m_mass = m_motion->GetInverseMass();
            m_inertia = m_motion->GetInverseInertiaDiagonal();
            m_motion->SetInverseMass(m_mass * factor);
            m_motion->SetInverseInertia(m_inertia * factor, m_motion->GetInertiaRotation());
        }
        ~Scale()
        {
            if (!m_motion)
                return;
            m_motion->SetInverseMass(m_mass);
            m_motion->SetInverseInertia(m_inertia, m_motion->GetInertiaRotation());
        }
        Scale(const Scale&) = delete;
        Scale& operator=(const Scale&) = delete;

    private:
        JPH::MotionProperties* m_motion;
        float m_mass = 0.0f;
        JPH::Vec3 m_inertia = JPH::Vec3::sZero();
    };

    JPH::Ref<JPH::TwoBodyConstraint> m_inner;
    float m_factor1;
    float m_factor2;
};

// ---- What the joints share ----

JPH::Vec3 FromMassCentre(const Vec4& pivot, const RigidBody& body)
{
    return ToJolt(pivot) - body.jolt->GetShape()->GetCenterOfMass();
}

// A data's frame, made square, from the body's mass centre.
struct Axes
{
    Axes(const Matrix44& frame, const RigidBody& body)
    {
        x = ToJolt(frame.r[0]).NormalizedOr(JPH::Vec3::sAxisX());
        y = ToJolt(frame.r[1]);
        y -= x * x.Dot(y);
        y = y.IsNearZero() ? x.GetNormalizedPerpendicular() : y.Normalized();
        z = x.Cross(y);
        pivot = FromMassCentre(frame.r[3], body);
    }

    JPH::Quat Rotation() const
    {
        return JPH::Mat44(JPH::Vec4(x, 0.0f), JPH::Vec4(y, 0.0f), JPH::Vec4(z, 0.0f), JPH::Vec4(0.0f, 0.0f, 0.0f, 1.0f))
            .GetQuaternion();
    }

    JPH::Vec3 x;
    JPH::Vec3 y;
    JPH::Vec3 z;
    JPH::Vec3 pivot;
};

// Keeps the value, telling whether it's another. The types have no padding.
template <typename T>
bool Follow(T* kept, const T& now)
{
    if (!std::memcmp(kept, &now, sizeof(T)))
        return false;
    *kept = now;
    return true;
}

struct Range
{
    float min = -FLT_MAX;
    float max = FLT_MAX;
};

Range RangeOf(const AxisLimit& limit)
{
    if (!limit.enabled || !(limit.min <= limit.max))
        return Range{};
    return Range{limit.min <= -kNoLimit ? -FLT_MAX : limit.min, limit.max >= kNoLimit ? FLT_MAX : limit.max};
}

Range WithinTurn(const Range& range)
{
    return Range{std::clamp(range.min, -kPi, kPi), std::clamp(range.max, -kPi, kPi)};
}

// A spring that takes away the shares of the velocity and of the error in one of the Xbox's steps.
JPH::SpringSettings Spring(float velocityShare, float errorShare)
{
    constexpr float kMost = 0.999f;
    const float gain = 1.0f / (1.0f - std::min(velocityShare, kMost));
    return JPH::SpringSettings(JPH::ESpringMode::MassNormalizedStiffnessAndDamping,
                               gain * errorShare * (kXboxStepRate * kXboxStepRate),
                               std::max(gain * (velocityShare - errorShare) * kXboxStepRate, 0.0f));
}

// What a motor does in a step, the error being how far on its target is.
struct Push
{
    EMotorState state = EMotorState::Off;
    float velocity = 0.0f;
    float error = 0.0f;
    float min = 0.0f;
    float max = 0.0f;
    JPH::SpringSettings spring;
};

Push PushOf(const ConstraintMotor* motor, float error, float length)
{
    Push push;
    if (!motor)
        return push;
    push.error = error;
    push.min = std::min(motor->minForce, motor->maxForce);
    push.max = std::max(motor->minForce, motor->maxForce);
    switch (motor->type)
    {
    case kMotorPosition:
    {
        const auto& own = static_cast<const PositionMotor&>(*motor);
        const float distance = std::fabs(error);
        const float speed = std::min(distance / length, own.proportionalRecoveryVelocity * distance +
                                                            own.constantRecoveryVelocity);
        push.state = EMotorState::Velocity;
        push.velocity = std::copysign(speed, error);
        break;
    }
    case kMotorVelocity:
    {
        const auto& own = static_cast<const VelocityMotor&>(*motor);
        push.state = EMotorState::Velocity;
        push.velocity = own.useVelocityTargetFromConstraintTargets ? error / length : own.velocityTarget;
        break;
    }
    case kMotorSpringDamper:
    {
        const auto& own = static_cast<const SpringDamperMotor&>(*motor);
        push.state = EMotorState::PositionAndVelocity;
        push.spring = JPH::SpringSettings(JPH::ESpringMode::StiffnessAndDamping, own.springConstant, own.springDamping);
        break;
    }
    }
    return push;
}

void Set(JPH::MotorSettings* settings, const Push& push)
{
    settings->mSpringSettings = push.spring;
    settings->SetForceLimits(push.min, push.max);
    settings->SetTorqueLimits(push.min, push.max);
}

// The frames of a constraint of six degrees of freedom, all of them free.
Turn SixDegrees(const Axes& a, const Axes& b)
{
    Turn settings;
    settings.mSpace = JPH::EConstraintSpace::LocalToBodyCOM;
    settings.mPosition1 = JPH::RVec3(b.pivot);
    settings.mAxisX1 = b.x;
    settings.mAxisY1 = b.y;
    settings.mPosition2 = JPH::RVec3(a.pivot);
    settings.mAxisX2 = a.x;
    settings.mAxisY2 = a.y;
    return settings;
}

void FixPosition(Turn* settings)
{
    settings->MakeFixedAxis(Turn::TranslationX);
    settings->MakeFixedAxis(Turn::TranslationY);
    settings->MakeFixedAxis(Turn::TranslationZ);
}

void SetPush(JPH::SixDOFConstraint& joint, Turn::EAxis axis, const Push& push)
{
    if (push.state != EMotorState::Off)
        Set(&joint.GetMotorSettings(axis), push);
    joint.SetMotorState(axis, push.state);
}

// Puts a vector's components at a stride of two, where results' impulses are, and gives its square.
float Write(float* results, int32_t at, JPH::Vec3Arg v)
{
    for (int32_t i = 0; i < 3; ++i)
        results[at + i * 2] = v[static_cast<JPH::uint>(i)];
    return v.LengthSq();
}

float Write(float* results, int32_t at, const JPH::Vector<2>& v)
{
    results[at] = v[0];
    results[at + 2] = v[1];
    return v[0] * v[0] + v[1] * v[1];
}

float Write(float* results, int32_t at, float value)
{
    results[at] = value;
    return value * value;
}

// ---- The joints ----

class BallSocketJoint final : public Joint
{
public:
    using Joint::Joint;

    void Update(const HavokConstraintData& base, float) override
    {
        const auto& data = static_cast<const BallSocketData&>(base);
        const bool soft = strength < 1.0f;
        const bool moved = Follow(&m_pivotA, data.pivotA) | Follow(&m_pivotB, data.pivotB);
        if (IsStale() || moved || soft != m_soft)
        {
            m_soft = soft;
            const JPH::Vec3 a = FromMassCentre(m_pivotA, m_a);
            const JPH::Vec3 b = FromMassCentre(m_pivotB, m_b);
            if (soft)
            {
                Turn settings;
                settings.mSpace = JPH::EConstraintSpace::LocalToBodyCOM;
                settings.mPosition1 = JPH::RVec3(b);
                settings.mPosition2 = JPH::RVec3(a);
                FixPosition(&settings);
                Put(settings);
            }
            else
            {
                JPH::PointConstraintSettings settings;
                settings.mSpace = JPH::EConstraintSpace::LocalToBodyCOM;
                settings.mPoint1 = JPH::RVec3(b);
                settings.mPoint2 = JPH::RVec3(a);
                Put(settings);
            }
        }
        if (!soft)
            return;
        // Each of Havok's iterations does that part of the work; Jolt takes a spring without stiffness for a hard one.
        constexpr float kLeast = 1.0e-5f;
        const float share =
            1.0f - std::pow(1.0f - std::max(strength, kLeast) * kSolverDamping, static_cast<float>(kSolverIterations));
        const JPH::SpringSettings spring = Spring(share, share * kSolverTau / kSolverDamping);
        auto& joint = static_cast<JPH::SixDOFConstraint&>(*Inner());
        for (const Turn::EAxis axis : {Turn::TranslationX, Turn::TranslationY, Turn::TranslationZ})
            joint.SetLimitsSpringSettings(axis, spring);
    }

    float Results(float* results) override
    {
        if (!m_soft)
            return Write(results, 0, static_cast<const JPH::PointConstraint&>(*Inner()).GetTotalLambdaPosition());
        const JPH::Vec3 impulse = static_cast<const JPH::SixDOFConstraint&>(*Inner()).GetTotalLambdaPosition();
        return Write(results, 0, m_b.jolt->GetRotation() * impulse);
    }

private:
    Vec4 m_pivotA{};
    Vec4 m_pivotB{};
    bool m_soft = false;
};

class StiffSpringJoint final : public Joint
{
public:
    using Joint::Joint;

    void Update(const HavokConstraintData& base, float) override
    {
        const auto& data = static_cast<const StiffSpringData&>(base);
        const float distance = std::max(data.length, 0.0f);
        const bool moved = Follow(&m_pivotA, data.pivotA) | Follow(&m_pivotB, data.pivotB);
        if (IsStale() || moved)
        {
            JPH::DistanceConstraintSettings settings;
            settings.mSpace = JPH::EConstraintSpace::LocalToBodyCOM;
            settings.mPoint1 = JPH::RVec3(FromMassCentre(m_pivotB, m_b));
            settings.mPoint2 = JPH::RVec3(FromMassCentre(m_pivotA, m_a));
            settings.mMinDistance = distance;
            settings.mMaxDistance = distance;
            Put(settings);
        }
        else
        {
            static_cast<JPH::DistanceConstraint&>(*Inner()).SetDistance(distance, distance);
        }
    }

    float Results(float* results) override
    {
        return Write(results, 0, static_cast<const JPH::DistanceConstraint&>(*Inner()).GetTotalLambdaPosition());
    }

private:
    Vec4 m_pivotA{};
    Vec4 m_pivotB{};
};

// A hinge or a limited one.
class HingeJoint final : public Joint
{
public:
    using Joint::Joint;

    void Update(const HavokConstraintData& base, float length) override
    {
        const auto& data = static_cast<const FramedData&>(base);
        const auto* const limited =
            data.type == kConstraintLimitedHinge ? static_cast<const LimitedHingeData*>(&data) : nullptr;

        // Jolt's limits are either side of its zero, which goes to their middle when they aren't about the data's.
        const Range range = limited ? RangeOf(limited->limit) : Range{};
        const bool narrow = range.max - range.min < 2.0f * kPi;
        Range limits{-kPi, kPi};
        float zero = 0.0f;
        if (narrow)
        {
            if (range.min > 0.0f || range.max < 0.0f || range.min < -kPi || range.max > kPi)
                zero = 0.5f * (range.min + range.max);
            limits = Range{std::clamp(range.min - zero, -kPi, 0.0f), std::clamp(range.max - zero, 0.0f, kPi)};
        }

        const bool moved = Follow(&m_frameA, data.frameA) | Follow(&m_frameB, data.frameB) | Follow(&m_zero, zero);
        if (IsStale() || moved)
        {
            const Axes a(data.frameA, m_a);
            const Axes b(data.frameB, m_b);
            JPH::HingeConstraintSettings settings;
            settings.mSpace = JPH::EConstraintSpace::LocalToBodyCOM;
            settings.mPoint1 = JPH::RVec3(b.pivot);
            settings.mHingeAxis1 = b.x;
            settings.mNormalAxis1 = b.y * std::cos(zero) + b.z * std::sin(zero);
            settings.mPoint2 = JPH::RVec3(a.pivot);
            settings.mHingeAxis2 = a.x;
            settings.mNormalAxis2 = a.y;
            settings.mLimitsMin = limits.min;
            settings.mLimitsMax = limits.max;
            Put(settings);
        }
        auto& joint = static_cast<JPH::HingeConstraint&>(*Inner());
        if (joint.GetLimitsMin() != limits.min || joint.GetLimitsMax() != limits.max)
            joint.SetLimits(limits.min, limits.max);

        m_limited = limited != nullptr;
        if (!limited)
            return;
        if (!m_hasAngle && narrow)
            m_angle = 0.5f * (range.min + range.max);
        m_hasAngle = true;
        FollowAngle();
        const Push push = PushOf(limited->motorEnabled ? limited->motor : nullptr, limited->targetAngle - m_angle, length);
        m_motor = push.state != EMotorState::Off;
        if (m_motor)
        {
            Set(&joint.GetMotorSettings(), push);
            joint.SetTargetAngularVelocity(push.velocity);
            joint.SetTargetAngle(joint.GetCurrentAngle() + push.error);
        }
        joint.SetMotorState(push.state);
        joint.SetMaxFrictionTorque(limited->frictionEnabled ? std::max(limited->maxFrictionTorque, 0.0f) : 0.0f);
    }

    float Results(float* results) override
    {
        const auto& joint = static_cast<const JPH::HingeConstraint&>(*Inner());
        const JPH::Vector<2> turn = joint.GetTotalLambdaRotation();
        const JPH::Vec3 position = joint.GetTotalLambdaPosition();
        if (!m_limited)
            return Write(results, 0, turn) + Write(results, 4, position);
        FollowAngle();
        results[5] = -m_angle;
        return Write(results, m_motor ? 0 : 2, joint.GetTotalLambdaMotor()) + Write(results, m_motor ? 2 : 0, 0.0f) +
               Write(results, 4, joint.GetTotalLambdaRotationLimits()) + Write(results, 6, turn) +
               Write(results, 10, position);
    }

private:
    // The angle counts on past a half turn, as Havok's does.
    void FollowAngle()
    {
        const float angle = static_cast<const JPH::HingeConstraint&>(*Inner()).GetCurrentAngle() + m_zero;
        m_angle = angle + 2.0f * kPi * std::round((m_angle - angle) / (2.0f * kPi));
    }

    Matrix44 m_frameA{};
    Matrix44 m_frameB{};
    float m_zero = 0.0f;
    float m_angle = 0.0f;
    bool m_hasAngle = false;
    bool m_limited = false;
    bool m_motor = false;
};

class PrismaticJoint final : public Joint
{
public:
    using Joint::Joint;

    void Update(const HavokConstraintData& base, float length) override
    {
        const auto& data = static_cast<const PrismaticData&>(base);
        // Jolt's limits are either side of its zero, which goes to the nearest one when they aren't about the data's.
        const Range range = RangeOf(data.limit);
        const float zero = std::clamp(0.0f, range.min, range.max);
        const Range limits{range.min == -FLT_MAX ? -FLT_MAX : range.min - zero,
                           range.max == FLT_MAX ? FLT_MAX : range.max - zero};

        const bool moved = Follow(&m_frameA, data.frameA) | Follow(&m_frameB, data.frameB) | Follow(&m_zero, zero);
        if (IsStale() || moved)
        {
            const Axes a(data.frameA, m_a);
            const Axes b(data.frameB, m_b);
            JPH::SliderConstraintSettings settings;
            settings.mSpace = JPH::EConstraintSpace::LocalToBodyCOM;
            settings.mPoint1 = JPH::RVec3(b.pivot + b.x * zero);
            settings.mSliderAxis1 = b.x;
            settings.mNormalAxis1 = b.y;
            settings.mPoint2 = JPH::RVec3(a.pivot);
            settings.mSliderAxis2 = a.x;
            settings.mNormalAxis2 = a.y;
            settings.mLimitsMin = limits.min;
            settings.mLimitsMax = limits.max;
            Put(settings);
        }
        auto& joint = static_cast<JPH::SliderConstraint&>(*Inner());
        if (joint.GetLimitsMin() != limits.min || joint.GetLimitsMax() != limits.max)
            joint.SetLimits(limits.min, limits.max);

        const float position = joint.GetCurrentPosition();
        const Push push =
            PushOf(data.motorEnabled ? data.motor : nullptr, data.targetPosition - (position + zero), length);
        m_motor = push.state != EMotorState::Off;
        if (m_motor)
        {
            Set(&joint.GetMotorSettings(), push);
            joint.SetTargetVelocity(push.velocity);
            joint.SetTargetPosition(position + push.error);
        }
        joint.SetMotorState(push.state);
        joint.SetMaxFrictionForce(data.frictionEnabled ? std::max(data.maxFrictionForce, 0.0f) : 0.0f);
    }

    float Results(float* results) override
    {
        const auto& joint = static_cast<const JPH::SliderConstraint&>(*Inner());
        results[15] = -(joint.GetCurrentPosition() + m_zero);
        return Write(results, m_motor ? 0 : 2, joint.GetTotalLambdaMotor()) + Write(results, m_motor ? 2 : 0, 0.0f) +
               Write(results, 4, joint.GetTotalLambdaRotation()) + Write(results, 10, joint.GetTotalLambdaPosition()) +
               Write(results, 14, joint.GetTotalLambdaPositionLimits());
    }

private:
    Matrix44 m_frameA{};
    Matrix44 m_frameB{};
    float m_zero = 0.0f;
    bool m_motor = false;
};

// A ragdoll, or a ragdoll limits data, which leaves the bodies' distance alone. X is the twist axis, Y the plane's.
class RagdollJoint final : public Joint
{
public:
    using Joint::Joint;

    void Update(const HavokConstraintData& base, float length) override
    {
        const auto& data = static_cast<const FramedData&>(base);
        const auto* const ragdoll = data.type == kConstraintRagdoll ? static_cast<const RagdollData*>(&data) : nullptr;
        const RagdollAngles& angles = ragdoll ? ragdoll->angles : static_cast<const RagdollLimitsData&>(data).angles;

        // The planes cut the cone about Z, so a pyramid stands in for the cone when they do.
        const Range twist = WithinTurn(RangeOf(angles.twist));
        const float cone = angles.cone.enabled ? std::clamp(angles.cone.max, 0.0f, kPi) : kPi;
        const Range planes = WithinTurn(RangeOf(angles.planes));
        const bool cut = planes.min > -cone || planes.max < cone;
        const float low = std::clamp(planes.min, -cone, cone);
        const float high = std::clamp(planes.max, -cone, cone);

        const std::array<float, 6> limits{twist.min, twist.max, cone, low, high, cut ? 1.0f : 0.0f};
        const bool moved =
            Follow(&m_frameA, data.frameA) | Follow(&m_frameB, data.frameB) | Follow(&m_limits, limits);
        if (IsStale() || moved)
        {
            Turn settings = SixDegrees(Axes(data.frameA, m_a), Axes(data.frameB, m_b));
            if (ragdoll)
                FixPosition(&settings);
            settings.mSwingType = cut ? JPH::ESwingType::Pyramid : JPH::ESwingType::Cone;
            settings.SetLimitedAxis(Turn::RotationX, twist.min, twist.max);
            settings.SetLimitedAxis(Turn::RotationY, -cone, cone);
            settings.SetLimitedAxis(Turn::RotationZ, low, high);
            Put(settings);
        }
        m_ragdoll = ragdoll != nullptr;
        if (ragdoll)
            Drive(*ragdoll, length);
    }

    float Results(float* results) override
    {
        const auto& joint = static_cast<const JPH::SixDOFConstraint&>(*Inner());
        const JPH::Vec3 limits = joint.GetTotalLambdaRotation();
        if (!m_ragdoll)
            return Write(results, 0, limits);
        return Write(results, m_motor ? 0 : 6, joint.GetTotalLambdaMotorRotation()) +
               Write(results, m_motor ? 6 : 0, JPH::Vec3::sZero()) + Write(results, 12, limits) +
               Write(results, 18, joint.GetTotalLambdaPosition());
    }

private:
    void Drive(const RagdollData& data, float length)
    {
        auto& joint = static_cast<JPH::SixDOFConstraint&>(*Inner());
        m_motor = data.motorsEnabled;
        const float friction = data.frictionEnabled ? std::max(data.maxFrictionTorque, 0.0f) : 0.0f;
        JPH::Vec3 error = JPH::Vec3::sZero();
        if (m_motor)
        {
            const Matrix44 target{{data.target[0], data.target[1], data.target[2], data.frameB.r[3]}};
            const JPH::Quat goal =
                (Axes(data.frameB, m_b).Rotation().Conjugated() * Axes(target, m_b).Rotation()).Normalized();
            JPH::Quat turn = joint.GetRotationInConstraintSpace().Conjugated() * goal;
            if (turn.GetW() < 0.0f)
                turn = -turn;
            error = 2.0f * turn.GetXYZ();
            joint.SetTargetOrientationCS(goal);
        }
        JPH::Vec3 velocity = JPH::Vec3::sZero();
        for (JPH::uint i = 0; i < 3; ++i)
        {
            const auto axis = static_cast<Turn::EAxis>(Turn::RotationX + i);
            const Push push = PushOf(m_motor ? data.motors[i] : nullptr, error[i], length);
            SetPush(joint, axis, push);
            joint.SetMaxFriction(axis, friction);
            velocity.SetComponent(i, push.velocity);
        }
        joint.SetTargetAngularVelocityCS(velocity);
    }

    Matrix44 m_frameA{};
    Matrix44 m_frameB{};
    std::array<float, 6> m_limits{};
    bool m_ragdoll = false;
    bool m_motor = false;
};

class PointToPlaneJoint final : public Joint
{
public:
    using Joint::Joint;

    void Update(const HavokConstraintData& base, float) override
    {
        const auto& data = static_cast<const PointToPlaneData&>(base);
        const Vec4* const axes = data.frameB.r;
        const Matrix44 plane{{axes[data.axis % 3], axes[(data.axis + 1) % 3], axes[(data.axis + 2) % 3], axes[3]}};
        const bool moved = Follow(&m_frameA, data.frameA) | Follow(&m_plane, plane);
        if (!IsStale() && !moved)
            return;
        Turn settings = SixDegrees(Axes(data.frameA, m_a), Axes(plane, m_b));
        settings.MakeFixedAxis(Turn::TranslationX);
        Put(settings);
    }

    float Results(float* results) override
    {
        const auto& joint = static_cast<const JPH::SixDOFConstraint&>(*Inner());
        return Write(results, 0, joint.GetTotalLambdaPosition().GetX());
    }

private:
    Matrix44 m_frameA{};
    Matrix44 m_plane{};
};

// Turns about the axle, X, and travels along the suspension, Y, on a spring.
class WheelJoint final : public Joint
{
public:
    using Joint::Joint;

    void Update(const HavokConstraintData& base, float) override
    {
        const auto& data = static_cast<const WheelData&>(base);
        const Matrix44 a{{data.steeringA.r[0], data.steeringA.r[1], data.steeringA.r[2], data.frameA.r[3]}};
        const Matrix44 b{{data.steeringB.r[0], data.frameB.r[0], data.frameB.r[1], data.frameB.r[3]}};
        const Range travel = RangeOf(AxisLimit{true, data.suspensionMin, data.suspensionMax, 0.0f});
        const bool moved = Follow(&m_frameA, a) | Follow(&m_frameB, b) | Follow(&m_travel, travel);
        if (IsStale() || moved)
        {
            Turn settings = SixDegrees(Axes(a, m_a), Axes(b, m_b));
            settings.MakeFixedAxis(Turn::TranslationX);
            settings.SetLimitedAxis(Turn::TranslationY, travel.min, travel.max);
            settings.MakeFixedAxis(Turn::TranslationZ);
            settings.MakeFixedAxis(Turn::RotationY);
            settings.MakeFixedAxis(Turn::RotationZ);
            Put(settings);
        }
        Push push;
        if (data.suspensionTau > 0.0f || data.suspensionDamping > 0.0f)
        {
            push.state = EMotorState::PositionAndVelocity;
            push.spring = Spring(data.suspensionDamping, data.suspensionTau);
            push.min = -FLT_MAX;
            push.max = FLT_MAX;
        }
        SetPush(static_cast<JPH::SixDOFConstraint&>(*Inner()), Turn::TranslationY, push);
    }

    float Results(float* results) override
    {
        const auto& joint = static_cast<const JPH::SixDOFConstraint&>(*Inner());
        return Write(results, 0, joint.GetTotalLambdaMotorTranslation().GetY()) +
               Write(results, 2, joint.GetTotalLambdaPosition()) + Write(results, 8, joint.GetTotalLambdaRotation());
    }

private:
    Matrix44 m_frameA{};
    Matrix44 m_frameB{};
    Range m_travel;
};

// The game's own data: a motor and a limit about the frames' third axis, the bodies being free otherwise.
class AngularDriveJoint final : public Joint
{
public:
    using Joint::Joint;

    void Update(const HavokConstraintData& base, float length) override
    {
        constexpr float kSoftTau = 0.5f; // a limit weaker than this only slows the turn past it
        const AngularDrive data = static_cast<const AngularDriveData&>(base).Drive();
        const Matrix44 a = AboutThird(data.frameA);
        const Matrix44 b = AboutThird(data.frameB);
        const Range range = RangeOf(data.limit);
        const bool soft = data.limit.enabled && data.limit.tau < kSoftTau;
        const Range limits = soft ? Range{-kPi, kPi} : WithinTurn(range);
        const bool moved = Follow(&m_frameA, a) | Follow(&m_frameB, b) | Follow(&m_limits, limits);
        if (IsStale() || moved)
        {
            Turn settings = SixDegrees(Axes(a, m_a), Axes(b, m_b));
            settings.SetLimitedAxis(Turn::RotationX, limits.min, limits.max);
            Put(settings);
        }

        auto& joint = static_cast<JPH::SixDOFConstraint&>(*Inner());
        const JPH::Quat turn = joint.GetRotationInConstraintSpace();
        const float angle = turn.GetRotationAngle(JPH::Vec3::sAxisX());
        Push push;
        m_motor = data.motorEnabled && data.motor;
        if (m_motor)
        {
            push = PushOf(data.motor, std::remainder(data.targetAngle - angle, 2.0f * kPi), length);
            joint.SetTargetOrientationCS((turn * JPH::Quat::sRotation(JPH::Vec3::sAxisX(), push.error)).Normalized());
        }
        else if (soft)
        {
            // 0x82C40400: each iteration takes the limit's share of the speed over that share of the way left to it.
            const float strength = data.limit.tau * kSolverTau;
            const float share = 1.0f - std::pow(1.0f - strength, static_cast<float>(kSolverIterations));
            const JPH::Vec3 axis = m_b.jolt->GetRotation() * ToJolt(b.r[0]);
            const float speed = axis.Dot(m_a.jolt->GetAngularVelocity() - m_b.jolt->GetAngularVelocity());
            const bool below = speed / kXboxStepRate < strength * (0.5f * (range.min + range.max) - angle);
            push.state = EMotorState::PositionAndVelocity;
            push.error = (below ? range.min : range.max) - angle;
            push.min = below ? 0.0f : -FLT_MAX;
            push.max = below ? FLT_MAX : 0.0f;
            push.spring = Spring(share, share * strength);
            joint.SetTargetOrientationCS((turn * JPH::Quat::sRotation(JPH::Vec3::sAxisX(), push.error)).Normalized());
        }
        SetPush(joint, Turn::RotationX, push);
        joint.SetTargetAngularVelocityCS(JPH::Vec3(push.velocity, 0.0f, 0.0f));
    }

    float Results(float* results) override
    {
        const auto& joint = static_cast<const JPH::SixDOFConstraint&>(*Inner());
        return Write(results, m_motor ? 0 : 2, joint.GetTotalLambdaMotorRotation().GetX()) +
               Write(results, m_motor ? 2 : 0, joint.GetTotalLambdaRotation().GetX());
    }

private:
    // The first axis comes from the other two, as at 0x82C35FD4 and 0x82C36570: the game's own first row is reversed.
    static Matrix44 AboutThird(const Matrix44& frame)
    {
        const Vec4 first = FromJolt(ToJolt(frame.r[1]).Cross(ToJolt(frame.r[2])));
        return Matrix44{{frame.r[2], first, frame.r[1], frame.r[3]}};
    }

    Matrix44 m_frameA{};
    Matrix44 m_frameB{};
    Range m_limits;
    bool m_motor = false;
};

// What a joint is made of, under the data that weaken or break it.
struct Parts
{
    const HavokConstraintData* joint;
    const BreakableData* breakable = nullptr;
    float strength = 1.0f;
};

Parts PartsOf(const HavokReferencedObject* data)
{
    Parts parts;
    parts.joint = static_cast<const HavokConstraintData*>(data);
    while (const auto* const own = dynamic_cast<const ConstraintData*>(parts.joint))
    {
        if (own->type == kConstraintBreakable)
        {
            parts.breakable = static_cast<const BreakableData*>(own);
            parts.joint = parts.breakable->inner;
        }
        else if (own->type == kConstraintMalleable)
        {
            parts.strength *= static_cast<const MalleableData*>(own)->strength;
            parts.joint = static_cast<const MalleableData*>(own)->inner;
        }
        else
        {
            break;
        }
    }
    return parts;
}

Vec4 Between(const Vec4& before, JPH::Vec3Arg after, float share)
{
    const JPH::Vec3 from = ToJolt(before);
    return FromJolt(from + (after - from) * share);
}
} // namespace

// ---- Joint ----

Joint::~Joint()
{
    Remove();
}

void Joint::Remove()
{
    if (m_added)
        m_world.Jolt().RemoveConstraint(m_added);
    m_added = nullptr;
    m_inner = nullptr;
}

void Joint::Put(const JPH::TwoBodyConstraintSettings& settings)
{
    Remove();
    m_inner = settings.Create(*m_b.jolt, *m_a.jolt);
    if (m_factorA != 1.0f || m_factorB != 1.0f)
        m_added = new ScaledConstraint(m_inner, m_factorB, m_factorA);
    else
        m_added = m_inner;
    m_added->SetNumVelocityStepsOverride(velocitySteps);
    m_added->SetEnabled(m_enabled);
    m_world.Jolt().AddConstraint(m_added);
    m_stale = false;
}

void Joint::SetInverseMassFactors(float a, float b)
{
    if (a == m_factorA && b == m_factorB)
        return;
    m_factorA = a;
    m_factorB = b;
    m_stale = true;
}

void Joint::SetEnabled(bool enabled)
{
    m_enabled = enabled;
    if (m_added && m_added->GetEnabled() != enabled)
    {
        m_added->SetEnabled(enabled);
        m_added->ResetWarmStart();
    }
}

void Joint::NoteActive()
{
    m_wasActive = m_added && m_added->IsActive();
}

std::unique_ptr<Joint> MakeJoint(World& world, RigidBody& a, RigidBody& b, const HavokConstraintData& data)
{
    if (dynamic_cast<const AngularDriveData*>(&data))
        return std::make_unique<AngularDriveJoint>(world, a, b);
    const auto* const own = dynamic_cast<const ConstraintData*>(&data);
    if (!own)
        return nullptr;
    switch (own->type)
    {
    case kConstraintBallSocket:
        return std::make_unique<BallSocketJoint>(world, a, b);
    case kConstraintHinge:
    case kConstraintLimitedHinge:
        return std::make_unique<HingeJoint>(world, a, b);
    case kConstraintPrismatic:
        return std::make_unique<PrismaticJoint>(world, a, b);
    case kConstraintRagdoll:
    case kConstraintRagdollLimits:
        return std::make_unique<RagdollJoint>(world, a, b);
    case kConstraintStiffSpring:
        return std::make_unique<StiffSpringJoint>(world, a, b);
    case kConstraintWheel:
        return std::make_unique<WheelJoint>(world, a, b);
    case kConstraintPointToPlane:
        return std::make_unique<PointToPlaneJoint>(world, a, b);
    default:
        return nullptr;
    }
}

// ---- ConstraintInstance ----

static_assert(sizeof(ConstraintInstance) <= 0x2C * 2 + 64);

ConstraintInstance::ConstraintInstance(RigidBody* bodyA, RigidBody* bodyB, HavokReferencedObject* data_,
                                       uint8_t priority_)
    : bodies{bodyA, bodyB}, data(data_), priority(priority_)
{
    referenceCount = 1;
    for (RigidBody* const body : bodies)
        if (body)
            hkReferencedObject_addReference(body);
    if (data)
        hkReferencedObject_addReference(data);
}

ConstraintInstance::~ConstraintInstance()
{
    m_live.reset();
    for (RigidBody* const body : bodies)
        if (body)
            hkReferencedObject_removeReference(body);
    if (data)
        hkReferencedObject_removeReference(data);
}

void ConstraintInstance::Attach(World& into)
{
    if (world)
        return;
    world = &into;
    m_live = std::make_unique<Live>();
    for (int32_t i = 0; i < BodyCount(); ++i)
    {
        RigidBody* const body = BodyAt(i);
        if (!body)
            continue;
        if (std::find(body->constraints.begin(), body->constraints.end(), this) == body->constraints.end())
            body->constraints.push_back(this);
        body->Activate();
    }
}

void ConstraintInstance::Detach(World&)
{
    m_live.reset();
    world = nullptr;
    for (int32_t i = 0; i < BodyCount(); ++i)
    {
        RigidBody* const body = BodyAt(i);
        if (!body)
            continue;
        std::erase(body->constraints, this);
        body->Activate();
    }
}

void ConstraintInstance::Rebuild()
{
    if (m_live && m_live->joint)
        m_live->joint->Invalidate();
}

void ConstraintInstance::BeforeStep(float length)
{
    if (!m_live || !bodies[0] || !bodies[1] || !bodies[0]->jolt || !bodies[1]->jolt || !(length > 0.0f))
        return;
    const Parts parts = PartsOf(data);
    if (!parts.joint)
        return;
    std::unique_ptr<Joint>& joint = m_live->joint;
    if (!joint)
        joint = MakeJoint(*world, *bodies[0], *bodies[1], *parts.joint);
    if (!joint)
        return;
    joint->strength = parts.strength;
    joint->SetInverseMassFactors(hasMassFactors ? massFactors[0] : 1.0f, hasMassFactors ? massFactors[1] : 1.0f);
    joint->SetEnabled(!m_live->broken);
    joint->Update(*parts.joint, length);
    joint->NoteActive();
    if (!parts.breakable)
        return;
    for (int32_t i = 0; i < 2; ++i)
    {
        m_live->velocitiesBefore[i][0] = bodies[i]->linearVelocity;
        m_live->velocitiesBefore[i][1] = bodies[i]->angularVelocity;
    }
}

void ConstraintInstance::AfterStep(float)
{
    if (!m_live || !m_live->joint || !m_live->joint->WasActive())
        return;
    const float square = m_live->joint->Results(m_live->results);
    const BreakableData* const breakable = PartsOf(data).breakable;
    if (!breakable || !(square > breakable->limit * breakable->limit))
        return;

    m_live->broken = 1;
    m_live->joint->SetEnabled(false);
    if (breakable->revertVelocityOnBreak)
    {
        // The bodies keep only as much of the step's change as the joint could bear.
        const float share = breakable->limit / std::sqrt(square);
        for (int32_t i = 0; i < 2; ++i)
        {
            RigidBody& body = *bodies[i];
            if (!body.IsDynamic())
                continue;
            const JPH::Vec3 linear = body.jolt->GetLinearVelocity();
            const JPH::Vec3 angular = body.jolt->GetAngularVelocity();
            body.SetLinearVelocity(Between(m_live->velocitiesBefore[i][0], linear, share));
            body.SetAngularVelocity(Between(m_live->velocitiesBefore[i][1], angular, share));
        }
    }
    if (breakable->removeWhenBroken)
        world->RemoveConstraint(this);
}

void ConstraintInstance::SetBroken(int8_t value)
{
    if (m_live)
        m_live->broken = value;
}

ConstraintInstance* AsConstraint(void* constraint)
{
    auto* const object = static_cast<HavokReferencedObject*>(constraint);
    if (auto* const chain = dynamic_cast<HavokConstraintChainInstance*>(object))
        return chain->instance;
    return static_cast<ConstraintInstance*>(object);
}

const ConstraintInstance* AsConstraint(const void* constraint)
{
    return AsConstraint(const_cast<void*>(constraint));
}
} // namespace physics

// ---- What the game calls ----

using physics::AsBody;
using physics::AsConstraint;
using physics::ConstraintInstance;

// 0x829730D8
HavokReferencedObject* hkpConstraintInstance_ctor(void* constraint, void* bodyA, void* bodyB,
                                                  HavokReferencedObject* data, int32_t priority)
{
    return new (constraint) ConstraintInstance(AsBody(bodyA), AsBody(bodyB), data, static_cast<uint8_t>(priority));
}

const char* HavokConstraint_Name(const void* constraint)
{
    return AsConstraint(constraint)->name;
}

void HavokConstraint_SetName(HavokReferencedObject* constraint, const char* name)
{
    AsConstraint(constraint)->name = name;
}

uint8_t HavokConstraint_Priority(const void* constraint)
{
    return AsConstraint(constraint)->priority;
}

void HavokConstraint_SetWantsRuntime(void* constraint, uint8_t value)
{
    AsConstraint(constraint)->wantsRuntime = value;
}

void HavokConstraint_SetUserData(HavokReferencedObject* constraint, uint32_t value)
{
    AsConstraint(constraint)->userData = value;
}

void* HavokConstraint_Data(void* constraint)
{
    return AsConstraint(constraint)->data;
}

void* HavokConstraint_Entity(void* constraint, int32_t index)
{
    return AsConstraint(constraint)->BodyAt(index);
}

// The world itself stands for the island that owns a constraint on the Xbox.
void* HavokConstraint_Owner(void* constraint)
{
    return AsConstraint(constraint)->world;
}

void* HavokConstraintOwner_World(void* owner)
{
    return owner;
}

float* HavokConstraint_Results(HavokReferencedObject* constraint)
{
    return constraint ? AsConstraint(constraint)->Results() : nullptr;
}

void HavokConstraint_SetMassFactors(void* constraint, float factorA, float factorB)
{
    ConstraintInstance* const own = AsConstraint(constraint);
    own->massFactors[0] = factorA;
    own->massFactors[1] = factorB;
    own->hasMassFactors = true;
}

void HavokConstraint_ClearMassFactors(void* constraint)
{
    AsConstraint(constraint)->hasMassFactors = false;
}

int8_t HavokBreakableConstraint_RuntimeByte(const HavokReferencedObject* constraint, const HavokReferencedObject*)
{
    return constraint ? AsConstraint(constraint)->Broken() : int8_t{0};
}

void HavokBreakableConstraint_SetRuntimeByte(HavokReferencedObject* constraint, const HavokReferencedObject*,
                                             int8_t value)
{
    AsConstraint(constraint)->SetBroken(value);
}

// 0x8295DD38. A chain counts for its first two bodies only.
int32_t hkpEntity_GetNumConstraints(void* entity)
{
    const physics::RigidBody* const body = AsBody(entity);
    return static_cast<int32_t>(
        std::count_if(body->constraints.begin(), body->constraints.end(), [body](const ConstraintInstance* constraint) {
            return constraint->BodyAt(0) == body || constraint->BodyAt(1) == body;
        }));
}

// 0x8295DD48
void* hkpEntity_GetConstraint(void* entity, int32_t index)
{
    const physics::RigidBody* const body = AsBody(entity);
    for (ConstraintInstance* const constraint : body->constraints)
        if ((constraint->BodyAt(0) == body || constraint->BodyAt(1) == body) && index-- == 0)
            return constraint->Handle();
    return nullptr;
}

// 0x829D3AB0
int32_t UsesStr_Unsupported_type_of_constraint_in_prepar(void* constraint, Vec4* pivotA, Vec4* pivotB)
{
    constexpr int32_t kWarning = 1;
    constexpr uint32_t kId = 0xABBABF3B;
    constexpr int32_t kLine = 202;
    void* const data = HavokConstraint_Data(constraint);
    switch (HavokConstraintData_Type(data))
    {
    case physics::kConstraintBallSocket:
        HavokConstraintData_Pivots(data, pivotA, pivotB);
        return 0;
    case physics::kConstraintHinge:
    case physics::kConstraintLimitedHinge:
    case physics::kConstraintRagdoll:
        *pivotA = HavokConstraintData_FrameA(data).r[3];
        *pivotB = HavokConstraintData_FrameB(data).r[3];
        return 0;
    default:
        g_havokError->vf3(kWarning, kId, "Unsupported type of constraint in prepareSystemForRagdoll()",
                            ".\\Constraint\\Bilateral\\hkpConstraintUtils.cpp", kLine);
        return 1;
    }
}
