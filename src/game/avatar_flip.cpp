#include <algorithm>
#include <cfloat>
#include <cmath>

#include "game/activation_table.h"
#include "game/actor_body_physics.h"
#include "game/actuator.h"
#include "game/avatar_physics.h"
#include "game/entity.h"
#include "game/entity_math.h"
#include "game/player_camera.h"
#include "game/vehicle_core.h"
#include "game/vehicle_messages.h"
#include "game/vehicle_spawn.h"
#include "game/worlds.h"
#include "libraries/havok.h"

namespace
{
constexpr uint32_t kPropertyPhysicsEntry = 0x201E; // of a body: its MovingPart
constexpr float kPi = 3.1415927f;
constexpr float kHalfPi = 1.5707964f;
constexpr float kQuarterPi = 0.78539816f; // flt_82DA32F4
constexpr Vec4 kAxisX{1.0f, 0.0f, 0.0f, 0.0f};
constexpr Vec4 kAxisY{0.0f, 1.0f, 0.0f, 0.0f};
constexpr Vec4 kAxisZ{0.0f, 0.0f, 1.0f, 0.0f};

float Dot(const Vec4& a, const Vec4& b)
{
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

// The rotation by twice the half angle about the axis.
Vec4 Turn(const Vec4& axis, float halfAngle)
{
    const Vec4 unit = Vec3_Normalize(axis);
    const float sine = std::sin(halfAngle);
    return Vec4{unit.x * sine, unit.y * sine, unit.z * sine, std::cos(halfAngle)};
}
} // namespace

// 0x822A98D0
bool avatar_StartFlip(Entity* entity, void* body, int32_t turnsUpright, const Vec4* position, const Vec4* rotation,
                          int32_t isForced, int32_t ignoresUpVector)
{
    constexpr float kJustBegun = 1.3f; // flt_82107F58
    ActuatorHold* hold;
    Actuator* actuator;
    Vec4 bodyRotation;
    Vec4 bodyPosition;
    if (entity->rigidBody == body)
    {
        if (entity->isHeld && !isForced)
            return false;
        hold = &entity->actuatorHold;
        if (!entity->actuator)
            Entity_MakeActuator(entity);
        actuator = static_cast<Actuator*>(entity->actuator);
        bodyRotation = entity->rotation;
        bodyPosition = entity->position;
    }
    else
    {
        auto* const entry = static_cast<MovingPart*>(HavokEntity_PropertyPointer(body, kPropertyPhysicsEntry));
        if (!entry)
            return false;
        hold = &entry->actuatorHold;
        actuator = static_cast<Actuator*>(MovingPart_GetOrCreateActuator(entry));
        bodyRotation = HavokRigidBody_Rotation(body);
        bodyPosition = HavokRigidBody_GetCurrentPosition(body);
    }
    if (hold->timeLeft >= kJustBegun)
        return false;
    if (hold->isHeld)
        Actuator_Disable(hold, entity, body, actuator);

    VehicleMessageFindUpVector message{};
    WorldMessage_Init(&message, kVehicleMsgFlipFindUpVector);
    static_cast<WorldEntityObject*>(entity)->HandleMessage(&message);
    const Vec4 up = message.hasUpVector ? message.upVector : kAxisY;
    if (turnsUpright)
    {
        avatar_FindUprightTurn(hold, message.prefersZAxis, &bodyRotation, &up);
        hold->turnStrength = 1.0f;
    }
    else
    {
        float angle;
        avatar_ChooseFlipAxis(&bodyPosition, &bodyRotation, position, rotation, &hold->turnAxis, &angle);
        float score;
        hold->hasSecondTurn = avatar_FindFlipRotations(&bodyRotation, &hold->turnAxis, angle / std::fabs(angle), angle,
                                             !ignoresUpVector && message.hasUpVector ? &up : nullptr, &hold->targetRotation, &hold->secondTargetRotation,
                                             &hold->turnTime, &score);

        // The nearer what's there is to the line the body turns about, the harder it goes.
        Vec4 min;
        Vec4 max;
        HavokEntity_GetBox(body, &min, &max);
        const float half = std::max(bodyPosition.x - min.x, bodyPosition.z - min.z);
        const Vec4 axis = Vec3_Normalize(Quat_Rotate(bodyRotation, hold->turnAxis));
        const Vec4 to{position->x - bodyPosition.x, position->y - bodyPosition.y, position->z - bodyPosition.z, 0.0f};
        const float along = Dot(axis, to);
        const float x = bodyPosition.x + axis.x * along - position->x;
        const float z = bodyPosition.z + axis.z * along - position->z;
        hold->turnStrength = Math_Remap(std::min(half, std::sqrt(x * x + z * z)), 4.0f, 25.0f, 1.0f, 6.5f);
    }
    avatar_StartFlipActuator(hold, actuator, body, &bodyRotation);
    return true;
}

// 0x822A9CF0
int32_t avatar_FindFlipRotations(const Vec4* rotation, const Vec4* axis, float sign, float start, const Vec4* up,
                               Vec4* out1, Vec4* out2, float* turns, float* score)
{
    constexpr float kAlongAxis = 0.85f;
    constexpr float kStep = 0.05f;
    const Vec4 worldAxis = Vec3_Normalize(Quat_Rotate(*rotation, *axis));
    *score = 0.0f;
    if (up && std::fabs(Dot(Quat_Rotate(*rotation, *up), worldAxis)) < kAlongAxis)
    {
        float best = -1.0f;
        float bestAngle = start;
        for (float angle = start; std::fabs(angle) < kPi; angle += sign * kStep)
        {
            const Vec4 turned = Quat_Multiply(Turn(worldAxis, angle * 0.5f), *rotation);
            const float height = Quat_Rotate(turned, *up).y;
            if (height > best)
            {
                best = height;
                bestAngle = angle;
            }
        }
        *out1 = Quat_Multiply(Turn(worldAxis, bestAngle * 0.5f), *rotation);
        *score = best;
        *turns = bestAngle / (sign * kHalfPi);
        const Vec4 full = *out1;
        Quat_FindNearestUpright(out1, &full);
        if (!(std::fabs(bestAngle) > kHalfPi))
            return 0;
        *out2 = *out1;
        *out1 = Quat_Multiply(Turn(worldAxis, sign * kQuarterPi), *rotation);
        return 1;
    }
    *turns = 1.0f;
    const Vec4 quarter = Quat_Multiply(Turn(worldAxis, sign * kQuarterPi), *rotation);
    Quat_FindNearestUpright(out1, &quarter);
    return 0;
}

// 0x822AA378
void avatar_ChooseFlipAxis(const Vec4* position, const Vec4* rotation, const Vec4* targetPosition,
                                 const Vec4* targetRotation, Vec4* axis, float* angle)
{
    constexpr float kUpright = 0.75f;
    constexpr float kMargin = 0.2f;
    const Vec4 forward = Quat_Rotate(*targetRotation, kAxisZ);
    // An axis standing nearly upright counts as along the target's forward.
    const auto along = [&](const Vec4& local)
    {
        const Vec4 world = Quat_Rotate(*rotation, local);
        return std::fabs(world.y) <= kUpright ? std::fabs(Dot(world, forward)) : 1.0f;
    };
    const float alongZ = along(kAxisZ);
    const float alongX = along(Vec4{-1.0f, 0.0f, 0.0f, 0.0f});
    const float alongY = along(kAxisY);

    const Vec4 to{targetPosition->x - position->x, targetPosition->y - position->y, targetPosition->z - position->z,
                  0.0f};
    const Vec4 side = Quat_Rotate(Vec4{-rotation->x, -rotation->y, -rotation->z, rotation->w}, Vec3_Cross(to, kAxisY));
    const float limit = alongY + kMargin;
    float sign;
    if (alongX < limit && alongX < alongZ)
    {
        *axis = kAxisX;
        sign = side.x;
    }
    else if (alongZ < limit && alongZ < alongX)
    {
        *axis = kAxisZ;
        sign = side.z;
    }
    else
    {
        *axis = kAxisY;
        sign = side.y;
    }
    *angle = (sign >= 0.0f ? 1.0f : -1.0f) * kHalfPi;
}

// 0x822AA838. Sets the actuator turning the body to the hold's first rotation.
void avatar_StartFlipActuator(ActuatorHold* hold, Actuator* actuator, void* body, const Vec4* rotation)
{
    constexpr float kDamping = 0.8f;
    actuator->linearDamping = kDamping;
    actuator->linearSmoothing = kDamping;
    actuator->linearPeriod = hold->turnTime * 0.165f;
    actuator->angularDamping = actuator->linearDamping;
    actuator->torqueSmoothing = actuator->linearSmoothing;
    actuator->angularPeriod = actuator->linearPeriod;
    actuator->inverseAngularPeriodSquared = actuator->inverseLinearPeriodSquared;
    actuator->inverseAngularPeriod = actuator->inverseLinearPeriod;
    Actuator_SetTurnTarget(actuator, hold->targetRotation);

    hold->targetAngle = Quat_GetTwistAngle(hold->targetRotation, Vec3_Normalize(Quat_Rotate(*rotation, hold->turnAxis)));
    hold->previousLinearDamping = HavokRigidBody_LinearDamping(body);
    hold->isHeld = 1;
    hold->startPosition = HavokEntity_Position(body);
    hold->lastAngleOff = hold->hasSecondTurn ? kPi : kHalfPi;
    hold->stillTime = 0.0f;
    HavokRigidBody_SetDamping(body, 1.0f, HavokRigidBody_AngularDamping(body));
    hold->timeLeft = hold->turnTime * 1.5f;
    hkpEntity_Activate(body);
}

// 0x822AADF0
void avatar_FindUprightTurn(ActuatorHold* hold, int32_t prefer, const Vec4* rotation, const Vec4* up)
{
    constexpr float kAlongAxis = 0.9f;
    static const Vec4 kFlipAxes[2] = {kAxisZ, kAxisX}; // 0x82E29490
    float best = FLT_MIN;
    for (int i = 0; i < 2; ++i)
    {
        const Vec4& axis = kFlipAxes[i];
        if (!(std::fabs(Dot(*up, axis)) < kAlongAxis))
            continue;
        for (int j = 0; j < 2; ++j)
        {
            Vec4 first;
            Vec4 second{};
            float turns;
            float score;
            const int32_t more = avatar_FindFlipRotations(rotation, &axis, j ? 1.0f : -1.0f, 0.0f, up, &first, &second,
                                                        &turns, &score);
            if (i == 0 && prefer)
                score *= 2.0f;
            if (score > best)
            {
                best = score;
                hold->turnTime = turns;
                hold->hasSecondTurn = more;
                hold->targetRotation = first;
                hold->secondTargetRotation = second;
                hold->turnAxis = axis;
            }
        }
    }
}
