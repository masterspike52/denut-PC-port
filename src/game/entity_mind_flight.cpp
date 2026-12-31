#include "game/entity_mind_flight.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstring>

#include "core/array.h"
#include "core/frame_timer.h"
#include "core/inline_array.h"
#include "core/io/file_requests.h"
#include "core/io/file_streamer.h"
#include "game/actor_mind.h"
#include "game/avatar_effects.h"
#include "game/camera_modes.h"
#include "game/entity_math.h"
#include "game/entity_mind_common.h"
#include "game/entity_mind_drive.h"
#include "game/entity_mind_human.h"
#include "game/level_shapes.h"
#include "game/script_conditions.h"
#include "game/state_common.h"
#include "game/vehicle_block_jet.h"

using camera_modes::Add;
using camera_modes::Clamp;
using camera_modes::Scale;
using entity_mind::Destination;
using entity_mind::Flat;
using entity_mind::Forward;
using entity_mind::PushSticks;
using entity_mind::SetDestination;
using entity_mind::SetupPosition;
using entity_mind::TooFast;
using entity_mind::WriteSample;
using entity_strategy::AddScaled;
using entity_strategy::BoxMiddle;
using entity_strategy::DistanceSq;
using entity_strategy::Dot3;
using entity_strategy::Sub;

namespace
{
using Group = WorldActorGroup;
using Member = WorldActorGroupMember;
using Flier = WorldFlier;

constexpr float kFlierRangeSq = 1225.0f;  // how far off another flier is seen, squared
constexpr float kTooFastSpeed = 0.01f;    // what a goal pushes while its entity is too fast
constexpr uint32_t kGroupCapacity = 16;
constexpr int32_t kPointCandidates = 5;

Group* GroupByIndex(WorldActorGroups* groups, int32_t index)
{
    auto* const end = InlineArray_End<Group>(groups->groups);
    for (auto* group = InlineArray_Begin<Group>(groups->groups); group < end; ++group)
    {
        if (group->index == index)
            return group;
    }
    return nullptr;
}

Member* FindMember(Entity* entity)
{
    const Group* const group = WorldActorGroups_FindGroupOf(&entity->world->actorGroups, entity);
    if (!group || !group->members)
        return nullptr;
    auto* const end = reinterpret_cast<Member*>(group->members->end);
    for (auto* member = reinterpret_cast<Member*>(group->members->begin); member < end; ++member)
    {
        if (member->entity == entity)
            return member;
    }
    return nullptr;
}

void AddMember(Group* group, Entity* entity, const MindFlock* flock)
{
    auto* const member = static_cast<Member*>(Array_Push(&group->members));
    *member = Member{};
    member->entity = entity;
    static_assert(offsetof(Member, unk70) - offsetof(Member, groupKindAndLookAngle) >= sizeof(MindFlock) - 8);
    std::memcpy(member->groupKindAndLookAngle, flock, sizeof(MindFlock));
}

// Whether the cylinder is one of the kind, 0 and 1 being any.
bool KindFits(const LevelElementCylinderVolumeEntry* cylinder, uint32_t kind, uint32_t id)
{
    const uint32_t bits = cylinder->kindBits;
    if (kind && bits && kind != 1 && bits != 1 && !(bits & kind))
        return false;
    return !g_matchCylinderGameRefs || !id || id == cylinder->gameRef;
}

uint32_t CylinderKind(int32_t kind)
{
    if (static_cast<uint32_t>(kind) < 2)
        return 2;
    return kind == 4 ? 4 : 0;
}

bool OnFloor(const ActorBody* body)
{
    return actor_state::Flag(body, kActorBodyFlagIsOnTheFloor);
}
} // namespace

// 0x823A40B0
void entityMindHuman_FlyStraightAt(ActorMind* mind, const Vec4* point, float speed)
{
    const Vec4 way = Vec3_Normalize(Sub(*point, mind->entity->position));
    WorldPad* const pad = mind->entity->pad;
    WriteSample(pad).rightTrigger = speed;
    PushSticks(pad, Scale(way, speed));
}

