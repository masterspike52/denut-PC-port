#include "game/magnetic_action.h"

#include <algorithm>
#include <cmath>
#include <vector>

#include "core/thread_context.h"
#include "game/actuator.h"
#include "game/avatars_showdown_town_util.h"

using namespace showdown_town;

namespace
{
constexpr int32_t kActionMemoryClass = 41;
constexpr float kTwoPi = 6.2831855f;
constexpr float kMostForce = 20000.0f;
constexpr float kMostForceSquared = 400000000.0f;

// The Carlson integrals stop after this many steps, whatever's left.
constexpr int32_t kCarlsonSteps = 5;
} // namespace

// 0x82338450
float Math_CarlsonEllipticRF(int32_t* error, float y)
{
    const float tolerance = std::pow(4.76837158203125e-7f, 0.16666667f);
    if (error)
    {
        const float least = std::min(y, 1.0f);
        if (std::min(least, 0.0f) < 0.0f)
        {
            *error = 1;
            return 0.0f;
        }
        if (std::min(least, y + 1.0f) < 5.8774718e-38f)
        {
            *error = 2;
            return 0.0f;
        }
        if (std::max(y, 1.0f) > 6.8056469e37f)
        {
            *error = 3;
            return 0.0f;
        }
    }
    float x = 0.0f;
    float z = 1.0f;
    float mean = 0.0f;
    float xPart = 0.0f;
    float yPart = 0.0f;
    float zPart = 0.0f;
    for (int32_t step = 0; step < kCarlsonSteps; ++step)
    {
        mean = (z + y + x) * 0.33333334f;
        const float scale = 1.0f / mean;
        xPart = 2.0f - (mean + x) * scale;
        yPart = 2.0f - (mean + y) * scale;
        zPart = 2.0f - (mean + z) * scale;
        if (std::max({std::fabs(xPart), std::fabs(yPart), std::fabs(zPart)}) < tolerance)
            break;
        const float rootY = std::sqrt(y);
        const float rootZ = std::sqrt(z);
        const float lambda = std::sqrt(x) * (rootZ + rootY) + rootZ * rootY;
        x = (lambda + x) * 0.25f;
        y = (lambda + y) * 0.25f;
        z = (lambda + z) * 0.25f;
    }
    const float e2 = yPart * xPart - zPart * zPart;
    const float e3 = zPart * yPart * xPart;
    const float sum = (e2 * 0.041666668f - 0.1f - e3 * 0.06818182f) * e2 + e3 * 0.071428575f + 1.0f;
    if (error)
        *error = 0;
    return sum / std::sqrt(mean);
}

// 0x823386B8
float Math_CarlsonEllipticRD(int32_t* error, float y)
{
    const float tolerance = std::pow(3.973643103449831e-8f, 0.16666667f);
    if (error)
    {
        const float least = 2.0f / std::pow(3.4028235e38f, 0.6666667f);
        const float most = std::pow(tolerance * 0.1f, 0.33333334f) / std::pow(1.17549435e-38f, 0.33333334f);
        if (y < 0.0f)
        {
            *error = 1;
            return 0.0f;
        }
        if (std::max(y, 1.0f) > most * most)
        {
            *error = 2;
            return 0.0f;
        }
        if (std::min(y, 1.0f) < least)
        {
            *error = 3;
            return 0.0f;
        }
    }
    float x = 0.0f;
    float z = 1.0f;
    float sigma = 0.0f;
    float power = 1.0f;
    float mean = 0.0f;
    float xPart = 0.0f;
    float yPart = 0.0f;
    float zPart = 0.0f;
    for (int32_t step = 0; step < kCarlsonSteps; ++step)
    {
        mean = (z * 3.0f + y + x) * 0.2f;
        const float scale = 1.0f / mean;
        xPart = (mean - x) * scale;
        yPart = (mean - y) * scale;
        zPart = (mean - z) * scale;
        if (std::max({std::fabs(xPart), std::fabs(yPart), std::fabs(zPart)}) < tolerance)
            break;
        const float rootY = std::sqrt(y);
        const float rootZ = std::sqrt(z);
        const float lambda = std::sqrt(x) * (rootZ + rootY) + rootZ * rootY;
        sigma += power / ((lambda + z) * rootZ);
        power *= 0.25f;
        x = (lambda + x) * 0.25f;
        y = (lambda + y) * 0.25f;
        z = (lambda + z) * 0.25f;
    }
    const float ea = yPart * xPart;
    const float eb = zPart * zPart;
    const float ec = ea - eb;
    const float ed = ea - eb * 6.0f;
    const float ef = ec * 2.0f + ed;
    const float first = (ed * 0.10227273f - 0.21428572f - ef * zPart * 0.17307693f) * ed;
    const float second = ((ea * zPart * 0.11538462f - ec * 0.4090909f) * zPart + ef * 0.16666667f) * zPart;
    if (error)
        *error = 0;
    return sigma * 3.0f + (second + first + 1.0f) * power / (std::sqrt(mean) * mean);
}

HavokActionMagnetic::HavokActionMagnetic(const Vec4& position, const Vec4& direction, float radius, float strength, float speed,
                             float range)
    : HavokArrayAction(0)
{
    name = "Magnetic attract to action";
    point = position;
    axis = Vec3_Normalize(direction);
    loopRadius = radius;
    this->strength = strength;
    this->speed = speed;
    this->range = range;
    addsWeight = 1;
    skipsAxisSide = 1;
}

// 0x82338018 frees the chunk by its memSizeAndFlags.
void HavokActionMagnetic::operator delete(void* p, std::size_t size)
{
    hkThreadMemory_deallocateChunk(t_havokThreadMemory, p, static_cast<int32_t>(size), kActionMemoryClass);
}

