#pragma once

#include "game/entity_math.h"
#include "game/state_common.h"

// More port-only helpers for the code the states inline.
namespace actor_state
{
constexpr float kSixthPi = 0.52359879f;
constexpr int32_t kStateLedgeGrab = 92;

inline Vec4 Add(const Vec4& a, const Vec4& b)
{
    return Vec4{a.x + b.x, a.y + b.y, a.z + b.z, a.w + b.w};
}
inline Vec4 Minus(const Vec4& a, const Vec4& b)
{
    return Vec4{a.x - b.x, a.y - b.y, a.z - b.z, a.w - b.w};
}
inline Vec4 Times(const Vec4& v, float scale)
{
    return Vec4{v.x * scale, v.y * scale, v.z * scale, v.w * scale};
}
inline float Dot(const Vec4& a, const Vec4& b)
{
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

// The velocity it heads for, its targetVelocity.
inline Vec4 TargetVelocity(const ActorBody* body)
{
    return Vec4{body->targetVelocity[0], body->targetVelocity[1], body->targetVelocity[2], 0.0f};
}
inline void SetTarget(ActorBody* body, const Vec4& velocity)
{
    body->targetVelocity[0] = velocity.x;
    body->targetVelocity[1] = velocity.y;
    body->targetVelocity[2] = velocity.z;
}

inline const EntityAnimEntry* FindAnimation(ActorBody* body, const char* name)
{
    return Entity_PickAnim(body->entity, name, body->hasAnimationSuffix ? body->animationSuffix : nullptr);
}
// Whether the animation in the entity's first slot is over, or it has none.
inline bool AnimationDone(const Entity* entity)
{
    const Animation* const animation = PrimaryAnimation(entity);
    return !animation || Animation_IsFinished(animation);
}
// The yaw the entity faces.
inline float Facing(Entity* entity)
{
    float angles[3];
    Entity_GetWorldAngles(entity, angles);
    return angles[1];
}
// Has what moves its body hold neither its rotation nor its position.
inline void LetGo(ActorBody* body)
{
    if (!body->mover)
        return;
    body->mover->hasGoalRotation = 0;
    body->mover->hasGoalPosition = 0;
}
} // namespace actor_state