// 0x823A4178
int32_t entityMindHuman_FlyToPoint(ActorMind* mind, const Vec4* point, float arrive, float slow, float top)
{
    const Entity* const entity = mind->entity;
    const float distance = entity_strategy::Distance(*point, entity->position);
    if (distance < entity_strategy::Radius(entity) + arrive + 0.1f)
        return kActorGoalDone;
    float speed = 1.0f;
    if (distance < slow)
        speed = Math_Remap(distance, 0.1f, slow, 0.0f, 1.0f);
    if (TooFast(entity->body, top))
        speed = kTooFastSpeed;
    entityMindHuman_FlyStraightAt(mind, point, speed);
    return kActorGoalRunning;
}

// 0x823A42B8
int32_t entityMindHuman_FlyToPointInFlock(ActorMind* mind, const Vec4* point, float arrive, float slow, float top,
                                              const MindFlock* flock, int32_t sameCylinder)
{
    Entity* const entity = mind->entity;
    ActorBody* const body = entity->body;
    GameWorld* const world = entity->world;
    if (!FindMember(entity))
        return kActorGoalFailed;
    actor_state::SetFlag(body, kActorBodyFlagIsFlocking);
    entityMindHuman_UpdateFlockGroup(entity, flock->groupKind, flock->lookAngle * entity_mind::kDegrees, flock);
    const Member* const member = FindMember(entity);
    if (!member)
        return kActorGoalFailed;

    const Group* const own = mind->groupId > -1 ? GroupByIndex(&world->actorGroups, mind->groupId) : nullptr;
    Vec4 aim;
    float speed;
    if (!own || own->leader != entity)
    {
        actor_state::ClearFlag(body, kActorBodyFlagIsFlockLeader);
        const Group* const group = WorldActorGroups_FindGroupOf(&world->actorGroups, entity);
        Vec4 follow{};
        if (group && group->leader)
            follow = Scale(Sub(group->leader->position, entity->position), flock->followStrength);
        const Vec4 apart = entityMindHuman_GetAvoidancePush(entity, flock->avoidDistance, flock->avoidStrength);
        speed = actor_state::Length3(entity->velocity) > member->neighborSpeed ? flock->speedWhenFaster : flock->speedWhenSlower;
        aim = Add(Add(Add(member->separation, member->cohesion), apart), member->alignment);
        aim = Add(entity->position, Add(Add(aim, follow), member->containment));
    }
    else
    {
        actor_state::SetFlag(body, kActorBodyFlagIsFlockLeader);
        if (mind->target && sameCylinder)
        {
            const uint32_t kind = CylinderKind(flock->groupKind);
            const LevelElementCylinderVolumeEntry* const there =
                CylinderVolume_FindNearest(&world->cylinders, kind, entity->gameRef, *point);
            const LevelElementCylinderVolumeEntry* const target =
                CylinderVolume_FindNearest(&world->cylinders, kind, entity->gameRef, mind->target->shape.base);
            if (!there || !target)
                return kActorGoalFailed;
            if (there != target)
                return kActorGoalDone;
        }
        const Vec4 way = Sub(*point, entity->position);
        const float distance = actor_state::Length3(way);
        if (distance < entity_strategy::Radius(entity) + arrive + 0.1f)
            return kActorGoalDone;
        speed = 1.0f;
        if (distance < slow)
            speed = Math_Remap(distance, 0.1f, slow, 0.0f, 1.0f);
        if (TooFast(body, top))
            speed = kTooFastSpeed;
        const Vec4 apart = entityMindHuman_GetAvoidancePush(entity, flock->avoidDistance, flock->avoidStrength);
        aim = Add(Add(Add(way, member->separation), apart), member->containment);
        aim = Add(entity->position, AddScaled(aim, member->cohesion, flock->leaderCentreStrength));
    }
    entityMindHuman_FlyStraightAt(mind, &aim, speed);
    return kActorGoalRunning;
}