// 0x82338088. The field of the loop at the body, along the axis and away from it, sets the way the body is to go.
void HavokActionMagnetic::ApplyAction(const HavokStepInfo* step)
{
    const Vec4 gravity = HavokWorld_Gravity(t_threadContext.world);
    for (int32_t i = 0; i < entityCount; ++i)
    {
        void* const body = entities[i];
        const Vec4 offset = Vec4_Sub(HavokEntity_CenterOfMass(body), point);
        if (Vec4_Length3(offset) > range)
            continue;
        const float height = Vec4_Dot3(offset, axis);
        if (skipsAxisSide && height > 0.0f)
            continue;

        const Vec4 outward = Vec4_AddScaled(offset, axis, -height);
        const float distance = Vec4_Length3(outward);
        const float inverseRadius = 1.0f / loopRadius;
        const float a = inverseRadius * distance;
        const float b = inverseRadius * height;
        const float q = (a + 1.0f) * (a + 1.0f) + b * b;
        const float modulus = std::sqrt(a * 4.0f / q);
        const float modulusSquared = modulus * modulus;
        int32_t error;
        const float k = Math_CarlsonEllipticRF(&error, 1.0f - modulusSquared);
        const float rd = Math_CarlsonEllipticRD(&error, 1.0f - modulusSquared);
        const float e = static_cast<float>(k - rd * (modulusSquared * (1.0 / 3.0)));
        const float gap = q - a * 4.0f;
        const float scale = strength / (std::sqrt(q) * loopRadius * kTwoPi);
        const float along = ((1.0f - a * a - b * b) * e / gap + k) * scale;
        const float away =
            distance == 0.0f ? 0.0f : ((b * b + a * a + 1.0f) * e / gap - k) * (height / distance) * scale;
        const Vec4 field = Vec4_AddScaled(Vec4_Scaled(axis, along), Vec3_Normalize(outward), away);

        void* const motion = HavokEntity_Motion(body);
        const float mass = hkpRigidBody_getMass(motion);
        const Vec4 velocity = Vec4_AddScaled(field, Vec3_Normalize(field), speed);
        Vec4 force = Vec4_Scaled(Vec4_Sub(velocity, HavokRigidBody_LinearVelocity(body)), mass / step->deltaTime);
        const float squared = Vec4_Dot3(force, force);
        if (squared > kMostForceSquared)
            force = Vec4_Scaled(force, kMostForce / std::sqrt(squared));
        force = Vec4_AddScaled(force, gravity, addsWeight ? mass : -mass);
        HavokRigidBody_ApplyForce(body, step->deltaTime, &force);
    }
}

HavokActionJiggyBank::HavokActionJiggyBank(const Vec4& axis, const Vec4& position) : HavokArrayAction(0)
{
    name = "JiggyBank";
    this->axis = axis;
    point = position;
    pull = -2.0f;
    range = 10.0f;
    pullPower = -1.6f;
    swirl = 2.0f;
    holdsWeight = 1;
    push = 250.0f;
    pushPower = 1.3f;
    pusherIndex = 0;
    maxDistance = 6.0f;
}

// 0x82337888 frees the chunk by its memSizeAndFlags.
void HavokActionJiggyBank::operator delete(void* p, std::size_t size)
{
    hkThreadMemory_deallocateChunk(t_havokThreadMemory, p, static_cast<int32_t>(size), kActionMemoryClass);
}

// 0x823378F8. The Xbox wraps this in the Havok monitor's "TtJiggyBank" timer.
void HavokActionJiggyBank::ApplyAction(const HavokStepInfo* step)
{
    const Vec4 gravity = HavokWorld_Gravity(t_threadContext.world);
    const int32_t count = entityCount;
    if (++pusherIndex >= count)
        pusherIndex = 0;
    if (count <= 0)
        return;
    const Vec4 other = HavokEntity_Position(entities[pusherIndex]);
    for (int32_t i = 0; i < count; ++i)
    {
        void* const body = entities[i];
        const Vec4 position = HavokEntity_Position(body);
        const Vec4 offset = Vec4_Sub(position, point);
        const float distance = Vec4_Length3(offset);
        if (distance >= range)
            continue;
        const Vec4 outward = Vec3_Normalize(offset);
        const float pull = this->pull / static_cast<float>(std::pow(distance, pullPower));
        const Vec4 round = Vec3_Normalize(Vec3_Cross(axis, outward));
        Vec4 force = Vec4_AddScaled(Vec4_Scaled(round, swirl), outward, pull);
        if (i != pusherIndex)
        {
            const Vec4 apart = Vec4_Sub(position, other);
            const float push = this->push / static_cast<float>(std::pow(Vec4_Length3(apart), pushPower));
            force = Vec4_AddScaled(force, Vec3_Normalize(apart), push);
        }
        const float mass = hkpRigidBody_getMass(HavokEntity_Motion(body));
        if (distance > maxDistance)
        {
            const float leaving = Vec4_Dot3(HavokRigidBody_LinearVelocity(body), outward);
            if (leaving > 0.0f)
                force = Vec4_AddScaled(force, outward, -(leaving / step->deltaTime * mass));
        }
        force = Vec4_AddScaled(force, gravity, holdsWeight ? -mass : 0.0f);
        HavokRigidBody_ApplyForce(body, step->deltaTime, &force);
    }
}

// 0x823A9438. The Xbox copies the entities out first through its slot 4.
void HavokArrayAction_RemoveAndClear(HavokArrayAction* action)
{
    if (void* const world = HavokAction_World(action))
        hkpWorld_RemoveAction(world, action);
    const std::vector<void*> bodies(action->entities, action->entities + action->entityCount);
    for (void* const body : bodies)
        hkpArrayAction_RemoveEntity(action, body);
}
