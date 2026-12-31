#include "game/world_groups.h"

#include <cmath>

#include "core/array.h"
#include "core/inline_array.h"
#include "game/entity.h"
#include "game/entity_math.h"
#include "game/level_shapes.h"
#include "game/worlds.h"

int32_t g_matchCylinderGameRefs; // 0x82E19E34

namespace
{
using Member = WorldActorGroupMember;

Vec4 Add(const Vec4& a, const Vec4& b)
{
    return Vec4{a.x + b.x, a.y + b.y, a.z + b.z, a.w + b.w};
}

Vec4 Sub(const Vec4& a, const Vec4& b)
{
    return Vec4{a.x - b.x, a.y - b.y, a.z - b.z, a.w - b.w};
}

Vec4 Scale(const Vec4& v, float s)
{
    return Vec4{v.x * s, v.y * s, v.z * s, v.w * s};
}

float Dot3(const Vec4& a, const Vec4& b)
{
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

float Length3(const Vec4& v)
{
    return std::sqrt(Dot3(v, v));
}

// The entity's forward axis without its scale. The Xbox divides by a reciprocal estimate.
Vec4 Forward(const Entity* entity)
{
    return Scale(entity->transform.r[2], 1.0f / (entity->modelScale * entity->scaleZ));
}

float Radius(const Entity* entity)
{
    return entity->modelScale * entity->capsuleRadius * entity->scaleZ;
}

// The cylinders a group's kind keeps to: 2 below kind 2, 4 for kind 4, else any.
uint32_t CylinderKind(uint32_t kind)
{
    if (kind < 2)
        return 2;
    return kind == 4 ? 4 : 0;
}

Member* MembersBegin(const WorldActorGroup* entry)
{
    return reinterpret_cast<Member*>(entry->members->begin);
}

Member* MembersEnd(const WorldActorGroup* entry)
{
    return reinterpret_cast<Member*>(entry->members->end);
}
} // namespace

// 0x8226B3D0. Steers each group's members, then hands the group to a new leader: the member nearest its point, or
// for kind 1 the one in reach most ahead of the current leader.
void WorldActorGroups_Update(WorldActorGroups* block)
{
    auto* const end = InlineArray_End<WorldActorGroup>(block->groups);
    for (auto* entry = InlineArray_Begin<WorldActorGroup>(block->groups); entry < end; ++entry)
    {
        const int32_t count = static_cast<int32_t>(Array_Count(entry->members));
        if (!count)
            continue;
        WorldActorGroup_SteerMembers(block->world, entry);
        Vec4 forwards{}; // v45 | v77 on the Xbox, taken as zero
        Entity* leader = nullptr;
        if (entry->kind != 1)
        {
            const Member* nearest = nullptr;
            float nearestSq = 0.0f;
            for (const Member* member = MembersBegin(entry); member < MembersEnd(entry); ++member)
            {
                const Vec4 offset = Sub(entry->gatherPoint, member->entity->position);
                const float distanceSq = Dot3(offset, offset);
                if (!nearest || distanceSq < nearestSq)
                {
                    nearestSq = distanceSq;
                    nearest = member;
                }
                forwards = Add(forwards, Forward(member->entity));
            }
            if (nearest && entry->leader != nearest->entity)
                leader = nearest->entity;
        }
        else if (!entry->leader)
        {
            leader = MembersBegin(entry)->entity;
        }
        else
        {
            const Entity* const current = entry->leader;
            const Vec4 ahead = Forward(current);
            const Member* best = nullptr;
            float bestDot = -1.0f;
            for (const Member* member = MembersBegin(entry); member < MembersEnd(entry); ++member)
            {
                const Entity* const other = member->entity;
                if (other != current &&
                    WorldCylinders_IsPointInside(&other->world->cylinders, other->position, CylinderKind(entry->kind),
                                          other->gameRef, nullptr))
                {
                    const Vec4 offset = Sub(other->position, current->position);
                    if (Dot3(offset, offset) < 625.0f)
                    {
                        const float along = Dot3(offset, ahead);
                        if (along > 0.0f && along > bestDot)
                        {
                            bestDot = along;
                            best = member;
                        }
                    }
                }
                forwards = Add(forwards, Forward(other));
            }
            if (best)
                leader = best->entity;
        }
        if (leader)
        {
            WorldActorGroup* const group = WorldActorGroups_FindGroupOf(block, leader);
            group->leader = leader;
            ActorMind* const ac4 = leader->mind;
            ac4->destinations[ac4->destinationIndex] = group->gatherPoint;
            ac4->unk180[ac4->destinationIndex] = 0.0f;
        }
        entry->forwardSum = Scale(forwards, static_cast<float>(count));
    }
}

// 0x825116F0. For each member: apart from those close by, towards the centre of those in view, along their
// heading, and back into its cylinder, each scaled by the member's weights.
void WorldActorGroup_SteerMembers(GameWorld* world, WorldActorGroup* entry)
{
    const WorldCylinders* const cylinders = &world->cylinders;
    const uint32_t kind = CylinderKind(entry->kind);
    const Vec4 point = entry->gatherPoint;
    for (Member* member = MembersBegin(entry); member < MembersEnd(entry); ++member)
    {
        const Entity* const self = member->entity;
        Vec4 centre{}; // v45 | v77 on the Xbox, taken as zero
        float inView = 0.0f;
        float aligned = 0.0f;
        float closeBy = 0.0f;
        const float radius = Radius(self);
        const Vec4 position = self->position;
        member->neighborSpeed = 0.0f;
        member->separation = Vec4{};
        member->cohesion = Vec4{};
        member->alignment = Vec4{};
        member->containment = Vec4{};
        for (const Member* other = MembersBegin(entry); other < MembersEnd(entry); ++other)
        {
            const Entity* const entity = other->entity;
            if (entity == self)
                continue;
            const Vec4 there = entity->position;
            const Vec4 between = Sub(position, there);
            if (Dot3(between, between) >= 1225.0f)
                continue;
            const Vec4 offset = Sub(there, position);
            const Vec4 forward = Forward(entity);
            const float facing = Dot3(offset, forward);
            float push = Math_Remap(Length3(offset) - Radius(entity) - radius, member->separationGap, 0.0f, 0.0f, 1.0f);
            const bool seen = facing > Math_PolynomialCos(member->viewAngle);
            if (!WorldCylinders_IsPointInside(cylinders, there, kind, entity->gameRef, nullptr))
                push *= 2.0f;
            member->separation = Add(Scale(offset, push * -1.0f), member->separation);
            if (seen)
            {
                inView += 1.0f;
                centre = Add(centre, there);
                aligned += 1.0f;
                member->alignment = Add(forward, member->alignment);
            }
            closeBy += 1.0f;
            member->neighborSpeed += Length3(entity->velocity);
        }
        const LevelElementCylinderVolumeEntry* cylinder = nullptr;
        WorldCylinders_IsPointInside(cylinders, point, kind, self->gameRef, &cylinder);
        if (cylinder && !CylinderVolume_ContainsPoint(cylinder, position))
            member->containment = Scale(Vec3_Normalize(Sub(cylinder->center, position)), member->containmentWeight);
        if (inView != 0.0f)
            member->cohesion = Scale(Sub(Scale(centre, 1.0f / inView), position), member->cohesionWeight);
        if (aligned != 0.0f)
            member->alignment = Scale(member->alignment, member->alignmentWeight / aligned);
        if (closeBy != 0.0f)
            member->neighborSpeed /= closeBy;
        member->separation = Scale(member->separation, member->separationWeight);
    }
}

// 0x82511678. The group with the index in the entity's mind->groupId, or null.
WorldActorGroup* WorldActorGroups_FindGroupOf(WorldActorGroups* block, const Entity* entity)
{
    const int32_t index = entity->mind->groupId;
    if (index <= -1)
        return nullptr;
    auto* const end = InlineArray_End<WorldActorGroup>(block->groups);
    for (auto* entry = InlineArray_Begin<WorldActorGroup>(block->groups); entry < end; ++entry)
    {
        if (entry->index == index)
            return entry;
    }
    return nullptr;
}

// 0x82512128. Whether the point is inside the nearest cylinder of the kind; found gets that cylinder, or null.
bool WorldCylinders_IsPointInside(const WorldCylinders* cylinders, const Vec4& point, uint32_t kind, uint32_t id,
                           const LevelElementCylinderVolumeEntry** found)
{
    const LevelElementCylinderVolumeEntry* nearest = nullptr;
    float nearestSq = 3.4028235e38f;
    auto* const end = InlineArray_End<const LevelElementCylinderVolumeEntry>(cylinders->cylinders);
    for (auto* cylinder = InlineArray_Begin<const LevelElementCylinderVolumeEntry>(cylinders->cylinders); cylinder < end; ++cylinder)
    {
        const uint32_t bits = cylinder->kindBits;
        if (kind && bits && kind != 1 && bits != 1 && !(bits & kind))
            continue;
        if (g_matchCylinderGameRefs && id && id != cylinder->gameRef)
            continue;
        const Vec4 offset = Sub(point, cylinder->base);
        const float distanceSq = Dot3(offset, offset);
        if (!nearest || distanceSq < nearestSq)
        {
            nearestSq = distanceSq;
            nearest = cylinder;
        }
    }
    if (found)
        *found = nearest;
    return nearest && CylinderVolume_ContainsPoint(nearest, point);
}

// 0x82512230. Whether the point is within the cylinder's radius and between its base and top.
bool CylinderVolume_ContainsPoint(const LevelElementCylinderVolumeEntry* cylinder, const Vec4& point)
{
    const float dx = point.x - cylinder->base.x;
    const float dz = point.z - cylinder->base.z;
    if (std::sqrt(dx * dx + dz * dz) - cylinder->radius > 0.0f)
        return false;
    if (point.y < cylinder->base.y)
        return false;
    return point.y < cylinder->height + cylinder->base.y;
}