// 0x8243BE50. Picks the speed, and puts an entity that flies in a group in one and among the level's fliers.
void entityMindHuman_StartFlyGoal(ActorMind* mind, MindFlyState* state, const MindFlyParams* params)
{
    Entity* const entity = mind->entity;
    state->topSpeed = entity_strategy::RandomBetween(params->minSpeed, params->maxSpeed);
    if (!params->fliesInGroup)
        return;
    actor_state::SetFlag(entity->body, kActorBodyFlagIsFlockLeader);
    void* const data = Asset_Get(&params->flockAsset, 0);
    std::memcpy(&state->flock, data, sizeof(MindFlock));
    Asset_Release(data);
    WorldActorGroups* const groups = &entity->world->actorGroups;
    if (mind->groupId <= -1)
        WorldActorGroups_StartGroup(groups, entity, state->flock.groupKind, &state->flock);
    else if (const Group* const own = GroupByIndex(groups, mind->groupId); own && own->leader == entity)
        WorldActorGroups_FindGroupOf(groups, entity)->gatherPoint = Destination(mind);
    auto* const flier = static_cast<Flier*>(InlineArray_Push(&entity->world->level->fliers));
    flier->entity = entity;
    flier->type = entity->tag;
    flier->kind = state->flock.groupKind;
}

// 0x82438F90
int32_t entityMindHuman_StepFlyToTarget(ActorMind* mind, ActorGoal* goal)
{
    static constexpr int32_t kDown[3] = {kActorBodyFlagIsGettingUp, kActorBodyFlagIsInKnockDown,
                                         kActorBodyFlagIsLyingOnTheFloor}; // 0x8211EF2C
    const Entity* const entity = mind->entity;
    const ActorBody* const body = entity->body;
    const TargetBox* const target = mind->target;
    if (!target)
        return kActorGoalDone;
    if (ActorGoal_Param<int32_t>(goal, 0x3C) && !target->kind && actorBody_HasAnyFlag(target->entity->body, kDown, 3))
        return kActorGoalRunning;
    if (OnFloor(body) && !ActorGoal_Param<int32_t>(goal, 0x28))
        return kActorGoalFailed;
    Vec4 aim = BoxMiddle(target);
    aim.y += ActorGoal_Param<float>(goal, 0x44);
    const float ahead = ActorGoal_Param<float>(goal, 0x34);
    if (ahead > 0.0f)
    {
        const Vec4 facing = Flat(target->velocity);
        const float along = Dot3(facing, Sub(target->shape.base, entity->position));
        if (!ActorGoal_Param<int32_t>(goal, 0x38) || along < 0.0f)
            aim = AddScaled(aim, facing, ahead);
    }
    const float distance = entity_strategy::Distance(aim, entity->position);
    if (!ActorGoal_Param<int32_t>(goal, 0x40) &&
        distance < entity_strategy::Radius(entity) + entity->scaleZ * body->reachPastRadius + target->shape.radius +
                       ActorGoal_Param<float>(goal, 0x20) + 0.1f)
        return kActorGoalDone;
    float speed = 1.0f;
    const float slow = ActorGoal_Param<float>(goal, 0x24);
    if (distance < slow)
        speed = Math_Remap(distance, 0.0f, slow, 0.0f, 1.0f);
    if (TooFast(body, ActorGoal_Param<float>(goal, 0x48)))
        speed = kTooFastSpeed;
    entityMindHuman_FlyStraightAt(mind, &aim, speed);
    return kActorGoalRunning;
}

// 0x82438CC0. Away from the target until it's far enough, lower the smaller the goal's percentage.
int32_t entityMindHuman_StepGruntbotFlyEvadeTarget(ActorMind* mind, ActorGoal* goal)
{
    const Entity* const entity = mind->entity;
    if (!mind->target)
        return kActorGoalDone;
    const Vec4 away = Sub(entity->position, BoxMiddle(mind->target));
    const float far = ActorGoal_Param<float>(goal, 0x20);
    if (Dot3(away, away) > far * far && !ActorGoal_Param<int32_t>(goal, 0x1C))
        return kActorGoalDone;
    const float speed = TooFast(entity->body, ActorGoal_Param<float>(goal, 0x18)) ? kTooFastSpeed : 1.0f;
    Vec4 aim = Add(entity->position, away);
    aim.y = Math_Remap(ActorGoal_Param<float>(goal, 0x24), 0.0f, 100.0f, entity->position.y, aim.y);
    entityMindHuman_FlyStraightAt(mind, &aim, speed);
    return kActorGoalRunning;
}

