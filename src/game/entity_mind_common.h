#pragma once

#include "game/actor_mind.h"
#include "game/entity.h"
#include "game/entity_mind_navigation.h"
#include "game/entity_strategy.h"
#include "game/level_shapes.h"
#include "game/state_common.h"
#include "game/worlds.h"

// Port-only helpers for the code the entity minds inline.
namespace entity_mind
{
constexpr float kMilesPerHour = 2.2369974f; // from metres a second
constexpr float kDegrees = 0.017453292f;
constexpr float kPi = 3.1415927f;
constexpr float kHalfPi = 1.5707964f;
constexpr float kTwoPi = 6.2831855f;

inline PadSample& WriteSample(WorldPad* pad)
{
    return pad->state.samples[pad->state.latestIndex];
}
// Puts the left stick along the way, x and z, and leaves the rest.
inline void PushStick(WorldPad* pad, const Vec4& way)
{
    PadSample& sample = WriteSample(pad);
    sample.leftX = way.z;
    sample.leftY = way.x;
}
// The same, with the right stick for up and down.
inline void PushSticks(WorldPad* pad, const Vec4& way)
{
    PadSample& sample = WriteSample(pad);
    sample.leftX = way.z;
    sample.leftY = way.x;
    sample.rightX = 0.0f;
    sample.rightY = way.y;
}
inline Vec4 Flat(const Vec4& v)
{
    return Vec4{v.x, 0.0f, v.z, v.w};
}
// The point its goals go to.
inline Vec4& Destination(Entity_AC4* mind)
{
    return mind->destinations[mind->destinationIndex];
}
inline void SetDestination(Entity_AC4* mind, const Vec4& point, float unk180 = 0.0f)
{
    mind->destinations[mind->destinationIndex] = point;
    mind->unk180[mind->destinationIndex] = unk180;
}
inline Vec4 SetupPosition(const Entity* entity)
{
    return Vec4{entity->placedPosition[0], entity->placedPosition[1], entity->placedPosition[2], 0.0f};
}
inline Vec4 Forward(const Entity* entity)
{
    const float scale = 1.0f / (entity->modelScale * entity->scaleZ);
    const Vec4& row = entity->transform.r[2];
    return Vec4{row.x * scale, row.y * scale, row.z * scale, row.w * scale};
}
// A Vec4 among a goal's parameters, which needn't be aligned there.
inline Vec4 LoadVec(ActorGoal* goal, uint32_t offset)
{
    const float* const v = &ActorGoal_Param<float>(goal, offset);
    return Vec4{v[0], v[1], v[2], v[3]};
}
inline void StoreVec(ActorGoal* goal, uint32_t offset, const Vec4& value)
{
    float* const v = &ActorGoal_Param<float>(goal, offset);
    v[0] = value.x;
    v[1] = value.y;
    v[2] = value.z;
    v[3] = value.w;
}
// Walks to the point the way the twelve parameters from the offset on say.
inline int32_t WalkByGoal(Entity_AC4* mind, ActorGoal* goal, uint32_t offset, const Vec4* point, float arrive,
                          float slow, float speed, Entity* const* entities = nullptr, int32_t count = 0)
{
    const auto real = [goal, offset](uint32_t at) { return ActorGoal_Param<float>(goal, offset + at); };
    const auto whole = [goal, offset](uint32_t at) { return ActorGoal_Param<int32_t>(goal, offset + at); };
    return entityMindHuman_util_8224A3D0(mind, mind->entity->pad, point, arrive, slow, speed, entities, count,
                                         ActorGoal_Param<uint32_t>(goal, offset), whole(0x04), real(0x08), real(0x0C),
                                         real(0x10), real(0x14), real(0x18), whole(0x1C), whole(0x20), real(0x24),
                                         real(0x28), real(0x2C));
}
// The most it moves in mode 1, times what its goal allows; past it the goals ease off.
inline bool TooFast(const EntityAC8* body, float scale)
{
    return actor_state::Length3(body->entity->velocity) > body->flySpeed * body->speedLimitScale * body->speedScale * scale;
}
} // namespace entity_mind
