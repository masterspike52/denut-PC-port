#include "game/vortex_action.h"

#include <algorithm>
#include <cmath>
#include <new>

#include "core/math.h"
#include "core/thread_context.h"
#include "game/actuator.h"
#include "game/avatars_showdown_town_util.h"
#include "game/entity_math.h"

using namespace showdown_town;

namespace
{
constexpr int32_t kActionMemoryClass = 41;
constexpr uint8_t kMotionKeyframed = 6;
constexpr float kMostSpeed = 100.0f;
constexpr Vec4 kUnitX = {1.0f, 0.0f, 0.0f, 0.0f};
constexpr Vec4 kUnitZ = {0.0f, 0.0f, 1.0f, 0.0f};

// Set, a swirling body's weight is taken away; nothing writes it.
const int32_t g_swirlCancelsWeight = 0; // 0x82E294D4

void ApplyForceAt(void* body, float deltaTime, const Vec4& force, const Vec4& point)
{
    hkpEntity_Activate(body);
    HavokMotion_ApplyPointForce(HavokEntity_Motion(body), deltaTime, &force, &point);
}
} // namespace

BasketballHoopAction::BasketballHoopAction() : HavokArrayAction(0)
{
    name = "BasketballHoop";
    time = 0.0f;
    forceOffset = 0.0f;
    strength = 0.0f;
    period = 1.0f;
}

// 0x823357D0 frees the chunk by its memSizeAndFlags.
void BasketballHoopAction::operator delete(void* p, std::size_t size)
{
    hkThreadMemory_deallocateChunk(t_havokThreadMemory, p, static_cast<int32_t>(size), kActionMemoryClass);
}

// 0x82335840. The Xbox wraps this in the Havok monitor's "TtVortex" timer.
void BasketballHoopAction::ApplyAction(const HavokStepInfo* step)
{
    const Vec4 gravity = HavokWorld_Gravity(t_threadContext.world);
    for (int32_t i = 0; i < entityCount; ++i)
    {
        void* const body = entities[i];
        const Vec4 rotation = HavokRigidBody_Rotation(body);
        const Vec4 position = HavokEntity_Position(body);
        time += step->deltaTime;
        const float angle = time / period;
        const float along = Math_PolynomialCos(angle) * strength;
        const float across = Math_PolynomialSin(angle) * strength;

        ApplyForceAt(body, step->deltaTime, Vec4_Scaled(kUnitY, along),
                     Vec4_AddScaled(position, Quat_Rotate(rotation, kUnitZ), forceOffset));
        ApplyForceAt(body, step->deltaTime, Vec4_Scaled(kUnitY, across),
                     Vec4_AddScaled(position, Quat_Rotate(rotation, kUnitX), forceOffset));
        if (g_swirlCancelsWeight)
        {
            const Vec4 lift = Vec4_Scaled(gravity, -hkpRigidBody_getMass(HavokEntity_Motion(body)));
            HavokRigidBody_ApplyForce(body, step->deltaTime, &lift);
        }
    }
}

HavokActionFloatAtHeight::HavokActionFloatAtHeight(void* body, float height, float distance, float speed, float inverseTime)
    : HavokUnaryAction(body, 0), height(height), fullSpeedDistance(distance), speed(speed), inverseTime(inverseTime)
{
}

// 0x823367B0 frees the chunk by its memSizeAndFlags.
void HavokActionFloatAtHeight::operator delete(void* p, std::size_t size)
{
    hkThreadMemory_deallocateChunk(t_havokThreadMemory, p, static_cast<int32_t>(size), kActionMemoryClass);
}

// 0x823369A0. The Xbox wraps this in the Havok monitor's "TtFloatAtHeight" timer.
void HavokActionFloatAtHeight::ApplyAction(const HavokStepInfo* step)
{
    void* const body = entity;
    if (HavokEntity_MotionType(body) == kMotionKeyframed)
        return;
    const float off = (HavokEntity_Position(body).y - height) / fullSpeedDistance;
    const float speed = std::clamp(-(std::fabs(off) * this->speed * off), -kMostSpeed, kMostSpeed);
    const float mass = hkpRigidBody_getMass(HavokEntity_Motion(body));
    const float lift = (speed - HavokRigidBody_LinearVelocity(body).y) * inverseTime * mass;
    const Vec4 gravity = HavokWorld_Gravity(HavokEntity_World(body));
    const Vec4 force = Vec4_AddScaled(Vec4_Scaled(kUnitY, lift), gravity, -mass);
    HavokRigidBody_ApplyForce(body, step->deltaTime, &force);
}

BasketballHoopAction* BasketballHoopAction_New()
{
    void* const memory =
        hkThreadMemory_allocateChunk(t_havokThreadMemory, sizeof(BasketballHoopAction), kActionMemoryClass);
    auto* const action = new (memory) BasketballHoopAction();
    action->memSizeAndFlags = sizeof(BasketballHoopAction);
    return action;
}

HavokActionFloatAtHeight* HavokActionFloatAtHeight_New(void* body, float height, float distance, float speed, float inverseTime)
{
    void* const memory =
        hkThreadMemory_allocateChunk(t_havokThreadMemory, sizeof(HavokActionFloatAtHeight), kActionMemoryClass);
    auto* const action = new (memory) HavokActionFloatAtHeight(body, height, distance, speed, inverseTime);
    action->memSizeAndFlags = sizeof(HavokActionFloatAtHeight);
    return action;
}