// 0x82437328. Round the target in a circle that closes in as it comes down.
int32_t entityMindHuman_StepCircleTarget(ActorMind* mind, ActorGoal* goal)
{
    constexpr float kLead = 5.0f;
    const Entity* const entity = mind->entity;
    if (!mind->target)
        return kActorGoalDone;
    const float speed = ActorGoal_Param<float>(goal, 0x18);
    const float wideRadius = ActorGoal_Param<float>(goal, 0x1C);
    const float nearRadius = ActorGoal_Param<float>(goal, 0x20);
    const float highest = ActorGoal_Param<float>(goal, 0x24);
    const float lowest = ActorGoal_Param<float>(goal, 0x28);
    float& radius = ActorGoal_Param<float>(goal, 0x38);
    float& height = ActorGoal_Param<float>(goal, 0x3C);
    Vec4 centre = BoxMiddle(mind->target);
    const float end = lowest + centre.y;
    if (entity->position.y < end + 0.1f)
        return kActorGoalDone;
    radius = std::max(nearRadius, radius - (wideRadius - nearRadius) / ActorGoal_Param<float>(goal, 0x2C) * entity->frameTime);
    centre.y = 0.0f;
    Vec4 out = Sub(entity->position, centre);
    out.y = 0.0f;
    out = Scale(out, radius / actor_state::Length3(out));
    const Vec4 along = Scale(Vec3_Normalize(Vec4{out.z, 0.0f, -out.x, 0.0f}), kLead);
    height = std::max(end, height - (highest - lowest) / ActorGoal_Param<float>(goal, 0x30) * entity->frameTime);
    Vec4 point = Add(Add(out, along), centre);
    point.y = height;
    PushSticks(entity->pad, Scale(Vec3_Normalize(Sub(point, entity->position)), speed));
    return kActorGoalRunning;
}

// 0x82439200
int32_t entityMindHuman_StepFlyAroundCourse(ActorMind* mind, ActorGoal* goal)
{
    if (!mind->path)
        return kActorGoalFailed;
    const Entity* const entity = mind->entity;
    WorldPathFollower* const block = mind->pathFollower;
    if (ActorGoal_Param<float>(goal, 0x24) > 0.0f)
        entityMindHuman_SwayFlightOnCourse(mind, goal, block);
    float lead = ActorGoal_Param<float>(goal, 0x1C);
    if (lead <= 0.0f)
        lead = std::max(actor_state::Length3(entity->velocity) * entity_mind::kMilesPerHour * 0.1f, 2.5f);
    block->aimDistance = lead;
    Vec4 point = block->aimPoint;
    point.y += ActorGoal_Param<float>(goal, 0x30);
    const Vec4 way = Vec3_Normalize(Sub(point, entity->position));
    PushSticks(entity->pad, Scale(way, ActorGoal_Param<float>(goal, 0x18)));
    return kActorGoalRunning;
}

// 0x824393B0. Drifts across the course and up and down, to new random places every few seconds.
void entityMindHuman_SwayFlightOnCourse(ActorMind* mind, ActorGoal* goal, WorldPathFollower* block)
{
    const float step = mind->entity->frameTime;
    float& across = ActorGoal_Param<float>(goal, 0x28);
    float& up = ActorGoal_Param<float>(goal, 0x2C);
    if (entity_strategy::CountDown(&ActorGoal_Param<float>(goal, 0x34), step))
    {
        across = actor_state::Random() * ActorGoal_Param<float>(goal, 0x24);
        up = actor_state::Random() * ActorGoal_Param<float>(goal, 0x20);
        ActorGoal_Param<float>(goal, 0x34) = actor_state::Random() * 2.0f + 3.0f;
    }
    float& height = ActorGoal_Param<float>(goal, 0x30);
    height += Clamp(up - height, -step, step);
    block->levelPathBlend += Clamp(across - block->levelPathBlend, -step, step);
}

// 0x82439518. Turns its buggy, or what that rides on, to the target while rolling, and flies at it.
int32_t entityMindHuman_StepDiveBombAtTarget(ActorMind* mind, ActorGoal* goal)
{
    Entity* const entity = mind->entity;
    if (!mind->target || !entity->buggy)
        return kActorGoalFailed;
    const Vec4 aim = BoxMiddle(mind->target);
    float pitch = 0.0f;
    float yaw = 0.0f;
    Vector3_ToPitchYaw(&pitch, &yaw, Sub(aim, entity->position));
    float& roll = ActorGoal_Param<float>(goal, 0x20);
    roll += entity->frameTime * ActorGoal_Param<float>(goal, 0x1C) * entity_mind::kTwoPi;
    if (roll > entity_mind::kTwoPi)
        roll -= entity_mind::kTwoPi;
    const float angles[3] = {pitch, yaw, roll};
    const Vec4 rotation = Quat_Normalize(Quat_FromEuler(angles));
    Entity* const parent = Entity_GetParent(entity);
    Entity* const mover = parent ? parent : entity;
    mover->hasNewTarget = 1;
    mover->stopsActuator = 1;
    mover->holdsTarget = 0;
    mover->targetAngularDamping = 1.0f;
    mover->targetTorqueSmoothing = 0.7f;
    mover->targetAngularPeriod = 0.0f;
    mover->movesToTarget = 0;
    mover->turnsToTarget = 1;
    mover->targetRotation = rotation;
    entityMindHuman_FlyStraightAt(mind, &aim, ActorGoal_Param<float>(goal, 0x18));
    return kActorGoalRunning;
}

// 0x82439B08
int32_t entityMindHuman_StepHoverAtDestination(ActorMind* mind, ActorGoal* goal)
{
    constexpr float kLimit = 0.001f; // miles an hour
    const Entity* const entity = mind->entity;
    float& time = ActorGoal_Param<float>(goal, 0xA4);
    const float most = ActorGoal_Param<float>(goal, 0x18);
    time += entity->frameTime;
    if (most > 0.0f && time > most)
        return kActorGoalDone;
    if (entity->ride && entity->ride->specospyAction)
    {
        entityMindHuman_HoldHoverOverDestination(mind);
        entityMindHuman_UpdateHoverLift(mind, goal);
        return kActorGoalRunning;
    }
    const Vec4 point = Destination(mind);
    MindDrive* const drive = &ActorGoal_Param<MindDrive>(goal, 0x1C);
    if (mind->path)
        return entityMindHuman_DriveVehicleOnPath(mind, mind->path, mind->pathFollower, drive, kLimit, 0.0f, nullptr);
    return entityMindHuman_DriveVehicleToPoint(mind, &point, drive, kLimit);
}

// 0x82439C08
void entityMindHuman_HoldHoverOverDestination(ActorMind* mind)
{
    constexpr float kAhead = 2.0f; // seconds of its velocity it allows for
    const Entity* const entity = mind->entity;
    const Entity* const vehicle = entity->ride;
    if (!vehicle)
        return;
    const Vec4 forward = Forward(vehicle);
    const Vec4 lead = Flat(Sub(Destination(mind), AddScaled(entity->position, entity->velocity, kAhead)));
    Vec4 side;
    Entity_GetSideAxis(vehicle, &side);
    SpecospyActionBase* const action = entity_strategy::Action(vehicle);
    action->hasInput = 1;
    action->stepsWithoutInput = 0;
    action->throttle = entity_strategy::ClampUnit(Dot3(lead, forward) * 0.1f);
    action->strafe = entity_strategy::ClampUnit(Dot3(lead, side) * 0.1f);
}

// 0x82439DB0. Holds the destination's height: up while a second of its velocity leaves it below, else down, eased.
void entityMindHuman_UpdateHoverLift(ActorMind* mind, ActorGoal* goal)
{
    const Entity* const entity = mind->entity;
    const Entity* const vehicle = entity->ride;
    if (!vehicle)
        return;
    float& lift = ActorGoal_Param<float>(goal, 0xA8);
    float& timer = ActorGoal_Param<float>(goal, 0xAC);
    int32_t& up = ActorGoal_Param<int32_t>(goal, 0xB0);
    if (timer != 0.0f)
        timer = std::max(timer - entity->frameTime, 0.0f);
    const int32_t isBelow = entity->position.y + entity->velocity.y < Destination(mind).y ? 1 : 0;
    if (timer == 0.0f && isBelow != up)
    {
        up = isBelow;
        timer = 1.0f;
    }
    const float want = up ? 0.1f : -0.1f;
    lift += (want - lift) * Frame_ShareOver(0.1f, entity->frameTime);
    entity_strategy::Action(vehicle)->lift = lift;
    for (VehicleBlockEntry* entry = vehicle->blocks; entry < vehicle->blocksEnd; ++entry)
    {
        if (entry->block->kind == 8)
            static_cast<VehicleBlockJetEngine*>(entry->block)->driverThrustShare = want > 0.0f ? want * 0.5f : 0.000001f;
    }
}

// 0x82438E20
int32_t entityMindHuman_PickRandomFlyDestination(ActorMind* mind, int32_t atSetup, int32_t aroundSetup, int32_t nearest,
                                        float radius, uint32_t kind)
{
    const Entity* const entity = mind->entity;
    const WorldCylinders* const cylinders = &entity->world->cylinders;
    if (!cylinders->cylinders.count)
        return kActorGoalFailed;
    if (atSetup)
    {
        SetDestination(mind, SetupPosition(entity));
        return kActorGoalDone;
    }
    const Vec4 point = aroundSetup ? SetupPosition(entity) : entity->position;
    Vec4 out;
    int32_t found = 0;
    if (nearest)
    {
        const LevelElementCylinderVolumeEntry* const cylinder = CylinderVolume_FindNearest(cylinders, kind, entity->gameRef, point);
        if (cylinder)
        {
            found = CylinderVolume_RandomPointNear(cylinder, &point, radius, &out);
            if (entity->entityKind == 5 && !found)
                found = CylinderVolume_RandomPoint(cylinder, &out);
        }
    }
    else
        found = WorldCylinders_RandomPointNear(cylinders, kind, &point, radius, entity->gameRef, &out);
    if (!found)
        return kActorGoalFailed;
    SetDestination(mind, out);
    return kActorGoalDone;
}

// 0x82438BE8
int32_t entityMindHuman_PickFlyDestinationByTarget(ActorMind* mind, ActorGoal* goal)
{
    const uint32_t kind = ActorGoal_Param<uint32_t>(goal, 0x30);
    if (!mind->target)
    {
        if (!ActorGoal_Param<int32_t>(goal, 0x18))
            return kActorGoalFailed;
        return entityMindHuman_PickRandomFlyDestination(mind, ActorGoal_Param<int32_t>(goal, 0x28),
                                               ActorGoal_Param<int32_t>(goal, 0x24),
                                               ActorGoal_Param<int32_t>(goal, 0x2C),
                                               ActorGoal_Param<float>(goal, 0x20), kind);
    }
    const Entity* const entity = mind->entity;
    const WorldCylinders* const cylinders = &entity->world->cylinders;
    if (!cylinders->cylinders.count)
        return kActorGoalFailed;
    // The Xbox doesn't look whether there's one of the kind.
    const LevelElementCylinderVolumeEntry* const cylinder =
        CylinderVolume_FindNearest(cylinders, kind, entity->gameRef, mind->target->shape.base);
    if (!cylinder)
        return kActorGoalFailed;
    Vec4 out;
    CylinderVolume_RandomPoint(cylinder, &out);
    SetDestination(mind, out);
    return kActorGoalDone;
}

// 0x82511BD0
const LevelElementCylinderVolumeEntry* CylinderVolume_FindNearest(const WorldCylinders* cylinders, uint32_t kind, uint32_t id,
                                                 const Vec4& point)
{
    const LevelElementCylinderVolumeEntry* nearest = nullptr;
    float nearestSq = 3.4028235e38f;
    auto* const end = InlineArray_End<const LevelElementCylinderVolumeEntry>(cylinders->cylinders);
    for (auto* cylinder = InlineArray_Begin<const LevelElementCylinderVolumeEntry>(cylinders->cylinders); cylinder < end; ++cylinder)
    {
        if (!KindFits(cylinder, kind, id))
            continue;
        const float distanceSq = DistanceSq(point, cylinder->center);
        if (!nearest || distanceSq < nearestSq)
        {
            nearestSq = distanceSq;
            nearest = cylinder;
        }
    }
    return nearest;
}

// 0x82511C98
int32_t CylinderVolume_RandomPoint(const LevelElementCylinderVolumeEntry* cylinder, Vec4* out)
{
    const float distance = actor_state::Random() * cylinder->radius;
    const float angle = actor_state::Random() * entity_mind::kTwoPi;
    *out = Vector3_MoveAlongYaw(cylinder->base, angle, distance);
    out->y += actor_state::Random() * cylinder->height;
    return 1;
}

// 0x82511D78
int32_t WorldCylinders_RandomPointNear(const WorldCylinders* cylinders, uint32_t kind, const Vec4* point,
                                      float radius, uint32_t id, Vec4* out)
{
    Vec4 points[kPointCandidates];
    int32_t count = 0;
    auto* const end = InlineArray_End<const LevelElementCylinderVolumeEntry>(cylinders->cylinders);
    for (auto* cylinder = InlineArray_Begin<const LevelElementCylinderVolumeEntry>(cylinders->cylinders);
         cylinder < end && count < kPointCandidates; ++cylinder)
    {
        if (KindFits(cylinder, kind, id) && CylinderVolume_RandomPointNear(cylinder, point, radius, &points[count]))
            ++count;
    }
    if (!count)
        return 0;
    *out = points[static_cast<int32_t>(actor_state::Random() * static_cast<float>(count))];
    return 1;
}

// 0x82511ED0. Circles that overlap give a smaller one in the part they share, one inside the other the inner one.
int32_t CylinderVolume_RandomPointNear(const LevelElementCylinderVolumeEntry* cylinder, const Vec4* point, float radius, Vec4* out)
{
    const Vec4 offset = Sub(cylinder->base, *point);
    const float distance = actor_state::Length3(offset);
    const Vec4 way = Vec3_Normalize(offset);
    float reach = cylinder->radius;
    const bool overlap = reach + distance > radius && distance - reach < radius;
    const float height = actor_state::Random() * cylinder->height + cylinder->base.y;
    Vec4 centre = cylinder->base;
    if (reach + distance >= radius)
    {
        if (!overlap)
            return 0;
        if (distance + radius >= reach)
        {
            const float half = (radius - (distance - reach)) * 0.5f;
            centre = AddScaled(*point, way, radius - half);
            reach = half;
        }
        else
        {
            centre = *point;
            reach = radius;
        }
    }
    const float along = actor_state::Random() * reach;
    const float angle = actor_state::Random() * entity_mind::kTwoPi;
    *out = Vector3_MoveAlongYaw(centre, angle, along);
    out->y = height;
    return CylinderVolume_ContainsPoint(cylinder, *out) ? 1 : 0;
}

// 0x82511360. Its index is the first none has in the order they're in; it gathers at the mind's destination.
WorldActorGroup* WorldActorGroups_StartGroup(WorldActorGroups* groups, Entity* entity,
                                                             int32_t kind, const MindFlock* flock)
{
    ActorMind* const mind = entity->mind;
    if (mind->groupId > -1)
    {
        if (Group* const group = GroupByIndex(groups, mind->groupId))
            WorldActorGroups_LeaveGroup(groups, entity, group);
    }
    int32_t index = 0;
    auto* const end = InlineArray_End<Group>(groups->groups);
    for (auto* group = InlineArray_Begin<Group>(groups->groups); group < end; ++group)
    {
        if (group->index == index)
            ++index;
    }
    auto* const added = static_cast<Group*>(InlineArray_PushZeroed(&groups->groups));
    added->index = index;
    added->leader = entity;
    added->kind = static_cast<uint32_t>(kind);
    added->members = Array_Create(sizeof(Member), kGroupCapacity);
    AddMember(added, entity, flock);
    mind->groupId = index;
    added->gatherPoint = Destination(mind);
    InlineArray_Sort(&groups->groups, WorldActorGroup_CompareIndex);
    return added;
}

// 0x825116C0
int WorldActorGroup_CompareIndex(const void* a, const void* b)
{
    const int32_t first = static_cast<const Group*>(a)->index;
    const int32_t second = static_cast<const Group*>(b)->index;
    return first < second ? -1 : first > second ? 1 : 0;
}

// 0x825114B0
void WorldActorGroups_JoinGroup(WorldActorGroups* groups, Entity* entity, int32_t index,
                                           const MindFlock* flock)
{
    ActorMind* const mind = entity->mind;
    if (mind->groupId > -1)
    {
        if (Group* const old = GroupByIndex(groups, mind->groupId))
            WorldActorGroups_LeaveGroup(groups, entity, old);
    }
    // Not checked on the Xbox.
    Group* const group = GroupByIndex(groups, index);
    if (!group)
        return;
    AddMember(group, entity, flock);
    mind->groupId = group->index;
    if (!group->leader)
        WorldActorGroups_FindGroupOf(groups, entity)->leader = entity;
    SetDestination(mind, group->gatherPoint);
}

// 0x824FA260
const WorldFlier* WorldLevel_NextFlierNear(const WorldLevel* level,
                                                                    const Entity* entity, int32_t kind,
                                                                    const WorldFlier* after)
{
    const Flier* const end = InlineArray_End<const Flier>(level->fliers);
    for (const Flier* flier = after ? after + 1 : InlineArray_Begin<const Flier>(level->fliers); flier < end; ++flier)
    {
        if (flier->kind == kind && DistanceSq(flier->entity->position, entity->position) < kFlierRangeSq)
            return flier;
    }
    return nullptr;
}

// 0x82537F10
void entityMindHuman_UpdateFlockGroup(Entity* entity, int32_t kind, float angle, const MindFlock* flock)
{
    WorldActorGroups* const groups = &entity->world->actorGroups;
    const WorldLevel* const level = entity->world->level;
    const Group* const own = WorldActorGroups_FindGroupOf(groups, entity);
    const Vec4 forward = Forward(entity);
    const Flier* flier = WorldLevel_NextFlierNear(level, entity, kind, nullptr);
    if (flier)
    {
        const Entity* found = nullptr;
        float bestSq = 3.4028235e38f;
        for (; flier; flier = WorldLevel_NextFlierNear(level, entity, kind, flier))
        {
            if (flier->entity == entity || WorldActorGroups_FindGroupOf(groups, flier->entity) == own)
                continue;
            const Vec4 offset = Sub(flier->entity->position, entity->position);
            const float distanceSq = Dot3(offset, offset);
            if (distanceSq < bestSq && Dot3(Vec3_Normalize(offset), forward) > Math_PolynomialCos(angle) && !found)
            {
                found = flier->entity;
                bestSq = distanceSq;
            }
        }
        if (found)
            WorldActorGroups_JoinGroup(groups, entity, found->mind->groupId, flock);
    }
    else if (own && Array_Count(own->members) > 1)
    {
        if (Group* const group = WorldActorGroups_FindGroupOf(groups, entity))
            WorldActorGroups_LeaveGroup(groups, entity, group);
        WorldActorGroups_StartGroup(groups, entity, kind, flock);
    }
}

// 0x82538190
Vec4 entityMindHuman_GetAvoidancePush(const Entity* entity, float gap, float weight)
{
    const InlineArray& avoided = entity->world->actorGroups.avoidedEntities;
    const float reach = entity->modelScale * entity->capsuleRadius * entity->scaleZ;
    Vec4 push{};
    Entity* const* const end = InlineArray_End<Entity* const>(avoided);
    for (Entity* const* it = InlineArray_Begin<Entity* const>(avoided); it < end && *it; ++it)
    {
        const Entity* const other = *it;
        const Vec4 offset = Sub(other->position, entity->position);
        const float between = actor_state::Length3(offset) - other->modelScale * other->capsuleRadius * other->scaleZ - reach;
        push = AddScaled(push, offset, Math_Remap(between, gap, 0.0f, 0.0f, 1.0f) * 2.0f * -1.0f);
    }
    return Scale(push, weight);
}
